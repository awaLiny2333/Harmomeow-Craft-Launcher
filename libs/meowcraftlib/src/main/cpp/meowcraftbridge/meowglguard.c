/*
 * meowglguard.c - GL guard: an application-side fix for the Mesa "glthread"
 * texture-upload memory-safety bug that intermittently killed Minecraft 26.x here.
 *
 * ============================== THE BUG ==============================
 *
 * Symptom
 *   With Mesa's threaded context enabled (env GALLIUM_THREAD=1) MC 26.x died at
 *   the loading screen (occasionally in-game) in ~50% of runs with SIGSEGV
 *   (SEGV_ACCERR) while reading unmapped memory. Older MC versions (<=1.21) only
 *   hit benign HotSpot safepoint-poll faults. With GALLIUM_THREAD=0 it never died.
 *
 * Crash chain (symbolised; see notes 90-archive/analysis/perf/glthread崩溃-Bug报告.md)
 *   glTexSubImage2D                                  (MC via LWJGL, Render thread)
 *     -> _mesa_TexSubImage2D -> texsubimage_err -> texture_sub_image
 *     -> st_TexSubImage                              (state tracker)
 *     -> tc_texture_subdata                          (glthread threaded context)
 *     -> zink_buffer_subdata                         (libgallium-25.0.1.so +0xE26CC4)
 *     -> memcpy(dst, src = the caller's pixel pointer, n)   <-- faulted here
 *
 * Root cause (corrected 2026-12-24 from Mesa 25.0.1 source + device disassembly)
 *   tc_texture_subdata copies <=320 B synchronously. For >320 B, when the renderpass
 *   staging path is taken (parse_renderpass_info && tc->in_renderpass), it:
 *     (a) copies layer_stride * box->depth instead of size -> over-reads client rows
 *         that have padding (e.g. GL_UNPACK_ROW_LENGTH > width);
 *     (b) calls pipe->buffer_subdata() directly from the frontend thread, bypassing
 *         threaded-context serialization. With Zink's u_upload fallback (buffers with
 *         width0 >= 8196 and no resizable BAR) the unmap/copy races with the TC
 *         worker and corrupts batch/heap state.
 *   That is the real 26.x crash (memcpy of an invalid source at a page boundary);
 *   upstream 5983a554616d fixes both (route via tc->base.buffer_subdata, pass size).
 *   The earlier "deferred client-pointer read" explanation was wrong.
 *
 *   glFlush -> _mesa_Flush -> st_glFlush(PIPE_FLUSH_ASYNC) -> tc_flush sets
 *   tc->in_renderpass = false and drains the batch; the next upload then skips the
 *   staging branch and uses the _tc_sync + direct safe path. flush helps because of
 *   this state/serialization change, not because it extends the client pointer life.
 *
 *   Mesa's libgallium is stripped but keeps a .gnu_debugdata section with a full
 *   .symtab, which is how the frames above were named; see
 *   stuffs/research/mesa/README.md for the symbolisation recipe.
 *
 * ============================== THE FIX ==============================
 *
 * LWJGL resolves every GL entry point through the library named by
 * -Dorg.lwjgl.opengl.libname (its glXGetProcAddress first, then dlsym on that
 * handle). This guard is that library: it exports glXGetProcAddress and
 * glXGetProcAddressARB (no eglGetProcAddress; LWJGL falls back to dlsym on the
 * handle, which our resolver mirrors) and forwards every name to the real
 * libGLv4, except that the CLIENT-MEMORY TEXTURE UPLOAD family gets a wrapper
 * selected by MEOW_GUARD_SYNC. The wrappers are only installed when GALLIUM_THREAD
 * is on and MEOW_GUARD_SYNC is not "none"; otherwise the resolver returns the real
 * libGLv4 pointer directly (zero trampoline cost):
 *
 *   none    no sync    (pure passthrough)
 *   flush   glFlush    (default). Non-quads paths (26.x etc.) flush after each upload.
 *                       Quads-enabled legacy GLv4 compat (1.15/1.16) uses "smart
 *                       pre-flush": when a draw has set tc->in_renderpass, flush once
 *                       *before* the next upload, so it and consecutive uploads take
 *                       the safe path without one glFlush per sprite/animation frame.
 *   finish  glFinish   (strongest; waits for the GPU -> stalls per upload)
 *
 * Evidence (on device): flush and finish crashed zero times; the only remaining
 * faults were benign constant-address HotSpot poll-page ones.
 *
 * A fourth strategy (copy the client data into a staging buffer reclaimed via
 * glFenceSync, to avoid the per-upload sync entirely) was tried and REMOVED: it
 * crashed (staging/fence reclamation timing under glthread). See
 * notes 20-design/perf/glthread-GL-guard-方案.md §2.1 for the record.
 *
 * Scope (2026-09-15)
 *   - Wrapped: glTexSubImage2D (the original crash), plus the rest of the
 *     texture-upload family that also forwards a client pointer:
 *     glTexImage2D/1D/3D, glTexSubImage1D/3D, glCompressedTexImage2D/SubImage2D.
 *     The wrappers exist because a *corrupted* (not crashing) upload shows up as
 *     a partially-blank texture -- e.g. 26.2's inventory background arriving half
 *     transparent with GALLIUM_THREAD=1 and fine with it off.
 *   - Separately, legacy GLv4 compatibility (currently 1.15.x / 1.16.x, chosen in
 *     ArkTS RendererPolicy) can replace safe GL_QUADS draws with indexed triangles
 *     (meowglquads.h); this does not change texture synchronization.
 *   - Shader-source compatibility (cold glShaderSource path only): the guard wraps
 *     glShaderSource to apply three compatibility source rewrites without touching
 *     external shaderpack files: Iris 1.4.5 centerDepth.fsh scalar
 *     `out float outputColor` -> `out vec4` (MEOW_FIX_SCALAR_FRAG_OUT), a
 *     `f > 4.0 -> vec3(0)` guard in vec3 Spheremap decode functions used by
 *     Chocapic13-family packs (MEOW_FIX_NAN_DECODE), and an
 *     `#extension GL_EXT_gpu_shader4 : enable` header for legacy
 *     `#version 110/120` sources that declare `flat`/`noperspective varying` or
 *     call GL_EXT_gpu_shader4 texture built-ins (MEOW_FIX_EXT_GPU_SHADER4;
 *     only on a Compatibility context, e.g. BSL gbuffers_basic and Bliss
 *     deferred1 on 1.16.5 + Iris 1.4.5). *Lod-only sources already covered by
 *     GL_ARB_shader_texture_lod are left unchanged; one-shot logs record the
 *     trigger family/first builtin on injection and the reason for skipped
 *     raw-preprocessor or ARB-covered Lod sources. The rewrite logic lives in
 *     meowglshader.c and is host-tested; all three knobs default on and can be
 *     set to 0 in the extra render env. A fourth, optional approximate pass
 *     (generic zero-weight mix early-out, MEOW_OPT_ZERO_WEIGHT=1, default off)
 *     lives in meowglslopt.c. GL4ES/Vulkan never load this guard.
 *   - GLv4 clear/FBO experiments live in meowglperf.h: skip/defer are default-on
 *     for legacy QUADS only when the launcher signals an active Iris shaderpack
 *     (MEOW_GL_PERF_DEFAULT=1; vanilla keeps the state machine off; explicit
 *     MEOW_SKIP_REDUNDANT_CLEAR=0 / MEOW_DEFER_CLEAR=0 opt out). FBO0 invalidation,
 *     TBDR invalidation, single-draw QUADS program conversion and zero-weight mix
 *     are opt-in. Display list or GL context switch makes the process-wide perf
 *     state machine disable itself conservatively.
 *   - Deliberately NOT wrapped by the texture-sync scope (hot per-frame paths,
 *     no evidence yet):
 *     glBufferData / glBufferSubData, glMapBuffer and friends (map/unmap), client
 *     vertex arrays, glReadPixels. The resolve path LOGS the first
 *     use of such an entry (once per name) so the next occurrence is self-diagnosing
 *     instead of guesswork.
 *     (With the boolean MEOW_GL_QUADS switch enabled, meowglquads.h additionally
 *     hooks a small set of buffer/state entries for its GL_QUADS conversion and
 *     state-cache validation; that is separate from the texture-sync wrappers above.)
 *   - The gl4es path (MC <=1.16 / legacy) uses libgl4es.so and is unaffected.
 *   - Rollback: select GL4ES for the instance (safest; bypasses desktop GL/QUADS), or
 *     switch off the per-version "threaded rendering" toggle. Pointing RENDERER_LIB
 *     back at libGLv4.so drops the QUADS compatibility layer and is not recommended
 *     for legacy compat versions.
 *
 * See notes 20-design/perf/glthread-GL-guard-方案.md, notes 90-archive/analysis/render/MC26.x渲染栈-差异分析.md §5, and
 * 00-current/运行时环境变量.md for the full plan, evidence and knobs.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <dlfcn.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "hilog/log.h"
#include "meowglshader.h"
#include "meowglslopt.h"
#include "meowglsnorm.h"

#undef LOG_TAG
#define LOG_TAG "MeowGlGuard"
#undef LOG_DOMAIN
#define LOG_DOMAIN 0x0001

typedef void (*GlProc)(void);
typedef GlProc (*GetProcFn)(const char *);
typedef void (*FnVoid)(void);

typedef void (*FnTexSubImage2D)(unsigned int target, int level, int xoff, int yoff, int w, int h,
                                unsigned int format, unsigned int type, const void *pixels);
typedef void (*FnTexImage2D)(unsigned int target, int level, int internalformat, int w, int h,
                             int border, unsigned int format, unsigned int type, const void *pixels);
typedef void (*FnTexImage1D)(unsigned int target, int level, int internalformat, int w, int border,
                             unsigned int format, unsigned int type, const void *pixels);
typedef void (*FnTexImage3D)(unsigned int target, int level, int internalformat, int w, int h,
                             int depth, int border, unsigned int format, unsigned int type,
                             const void *pixels);
typedef void (*FnTexSubImage1D)(unsigned int target, int level, int xoff, int w, unsigned int format,
                                unsigned int type, const void *pixels);
typedef void (*FnTexSubImage3D)(unsigned int target, int level, int xoff, int yoff, int zoff,
                                int w, int h, int depth, unsigned int format, unsigned int type,
                                const void *pixels);
typedef void (*FnCompressedTexImage2D)(unsigned int target, int level, unsigned int internalformat,
                                       int w, int h, int border, int imageSize, const void *data);
typedef void (*FnCompressedTexSubImage2D)(unsigned int target, int level, int xoff, int yoff,
                                          int w, int h, unsigned int format, int imageSize,
                                          const void *data);
typedef void (*FnTexStorage2D)(unsigned int target, int levels, unsigned int internalformat,
                               int width, int height);
typedef void (*FnRenderbufferStorage)(unsigned int target, unsigned int internalformat,
                                      int width, int height);
typedef void (*FnRenderbufferStorageMultisample)(unsigned int target, int samples,
                                                 unsigned int internalformat, int width,
                                                 int height);

/* A12 real-FBO probe helpers (resolved from the real libGLv4). */
typedef void (*FnGenTextures)(int n, unsigned int *textures);
typedef void (*FnBindTexture)(unsigned int target, unsigned int texture);
typedef void (*FnDeleteTextures)(int n, const unsigned int *textures);
typedef void (*FnGenFramebuffers)(int n, unsigned int *framebuffers);
typedef void (*FnBindFramebuffer)(unsigned int target, unsigned int framebuffer);
typedef void (*FnFramebufferTexture2D)(unsigned int target, unsigned int attachment,
                                       unsigned int textarget, unsigned int texture,
                                       int level);
typedef void (*FnFramebufferRenderbuffer)(unsigned int target, unsigned int attachment,
                                          unsigned int renderbuffertarget,
                                          unsigned int renderbuffer);
typedef void (*FnDrawBuffers)(int n, const unsigned int *bufs);
typedef unsigned int (*FnCheckFramebufferStatus)(unsigned int target);
typedef void (*FnDeleteFramebuffers)(int n, const unsigned int *framebuffers);
typedef void (*FnGenRenderbuffers)(int n, unsigned int *renderbuffers);
typedef void (*FnBindRenderbuffer)(unsigned int target, unsigned int renderbuffer);
typedef void (*FnDeleteRenderbuffers)(int n, const unsigned int *renderbuffers);
typedef unsigned int (*FnGetError)(void);
typedef void (*FnGetIntegerv)(unsigned int pname, int *params);

enum { SYNC_NONE = 0, SYNC_FLUSH = 1, SYNC_FINISH = 2 };

static void *g_realLib = NULL;
static GetProcFn g_realGetProc = NULL;

static GlProc meow_gl_real_proc(const char *name) {
    /* Faithful to LWJGL's pre-guard path: libGLv4's own resolver (absent today),
     * then dlsym on the libGLv4 handle (which also searches its dependencies).
     * NO dlsym(RTLD_DEFAULT): that would be a behavioural superset. */
    GlProc p = NULL;
    if (g_realGetProc != NULL) {
        p = g_realGetProc(name);
    }
    if (p == NULL && g_realLib != NULL) {
        p = (GlProc)dlsym(g_realLib, name);
    }
    return p;
}

typedef void *(*FnEglCurrentContext)(void);
static FnEglCurrentContext g_eglCurrentContext = NULL;
static FnEglCurrentContext g_mesaEglCurrentContext = NULL;
static int g_mesaEglProbed = 0;

static void *meow_gl_current_context(void) {
#ifdef RTLD_NOLOAD
    /* libEGL_mesa.so is loaded after EGL init; prefer its lock-free eglGetCurrentContext
     * over OHOS libEGL.so's wrapper (which locks a global mutex in OHOS::EglCoreInit()). */
    if (!g_mesaEglProbed) {
        g_mesaEglProbed = 1;
        void *mesa_egl = dlopen("libEGL_mesa.so", RTLD_NOW | RTLD_NOLOAD);
        if (mesa_egl != NULL) {
            FnEglCurrentContext fn = (FnEglCurrentContext)dlsym(mesa_egl, "eglGetCurrentContext");
            /* Adopt the function pointer even if no context is current *right now*:
             * the call itself returns the current context on later calls. Bailing out
             * here would burn the one-shot probe and lose the lock-free preference. */
            if (fn != NULL) {
                g_mesaEglCurrentContext = fn;
            }
        }
    }
    if (g_mesaEglCurrentContext != NULL) {
        return g_mesaEglCurrentContext();
    }
#endif
    return g_eglCurrentContext != NULL ? g_eglCurrentContext() : NULL;
}
#define MEOW_QUADS_CURRENT_CTX meow_gl_current_context

#include "meowglperf.h"
#define MEOW_PERF_HOOKS 1
#include "meowglquads.h"

static FnTexSubImage2D g_realTexSubImage2D = NULL;
static FnTexImage2D g_realTexImage2D = NULL;
static FnTexImage1D g_realTexImage1D = NULL;
static FnTexImage3D g_realTexImage3D = NULL;
static FnTexSubImage1D g_realTexSubImage1D = NULL;
static FnTexSubImage3D g_realTexSubImage3D = NULL;
static FnCompressedTexImage2D g_realCompressedTexImage2D = NULL;
static FnCompressedTexSubImage2D g_realCompressedTexSubImage2D = NULL;
static FnTexStorage2D g_realTexStorage2D = NULL;
static FnRenderbufferStorage g_realRenderbufferStorage = NULL;
static FnRenderbufferStorageMultisample g_realRenderbufferStorageMultisample = NULL;
static FnGenTextures g_realGenTextures = NULL;
static FnBindTexture g_realBindTexture = NULL;
static FnDeleteTextures g_realDeleteTextures = NULL;
static FnGenFramebuffers g_realGenFramebuffers = NULL;
static FnBindFramebuffer g_realBindFramebuffer = NULL;
static FnFramebufferTexture2D g_realFramebufferTexture2D = NULL;
static FnFramebufferRenderbuffer g_realFramebufferRenderbuffer = NULL;
static FnDrawBuffers g_realDrawBuffers = NULL;
static FnCheckFramebufferStatus g_realCheckFramebufferStatus = NULL;
static FnDeleteFramebuffers g_realDeleteFramebuffers = NULL;
static FnGenRenderbuffers g_realGenRenderbuffers = NULL;
static FnBindRenderbuffer g_realBindRenderbuffer = NULL;
static FnDeleteRenderbuffers g_realDeleteRenderbuffers = NULL;
static FnGetError g_realGetError = NULL;
static FnGetIntegerv g_realGetIntegerv = NULL;
static FnVoid g_glFinish = NULL;
static FnVoid g_glFlush = NULL;
static int g_glthread = 0;
static int g_syncMode = SYNC_FLUSH;
static int g_sync_logged = 0;
static int g_snormMode = MEOW_SNORM_AUTO;
static unsigned int g_snormLogMask = 0;
static int g_snormLock = 0;

static void meow_gl_log_sync(const char *mode) {
    if (g_sync_logged) {
        return;
    }
    g_sync_logged = 1;
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: first texture-upload sync executed (%{public}s)", mode);
}

static int env_truthy(const char *v) {
    return v != NULL && v[0] != '\0' && !(v[0] == '0' && v[1] == '\0');
}

/* Smart flush for quads-enabled legacy GLv4 compat (1.15/1.16): a draw sets
 * tc->in_renderpass=true, and Mesa 25.0.1's tc_texture_subdata staging branch then
 * over-reads/races on client uploads (1.15 default sync=none corrupts most atlas
 * textures). Flushing *before* the first upload after a draw makes that upload (and
 * consecutive uploads with no draw in between) take the safe direct path. We do not
 * flush per upload, which otherwise costs ~10x FPS on 1.15's atlas/animation uploads.
 * Non-quads paths (26.x etc.) keep the original post-upload flush.
 * Draw coverage matches meowglquads.h (glDrawArrays / multiDrawArrays / multi MDI,
 * glBegin/glEnd, glCallList(s), and indexed/instanced/indirect entrypoints). Vanilla
 * 1.15/1.16 have no glDrawElements, and 1.16 Sodium uses MDI. Exotic immediate/raster
 * entrypoints (glRect/glEval/glDrawPixels) remain untracked; for a mod that uses them
 * the fallback is GALLIUM_THREAD=0 or ZINK_DEBUG=norp (outside this guard). */
static int meow_gl_smart_flush_active(void) {
    return g_glthread && g_syncMode == SYNC_FLUSH && g_glFlush != NULL && quads_active();
}
static void meow_gl_sync_before_upload(void) {
    if (!meow_gl_smart_flush_active()) {
        return;
    }
    if (quads_take_draw_dirty()) {
        g_glFlush();
        meow_gl_log_sync("smart-preflush");
    }
}
/* Legacy post-upload flush path (non-quads paths such as 26.x, and SYNC_FINISH):
 * drain the threaded-context queue after the upload. */
static void meow_gl_sync_after_upload(void) {
    if (!g_glthread || meow_gl_smart_flush_active()) {
        return;
    }
    if (g_syncMode == SYNC_FINISH && g_glFinish != NULL) {
        g_glFinish();
        meow_gl_log_sync("finish");
    } else if (g_syncMode == SYNC_FLUSH && g_glFlush != NULL) {
        g_glFlush();
        meow_gl_log_sync("flush");
    }
}

/* ---------------- A12: SNORM render-target format virtualization ----------------
 *
 * Maleoon 916's Vulkan driver lacks SNORM color-attachment support, so Iris's
 * Complementary colortex1/4 fail FBO completeness (0x8CDD). On a Compatibility
 * context, SNORM render targets are optional: probe the real FBO per format and
 * keep native SNORM when it works; otherwise remap only NULL allocations to a
 * component-preserving float format (8-bit -> 16F, 16-bit -> 32F). Never use
 * glGetInternalformativ: Mesa reports SNORM as renderable while the FBO fails.
 *
 * Contract: only the pixels==NULL allocation path is remapped; data-bearing
 * uploads keep native SNORM. Mapping is an approximation (no SNORM clamp or
 * fixed-point quantization; packs that write out of [-1,1] can differ). The
 * force/no-probe paths (=1/=0) never call glGetError; auto probes consume any
 * pre-existing GL error and log it once. State is per EGL context.
 */
enum {
    MEOW_GL_TEXTURE_2D = 0x0DE1u,
    MEOW_GL_TEXTURE_BINDING_2D = 0x8069u,
    MEOW_GL_RENDERBUFFER = 0x8D41u,
    MEOW_GL_RENDERBUFFER_BINDING = 0x8CA7u,
    MEOW_GL_FRAMEBUFFER = 0x8D40u,
    MEOW_GL_DRAW_FRAMEBUFFER = 0x8CA9u,
    MEOW_GL_READ_FRAMEBUFFER = 0x8CA8u,
    MEOW_GL_DRAW_FRAMEBUFFER_BINDING = 0x8CA6u,
    MEOW_GL_READ_FRAMEBUFFER_BINDING = 0x8CAAu,
    MEOW_GL_COLOR_ATTACHMENT0 = 0x8CE0u,
    MEOW_GL_FRAMEBUFFER_COMPLETE = 0x8CD5u,
};

#define MEOW_SNORM_CTX_MAX 16
typedef struct {
    void *ctx;
    MeowSnormState *state;
} MeowSnormCtx;
static MeowSnormCtx g_snormCtx[MEOW_SNORM_CTX_MAX];
static int g_snormPreErrLogged = 0;
static int g_snormStateLogged = 0;

static void meow_snorm_lock(void) {
    while (__atomic_test_and_set(&g_snormLock, __ATOMIC_ACQUIRE)) {
        /* GL allocation cold path; contention is only another context's first probe. */
    }
}

static void meow_snorm_unlock(void) {
    __atomic_clear(&g_snormLock, __ATOMIC_RELEASE);
}

static const char *meow_snorm_name(unsigned int fmt) {
    switch (fmt) {
    case 0x8F94u: return "R8_SNORM";
    case 0x8F95u: return "RG8_SNORM";
    case 0x8F96u: return "RGB8_SNORM";
    case 0x8F97u: return "RGBA8_SNORM";
    case 0x8F98u: return "R16_SNORM";
    case 0x8F99u: return "RG16_SNORM";
    case 0x8F9Au: return "RGB16_SNORM";
    case 0x8F9Bu: return "RGBA16_SNORM";
    /* Mapped float substitutes (and common renderable float formats). */
    case 0x822Du: return "R16F";
    case 0x822Fu: return "RG16F";
    case 0x881Bu: return "RGB16F";
    case 0x881Au: return "RGBA16F";
    case 0x822Eu: return "R32F";
    case 0x8230u: return "RG32F";
    case 0x8815u: return "RGB32F";
    case 0x8814u: return "RGBA32F";
    default: return "unknown";
    }
}

static const char *meow_snorm_alloc_name(int kind) {
    switch (kind) {
    case 0: return "TexImage2D";
    case 1: return "TexStorage2D";
    case 2: return "Renderbuffer";
    default: return "alloc";
    }
}

/* Claim the one-time log slot for an SNORM format. Safe without the state
 * lock so FORCE_ON and the conservative AUTO fallback stay state-independent. */
static int meow_snorm_claim_log(int slot) {
    if (slot < 0 || slot >= 32) {
        return 0;
    }
    unsigned int bit = 1u << (unsigned int)slot;
    return (__atomic_fetch_or(&g_snormLogMask, bit, __ATOMIC_RELAXED) & bit) == 0;
}

/* Drain and return the first pending GL error (0 if none) without requiring
 * callers to preserve the error queue. */
static unsigned int meow_snorm_drain_errors(void) {
    if (g_realGetError == NULL) {
        return 0;
    }
    unsigned int first = 0;
    for (int i = 0; i < 32; i++) {
        unsigned int e = g_realGetError();
        if (e == 0) {
            break;
        }
        if (first == 0) {
            first = e;
        }
    }
    return first;
}

static MeowSnormState *meow_snorm_state_for_current_locked(void) {
    void *ctx = meow_gl_current_context();
    if (ctx == NULL) {
        return NULL;
    }
    for (int i = 0; i < MEOW_SNORM_CTX_MAX; i++) {
        if (g_snormCtx[i].ctx == ctx) {
            return g_snormCtx[i].state;
        }
    }
    for (int i = 0; i < MEOW_SNORM_CTX_MAX; i++) {
        if (g_snormCtx[i].ctx == NULL) {
            MeowSnormState *st = meow_snorm_state_create(NULL);
            if (st == NULL) {
                return NULL;
            }
            st->mode = g_snormMode;
            g_snormCtx[i].ctx = ctx;
            g_snormCtx[i].state = st;
            return st;
        }
    }
    if (!g_snormStateLogged) {
        g_snormStateLogged = 1;
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: SNORM RT context table full (%d); AUTO will map conservatively",
                     MEOW_SNORM_CTX_MAX);
    }
    return NULL;
}

static int meow_snorm_have_probe_gl(void) {
    return g_realGetIntegerv != NULL && g_realGenTextures != NULL &&
           g_realBindTexture != NULL && g_realDeleteTextures != NULL &&
           g_realTexImage2D != NULL && g_realGenFramebuffers != NULL &&
           g_realBindFramebuffer != NULL && g_realFramebufferTexture2D != NULL &&
           g_realDrawBuffers != NULL && g_realCheckFramebufferStatus != NULL &&
           g_realDeleteFramebuffers != NULL && g_realGetError != NULL;
}

/* Real-FBO probe for a 2D texture allocation. The caller must have drained
 * pending errors. Returns 1 only when the framebuffer is complete and the
 * probe itself produced no GL error. */
static int meow_snorm_probe_texture(unsigned int internalformat, int storage,
                                    unsigned int pformat, unsigned int ptype,
                                    unsigned int *out_status, unsigned int *out_err) {
    *out_status = 0;
    *out_err = 0;
    if (!meow_snorm_have_probe_gl()) {
        return 0;
    }
    int prev_tex = 0, prev_draw = 0, prev_read = 0;
    g_realGetIntegerv(MEOW_GL_TEXTURE_BINDING_2D, &prev_tex);
    g_realGetIntegerv(MEOW_GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw);
    g_realGetIntegerv(MEOW_GL_READ_FRAMEBUFFER_BINDING, &prev_read);
    /* Intentionally no glActiveTexture: the probe binds on the caller's current
     * texture unit and restores that unit's binding; the active unit never changes. */
    unsigned int tex = 0;
    unsigned int fbo = 0;
    unsigned int status = 0;
    unsigned int err = 0;
    g_realGenTextures(1, &tex);
    g_realBindTexture(MEOW_GL_TEXTURE_2D, tex);
    if (storage) {
        if (g_realTexStorage2D == NULL) {
            goto cleanup;
        }
        g_realTexStorage2D(MEOW_GL_TEXTURE_2D, 1, internalformat, 4, 4);
    } else {
        g_realTexImage2D(MEOW_GL_TEXTURE_2D, 0, internalformat, 4, 4, 0,
                         pformat, ptype, NULL);
    }
    g_realGenFramebuffers(1, &fbo);
    g_realBindFramebuffer(MEOW_GL_FRAMEBUFFER, fbo);
    g_realFramebufferTexture2D(MEOW_GL_FRAMEBUFFER, MEOW_GL_COLOR_ATTACHMENT0,
                               MEOW_GL_TEXTURE_2D, tex, 0);
    {
        unsigned int att = MEOW_GL_COLOR_ATTACHMENT0;
        g_realDrawBuffers(1, &att);
    }
    status = g_realCheckFramebufferStatus(MEOW_GL_FRAMEBUFFER);
    err = meow_snorm_drain_errors();

cleanup:
    if (g_realBindFramebuffer != NULL) {
        g_realBindFramebuffer(MEOW_GL_DRAW_FRAMEBUFFER, (unsigned int)prev_draw);
        g_realBindFramebuffer(MEOW_GL_READ_FRAMEBUFFER, (unsigned int)prev_read);
    }
    if (g_realBindTexture != NULL) {
        g_realBindTexture(MEOW_GL_TEXTURE_2D, (unsigned int)prev_tex);
    }
    if (fbo != 0 && g_realDeleteFramebuffers != NULL) {
        g_realDeleteFramebuffers(1, &fbo);
    }
    if (tex != 0 && g_realDeleteTextures != NULL) {
        g_realDeleteTextures(1, &tex);
    }
    if (err == 0) {
        err = meow_snorm_drain_errors(); /* include cleanup/restore errors */
    }
    *out_status = status;
    *out_err = err;
    return status == MEOW_GL_FRAMEBUFFER_COMPLETE && err == 0;
}

static int meow_snorm_probe_renderbuffer(unsigned int internalformat,
                                         unsigned int *out_status,
                                         unsigned int *out_err) {
    *out_status = 0;
    *out_err = 0;
    if (!meow_snorm_have_probe_gl() || g_realGenRenderbuffers == NULL ||
        g_realBindRenderbuffer == NULL || g_realRenderbufferStorage == NULL ||
        g_realFramebufferRenderbuffer == NULL || g_realDeleteRenderbuffers == NULL) {
        return 0;
    }
    int prev_rb = 0, prev_draw = 0, prev_read = 0;
    g_realGetIntegerv(MEOW_GL_RENDERBUFFER_BINDING, &prev_rb);
    g_realGetIntegerv(MEOW_GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw);
    g_realGetIntegerv(MEOW_GL_READ_FRAMEBUFFER_BINDING, &prev_read);
    unsigned int rb = 0;
    unsigned int fbo = 0;
    unsigned int status = 0;
    unsigned int err = 0;
    g_realGenRenderbuffers(1, &rb);
    g_realBindRenderbuffer(MEOW_GL_RENDERBUFFER, rb);
    g_realRenderbufferStorage(MEOW_GL_RENDERBUFFER, internalformat, 4, 4);
    g_realGenFramebuffers(1, &fbo);
    g_realBindFramebuffer(MEOW_GL_FRAMEBUFFER, fbo);
    g_realFramebufferRenderbuffer(MEOW_GL_FRAMEBUFFER, MEOW_GL_COLOR_ATTACHMENT0,
                                  MEOW_GL_RENDERBUFFER, rb);
    {
        unsigned int att = MEOW_GL_COLOR_ATTACHMENT0;
        g_realDrawBuffers(1, &att);
    }
    status = g_realCheckFramebufferStatus(MEOW_GL_FRAMEBUFFER);
    err = meow_snorm_drain_errors();

    g_realBindFramebuffer(MEOW_GL_DRAW_FRAMEBUFFER, (unsigned int)prev_draw);
    g_realBindFramebuffer(MEOW_GL_READ_FRAMEBUFFER, (unsigned int)prev_read);
    g_realBindRenderbuffer(MEOW_GL_RENDERBUFFER, (unsigned int)prev_rb);
    if (fbo != 0) {
        g_realDeleteFramebuffers(1, &fbo);
    }
    if (rb != 0) {
        g_realDeleteRenderbuffers(1, &rb);
    }
    if (err == 0) {
        err = meow_snorm_drain_errors(); /* include cleanup/restore errors */
    }
    *out_status = status;
    *out_err = err;
    return status == MEOW_GL_FRAMEBUFFER_COMPLETE && err == 0;
}

enum {
    MEOW_SNORM_ALLOC_TEX_IMAGE = 0,
    MEOW_SNORM_ALLOC_TEX_STORAGE = 1,
    MEOW_SNORM_ALLOC_RENDERBUFFER = 2,
};

/* Decide/remap one SNORM allocation. `kind` selects the real-FBO probe shape;
 * pformat/ptype are the caller's TexImage format/type (GL_TEXTURE_2D only).
 * Returns the internalformat to pass to the real GL. */
static unsigned int meow_snorm_apply(unsigned int internalformat, int kind,
                                     unsigned int pformat, unsigned int ptype) {
    unsigned int mapped = internalformat;
    int slot = -1;
    if (g_snormMode == MEOW_SNORM_FORCE_OFF ||
        !meow_snorm_map(internalformat, &mapped, &slot)) {
        return internalformat;
    }
    /* FORCE_ON must not depend on the per-context state table or
     * eglGetCurrentContext: it is the explicit "always remap" fallback. It does
     * no probe and never calls glGetError. */
    if (g_snormMode == MEOW_SNORM_FORCE_ON) {
        if (meow_snorm_claim_log(slot)) {
            OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                         "guard: SNORM RT force-mapping %{public}s(0x%{public}X) -> "
                         "%{public}s(0x%{public}X) via %{public}s (MEOW_FIX_SNORM_RT=1)",
                         meow_snorm_name(internalformat), internalformat,
                         meow_snorm_name(mapped), mapped,
                         meow_snorm_alloc_name(kind));
        }
        return mapped;
    }
    meow_snorm_lock();
    MeowSnormState *st = meow_snorm_state_for_current_locked();
    if (st == NULL) {
        meow_snorm_unlock();
        /* AUTO cannot cache/probe without a state (no current context, table
         * full, or allocation failure). Fail toward compatibility, not toward
         * the known-broken native SNORM FBO, and make the fallback visible. */
        if (meow_snorm_claim_log(slot)) {
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: SNORM RT state unavailable; mapping %{public}s(0x%{public}X) -> "
                         "%{public}s(0x%{public}X) via %{public}s conservatively (auto)",
                         meow_snorm_name(internalformat), internalformat,
                         meow_snorm_name(mapped), mapped,
                         meow_snorm_alloc_name(kind));
        }
        return mapped;
    }
    int needs_probe = 0;
    int should_map = 0;
    meow_snorm_decide(st, internalformat, 1, &needs_probe, &mapped, &should_map);
    if (needs_probe) {
        unsigned int pre = meow_snorm_drain_errors();
        if (pre != 0 && !g_snormPreErrLogged) {
            g_snormPreErrLogged = 1;
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: SNORM RT probe consumed pre-existing GL error "
                         "0x%{public}X (auto probes necessarily drain the error queue)",
                         pre);
        }
        unsigned int status = 0;
        unsigned int perr = 0;
        int ok;
        if (!meow_snorm_have_probe_gl()) {
            static int helpers_logged = 0;
            if (!helpers_logged) {
                helpers_logged = 1;
                OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                             "guard: SNORM probe helpers unavailable; mapping conservatively "
                             "(auto)");
            }
            ok = 0;
        } else if (kind == MEOW_SNORM_ALLOC_TEX_STORAGE) {
            ok = meow_snorm_probe_texture(internalformat, 1, 0, 0, &status, &perr);
        } else if (kind == MEOW_SNORM_ALLOC_RENDERBUFFER) {
            ok = meow_snorm_probe_renderbuffer(internalformat, &status, &perr);
        } else {
            ok = meow_snorm_probe_texture(internalformat, 0, pformat, ptype,
                                          &status, &perr);
        }
        meow_snorm_record_probe(st, internalformat, ok);
        meow_snorm_decide(st, internalformat, 1, &needs_probe, &mapped, &should_map);
        if (meow_snorm_claim_log(slot)) {
            if (ok) {
                OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                             "guard: SNORM FBO probe %{public}s(0x%{public}X) via %{public}s "
                             "complete; keeping native format",
                             meow_snorm_name(internalformat), internalformat,
                             meow_snorm_alloc_name(kind));
            } else {
                OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                             "guard: SNORM FBO probe %{public}s(0x%{public}X) via %{public}s unsupported "
                             "(status=0x%{public}X err=0x%{public}X); mapping to %{public}s"
                             "(0x%{public}X) (MEOW_FIX_SNORM_RT=0 disables)",
                             meow_snorm_name(internalformat), internalformat,
                             meow_snorm_alloc_name(kind), status, perr,
                             meow_snorm_name(mapped), mapped);
            }
        }
    } else if (should_map && meow_snorm_claim_log(slot)) {
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "guard: SNORM RT mapping %{public}s(0x%{public}X) -> %{public}s(0x%{public}X) "
                     "via %{public}s (cached unsupported)",
                     meow_snorm_name(internalformat), internalformat,
                     meow_snorm_name(mapped), mapped,
                     meow_snorm_alloc_name(kind));
    }
    unsigned int result = should_map ? mapped : internalformat;
    meow_snorm_unlock();
    return result;
}

/* ---------------- the texture-upload family wrappers ---------------- */

static void meow_gl_TexSubImage2D(unsigned int target, int level, int xoff, int yoff, int w, int h,
                                  unsigned int format, unsigned int type, const void *pixels) {
    if (g_realTexSubImage2D == NULL) {
        return;
    }
    perf_note_tex_upload(target);
    meow_gl_sync_before_upload();
    g_realTexSubImage2D(target, level, xoff, yoff, w, h, format, type, pixels);
    meow_gl_sync_after_upload();
}

static void meow_gl_TexImage2D(unsigned int target, int level, int internalformat, int w, int h,
                               int border, unsigned int format, unsigned int type,
                               const void *pixels) {
    if (g_realTexImage2D == NULL) {
        return;
    }
    perf_note_tex_upload(target);
    unsigned int ifmt = (unsigned int)internalformat;
    if (target == MEOW_GL_TEXTURE_2D && level == 0 && pixels == NULL) {
        ifmt = meow_snorm_apply(ifmt, MEOW_SNORM_ALLOC_TEX_IMAGE, format, type);
    }
    meow_gl_sync_before_upload();
    g_realTexImage2D(target, level, (int)ifmt, w, h, border, format, type, pixels);
    meow_gl_sync_after_upload();
}

static void meow_gl_TexStorage2D(unsigned int target, int levels, unsigned int internalformat,
                                 int w, int h) {
    if (g_realTexStorage2D == NULL) {
        return;
    }
    perf_note_tex_upload(target);
    if (target == MEOW_GL_TEXTURE_2D) {
        internalformat = meow_snorm_apply(internalformat, MEOW_SNORM_ALLOC_TEX_STORAGE, 0, 0);
    }
    g_realTexStorage2D(target, levels, internalformat, w, h);
}

static void meow_gl_RenderbufferStorage(unsigned int target, unsigned int internalformat,
                                        int w, int h) {
    if (g_realRenderbufferStorage == NULL) {
        return;
    }
    if (target == MEOW_GL_RENDERBUFFER) {
        internalformat = meow_snorm_apply(internalformat, MEOW_SNORM_ALLOC_RENDERBUFFER, 0, 0);
    }
    g_realRenderbufferStorage(target, internalformat, w, h);
}

static void meow_gl_RenderbufferStorageMultisample(unsigned int target, int samples,
                                                   unsigned int internalformat, int w, int h) {
    if (g_realRenderbufferStorageMultisample == NULL) {
        return;
    }
    if (target == MEOW_GL_RENDERBUFFER) {
        internalformat = meow_snorm_apply(internalformat, MEOW_SNORM_ALLOC_RENDERBUFFER, 0, 0);
    }
    g_realRenderbufferStorageMultisample(target, samples, internalformat, w, h);
}

static void meow_gl_TexImage1D(unsigned int target, int level, int internalformat, int w, int border,
                               unsigned int format, unsigned int type, const void *pixels) {
    if (g_realTexImage1D == NULL) {
        return;
    }
    meow_gl_sync_before_upload();
    g_realTexImage1D(target, level, internalformat, w, border, format, type, pixels);
    meow_gl_sync_after_upload();
}

static void meow_gl_TexImage3D(unsigned int target, int level, int internalformat, int w, int h,
                               int depth, int border, unsigned int format, unsigned int type,
                               const void *pixels) {
    if (g_realTexImage3D == NULL) {
        return;
    }
    meow_gl_sync_before_upload();
    g_realTexImage3D(target, level, internalformat, w, h, depth, border, format, type, pixels);
    meow_gl_sync_after_upload();
}

static void meow_gl_TexSubImage1D(unsigned int target, int level, int xoff, int w,
                                  unsigned int format, unsigned int type, const void *pixels) {
    if (g_realTexSubImage1D == NULL) {
        return;
    }
    meow_gl_sync_before_upload();
    g_realTexSubImage1D(target, level, xoff, w, format, type, pixels);
    meow_gl_sync_after_upload();
}

static void meow_gl_TexSubImage3D(unsigned int target, int level, int xoff, int yoff, int zoff,
                                  int w, int h, int depth, unsigned int format, unsigned int type,
                                  const void *pixels) {
    if (g_realTexSubImage3D == NULL) {
        return;
    }
    meow_gl_sync_before_upload();
    g_realTexSubImage3D(target, level, xoff, yoff, zoff, w, h, depth, format, type, pixels);
    meow_gl_sync_after_upload();
}

static void meow_gl_CompressedTexImage2D(unsigned int target, int level, unsigned int internalformat,
                                         int w, int h, int border, int imageSize,
                                         const void *data) {
    if (g_realCompressedTexImage2D == NULL) {
        return;
    }
    meow_gl_sync_before_upload();
    g_realCompressedTexImage2D(target, level, internalformat, w, h, border, imageSize, data);
    meow_gl_sync_after_upload();
}

static void meow_gl_CompressedTexSubImage2D(unsigned int target, int level, int xoff, int yoff,
                                            int w, int h, unsigned int format, int imageSize,
                                            const void *data) {
    if (g_realCompressedTexSubImage2D == NULL) {
        return;
    }
    meow_gl_sync_before_upload();
    g_realCompressedTexSubImage2D(target, level, xoff, yoff, w, h, format, imageSize, data);
    meow_gl_sync_after_upload();
}

/* Same bug class, deliberately NOT wrapped (hot per-frame paths). We log the first
 * resolve of each so a future blank/corrupt-texture report is self-diagnosing. */
static const char *const kUnwrappedClientMem[] = {
    "glBufferData", "glBufferSubData", "glNamedBufferData", "glNamedBufferSubData",
    "glMapBuffer", "glMapBufferRange", "glUnmapBuffer",
    "glReadPixels", "glDrawArrays", "glDrawElements",
    "glVertexPointer", "glTexCoordPointer", "glNormalPointer", "glColorPointer",
};
#define UNWRAPPED_N (sizeof(kUnwrappedClientMem) / sizeof(kUnwrappedClientMem[0]))
static unsigned char g_loggedUnwrapped[UNWRAPPED_N];

/* ------------------------------------------------------------------------- *
 * 【已撤销】GL 层"谎报能力"实验（2026-09-16，结论：对本消费者无效，勿重试）
 *
 * 目标：本机 Maleoon 的 Bisheng 编译器在编译**合法 compute SPIR-V** 时空指针崩溃
 * （见 notes 20-design/render/gl-common/1.21.1崩溃-两条链与随包规避-方案.md §1），于是想从 GL 层把
 * `GL_ARB_compute_shader` 从扩展表里藏掉，让模组（Flywheel 的 INDIRECT）自动降级。
 *
 * **实测结论：无效** ✗。用 DEBUG 日志按轮次判后端（`Compiled culling/…` = INDIRECT vs
 * `Compiled pipeline/instancing/…` = INSTANCING）证明：即使本 guard 的过滤表已生效
 * （它自己的日志会打"已隐藏 …"），**Flywheel 仍然选择了 INDIRECT** ⇒ 说明 LWJGL 的能力集
 * **不是**从我们的 `glGetStringi`/`glGetIntegerv` 包装里取的。
 *
 * **有效的是 Mesa 层**：渲染 env 里 `MESA_EXTENSION_OVERRIDE=-GL_ARB_compute_shader`
 * （进程级、一致）⇒ 那一轮日志显示 Flywheel **退回了 INSTANCING 且稳定** ✓✓。
 * 现由启动器按芯片（Kirin/Maleoon）在渲染 env 里注入（见 `GameLauncher.ets`）。
 *
 * ⚠️ **机制更正（2026-09-16，3/3 复现）**：Mesa 层的有效**不是**"模组看不见能力后主动降级"——
 * Flywheel 的 `GlCompat.isIndirectSupported()`（字节码已核：确查 `GL_ARB_compute_shader`）**仍为真**，
 * 它照常选 INDIRECT 并去编译 compute 程序，是 **Zink 拒绝创建该着色器**（`GL_INVALID_VALUE in
 * glShaderSourceARB/glCompileShader`）后由 `BackendManagerImpl` **捕获该失败**才 `fell back from
 * 'flywheel:indirect' to 'flywheel:instancing'`。⇒ 兜底靠**模组的错误处理**；不捕获编译错误的
 * compute 模组会抛异常（今天进程内只有 Flywheel 与 Iris 用 compute，Iris 无光影包 ⇒ 无暴露）。
 * GL 层那条路与此**同源**：LWJGL 既不吃我们改过的扩展表、也不受其约束。
 *
 * 代码已删（保计数/占位名的实现也一并删除：既然到不了消费者，留着只是负担）。
 * ------------------------------------------------------------------------- */

/* Exported so the bridge can verify (before JLI_Launch) that the guard is armed
 * and, if not, force GALLIUM_THREAD=0 rather than leave glthread unprotected. */
int meow_glguard_armed(void) {
    if (g_realTexSubImage2D == NULL) {
        return 0;
    }
    if (g_syncMode == SYNC_NONE) {
        return 1; /* the operator explicitly asked for no sync */
    }
    if (g_syncMode == SYNC_FINISH) {
        return g_glFinish != NULL ? 1 : 0;
    }
    return g_glFlush != NULL ? 1 : 0;
}

static int g_fixScalarFragOut = 1;
static int g_loggedScalarFragOut = 0;
static int g_fixNanDecode = 1;
static int g_loggedNanDecode = 0;
static int g_fixGpu4Ext = 1;
static int g_loggedGpu4Ext = 0;
static int g_loggedGpu4SkipOtherPp = 0;
static int g_loggedGpu4SkipArbLod = 0;
/* 实验性近似优化：默认关闭。非一致早退可能改变隐式纹理 LOD/导数的未定义语义。 */
static int g_optZeroWeight = 0;
static int g_loggedOptZeroWeight = 0;
typedef void (*FnShaderSource)(unsigned int shader, int count, const char *const *string, const int *length);
static FnShaderSource g_realShaderSource = NULL;

/* New fix switches accept only 0/1. Unset keeps the default (on); anything
 * else is a typo and keeps the default with a warning, matching the explicit
 * documentation in 运行时环境变量.md. */
static int meow_fix_flag_from_env(const char *name, const char *value) {
    if (value == NULL) {
        return 1;
    }
    if (strcmp(value, "0") == 0) {
        return 0;
    }
    if (strcmp(value, "1") == 0) {
        return 1;
    }
    OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                 "guard: invalid %{public}s=%{public}s (use 0/1); keeping default 1",
                 name, value);
    return 1;
}

/* 实验性开关默认关闭：仅显式 1 开启；未设置/0/非法值均保持关闭。 */
static int meow_opt_flag_from_env(const char *name, const char *value) {
    if (value == NULL || strcmp(value, "0") == 0) {
        return 0;
    }
    if (strcmp(value, "1") == 0) {
        return 1;
    }
    OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                 "guard: invalid %{public}s=%{public}s (use 0/1); keeping default 0",
                 name, value);
    return 0;
}

__attribute__((constructor)) static void meow_gl_guard_init(void) {
    void *h = dlopen("libGLv4.so", RTLD_NOW | RTLD_GLOBAL);
    if (h == NULL) {
        h = dlopen("/system/lib64/ndk/libGLv4.so", RTLD_NOW | RTLD_GLOBAL);
    }
    if (h == NULL) {
        OH_LOG_Print(LOG_APP, LOG_ERROR, LOG_DOMAIN, LOG_TAG,
                     "guard: dlopen libGLv4 failed: %{public}s", dlerror());
        return;
    }
    g_realLib = h;
    g_realGetProc = (GetProcFn)dlsym(h, "glXGetProcAddress");
    if (g_realGetProc == NULL) {
        g_realGetProc = (GetProcFn)dlsym(h, "glXGetProcAddressARB");
    }
    if (g_realGetProc == NULL) {
        g_realGetProc = (GetProcFn)dlsym(h, "eglGetProcAddress");
    }
    g_eglCurrentContext = (FnEglCurrentContext)dlsym(RTLD_DEFAULT, "eglGetCurrentContext");
    if (g_eglCurrentContext == NULL) {
        g_eglCurrentContext = (FnEglCurrentContext)dlsym(h, "eglGetCurrentContext");
    }
#ifdef RTLD_NOLOAD
    if (g_eglCurrentContext == NULL) {
        void *egl = dlopen("libEGL.so", RTLD_NOW | RTLD_NOLOAD);
        if (egl != NULL) {
            g_eglCurrentContext = (FnEglCurrentContext)dlsym(egl, "eglGetCurrentContext");
        }
    }
#endif
    quads_init();
    perf_init(quads_active());
    g_realTexSubImage2D = (FnTexSubImage2D)dlsym(h, "glTexSubImage2D");
    g_realTexImage2D = (FnTexImage2D)dlsym(h, "glTexImage2D");
    g_realTexImage1D = (FnTexImage1D)dlsym(h, "glTexImage1D");
    g_realTexImage3D = (FnTexImage3D)dlsym(h, "glTexImage3D");
    g_realTexSubImage1D = (FnTexSubImage1D)dlsym(h, "glTexSubImage1D");
    g_realTexSubImage3D = (FnTexSubImage3D)dlsym(h, "glTexSubImage3D");
    g_realCompressedTexImage2D = (FnCompressedTexImage2D)dlsym(h, "glCompressedTexImage2D");
    g_realCompressedTexSubImage2D = (FnCompressedTexSubImage2D)dlsym(h, "glCompressedTexSubImage2D");
    g_realTexStorage2D = (FnTexStorage2D)meow_gl_real_proc("glTexStorage2D");
    g_realRenderbufferStorage = (FnRenderbufferStorage)meow_gl_real_proc("glRenderbufferStorage");
    g_realRenderbufferStorageMultisample =
        (FnRenderbufferStorageMultisample)meow_gl_real_proc("glRenderbufferStorageMultisample");
    g_realGenTextures = (FnGenTextures)meow_gl_real_proc("glGenTextures");
    g_realBindTexture = (FnBindTexture)meow_gl_real_proc("glBindTexture");
    g_realDeleteTextures = (FnDeleteTextures)meow_gl_real_proc("glDeleteTextures");
    g_realGenFramebuffers = (FnGenFramebuffers)meow_gl_real_proc("glGenFramebuffers");
    g_realBindFramebuffer = (FnBindFramebuffer)meow_gl_real_proc("glBindFramebuffer");
    g_realFramebufferTexture2D = (FnFramebufferTexture2D)meow_gl_real_proc("glFramebufferTexture2D");
    g_realFramebufferRenderbuffer =
        (FnFramebufferRenderbuffer)meow_gl_real_proc("glFramebufferRenderbuffer");
    g_realDrawBuffers = (FnDrawBuffers)meow_gl_real_proc("glDrawBuffers");
    g_realCheckFramebufferStatus =
        (FnCheckFramebufferStatus)meow_gl_real_proc("glCheckFramebufferStatus");
    g_realDeleteFramebuffers = (FnDeleteFramebuffers)meow_gl_real_proc("glDeleteFramebuffers");
    g_realGenRenderbuffers = (FnGenRenderbuffers)meow_gl_real_proc("glGenRenderbuffers");
    g_realBindRenderbuffer = (FnBindRenderbuffer)meow_gl_real_proc("glBindRenderbuffer");
    g_realDeleteRenderbuffers = (FnDeleteRenderbuffers)meow_gl_real_proc("glDeleteRenderbuffers");
    g_realGetError = (FnGetError)meow_gl_real_proc("glGetError");
    g_glFinish = (FnVoid)dlsym(h, "glFinish");
    g_glFlush = (FnVoid)dlsym(h, "glFlush");
    g_realGetIntegerv = (FnGetIntegerv)dlsym(h, "glGetIntegerv");
    __atomic_store_n(&g_realShaderSource, (FnShaderSource)dlsym(h, "glShaderSource"),
                     __ATOMIC_RELEASE);
    g_glthread = env_truthy(getenv("GALLIUM_THREAD"));
    {
        const char *ff = getenv("MEOW_FIX_SCALAR_FRAG_OUT");
        /* Enabled by default: Kirin/Maleoon's BiSheng compiler (libbishenggpucompiler_v210.so.15)
         * deterministically SIGSEGV-crashes when compiling Iris centerDepth.fsh's scalar
         * `out float outputColor;`. Set MEOW_FIX_SCALAR_FRAG_OUT=0 to disable. */
        g_fixScalarFragOut = meow_fix_flag_from_env("MEOW_FIX_SCALAR_FRAG_OUT", ff);
        const char *nd = getenv("MEOW_FIX_NAN_DECODE");
        /* Enabled by default: BiSheng fuses a bare `dot(n, n) > 0.0` branch into an unordered
         * compare, taking the true branch on NaN produced by Spheremap `decode(vec2(0,0))`
         * (`sqrt(1 - f/4) = sqrt(-1) = NaN`), causing handheld items in Chocapic13-family packs
         * to render pitch black. Set MEOW_FIX_NAN_DECODE=0 to disable. */
        g_fixNanDecode = meow_fix_flag_from_env("MEOW_FIX_NAN_DECODE", nd);
        const char *g4 = getenv("MEOW_FIX_EXT_GPU_SHADER4");
        /* Enabled by default: Iris 1.4.5 leaves legacy `#version 110/120`
         * shaders using `flat`/`noperspective varying` (BSL) or
         * GL_EXT_gpu_shader4 texture built-ins such as `texelFetch2D`
         * (Bliss, Continuum) untouched, which Mesa's strict GLSL 1.10/1.20
         * parser rejects. On a Compatibility context the GL_EXT_gpu_shader4
         * extension provides those qualifiers and built-ins without changing
         * __VERSION__. *Lod-only sources already covered by
         * GL_ARB_shader_texture_lod are left unchanged. Set
         * MEOW_FIX_EXT_GPU_SHADER4=0 to disable. */
        g_fixGpu4Ext = meow_fix_flag_from_env("MEOW_FIX_EXT_GPU_SHADER4", g4);
        const char *zw = getenv("MEOW_OPT_ZERO_WEIGHT");
        /* 通用零权重 mix 早退：不认光影/函数名，自动查找最终 mix 的本地标量因子。
         * 仅显式 MEOW_OPT_ZERO_WEIGHT=1 开启；属于近似档：逐像素非一致 return 会使
         * 被跳过区的隐式 texture2D LOD/导数落到规范未定义区，且当前纯分析不跨函数证明
         * 被跳过区无全局写入。默认关闭，保持严格渲染语义。 */
        g_optZeroWeight = meow_opt_flag_from_env("MEOW_OPT_ZERO_WEIGHT", zw);
        const char *snorm = getenv("MEOW_FIX_SNORM_RT");
        g_snormMode = meow_snorm_parse_mode(snorm);
        if (snorm != NULL && snorm[0] != '\0' &&
            strcmp(snorm, "auto") != 0 && strcmp(snorm, "1") != 0 &&
            strcmp(snorm, "on") != 0 && strcmp(snorm, "0") != 0 &&
            strcmp(snorm, "off") != 0) {
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: invalid MEOW_FIX_SNORM_RT=%{public}s "
                         "(use auto/1/0); using auto", snorm);
        }
    }
    {
        const char *sm = getenv("MEOW_GUARD_SYNC");
        if (sm != NULL && strcmp(sm, "none") == 0) {
            g_syncMode = SYNC_NONE;
        } else if (sm != NULL && strcmp(sm, "finish") == 0) {
            g_syncMode = SYNC_FINISH;
        } else {
            g_syncMode = SYNC_FLUSH;
        }
    }
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: libGLv4=%{public}d resolver=%{public}p glthread=%{public}d sync=%{public}d "
                 "(texsub=%{public}p tex=%{public}p tex1d=%{public}p tex3d=%{public}p "
                 "sub1d=%{public}p sub3d=%{public}p comp2d=%{public}p compsub2d=%{public}p "
                 "finish=%{public}p flush=%{public}p)",
                 (int)(h != NULL), (void *)g_realGetProc, g_glthread, g_syncMode,
                 (void *)g_realTexSubImage2D, (void *)g_realTexImage2D, (void *)g_realTexImage1D,
                 (void *)g_realTexImage3D, (void *)g_realTexSubImage1D, (void *)g_realTexSubImage3D,
                 (void *)g_realCompressedTexImage2D, (void *)g_realCompressedTexSubImage2D,
                 (void *)g_glFinish, (void *)g_glFlush);
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: shader workarounds scalar=%{public}d nan=%{public}d gpu4ext=%{public}d zeroWeight=%{public}d "
                 "glShaderSource=%{public}p",
                 g_fixScalarFragOut, g_fixNanDecode, g_fixGpu4Ext, g_optZeroWeight,
                 (void *)__atomic_load_n(&g_realShaderSource, __ATOMIC_ACQUIRE));
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: SNORM RT fix=%{public}s (real-FBO probe when auto; "
                 "MEOW_FIX_SNORM_RT=auto|1|0; on/off aliases)",
                 (g_snormMode == MEOW_SNORM_AUTO) ? "auto" :
                 (g_snormMode == MEOW_SNORM_FORCE_ON) ? "1" : "0");
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: SNORM RT helpers eglctx=%{public}d probe=%{public}d "
                 "(auto needs both; force=1 and conservative auto work without eglctx)",
                 (g_eglCurrentContext != NULL || g_mesaEglCurrentContext != NULL) ? 1 : 0,
                 meow_snorm_have_probe_gl());
    /* Fail-safe: if glthread is on but this guard cannot protect glTexSubImage2D
     * (missing real symbol / missing sync entry point), do not leave the platform
     * in the unprotected configuration that reintroduces the Mesa staging bug. This runs
     * when the bridge pre-dlopen()s us, i.e. after it set the env and before
     * Mesa screen init, so the override is effective. */
    if (g_glthread && !meow_glguard_armed()) {
        setenv("GALLIUM_THREAD", "0", 1);
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: NOT armed (texsub=%{public}p finish=%{public}p flush=%{public}p) -> forced GALLIUM_THREAD=0",
                     (void *)g_realTexSubImage2D, (void *)g_glFinish, (void *)g_glFlush);
    }
}

/*
 * Shader-source compatibility wrapper (cold path: shader compile only).
 *
 * The actual rewrites live in meowglshader.c (pure C, host-tested):
 *   1. Iris 1.4.5 centerDepth.fsh scalar `out float outputColor` -> `out vec4`
 *   2. vec3 Spheremap decode: insert `if (f > 4.0) return vec3(0.0);`
 *   3. legacy #version 110/120 flat/noperspective varying or gpu_shader4
 *      texture built-ins: inject `#extension GL_EXT_gpu_shader4 : enable`
 *      (Compat contexts only; *Lod-only sources already covered by
 *      GL_ARB_shader_texture_lod are skipped)
 * One-shot logs record the injection trigger (flat / builtin / lod-only plus
 * first builtin name) and skipped raw-preprocessor / ARB-only Lod sources.
 * Only count==1 sources are handled; everything else, and any source that does
 * not safely match, is forwarded unchanged. All three switches default on and can be
 * disabled with MEOW_FIX_* = 0; GL4ES/Vulkan never load this guard.
 */
static int meow_gpu4_context_is_compat(void) {
    if (g_realGetIntegerv == NULL || meow_gl_current_context() == NULL) {
        return 1; /* cannot determine: keep the legacy-source rewrite available */
    }
    int mask = 0;
    /* GL_CONTEXT_PROFILE_MASK is core in GL 3.2+; the guard only runs on GLv4
     * (4.2). A zero mask means a profile-less/compatibility context. */
    g_realGetIntegerv(0x9126u /* GL_CONTEXT_PROFILE_MASK */, &mask);
    if (mask == 0) {
        return 1;
    }
    return (mask & 0x0002 /* GL_CONTEXT_COMPATIBILITY_PROFILE_BIT */) != 0;
}

/* Log token for MeowShaderRewrite.gpu4_trigger (see meowglshader.h). */
static const char *meow_gpu4_trigger_name(int trigger) {
    switch (trigger) {
    case MEOW_GPU4_TRIGGER_FLAT:
        return "flat";
    case MEOW_GPU4_TRIGGER_BUILTIN:
        return "builtin";
    case MEOW_GPU4_TRIGGER_LOD_ONLY:
        return "lod-only";
    default:
        return "none";
    }
}

static void meow_gl_ShaderSource(unsigned int shader, int count,
                                 const char *const *string, const int *length) {
    FnShaderSource real = __atomic_load_n(&g_realShaderSource, __ATOMIC_ACQUIRE);
    if (real == NULL) {
        return;
    }
    const int fix_scalar = g_fixScalarFragOut;
    const int fix_nan = g_fixNanDecode;
    const int fix_gpu4 = g_fixGpu4Ext && meow_gpu4_context_is_compat();
    const int opt_zero = g_optZeroWeight;
    if ((fix_scalar || fix_nan || fix_gpu4 || opt_zero) && count == 1 &&
        string != NULL && string[0] != NULL) {
        size_t len = (length != NULL && length[0] >= 0)
            ? (size_t)length[0] : strlen(string[0]);
        MeowShaderRewrite rewrite;
        memset(&rewrite, 0, sizeof(rewrite));
        int have_rewrite = meow_shader_rewrite(string[0], len, fix_scalar, fix_nan, fix_gpu4,
                                               &rewrite);
        MeowGlslOpt opt;
        memset(&opt, 0, sizeof(opt));
        const char *opt_src = have_rewrite ? rewrite.data : string[0];
        size_t opt_len = have_rewrite ? rewrite.len : len;
        int have_opt = opt_zero && meow_glsl_opt_zero_weight(opt_src, opt_len, &opt);
        if (have_rewrite) {
            if (rewrite.scalar_promoted &&
                !__atomic_exchange_n(&g_loggedScalarFragOut, 1, __ATOMIC_RELAXED)) {
                OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                             "guard: promoted Iris centerDepth scalar `out float` -> `out vec4` "
                             "(BiSheng crash workaround; MEOW_FIX_SCALAR_FRAG_OUT=0 disables)");
            }
            if (rewrite.nan_guards > 0 &&
                !__atomic_exchange_n(&g_loggedNanDecode, 1, __ATOMIC_RELAXED)) {
                OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                             "guard: guarded Spheremap decode(enc) for f>4.0 -> vec3(0.0) "
                             "(BiSheng NaN-branch workaround; MEOW_FIX_NAN_DECODE=0 disables)");
            }
            if (rewrite.gpu4_ext &&
                !__atomic_exchange_n(&g_loggedGpu4Ext, 1, __ATOMIC_RELAXED)) {
                OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                             "guard: injected GL_EXT_gpu_shader4 for legacy #version 110/120 "
                             "(trigger=%{public}s first=%{public}s mode=%{public}d; "
                             "MEOW_FIX_EXT_GPU_SHADER4=0 disables)",
                             meow_gpu4_trigger_name(rewrite.gpu4_trigger),
                             rewrite.gpu4_first_builtin[0]
                                 ? rewrite.gpu4_first_builtin : "-",
                             rewrite.gpu4_mode);
            }
        }
        /* One-shot skip diagnostics: legacy sources the gpu4 pass deliberately
         * declined, so a silent drop on a non-Iris/raw path is visible in hilog
         * without logging per shader. */
        if (rewrite.gpu4_skip == MEOW_GPU4_SKIP_OTHER_PP &&
            !__atomic_exchange_n(&g_loggedGpu4SkipOtherPp, 1, __ATOMIC_RELAXED)) {
            OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                         "guard: skipped GL_EXT_gpu_shader4 for legacy #version 110/120 "
                         "source: raw/unexpanded preprocessor directives "
                         "(#define/#include/#if/#line) (MEOW_FIX_EXT_GPU_SHADER4=0 disables)");
        }
        if (rewrite.gpu4_skip == MEOW_GPU4_SKIP_ARB_LOD &&
            !__atomic_exchange_n(&g_loggedGpu4SkipArbLod, 1, __ATOMIC_RELAXED)) {
            OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                         "guard: skipped GL_EXT_gpu_shader4 for legacy #version 110/120 "
                         "source: trigger=lod-only first=%{public}s is already covered by "
                         "GL_ARB_shader_texture_lod (MEOW_FIX_EXT_GPU_SHADER4=0 disables)",
                         rewrite.gpu4_first_builtin[0]
                             ? rewrite.gpu4_first_builtin : "-");
        }
        if (have_opt &&
            !__atomic_exchange_n(&g_loggedOptZeroWeight, 1, __ATOMIC_RELAXED)) {
            OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                         "guard: generic zero-weight mix early-outs=%{public}u "
                         "(experimental approximate: non-uniform return may change implicit LOD derivatives)",
                         opt.guards);
        }
        if (have_rewrite || have_opt) {
            const char *arr[1] = { have_opt ? opt.data : opt_src };
            int outLen = (int)(have_opt ? opt.len : opt_len);
            real(shader, 1, arr, &outLen);
            if (have_opt) meow_glsl_opt_free(&opt);
            if (have_rewrite) meow_shader_rewrite_free(&rewrite);
            return;
        }
    }
    real(shader, count, string, length);
}

static GlProc meow_gl_guard_resolve(const char *name) {
    if (name == NULL) {
        return NULL;
    }
    GlProc p = meow_gl_real_proc(name);
    if (p != NULL && strcmp(name, "glShaderSource") == 0 &&
        (g_fixScalarFragOut || g_fixNanDecode || g_fixGpu4Ext || g_optZeroWeight)) {
        FnShaderSource real = __atomic_load_n(&g_realShaderSource, __ATOMIC_ACQUIRE);
        if (real == NULL) {
            __atomic_store_n(&g_realShaderSource, (FnShaderSource)p, __ATOMIC_RELEASE);
            real = (FnShaderSource)p;
        }
        if (real != NULL) {
            return (GlProc)meow_gl_ShaderSource;
        }
    }
    /* Wrap draw/quads state entries first so the "unwrapped" diagnostic below only
     * reports entries that really pass through without any guard coverage. */
    GlProc q = quads_wrap(name, p);
    if (q == p) {
        q = perf_wrap(name, p);
    }
    /* Client-memory texture uploads: only wrap when glthread sync is actually active.
     * A12 SNORM allocation remapping has its own switch and must also wrap with
     * SYNC_NONE / glthread off; MEOW_FIX_SNORM_RT=0 installs no A12 trampolines. */
    const int sync_wrap = g_glthread && g_syncMode != SYNC_NONE;
    const int snorm_wrap = g_snormMode != MEOW_SNORM_FORCE_OFF;
    if (sync_wrap || snorm_wrap || g_perf_skip_clear) {
        if (strcmp(name, "glTexImage2D") == 0 && g_realTexImage2D != NULL) {
            return (GlProc)meow_gl_TexImage2D;
        }
    }
    if (snorm_wrap || g_perf_skip_clear) {
        if (strcmp(name, "glTexStorage2D") == 0 && g_realTexStorage2D != NULL) {
            return (GlProc)meow_gl_TexStorage2D;
        }
    }
    if (g_perf_skip_clear && !sync_wrap) {
        if (strcmp(name, "glTexSubImage2D") == 0 && g_realTexSubImage2D != NULL) {
            return (GlProc)meow_gl_TexSubImage2D;
        }
    }
    if (snorm_wrap) {
        if (strcmp(name, "glRenderbufferStorage") == 0 && g_realRenderbufferStorage != NULL) {
            return (GlProc)meow_gl_RenderbufferStorage;
        }
        if (strcmp(name, "glRenderbufferStorageMultisample") == 0 &&
            g_realRenderbufferStorageMultisample != NULL) {
            return (GlProc)meow_gl_RenderbufferStorageMultisample;
        }
    }
    if (sync_wrap) {
        if (strcmp(name, "glTexSubImage2D") == 0 && g_realTexSubImage2D != NULL) {
            return (GlProc)meow_gl_TexSubImage2D;
        }
        if (strcmp(name, "glTexImage1D") == 0 && g_realTexImage1D != NULL) {
            return (GlProc)meow_gl_TexImage1D;
        }
        if (strcmp(name, "glTexImage3D") == 0 && g_realTexImage3D != NULL) {
            return (GlProc)meow_gl_TexImage3D;
        }
        if (strcmp(name, "glTexSubImage1D") == 0 && g_realTexSubImage1D != NULL) {
            return (GlProc)meow_gl_TexSubImage1D;
        }
        if (strcmp(name, "glTexSubImage3D") == 0 && g_realTexSubImage3D != NULL) {
            return (GlProc)meow_gl_TexSubImage3D;
        }
        if (strcmp(name, "glCompressedTexImage2D") == 0 && g_realCompressedTexImage2D != NULL) {
            return (GlProc)meow_gl_CompressedTexImage2D;
        }
        if (strcmp(name, "glCompressedTexSubImage2D") == 0 && g_realCompressedTexSubImage2D != NULL) {
            return (GlProc)meow_gl_CompressedTexSubImage2D;
        }
        /* Not wrapped by either guard: log the FIRST resolve of known client-memory
         * entries (deliberately left hot). One line per name, ever. */
        for (size_t i = 0; i < UNWRAPPED_N; i++) {
            if (q == p && !g_loggedUnwrapped[i] && strcmp(name, kUnwrappedClientMem[i]) == 0) {
                g_loggedUnwrapped[i] = 1;
                OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                             "guard: unwrapped client-memory entry used: %{public}s "
                             "(not covered by the texture-sync guard)",
                             name);
                break;
            }
        }
    }
    return q;
}

/* Exported as the OpenGL library by LWJGL. */
GlProc glXGetProcAddress(const char *name) {
    return meow_gl_guard_resolve(name);
}

GlProc glXGetProcAddressARB(const char *name) {
    return meow_gl_guard_resolve(name);
}
