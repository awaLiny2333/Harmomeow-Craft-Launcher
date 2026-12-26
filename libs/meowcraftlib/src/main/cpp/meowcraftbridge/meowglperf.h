/*
 * meowglperf.h - GLv4 / Maleoon TBDR 冗余清屏消除、FBO Invalidate 与 GPU 性能剖析模块。
 *
 * 1) MEOW_SKIP_REDUNDANT_CLEAR=1|0（默认 1，仅在 GLv4 compat + QUADS 启用时生效）
 *    严格等价的「洁净纹理冗余 glClear(GL_COLOR_BUFFER_BIT) 消除」：
 *    Iris 1.4.5 每帧开场会逐个绑定所有已分配的 colortex 清屏 FBO 并执行全屏 3K glClear，
 *    其中绝大多数 colortex（尤其轻中量光影）整帧从未被写入。在 TBDR GPU 上每帧白白
 *    写入数百 MB DDR（实测 31 次 3120x1843 clear 耗掉 ~14ms/帧）。
 *    本模块追踪每张颜色附件纹理的洁净状态与上次清屏 RGBA 浮点位模式：
 *      - 任何绘制、Blit、CopyTex、Mipmap、TexImage/SubImage、ImageTexture 绑定、
 *        删除或未知状态都会保守标脏；
 *      - 仅当 glClear 仅清 COLOR（无 DEPTH/STENCIL）、目标为已知离屏 FBO、无 scissor、
 *        colorMask 全开、且当前 drawBuffers 绑定的全部颜色纹理均处于洁净态且上次清屏
 *        RGBA 比特完全一致时，跳过本次冗余 glClear。
 *
 * 2) MEOW_TBDR_INVALIDATE=1|2（默认 0）
 *    离屏 FBO 全屏覆写 pass 前自动 glInvalidateFramebuffer / glClear(COLOR)。
 *
 * 3) MEOW_GL_PROFILE=1|2（默认 0）
 *    异步 GL_TIME_ELAPSED GPU 耗时剖析器（=2 附加逐调用热点与 FBO 附件尺寸打印）。
 */
#ifndef MEOW_GL_PERF_H
#define MEOW_GL_PERF_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef void (*PerfBindFboFn)(unsigned, unsigned);
typedef void (*PerfDeleteFbosFn)(int, const unsigned *);
typedef void (*PerfFboTex2DFn)(unsigned, unsigned, unsigned, unsigned, int);
typedef void (*PerfFboTexFn)(unsigned, unsigned, unsigned, int);
typedef void (*PerfFboRbFn)(unsigned, unsigned, unsigned, unsigned);
typedef void (*PerfNamedFboTexFn)(unsigned, unsigned, unsigned, int);
typedef void (*PerfNamedFboRbFn)(unsigned, unsigned, unsigned, unsigned);
typedef void (*PerfNamedFboDrawBufsFn)(unsigned, int, const unsigned *);
typedef void (*PerfNamedFboDrawBufFn)(unsigned, unsigned);
typedef void (*PerfDrawBuffersFn)(int, const unsigned *);
typedef void (*PerfDrawBufferFn)(unsigned);
typedef void (*PerfClearFn)(unsigned);
typedef void (*PerfClearColorFn)(float, float, float, float);
typedef void (*PerfColorMaskFn)(unsigned char, unsigned char, unsigned char, unsigned char);
typedef void (*PerfColorMaskiFn)(unsigned, unsigned char, unsigned char, unsigned char, unsigned char);
typedef void (*PerfInvalidateFboFn)(unsigned, int, const unsigned *);
typedef void (*PerfGenMipmapFn)(unsigned);
typedef void (*PerfCopyTexSub2DFn)(unsigned, int, int, int, int, int, int, int);
typedef void (*PerfCopyTex2DFn)(unsigned, int, unsigned, int, int, int, int, int);
typedef void (*PerfBlitFboFn)(int, int, int, int, int, int, int, int, unsigned, unsigned);
typedef void (*PerfDeleteTexFn)(int, const unsigned *);
typedef void (*PerfBindImageTexFn)(unsigned, unsigned, int, unsigned char, int, unsigned, unsigned);
typedef void (*PerfActiveTexFn)(unsigned);
typedef void (*PerfBindTexUnitFn)(unsigned, unsigned);
typedef void (*PerfBindTexturesFn)(unsigned, int, const unsigned *);
typedef void (*PerfGenTexMipmapFn)(unsigned);
typedef void (*PerfClearBufFvFn)(unsigned, int, const float *);
typedef void (*PerfClearBufIvFn)(unsigned, int, const int *);
typedef void (*PerfClearBufUivFn)(unsigned, int, const unsigned *);
typedef void (*PerfClearBufFiFn)(unsigned, int, float, int);
typedef void (*PerfClearTexImgFn)(unsigned, int, unsigned, unsigned, const void *);
typedef void (*PerfClearTexSubImgFn)(unsigned, int, int, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*PerfTexSubImg2DDirectFn)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*PerfFboTexLayerFn)(unsigned, unsigned, unsigned, int, int);
typedef void (*PerfNamedFboTexLayerFn)(unsigned, unsigned, unsigned, int, int);
typedef void (*PerfGenQueriesFn)(int, unsigned *);
typedef void (*PerfBeginQueryFn)(unsigned, unsigned);
typedef void (*PerfEndQueryFn)(unsigned);
typedef void (*PerfGetQueryObj64Fn)(unsigned, unsigned, uint64_t *);
typedef void (*PerfGetQueryObjIntFn)(unsigned, unsigned, int *);
typedef void (*PerfViewportFn)(int, int, int, int);
typedef void (*PerfGetFboAttachIvFn)(unsigned, unsigned, unsigned, int *);
typedef void (*PerfGetTexLevelIvFn)(unsigned, int, unsigned, int *);
typedef void (*PerfGetIntvFn)(unsigned, int *);
typedef void (*PerfGetFloatvFn)(unsigned, float *);
typedef unsigned char (*PerfIsEnabledFn)(unsigned);
typedef void (*PerfGetBoolvFn)(unsigned, unsigned char *);
typedef void (*PerfBindTexFn)(unsigned, unsigned);

enum {
    PERF_CAT_MDI = 0,
    PERF_CAT_FS_STRIP = 1,
    PERF_CAT_QUADS = 2,
    PERF_CAT_MIPMAP = 3,
    PERF_CAT_COPYTEX = 4,
    PERF_CAT_BLIT = 5,
    PERF_CAT_OTHER_DRAW = 6,
    PERF_CAT_CLEAR = 7,
    PERF_CAT_COUNT = 8,
    PERF_QUERY_RING = 512,
    PERF_PROG_SLOTS = 64,
    PERF_MAX_FBOS = 512,
    PERF_MAX_TEXS = 1024,
    PERF_MAX_COLOR_ATT = 8,
    PERF_MAX_TEX_UNITS = 32
};

static int g_perf_skip_clear = 0;  /* 0=关闭, 1=跳过洁净纹理的冗余颜色清屏 */
static int g_perf_skip_clear_stats = 0;
static int g_perf_tbdr_mode = 0;   /* 0=关闭, 1=glInvalidateFramebuffer, 2=glClear(COLOR) */
static int g_perf_profile = 0;     /* 0=关闭, 1=汇总耗时, 2=逐调用热点明细 */

static PerfBindFboFn g_perf_real_bind_fbo = NULL;
static PerfDeleteFbosFn g_perf_real_delete_fbos = NULL;
static PerfFboTex2DFn g_perf_real_fbo_tex2d = NULL;
static PerfFboTexFn g_perf_real_fbo_tex = NULL;
static PerfFboRbFn g_perf_real_fbo_rb = NULL;
static PerfNamedFboTexFn g_perf_real_named_fbo_tex = NULL;
static PerfNamedFboRbFn g_perf_real_named_fbo_rb = NULL;
static PerfNamedFboDrawBufsFn g_perf_real_named_draw_bufs = NULL;
static PerfNamedFboDrawBufFn g_perf_real_named_draw_buf = NULL;
static PerfDrawBuffersFn g_perf_real_draw_buffers = NULL;
static PerfDrawBufferFn g_perf_real_draw_buffer = NULL;
static PerfClearFn g_perf_real_clear = NULL;
static PerfClearColorFn g_perf_real_clear_color = NULL;
static PerfColorMaskFn g_perf_real_color_mask = NULL;
static PerfColorMaskiFn g_perf_real_color_maski = NULL;
static PerfInvalidateFboFn g_perf_real_invalidate_fbo = NULL;
static PerfGenMipmapFn g_perf_real_gen_mipmap = NULL;
static PerfCopyTexSub2DFn g_perf_real_copy_tex_sub2d = NULL;
static PerfCopyTex2DFn g_perf_real_copy_tex2d = NULL;
static PerfBlitFboFn g_perf_real_blit_fbo = NULL;
static PerfDeleteTexFn g_perf_real_delete_tex = NULL;
static PerfBindImageTexFn g_perf_real_bind_image_tex = NULL;
static PerfActiveTexFn g_perf_real_active_tex = NULL;
static PerfBindTexFn g_perf_real_bind_tex = NULL;
static PerfBindTexUnitFn g_perf_real_bind_tex_unit = NULL;
static PerfBindTexturesFn g_perf_real_bind_textures = NULL;
static PerfGenTexMipmapFn g_perf_real_gen_tex_mipmap = NULL;
static PerfClearBufFvFn g_perf_real_clear_buf_fv = NULL;
static PerfClearBufIvFn g_perf_real_clear_buf_iv = NULL;
static PerfClearBufUivFn g_perf_real_clear_buf_uiv = NULL;
static PerfClearBufFiFn g_perf_real_clear_buf_fi = NULL;
static PerfClearTexImgFn g_perf_real_clear_tex_img = NULL;
static PerfClearTexSubImgFn g_perf_real_clear_tex_sub_img = NULL;
static PerfTexSubImg2DDirectFn g_perf_real_tex_sub_2d_dsa = NULL;
static PerfFboTexLayerFn g_perf_real_fbo_tex_layer = NULL;
static PerfNamedFboTexLayerFn g_perf_real_named_fbo_tex_layer = NULL;
static PerfGenQueriesFn g_perf_gen_queries = NULL;
static PerfBeginQueryFn g_perf_begin_query = NULL;
static PerfEndQueryFn g_perf_end_query = NULL;
static PerfGetQueryObj64Fn g_perf_get_query_u64 = NULL;
static PerfGetQueryObjIntFn g_perf_get_query_iv = NULL;
static PerfViewportFn g_perf_real_viewport = NULL;
static PerfGetFboAttachIvFn g_perf_get_fbo_attach_iv = NULL;
static PerfGetTexLevelIvFn g_perf_get_tex_level_iv = NULL;
static PerfGetIntvFn g_perf_get_intv = NULL;
static PerfGetFloatvFn g_perf_get_floatv = NULL;
static PerfIsEnabledFn g_perf_is_enabled = NULL;
static PerfGetBoolvFn g_perf_get_boolv = NULL;
static PerfBindTexFn g_perf_bind_tex = NULL;

typedef struct {
    unsigned qid;
    unsigned prog;
    unsigned fbo;
    int count;
    int vp_w;
    int vp_h;
    int fbo_w;
    int fbo_h;
    int fbo_fmt;
    unsigned fbo_tex;
    unsigned char depth_on;
    unsigned char blend;
    unsigned char cat;
    unsigned char in_flight;
} PerfQuerySlot;

typedef struct {
    unsigned prog;
    uint64_t ns;
    unsigned calls;
} PerfProgStat;

typedef struct {
    unsigned char clean;
    uint32_t rgba[4];
} PerfTexTrack;

typedef struct {
    unsigned char valid;
    unsigned char unsafe;  /* 含 renderbuffer/非2D纹理/超范围附件时置 1，禁止跳过清屏 */
    unsigned char draw_buf_n;
    unsigned char draw_buf_idx[PERF_MAX_COLOR_ATT]; /* 0..7 对应 COLOR_ATTACHMENT0..7 */
    unsigned color_tex[PERF_MAX_COLOR_ATT];         /* 0=未绑定 */
} PerfFboTrack;

typedef struct {
    void *ctx;
    unsigned draw_fbo;
    unsigned char fbo_drawn;
    unsigned char fbo0_seen;
    unsigned char blend_on;
    unsigned char scissor_on;
    unsigned char depth_on;
    unsigned char color_mask_full;
    unsigned char clear_color_known;
    uint32_t clear_rgba[4];
    int draw_buf_n;
    unsigned draw_bufs[8];
    unsigned long long inv_hits;
    unsigned long long inv_skips;
    unsigned long long clr_skipped;
    unsigned long long clr_executed;
    /* 冗余清屏追踪表（每 GL 线程独立） */
    PerfTexTrack texs[PERF_MAX_TEXS];
    PerfFboTrack fbos[PERF_MAX_FBOS];
    unsigned active_tex_unit;
    unsigned bound_tex2d[PERF_MAX_TEX_UNITS];
    unsigned char bound_tex2d_known[PERF_MAX_TEX_UNITS];
    /* GPU 异步计时查询环形队列 */
    int q_inited;
    int q_active;
    unsigned q_head;
    unsigned q_tail;
    PerfQuerySlot q[PERF_QUERY_RING];
    uint64_t cat_ns[PERF_CAT_COUNT];
    unsigned cat_calls[PERF_CAT_COUNT];
    PerfProgStat progs[PERF_PROG_SLOTS];
    unsigned frames;
    unsigned cur_prog;
    unsigned detail_printed;
    int vp_w;
    int vp_h;
} PerfTlsState;

static _Thread_local PerfTlsState g_perf_tls = {
    .color_mask_full = 1,
    .clear_color_known = 1,
    .clear_rgba = { 0u, 0u, 0u, 0u },
    .draw_buf_n = 1,
    .draw_bufs = { 0x8CE0u }
};

static inline int perf_active(void) {
    return g_perf_skip_clear || g_perf_tbdr_mode || g_perf_profile;
}

static inline uint32_t perf_f32_bits(float v) {
    /* 将 -0.0f 规范化为 +0.0f，避免同值不同符号位误判 */
    if (v == 0.0f) return 0u;
    uint32_t u = 0;
    memcpy(&u, &v, sizeof(u));
    return u;
}

static void perf_sync_context(PerfTlsState *s) {
#ifdef MEOW_QUADS_CURRENT_CTX
    void *ctx = MEOW_QUADS_CURRENT_CTX();
    if (ctx != s->ctx) {
        s->ctx = ctx;
        s->draw_fbo = 0;
        s->fbo_drawn = 0;
        s->fbo0_seen = 0;
        memset(s->texs, 0, sizeof(s->texs));
        memset(s->fbos, 0, sizeof(s->fbos));
        memset(s->bound_tex2d_known, 0, sizeof(s->bound_tex2d_known));
        if (ctx != NULL && g_perf_is_enabled && g_perf_get_boolv && g_perf_get_floatv) {
            s->scissor_on = g_perf_is_enabled(0x0C11u /* GL_SCISSOR_TEST */) ? 1 : 0;
            s->blend_on = g_perf_is_enabled(0x0BE2u /* GL_BLEND */) ? 1 : 0;
            s->depth_on = g_perf_is_enabled(0x0B71u /* GL_DEPTH_TEST */) ? 1 : 0;
            unsigned char cm[4] = {0, 0, 0, 0};
            g_perf_get_boolv(0x0C23u /* GL_COLOR_WRITEMASK */, cm);
            s->color_mask_full = (unsigned char)(cm[0] && cm[1] && cm[2] && cm[3]);
            float cc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            g_perf_get_floatv(0x0C22u /* GL_COLOR_CLEAR_VALUE */, cc);
            s->clear_rgba[0] = perf_f32_bits(cc[0]);
            s->clear_rgba[1] = perf_f32_bits(cc[1]);
            s->clear_rgba[2] = perf_f32_bits(cc[2]);
            s->clear_rgba[3] = perf_f32_bits(cc[3]);
            s->clear_color_known = 1;
        } else {
            s->clear_color_known = 0;
            s->color_mask_full = 0;
            s->scissor_on = 1;
            s->blend_on = 1;
        }
    }
#else
    (void)s;
#endif
}

static void perf_dirty_all_tex(void) {
    if (!g_perf_skip_clear) return;
    PerfTlsState *s = &g_perf_tls;
    for (unsigned i = 0; i < PERF_MAX_TEXS; ++i) {
        s->texs[i].clean = 0;
    }
}

static void perf_dirty_tex(unsigned tex) {
    if (!g_perf_skip_clear) return;
    if (tex > 0 && tex < PERF_MAX_TEXS) {
        g_perf_tls.texs[tex].clean = 0;
    } else if (tex >= PERF_MAX_TEXS) {
        perf_dirty_all_tex();
    }
}

static PerfFboTrack *perf_get_fbo_track(PerfTlsState *s, unsigned fbo) {
    if (fbo == 0 || fbo >= PERF_MAX_FBOS) return NULL;
    PerfFboTrack *ft = &s->fbos[fbo];
    if (!ft->valid) {
        memset(ft, 0, sizeof(*ft));
        ft->valid = 1;
        ft->draw_buf_n = 1;
        ft->draw_buf_idx[0] = 0;
    }
    return ft;
}

static void perf_dirty_fbo_targets(PerfTlsState *s, unsigned fbo, int all_att) {
    if (!g_perf_skip_clear || fbo == 0) return;
    if (fbo >= PERF_MAX_FBOS) {
        perf_dirty_all_tex();
        return;
    }
    PerfFboTrack *ft = &s->fbos[fbo];
    if (!ft->valid) {
        /* 未跟踪 FBO 的写入：保守起见全标脏，保证 100% 正确 */
        perf_dirty_all_tex();
        return;
    }
    if (all_att) {
        for (unsigned i = 0; i < PERF_MAX_COLOR_ATT; ++i) {
            unsigned t = ft->color_tex[i];
            if (t > 0 && t < PERF_MAX_TEXS) s->texs[t].clean = 0;
        }
        return;
    }
    for (unsigned i = 0; i < ft->draw_buf_n; ++i) {
        unsigned idx = ft->draw_buf_idx[i];
        if (idx < PERF_MAX_COLOR_ATT) {
            unsigned t = ft->color_tex[idx];
            if (t > 0 && t < PERF_MAX_TEXS) s->texs[t].clean = 0;
        }
    }
}

static void perf_note_draw_to_fbo(void) {
    if (!g_perf_skip_clear) return;
    PerfTlsState *s = &g_perf_tls;
    if (s->draw_fbo != 0) {
        perf_dirty_fbo_targets(s, s->draw_fbo, 0);
    }
}

static void perf_note_pop_attrib(void) {
    if (!perf_active()) return;
    PerfTlsState *s = &g_perf_tls;
    s->clear_color_known = 0;
    s->color_mask_full = 0;
    s->scissor_on = 1;
    s->blend_on = 1;
    memset(s->bound_tex2d_known, 0, sizeof(s->bound_tex2d_known));
}

static void perf_dirty_bound_tex2d(unsigned target) {
    if (!g_perf_skip_clear) return;
    PerfTlsState *s = &g_perf_tls;
    if (target == 0x0DE1u /* GL_TEXTURE_2D */ &&
        s->active_tex_unit < PERF_MAX_TEX_UNITS &&
        s->bound_tex2d_known[s->active_tex_unit]) {
        unsigned t = s->bound_tex2d[s->active_tex_unit];
        if (t != 0) perf_dirty_tex(t);
        return;
    }
    /* 非 2D 纹理（如 1D/3D/Cube）不可能是 2D 颜色附件，仅当 2D 且绑定未知时保守全标脏 */
    if (target == 0x0DE1u) {
        perf_dirty_all_tex();
    }
}

static void perf_note_tex_upload(unsigned target) {
    perf_dirty_bound_tex2d(target);
}

static void perf_init(void) {
    /* 仅在桌面 GLv4 compat + MEOW_GL_QUADS=1（即 1.15/1.16 等光影路径）默认开启冗余清屏消除；
     * 显式 MEOW_SKIP_REDUNDANT_CLEAR=0/1 始终优先生效。 */
    const char *sc = getenv("MEOW_SKIP_REDUNDANT_CLEAR");
    if (sc != NULL && sc[0] != '\0') {
        g_perf_skip_clear = (strcmp(sc, "0") != 0);
    } else {
        const char *q = getenv("MEOW_GL_QUADS");
        g_perf_skip_clear = (q != NULL && strcmp(q, "1") == 0);
    }
    const char *scs = getenv("MEOW_SKIP_CLEAR_STATS");
    if (scs != NULL && strcmp(scs, "1") == 0) g_perf_skip_clear_stats = 1;

    const char *tbdr = getenv("MEOW_TBDR_INVALIDATE");
    if (tbdr != NULL) {
        if (strcmp(tbdr, "1") == 0) g_perf_tbdr_mode = 1;
        else if (strcmp(tbdr, "2") == 0) g_perf_tbdr_mode = 2;
    }
    const char *prof = getenv("MEOW_GL_PROFILE");
    if (prof != NULL) {
        if (strcmp(prof, "1") == 0) g_perf_profile = 1;
        else if (strcmp(prof, "2") == 0) g_perf_profile = 2;
    }
    if (!perf_active()) return;
    g_perf_real_invalidate_fbo = (PerfInvalidateFboFn)meow_gl_real_proc("glInvalidateFramebuffer");
    g_perf_real_clear = (PerfClearFn)meow_gl_real_proc("glClear");
    g_perf_get_intv = (PerfGetIntvFn)meow_gl_real_proc("glGetIntegerv");
    g_perf_get_floatv = (PerfGetFloatvFn)meow_gl_real_proc("glGetFloatv");
    g_perf_is_enabled = (PerfIsEnabledFn)meow_gl_real_proc("glIsEnabled");
    g_perf_get_boolv = (PerfGetBoolvFn)meow_gl_real_proc("glGetBooleanv");
    if (g_perf_profile) {
        g_perf_gen_queries = (PerfGenQueriesFn)meow_gl_real_proc("glGenQueries");
        g_perf_begin_query = (PerfBeginQueryFn)meow_gl_real_proc("glBeginQuery");
        g_perf_end_query = (PerfEndQueryFn)meow_gl_real_proc("glEndQuery");
        g_perf_get_query_u64 = (PerfGetQueryObj64Fn)meow_gl_real_proc("glGetQueryObjectui64v");
        g_perf_get_query_iv = (PerfGetQueryObjIntFn)meow_gl_real_proc("glGetQueryObjectiv");
        g_perf_get_fbo_attach_iv = (PerfGetFboAttachIvFn)meow_gl_real_proc("glGetFramebufferAttachmentParameteriv");
        g_perf_get_tex_level_iv = (PerfGetTexLevelIvFn)meow_gl_real_proc("glGetTexLevelParameteriv");
        g_perf_bind_tex = (PerfBindTexFn)meow_gl_real_proc("glBindTexture");
        if (!g_perf_gen_queries || !g_perf_begin_query || !g_perf_end_query ||
            !g_perf_get_query_u64 || !g_perf_get_query_iv) {
            g_perf_profile = 0;
        }
    }
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: perf module skip_clear=%{public}d tbdr_invalidate=%{public}d (inv_fn=%{public}d) gpu_profile=%{public}d",
                 g_perf_skip_clear, g_perf_tbdr_mode, g_perf_real_invalidate_fbo != NULL, g_perf_profile);
}

static void perf_prog_accum(PerfTlsState *s, unsigned prog, uint64_t ns) {
    for (int i = 0; i < PERF_PROG_SLOTS; ++i) {
        if (s->progs[i].calls > 0 && s->progs[i].prog == prog) {
            s->progs[i].ns += ns;
            s->progs[i].calls += 1;
            return;
        }
    }
    for (int i = 0; i < PERF_PROG_SLOTS; ++i) {
        if (s->progs[i].calls == 0) {
            s->progs[i].prog = prog;
            s->progs[i].ns = ns;
            s->progs[i].calls = 1;
            return;
        }
    }
}

static void perf_drain_queries(PerfTlsState *s) {
    if (!g_perf_profile || !s->q_inited) return;
    while (s->q_tail != s->q_head) {
        PerfQuerySlot *sl = &s->q[s->q_tail];
        if (!sl->in_flight) {
            s->q_tail = (s->q_tail + 1u) % PERF_QUERY_RING;
            continue;
        }
        int avail = 0;
        g_perf_get_query_iv(sl->qid, 0x8867u /* GL_QUERY_RESULT_AVAILABLE */, &avail);
        if (!avail) break;
        uint64_t ns = 0;
        g_perf_get_query_u64(sl->qid, 0x8866u /* GL_QUERY_RESULT */, &ns);
        sl->in_flight = 0;
        if (sl->cat < PERF_CAT_COUNT) {
            s->cat_ns[sl->cat] += ns;
            s->cat_calls[sl->cat] += 1;
        }
        if (sl->cat == PERF_CAT_FS_STRIP || sl->cat == PERF_CAT_MDI || sl->cat == PERF_CAT_QUADS) {
            perf_prog_accum(s, sl->prog, ns);
        }
        if (g_perf_profile >= 2 && ns >= 300000ULL && s->frames >= 10u && s->detail_printed < 40u) {
            s->detail_printed++;
            OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                         "gpu_hot #%{public}u: cat=%{public}u prog=%{public}u fbo=%{public}u(%{public}dx%{public}d fmt=0x%{public}x tex=%{public}u) vp=%{public}dx%{public}d cnt=%{public}d bl=%{public}u dp=%{public}u ms=%{public}.2f",
                         s->detail_printed, (unsigned)sl->cat, sl->prog, sl->fbo,
                         sl->fbo_w, sl->fbo_h, (unsigned)sl->fbo_fmt, sl->fbo_tex,
                         sl->vp_w, sl->vp_h, sl->count, (unsigned)sl->blend, (unsigned)sl->depth_on,
                         (double)ns * 1e-6);
        }
        s->q_tail = (s->q_tail + 1u) % PERF_QUERY_RING;
    }
}

static void perf_probe_fbo_info(unsigned fbo, int *w, int *h, int *fmt, unsigned *tex) {
    *w = 0; *h = 0; *fmt = 0; *tex = 0;
    if (fbo == 0 || !g_perf_get_fbo_attach_iv || !g_perf_get_tex_level_iv ||
        !g_perf_get_intv || !g_perf_bind_tex) return;
    int type = 0, name = 0;
    unsigned att = 0x8CE0u;
    g_perf_get_fbo_attach_iv(0x8CA9u, att, 0x8CD0u, &type);
    if (type == 0) {
        att = 0x8D00u;
        g_perf_get_fbo_attach_iv(0x8CA9u, att, 0x8CD0u, &type);
    }
    if (type == 0x1702) {
        g_perf_get_fbo_attach_iv(0x8CA9u, att, 0x8CD1u, &name);
        if (name > 0) {
            *tex = (unsigned)name;
            int prev_tex = 0;
            g_perf_get_intv(0x8069u, &prev_tex);
            g_perf_bind_tex(0x0DE1u, (unsigned)name);
            g_perf_get_tex_level_iv(0x0DE1u, 0, 0x1000u, w);
            g_perf_get_tex_level_iv(0x0DE1u, 0, 0x1001u, h);
            g_perf_get_tex_level_iv(0x0DE1u, 0, 0x1003u, fmt);
            g_perf_bind_tex(0x0DE1u, (unsigned)prev_tex);
        }
    }
}

static int perf_gpu_begin_ex(unsigned char cat, unsigned prog, int count) {
    if (!g_perf_profile) return 0;
    PerfTlsState *s = &g_perf_tls;
    if (s->q_active) return 0;
    if (!s->q_inited) {
        unsigned ids[PERF_QUERY_RING];
        g_perf_gen_queries(PERF_QUERY_RING, ids);
        for (unsigned i = 0; i < PERF_QUERY_RING; ++i) {
            s->q[i].qid = ids[i];
            s->q[i].in_flight = 0;
        }
        s->q_inited = 1;
    }
    perf_drain_queries(s);
    unsigned next = (s->q_head + 1u) % PERF_QUERY_RING;
    if (next == s->q_tail) return 0;
    PerfQuerySlot *sl = &s->q[s->q_head];
    if (!sl->qid) return 0;
    sl->cat = cat;
    sl->prog = prog;
    sl->fbo = s->draw_fbo;
    sl->count = count;
    sl->vp_w = s->vp_w;
    sl->vp_h = s->vp_h;
    sl->fbo_w = 0; sl->fbo_h = 0; sl->fbo_fmt = 0; sl->fbo_tex = 0;
    if (g_perf_profile >= 2 && s->frames >= 10u && s->frames <= 14u && s->detail_printed < 40u) {
        perf_probe_fbo_info(s->draw_fbo, &sl->fbo_w, &sl->fbo_h, &sl->fbo_fmt, &sl->fbo_tex);
    }
    sl->blend = s->blend_on;
    sl->depth_on = s->depth_on;
    sl->in_flight = 1;
    g_perf_begin_query(0x88BFu /* GL_TIME_ELAPSED */, sl->qid);
    s->q_active = 1;
    return 1;
}

static int perf_gpu_begin(unsigned char cat, unsigned prog) {
    return perf_gpu_begin_ex(cat, prog, 0);
}

static void perf_gpu_end(int started) {
    if (!started) return;
    PerfTlsState *s = &g_perf_tls;
    g_perf_end_query(0x88BFu /* GL_TIME_ELAPSED */);
    s->q_head = (s->q_head + 1u) % PERF_QUERY_RING;
    s->q_active = 0;
}

static void perf_on_frame_boundary(void) {
    PerfTlsState *s = &g_perf_tls;
    if (!g_perf_profile && !g_perf_tbdr_mode && !g_perf_skip_clear_stats) return;
    s->frames++;
    if (g_perf_profile) perf_drain_queries(s);
    if (s->frames < 120u) return;
    double inv_f = 1.0 / (double)s->frames;
    if (g_perf_profile) {
        double m_mdi   = (double)s->cat_ns[PERF_CAT_MDI] * 1e-6 * inv_f;
        double m_fs    = (double)s->cat_ns[PERF_CAT_FS_STRIP] * 1e-6 * inv_f;
        double m_quad  = (double)s->cat_ns[PERF_CAT_QUADS] * 1e-6 * inv_f;
        double m_mip   = (double)s->cat_ns[PERF_CAT_MIPMAP] * 1e-6 * inv_f;
        double m_copy  = (double)s->cat_ns[PERF_CAT_COPYTEX] * 1e-6 * inv_f;
        double m_blit  = (double)s->cat_ns[PERF_CAT_BLIT] * 1e-6 * inv_f;
        double m_other = (double)s->cat_ns[PERF_CAT_OTHER_DRAW] * 1e-6 * inv_f;
        double m_clr   = (double)s->cat_ns[PERF_CAT_CLEAR] * 1e-6 * inv_f;
        double total   = m_mdi + m_fs + m_quad + m_mip + m_copy + m_blit + m_other + m_clr;
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "gpu_prof (%{public}uf): total=%{public}.2fms | mdi=%{public}.2f(%{public}u) fs=%{public}.2f(%{public}u) quads=%{public}.2f(%{public}u) clr=%{public}.2f(%{public}u) mip=%{public}.2f(%{public}u) copy=%{public}.2f(%{public}u) blit=%{public}.2f(%{public}u) oth=%{public}.2f",
                     s->frames, total,
                     m_mdi, s->cat_calls[PERF_CAT_MDI] / s->frames,
                     m_fs, s->cat_calls[PERF_CAT_FS_STRIP] / s->frames,
                     m_quad, s->cat_calls[PERF_CAT_QUADS] / s->frames,
                     m_clr, s->cat_calls[PERF_CAT_CLEAR] / s->frames,
                     m_mip, s->cat_calls[PERF_CAT_MIPMAP] / s->frames,
                     m_copy, s->cat_calls[PERF_CAT_COPYTEX] / s->frames,
                     m_blit, s->cat_calls[PERF_CAT_BLIT] / s->frames,
                     m_other);
        for (int k = 0; k < 6; ++k) {
            int best = -1;
            for (int i = 0; i < PERF_PROG_SLOTS; ++i) {
                if (s->progs[i].calls == 0) continue;
                if (best < 0 || s->progs[i].ns > s->progs[best].ns) best = i;
            }
            if (best < 0) break;
            OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                         "gpu_prof top#%{public}d: prog=%{public}u %{public}.2fms/f (%{public}u calls/f)",
                         k + 1, s->progs[best].prog,
                         (double)s->progs[best].ns * 1e-6 * inv_f,
                         s->progs[best].calls / s->frames);
            s->progs[best].calls = 0;
            s->progs[best].ns = 0;
        }
        memset(s->cat_ns, 0, sizeof(s->cat_ns));
        memset(s->cat_calls, 0, sizeof(s->cat_calls));
        memset(s->progs, 0, sizeof(s->progs));
    }
    if (g_perf_tbdr_mode) {
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "tbdr_inv (mode=%{public}d, %{public}uf): hits=%{public}llu skips=%{public}llu",
                     g_perf_tbdr_mode, s->frames, s->inv_hits, s->inv_skips);
        s->inv_hits = 0;
        s->inv_skips = 0;
    }
    if (g_perf_skip_clear && (g_perf_skip_clear_stats || g_perf_profile)) {
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "skip_clear (%{public}uf): skipped=%{public}llu executed=%{public}llu",
                     s->frames, s->clr_skipped, s->clr_executed);
        s->clr_skipped = 0;
        s->clr_executed = 0;
    }
    s->frames = 0;
    s->detail_printed = 0;
}

static void perf_note_use_program(unsigned prog) {
    g_perf_tls.cur_prog = prog;
}

static void perf_note_enable(unsigned cap, int on) {
    if (cap == 0x0BE2u /* GL_BLEND */) g_perf_tls.blend_on = (unsigned char)on;
    else if (cap == 0x0C11u /* GL_SCISSOR_TEST */) g_perf_tls.scissor_on = (unsigned char)on;
    else if (cap == 0x0B71u /* GL_DEPTH_TEST */) g_perf_tls.depth_on = (unsigned char)on;
}

static void perf_before_fullscreen_draw(unsigned mode, int first, int count) {
    PerfTlsState *s = &g_perf_tls;
    if (!g_perf_tbdr_mode) {
        s->fbo_drawn = 1;
        return;
    }
    int is_fs = ((mode == 5u /* GL_TRIANGLE_STRIP */ && first == 0 && count == 4) ||
                 (mode == 4u /* GL_TRIANGLES */ && first == 0 && (count == 3 || count == 6)));
    if (is_fs && s->draw_fbo != 0 && !s->fbo_drawn && s->cur_prog != 0) {
        if (!s->blend_on && !s->scissor_on && s->color_mask_full && s->draw_buf_n > 0) {
            if (g_perf_tbdr_mode == 1 && g_perf_real_invalidate_fbo != NULL) {
                g_perf_real_invalidate_fbo(0x8D40u, s->draw_buf_n, s->draw_bufs);
                s->inv_hits++;
            } else if (g_perf_tbdr_mode == 2 && g_perf_real_clear != NULL) {
                g_perf_real_clear(0x4000u);
                s->inv_hits++;
            }
        } else {
            s->inv_skips++;
        }
    }
    s->fbo_drawn = 1;
}

static void perf_attach_tex_to_fbo(PerfTlsState *s, unsigned fbo, unsigned attachment,
                                   unsigned textarget, unsigned texture, int level) {
    if (fbo == 0 || fbo >= PERF_MAX_FBOS) return;
    PerfFboTrack *ft = perf_get_fbo_track(s, fbo);
    if (!ft) return;
    if (attachment >= 0x8CE0u && attachment < 0x8CE0u + PERF_MAX_COLOR_ATT) {
        unsigned idx = attachment - 0x8CE0u;
        if (texture == 0) {
            ft->color_tex[idx] = 0;
        } else if ((textarget == 0u || textarget == 0x0DE1u /* GL_TEXTURE_2D */) && level == 0 &&
                   texture < PERF_MAX_TEXS) {
            ft->color_tex[idx] = texture;
        } else {
            ft->color_tex[idx] = 0;
            ft->unsafe = 1;
        }
    } else if (attachment >= 0x8CE0u && attachment <= 0x8CEFu) {
        ft->unsafe = 1;
    }
}

static void perf_set_fbo_draw_bufs(PerfTlsState *s, unsigned fbo, int n, const unsigned *bufs) {
    if (fbo == 0 || fbo >= PERF_MAX_FBOS) return;
    PerfFboTrack *ft = perf_get_fbo_track(s, fbo);
    if (!ft) return;
    if (n <= 0 || bufs == NULL) {
        ft->draw_buf_n = 0;
        return;
    }
    unsigned char cnt = 0;
    for (int i = 0; i < n; ++i) {
        if (bufs[i] == 0u /* GL_NONE */) continue;
        if (bufs[i] >= 0x8CE0u && bufs[i] < 0x8CE0u + PERF_MAX_COLOR_ATT && cnt < PERF_MAX_COLOR_ATT) {
            ft->draw_buf_idx[cnt++] = (unsigned char)(bufs[i] - 0x8CE0u);
        } else {
            ft->unsafe = 1;
            ft->draw_buf_n = 0;
            return;
        }
    }
    ft->draw_buf_n = cnt;
}

static void perf_hook_bind_fbo(unsigned target, unsigned fbo) {
    if (target == 0x8D40u /* GL_FRAMEBUFFER */ || target == 0x8CA9u /* GL_DRAW_FRAMEBUFFER */) {
        PerfTlsState *s = &g_perf_tls;
        perf_sync_context(s);
        if (fbo == 0 && s->draw_fbo != 0 && !s->fbo0_seen) {
            s->fbo0_seen = 1;
            perf_on_frame_boundary();
        } else if (fbo != 0 && s->draw_fbo == 0) {
            s->fbo0_seen = 0;
        }
        s->draw_fbo = fbo;
        s->fbo_drawn = 0;
        if (fbo == 0) {
            s->draw_buf_n = 1;
            s->draw_bufs[0] = 0x0405u;
        } else if (fbo < PERF_MAX_FBOS && s->fbos[fbo].valid) {
            PerfFboTrack *ft = &s->fbos[fbo];
            s->draw_buf_n = (int)ft->draw_buf_n;
            for (unsigned i = 0; i < ft->draw_buf_n; ++i) {
                s->draw_bufs[i] = 0x8CE0u + ft->draw_buf_idx[i];
            }
        }
    }
    g_perf_real_bind_fbo(target, fbo);
}

static void perf_hook_delete_fbos(int n, const unsigned *fbos) {
    PerfTlsState *s = &g_perf_tls;
    if (n > 0 && fbos != NULL) {
        for (int i = 0; i < n; ++i) {
            if (fbos[i] > 0 && fbos[i] < PERF_MAX_FBOS) {
                s->fbos[fbos[i]].valid = 0;
            }
        }
    }
    g_perf_real_delete_fbos(n, fbos);
}

static void perf_hook_fbo_tex2d(unsigned target, unsigned attachment, unsigned textarget,
                                unsigned texture, int level) {
    if (target == 0x8D40u || target == 0x8CA9u) {
        PerfTlsState *s = &g_perf_tls;
        perf_attach_tex_to_fbo(s, s->draw_fbo, attachment, textarget, texture, level);
    }
    g_perf_real_fbo_tex2d(target, attachment, textarget, texture, level);
}

static void perf_hook_fbo_tex(unsigned target, unsigned attachment, unsigned texture, int level) {
    if (target == 0x8D40u || target == 0x8CA9u) {
        PerfTlsState *s = &g_perf_tls;
        perf_attach_tex_to_fbo(s, s->draw_fbo, attachment, 0u, texture, level);
    }
    g_perf_real_fbo_tex(target, attachment, texture, level);
}

static void perf_hook_fbo_rb(unsigned target, unsigned attachment, unsigned rbtarget, unsigned rb) {
    if ((target == 0x8D40u || target == 0x8CA9u) && attachment >= 0x8CE0u && attachment <= 0x8CEFu) {
        PerfTlsState *s = &g_perf_tls;
        PerfFboTrack *ft = perf_get_fbo_track(s, s->draw_fbo);
        if (ft) ft->unsafe = 1;
    }
    g_perf_real_fbo_rb(target, attachment, rbtarget, rb);
}

static void perf_hook_named_fbo_tex(unsigned fbo, unsigned attachment, unsigned texture, int level) {
    perf_attach_tex_to_fbo(&g_perf_tls, fbo, attachment, 0u, texture, level);
    g_perf_real_named_fbo_tex(fbo, attachment, texture, level);
}

static void perf_hook_named_fbo_rb(unsigned fbo, unsigned attachment, unsigned rbtarget, unsigned rb) {
    if (attachment >= 0x8CE0u && attachment <= 0x8CEFu) {
        PerfFboTrack *ft = perf_get_fbo_track(&g_perf_tls, fbo);
        if (ft) ft->unsafe = 1;
    }
    g_perf_real_named_fbo_rb(fbo, attachment, rbtarget, rb);
}

static void perf_hook_named_draw_bufs(unsigned fbo, int n, const unsigned *bufs) {
    perf_set_fbo_draw_bufs(&g_perf_tls, fbo, n, bufs);
    g_perf_real_named_draw_bufs(fbo, n, bufs);
}

static void perf_hook_named_draw_buf(unsigned fbo, unsigned buf) {
    perf_set_fbo_draw_bufs(&g_perf_tls, fbo, 1, &buf);
    g_perf_real_named_draw_buf(fbo, buf);
}

static void perf_hook_draw_buffers(int n, const unsigned *bufs) {
    PerfTlsState *s = &g_perf_tls;
    perf_set_fbo_draw_bufs(s, s->draw_fbo, n, bufs);
    if (n > 0 && bufs != NULL) {
        int cnt = 0;
        for (int i = 0; i < n && cnt < 8; ++i) {
            if (bufs[i] >= 0x8CE0u && bufs[i] <= 0x8CEFu) {
                s->draw_bufs[cnt++] = bufs[i];
            }
        }
        s->draw_buf_n = cnt;
    } else {
        s->draw_buf_n = 0;
    }
    g_perf_real_draw_buffers(n, bufs);
}

static void perf_hook_draw_buffer(unsigned buf) {
    PerfTlsState *s = &g_perf_tls;
    perf_set_fbo_draw_bufs(s, s->draw_fbo, 1, &buf);
    if (buf >= 0x8CE0u && buf <= 0x8CEFu) {
        s->draw_buf_n = 1;
        s->draw_bufs[0] = buf;
    } else {
        s->draw_buf_n = 0;
    }
    g_perf_real_draw_buffer(buf);
}

static void perf_hook_clear_color(float r, float g, float b, float a) {
    PerfTlsState *s = &g_perf_tls;
    s->clear_rgba[0] = perf_f32_bits(r);
    s->clear_rgba[1] = perf_f32_bits(g);
    s->clear_rgba[2] = perf_f32_bits(b);
    s->clear_rgba[3] = perf_f32_bits(a);
    s->clear_color_known = 1;
    g_perf_real_clear_color(r, g, b, a);
}

static void perf_hook_clear(unsigned mask) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (mask & 0x4000u) s->fbo_drawn = 1;
    if (g_perf_skip_clear && (mask & 0x4000u) != 0u && s->draw_fbo != 0 && s->ctx != NULL) {
        if (s->draw_fbo < PERF_MAX_FBOS && s->fbos[s->draw_fbo].valid &&
            !s->fbos[s->draw_fbo].unsafe && s->fbos[s->draw_fbo].draw_buf_n > 0 &&
            !s->scissor_on && s->color_mask_full && s->clear_color_known) {
            PerfFboTrack *ft = &s->fbos[s->draw_fbo];
            int all_known_tex = 1;
            int all_already_clean = 1;
            for (unsigned i = 0; i < ft->draw_buf_n; ++i) {
                unsigned idx = ft->draw_buf_idx[i];
                unsigned tex = (idx < PERF_MAX_COLOR_ATT) ? ft->color_tex[idx] : 0u;
                if (tex == 0 || tex >= PERF_MAX_TEXS) {
                    all_known_tex = 0;
                    all_already_clean = 0;
                    break;
                }
                PerfTexTrack *tt = &s->texs[tex];
                if (!tt->clean ||
                    tt->rgba[0] != s->clear_rgba[0] ||
                    tt->rgba[1] != s->clear_rgba[1] ||
                    tt->rgba[2] != s->clear_rgba[2] ||
                    tt->rgba[3] != s->clear_rgba[3]) {
                    all_already_clean = 0;
                }
            }
            if (mask == 0x4000u && all_already_clean) {
                s->clr_skipped++;
                return;
            }
            s->clr_executed++;
            int q = perf_gpu_begin_ex(PERF_CAT_CLEAR, (unsigned)mask, s->draw_buf_n);
            g_perf_real_clear(mask);
            perf_gpu_end(q);
            if (all_known_tex) {
                for (unsigned i = 0; i < ft->draw_buf_n; ++i) {
                    unsigned tex = ft->color_tex[ft->draw_buf_idx[i]];
                    PerfTexTrack *tt = &s->texs[tex];
                    tt->clean = 1;
                    tt->rgba[0] = s->clear_rgba[0];
                    tt->rgba[1] = s->clear_rgba[1];
                    tt->rgba[2] = s->clear_rgba[2];
                    tt->rgba[3] = s->clear_rgba[3];
                }
            } else {
                perf_dirty_fbo_targets(s, s->draw_fbo, 0);
            }
            return;
        }
        /* 非满屏/掩码/未知颜色清屏：保守标脏目标颜色纹理 */
        perf_dirty_fbo_targets(s, s->draw_fbo, 0);
    }
    s->clr_executed++;
    int q = perf_gpu_begin_ex(PERF_CAT_CLEAR, (unsigned)mask, s->draw_buf_n);
    g_perf_real_clear(mask);
    perf_gpu_end(q);
}

static void perf_hook_color_mask(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    g_perf_tls.color_mask_full = (unsigned char)(r && g && b && a);
    g_perf_real_color_mask(r, g, b, a);
}

static void perf_hook_color_maski(unsigned idx, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    (void)idx;
    if (!(r && g && b && a)) g_perf_tls.color_mask_full = 0;
    g_perf_real_color_maski(idx, r, g, b, a);
}

static void perf_hook_delete_tex(int n, const unsigned *texs) {
    if (n > 0 && texs != NULL) {
        PerfTlsState *s = &g_perf_tls;
        for (int i = 0; i < n; ++i) {
            perf_dirty_tex(texs[i]);
            if (texs[i] != 0) {
                for (unsigned u = 0; u < PERF_MAX_TEX_UNITS; ++u) {
                    if (s->bound_tex2d[u] == texs[i]) s->bound_tex2d[u] = 0;
                }
            }
        }
    }
    g_perf_real_delete_tex(n, texs);
}

static void perf_hook_active_tex(unsigned unit) {
    PerfTlsState *s = &g_perf_tls;
    s->active_tex_unit = (unit >= 0x84C0u) ? (unit - 0x84C0u) : PERF_MAX_TEX_UNITS;
    g_perf_real_active_tex(unit);
}

static void perf_hook_bind_tex(unsigned target, unsigned tex) {
    if (target == 0x0DE1u /* GL_TEXTURE_2D */) {
        PerfTlsState *s = &g_perf_tls;
        if (s->active_tex_unit < PERF_MAX_TEX_UNITS) {
            s->bound_tex2d[s->active_tex_unit] = tex;
            s->bound_tex2d_known[s->active_tex_unit] = 1;
        }
    }
    g_perf_real_bind_tex(target, tex);
}

static void perf_hook_bind_tex_unit(unsigned unit, unsigned tex) {
    if (unit < PERF_MAX_TEX_UNITS) {
        g_perf_tls.bound_tex2d[unit] = tex;
        g_perf_tls.bound_tex2d_known[unit] = 1;
    }
    g_perf_real_bind_tex_unit(unit, tex);
}

static void perf_hook_bind_textures(unsigned first, int count, const unsigned *textures) {
    PerfTlsState *s = &g_perf_tls;
    for (int i = 0; i < count; ++i) {
        unsigned u = first + (unsigned)i;
        if (u < PERF_MAX_TEX_UNITS) {
            s->bound_tex2d[u] = (textures != NULL) ? textures[i] : 0u;
            s->bound_tex2d_known[u] = 1;
        }
    }
    g_perf_real_bind_textures(first, count, textures);
}

static void perf_hook_gen_tex_mipmap(unsigned tex) {
    perf_dirty_tex(tex);
    g_perf_real_gen_tex_mipmap(tex);
}

static void perf_hook_clear_buf_fv(unsigned buffer, int drawbuffer, const float *value) {
    if (buffer == 0x1800u /* GL_COLOR */) {
        perf_dirty_fbo_targets(&g_perf_tls, g_perf_tls.draw_fbo, 1);
    }
    g_perf_real_clear_buf_fv(buffer, drawbuffer, value);
}

static void perf_hook_clear_buf_iv(unsigned buffer, int drawbuffer, const int *value) {
    if (buffer == 0x1800u) perf_dirty_fbo_targets(&g_perf_tls, g_perf_tls.draw_fbo, 1);
    g_perf_real_clear_buf_iv(buffer, drawbuffer, value);
}

static void perf_hook_clear_buf_uiv(unsigned buffer, int drawbuffer, const unsigned *value) {
    if (buffer == 0x1800u) perf_dirty_fbo_targets(&g_perf_tls, g_perf_tls.draw_fbo, 1);
    g_perf_real_clear_buf_uiv(buffer, drawbuffer, value);
}

static void perf_hook_clear_buf_fi(unsigned buffer, int drawbuffer, float depth, int stencil) {
    g_perf_real_clear_buf_fi(buffer, drawbuffer, depth, stencil);
}

static void perf_hook_clear_tex_img(unsigned tex, int level, unsigned fmt, unsigned type, const void *data) {
    perf_dirty_tex(tex);
    g_perf_real_clear_tex_img(tex, level, fmt, type, data);
}

static void perf_hook_clear_tex_sub_img(unsigned tex, int level, int x, int y, int z,
                                        int w, int h, int d, unsigned fmt, unsigned type, const void *data) {
    perf_dirty_tex(tex);
    g_perf_real_clear_tex_sub_img(tex, level, x, y, z, w, h, d, fmt, type, data);
}

static void perf_hook_tex_sub_2d_dsa(unsigned tex, int level, int x, int y, int w, int h,
                                     unsigned fmt, unsigned type, const void *pixels) {
    perf_dirty_tex(tex);
    g_perf_real_tex_sub_2d_dsa(tex, level, x, y, w, h, fmt, type, pixels);
}

static void perf_hook_fbo_tex_layer(unsigned target, unsigned attachment, unsigned tex, int level, int layer) {
    if ((target == 0x8D40u || target == 0x8CA9u) && attachment >= 0x8CE0u && attachment <= 0x8CEFu) {
        PerfFboTrack *ft = perf_get_fbo_track(&g_perf_tls, g_perf_tls.draw_fbo);
        if (ft) ft->unsafe = 1;
    }
    g_perf_real_fbo_tex_layer(target, attachment, tex, level, layer);
}

static void perf_hook_named_fbo_tex_layer(unsigned fbo, unsigned attachment, unsigned tex, int level, int layer) {
    if (attachment >= 0x8CE0u && attachment <= 0x8CEFu) {
        PerfFboTrack *ft = perf_get_fbo_track(&g_perf_tls, fbo);
        if (ft) ft->unsafe = 1;
    }
    g_perf_real_named_fbo_tex_layer(fbo, attachment, tex, level, layer);
}

static void perf_hook_bind_image_tex(unsigned unit, unsigned tex, int level,
                                     unsigned char layered, int layer, unsigned access, unsigned fmt) {
    perf_dirty_tex(tex);
    g_perf_real_bind_image_tex(unit, tex, level, layered, layer, access, fmt);
}

static void perf_hook_gen_mipmap(unsigned target) {
    perf_dirty_bound_tex2d(target);
    int q = perf_gpu_begin(PERF_CAT_MIPMAP, g_perf_tls.cur_prog);
    g_perf_real_gen_mipmap(target);
    perf_gpu_end(q);
}

static void perf_hook_copy_tex_sub2d(unsigned target, int level, int xoff, int yoff,
                                     int x, int y, int w, int h) {
    perf_dirty_bound_tex2d(target);
    int q = perf_gpu_begin(PERF_CAT_COPYTEX, g_perf_tls.cur_prog);
    g_perf_real_copy_tex_sub2d(target, level, xoff, yoff, x, y, w, h);
    perf_gpu_end(q);
}

static void perf_hook_copy_tex2d(unsigned target, int level, unsigned ifmt,
                                 int x, int y, int w, int h, int border) {
    perf_dirty_bound_tex2d(target);
    g_perf_real_copy_tex2d(target, level, ifmt, x, y, w, h, border);
}

static void perf_hook_blit_fbo(int sx0, int sy0, int sx1, int sy1,
                               int dx0, int dy0, int dx1, int dy1,
                               unsigned mask, unsigned filter) {
    if (mask & 0x4000u) {
        perf_dirty_fbo_targets(&g_perf_tls, g_perf_tls.draw_fbo, 1);
    }
    int q = perf_gpu_begin(PERF_CAT_BLIT, g_perf_tls.cur_prog);
    g_perf_real_blit_fbo(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
    perf_gpu_end(q);
}

static void perf_hook_viewport(int x, int y, int w, int h) {
    g_perf_tls.vp_w = w;
    g_perf_tls.vp_h = h;
    g_perf_real_viewport(x, y, w, h);
}

static GlProc perf_wrap(const char *name, GlProc real) {
    if (!perf_active() || !name || !real) return real;
    if (!strcmp(name, "glBindFramebuffer") || !strcmp(name, "glBindFramebufferEXT")) {
        g_perf_real_bind_fbo = (PerfBindFboFn)real;
        return (GlProc)perf_hook_bind_fbo;
    }
    if (!strcmp(name, "glDeleteFramebuffers") || !strcmp(name, "glDeleteFramebuffersEXT")) {
        g_perf_real_delete_fbos = (PerfDeleteFbosFn)real;
        return (GlProc)perf_hook_delete_fbos;
    }
    if (!strcmp(name, "glFramebufferTexture2D") || !strcmp(name, "glFramebufferTexture2DEXT")) {
        g_perf_real_fbo_tex2d = (PerfFboTex2DFn)real;
        return (GlProc)perf_hook_fbo_tex2d;
    }
    if (!strcmp(name, "glFramebufferTexture") || !strcmp(name, "glFramebufferTextureARB")) {
        g_perf_real_fbo_tex = (PerfFboTexFn)real;
        return (GlProc)perf_hook_fbo_tex;
    }
    if (!strcmp(name, "glFramebufferRenderbuffer") || !strcmp(name, "glFramebufferRenderbufferEXT")) {
        g_perf_real_fbo_rb = (PerfFboRbFn)real;
        return (GlProc)perf_hook_fbo_rb;
    }
    if (!strcmp(name, "glNamedFramebufferTexture")) {
        g_perf_real_named_fbo_tex = (PerfNamedFboTexFn)real;
        return (GlProc)perf_hook_named_fbo_tex;
    }
    if (!strcmp(name, "glNamedFramebufferRenderbuffer")) {
        g_perf_real_named_fbo_rb = (PerfNamedFboRbFn)real;
        return (GlProc)perf_hook_named_fbo_rb;
    }
    if (!strcmp(name, "glNamedFramebufferDrawBuffers")) {
        g_perf_real_named_draw_bufs = (PerfNamedFboDrawBufsFn)real;
        return (GlProc)perf_hook_named_draw_bufs;
    }
    if (!strcmp(name, "glNamedFramebufferDrawBuffer")) {
        g_perf_real_named_draw_buf = (PerfNamedFboDrawBufFn)real;
        return (GlProc)perf_hook_named_draw_buf;
    }
    if (!strcmp(name, "glDrawBuffers") || !strcmp(name, "glDrawBuffersARB")) {
        g_perf_real_draw_buffers = (PerfDrawBuffersFn)real;
        return (GlProc)perf_hook_draw_buffers;
    }
    if (!strcmp(name, "glDrawBuffer")) {
        g_perf_real_draw_buffer = (PerfDrawBufferFn)real;
        return (GlProc)perf_hook_draw_buffer;
    }
    if (!strcmp(name, "glClearColor")) {
        g_perf_real_clear_color = (PerfClearColorFn)real;
        return (GlProc)perf_hook_clear_color;
    }
    if (!strcmp(name, "glClear")) {
        g_perf_real_clear = (PerfClearFn)real;
        return (GlProc)perf_hook_clear;
    }
    if (!strcmp(name, "glColorMask")) {
        g_perf_real_color_mask = (PerfColorMaskFn)real;
        return (GlProc)perf_hook_color_mask;
    }
    if (!strcmp(name, "glColorMaski")) {
        g_perf_real_color_maski = (PerfColorMaskiFn)real;
        return (GlProc)perf_hook_color_maski;
    }
    if (!strcmp(name, "glDeleteTextures")) {
        g_perf_real_delete_tex = (PerfDeleteTexFn)real;
        return (GlProc)perf_hook_delete_tex;
    }
    if (!strcmp(name, "glActiveTexture") || !strcmp(name, "glActiveTextureARB")) {
        g_perf_real_active_tex = (PerfActiveTexFn)real;
        return (GlProc)perf_hook_active_tex;
    }
    if (!strcmp(name, "glBindTexture")) {
        g_perf_real_bind_tex = (PerfBindTexFn)real;
        return (GlProc)perf_hook_bind_tex;
    }
    if (!strcmp(name, "glBindTextureUnit")) {
        g_perf_real_bind_tex_unit = (PerfBindTexUnitFn)real;
        return (GlProc)perf_hook_bind_tex_unit;
    }
    if (!strcmp(name, "glBindTextures")) {
        g_perf_real_bind_textures = (PerfBindTexturesFn)real;
        return (GlProc)perf_hook_bind_textures;
    }
    if (!strcmp(name, "glGenerateTextureMipmap")) {
        g_perf_real_gen_tex_mipmap = (PerfGenTexMipmapFn)real;
        return (GlProc)perf_hook_gen_tex_mipmap;
    }
    if (!strcmp(name, "glClearBufferfv")) {
        g_perf_real_clear_buf_fv = (PerfClearBufFvFn)real;
        return (GlProc)perf_hook_clear_buf_fv;
    }
    if (!strcmp(name, "glClearBufferiv")) {
        g_perf_real_clear_buf_iv = (PerfClearBufIvFn)real;
        return (GlProc)perf_hook_clear_buf_iv;
    }
    if (!strcmp(name, "glClearBufferuiv")) {
        g_perf_real_clear_buf_uiv = (PerfClearBufUivFn)real;
        return (GlProc)perf_hook_clear_buf_uiv;
    }
    if (!strcmp(name, "glClearBufferfi")) {
        g_perf_real_clear_buf_fi = (PerfClearBufFiFn)real;
        return (GlProc)perf_hook_clear_buf_fi;
    }
    if (!strcmp(name, "glClearTexImage")) {
        g_perf_real_clear_tex_img = (PerfClearTexImgFn)real;
        return (GlProc)perf_hook_clear_tex_img;
    }
    if (!strcmp(name, "glClearTexSubImage")) {
        g_perf_real_clear_tex_sub_img = (PerfClearTexSubImgFn)real;
        return (GlProc)perf_hook_clear_tex_sub_img;
    }
    if (!strcmp(name, "glTextureSubImage2D")) {
        g_perf_real_tex_sub_2d_dsa = (PerfTexSubImg2DDirectFn)real;
        return (GlProc)perf_hook_tex_sub_2d_dsa;
    }
    if (!strcmp(name, "glFramebufferTextureLayer") || !strcmp(name, "glFramebufferTextureLayerEXT")) {
        g_perf_real_fbo_tex_layer = (PerfFboTexLayerFn)real;
        return (GlProc)perf_hook_fbo_tex_layer;
    }
    if (!strcmp(name, "glNamedFramebufferTextureLayer")) {
        g_perf_real_named_fbo_tex_layer = (PerfNamedFboTexLayerFn)real;
        return (GlProc)perf_hook_named_fbo_tex_layer;
    }
    if (!strcmp(name, "glBindImageTexture")) {
        g_perf_real_bind_image_tex = (PerfBindImageTexFn)real;
        return (GlProc)perf_hook_bind_image_tex;
    }
    if (!strcmp(name, "glGenerateMipmap") || !strcmp(name, "glGenerateMipmapEXT")) {
        g_perf_real_gen_mipmap = (PerfGenMipmapFn)real;
        return (GlProc)perf_hook_gen_mipmap;
    }
    if (!strcmp(name, "glCopyTexSubImage2D")) {
        g_perf_real_copy_tex_sub2d = (PerfCopyTexSub2DFn)real;
        return (GlProc)perf_hook_copy_tex_sub2d;
    }
    if (!strcmp(name, "glCopyTexImage2D")) {
        g_perf_real_copy_tex2d = (PerfCopyTex2DFn)real;
        return (GlProc)perf_hook_copy_tex2d;
    }
    if (!strcmp(name, "glBlitFramebuffer") || !strcmp(name, "glBlitFramebufferEXT")) {
        g_perf_real_blit_fbo = (PerfBlitFboFn)real;
        return (GlProc)perf_hook_blit_fbo;
    }
    if (g_perf_profile) {
        if (!strcmp(name, "glViewport")) {
            g_perf_real_viewport = (PerfViewportFn)real;
            return (GlProc)perf_hook_viewport;
        }
    }
    return real;
}
#endif /* MEOW_GL_PERF_H */
