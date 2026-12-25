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
 *     glShaderSource to apply three source rewrites without touching external
 *     shaderpack files: Iris 1.4.5 centerDepth.fsh scalar
 *     `out float outputColor` -> `out vec4` (MEOW_FIX_SCALAR_FRAG_OUT), a
 *     `f > 4.0 -> vec3(0)` guard in vec3 Spheremap decode functions used by
 *     Chocapic13-family packs (MEOW_FIX_NAN_DECODE), and an
 *     `#extension GL_EXT_gpu_shader4 : enable` header for legacy
 *     `#version 110/120` sources that declare `flat`/`noperspective varying`
 *     (MEOW_FIX_EXT_GPU_SHADER4; only on a Compatibility context, e.g. BSL
 *     gbuffers_basic on 1.16.5 + Iris 1.4.5). The rewrite logic lives in
 *     meowglshader.c and is host-tested; all three knobs default on and can be
 *     set to 0 in the extra render env. GL4ES/Vulkan never load this guard.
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

#include "meowglquads.h"

static FnTexSubImage2D g_realTexSubImage2D = NULL;
static FnTexImage2D g_realTexImage2D = NULL;
static FnTexImage1D g_realTexImage1D = NULL;
static FnTexImage3D g_realTexImage3D = NULL;
static FnTexSubImage1D g_realTexSubImage1D = NULL;
static FnTexSubImage3D g_realTexSubImage3D = NULL;
static FnCompressedTexImage2D g_realCompressedTexImage2D = NULL;
static FnCompressedTexSubImage2D g_realCompressedTexSubImage2D = NULL;
static FnVoid g_glFinish = NULL;
static FnVoid g_glFlush = NULL;
static int g_glthread = 0;
static int g_syncMode = SYNC_FLUSH;
static int g_sync_logged = 0;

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

/* ---------------- the texture-upload family wrappers ---------------- */

static void meow_gl_TexSubImage2D(unsigned int target, int level, int xoff, int yoff, int w, int h,
                                  unsigned int format, unsigned int type, const void *pixels) {
    if (g_realTexSubImage2D == NULL) {
        return;
    }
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
    meow_gl_sync_before_upload();
    g_realTexImage2D(target, level, internalformat, w, h, border, format, type, pixels);
    meow_gl_sync_after_upload();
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
typedef void (*FnGetIntegerv)(unsigned int pname, int *params);
static FnGetIntegerv g_realGetIntegerv = NULL;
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
    g_realTexSubImage2D = (FnTexSubImage2D)dlsym(h, "glTexSubImage2D");
    g_realTexImage2D = (FnTexImage2D)dlsym(h, "glTexImage2D");
    g_realTexImage1D = (FnTexImage1D)dlsym(h, "glTexImage1D");
    g_realTexImage3D = (FnTexImage3D)dlsym(h, "glTexImage3D");
    g_realTexSubImage1D = (FnTexSubImage1D)dlsym(h, "glTexSubImage1D");
    g_realTexSubImage3D = (FnTexSubImage3D)dlsym(h, "glTexSubImage3D");
    g_realCompressedTexImage2D = (FnCompressedTexImage2D)dlsym(h, "glCompressedTexImage2D");
    g_realCompressedTexSubImage2D = (FnCompressedTexSubImage2D)dlsym(h, "glCompressedTexSubImage2D");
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
        /* Enabled by default: Iris 1.4.5 leaves BSL's legacy `#version 120` +
         * `flat varying` untouched, which Mesa's strict GLSL 1.20 parser rejects.
         * On a Compatibility context the GL_EXT_gpu_shader4 extension provides
         * exactly those interpolation qualifiers without changing __VERSION__.
         * Set MEOW_FIX_EXT_GPU_SHADER4=0 to disable. */
        g_fixGpu4Ext = meow_fix_flag_from_env("MEOW_FIX_EXT_GPU_SHADER4", g4);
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
                 "guard: shader workarounds scalar=%{public}d nan=%{public}d gpu4ext=%{public}d "
                 "glShaderSource=%{public}p",
                 g_fixScalarFragOut, g_fixNanDecode, g_fixGpu4Ext,
                 (void *)__atomic_load_n(&g_realShaderSource, __ATOMIC_ACQUIRE));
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
 *   3. legacy #version 110/120 flat/noperspective varying: inject
 *      `#extension GL_EXT_gpu_shader4 : enable` (Compat contexts only)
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

static void meow_gl_ShaderSource(unsigned int shader, int count,
                                 const char *const *string, const int *length) {
    FnShaderSource real = __atomic_load_n(&g_realShaderSource, __ATOMIC_ACQUIRE);
    if (real == NULL) {
        return;
    }
    const int fix_scalar = g_fixScalarFragOut;
    const int fix_nan = g_fixNanDecode;
    const int fix_gpu4 = g_fixGpu4Ext && meow_gpu4_context_is_compat();
    if ((fix_scalar || fix_nan || fix_gpu4) && count == 1 &&
        string != NULL && string[0] != NULL) {
        size_t len = (length != NULL && length[0] >= 0)
            ? (size_t)length[0] : strlen(string[0]);
        MeowShaderRewrite rewrite;
        if (meow_shader_rewrite(string[0], len, fix_scalar, fix_nan, fix_gpu4,
                                &rewrite)) {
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
                             "guard: injected GL_EXT_gpu_shader4 for legacy #version 120 "
                             "flat/noperspective varying (BSL gbuffers_basic compatibility; "
                             "MEOW_FIX_EXT_GPU_SHADER4=0 disables)");
            }
            const char *arr[1] = { rewrite.data };
            int outLen = (int)rewrite.len;
            real(shader, 1, arr, &outLen);
            meow_shader_rewrite_free(&rewrite);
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
        (g_fixScalarFragOut || g_fixNanDecode || g_fixGpu4Ext)) {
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
    /* Client-memory texture uploads: only wrap when glthread sync is actually active.
     * With SYNC_NONE (or glthread off) return the real proc directly with zero trampoline cost. */
    if (g_glthread && g_syncMode != SYNC_NONE) {
        if (strcmp(name, "glTexSubImage2D") == 0 && g_realTexSubImage2D != NULL) {
            return (GlProc)meow_gl_TexSubImage2D;
        }
        if (strcmp(name, "glTexImage2D") == 0 && g_realTexImage2D != NULL) {
            return (GlProc)meow_gl_TexImage2D;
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
