/*
 * meowglperf.h - GLv4 / Maleoon TBDR 冗余清屏消除、FBO Invalidate 与 GPU 性能剖析模块。
 *
 * 1) MEOW_SKIP_REDUNDANT_CLEAR=1|0（legacy QUADS + MEOW_GL_PERF_DEFAULT=1 时默认 1，
 *    显式 =0 关闭；MEOW_GL_PERF_DEFAULT 由启动器在检测到活跃 Iris 光影包时注入）
 *    「洁净纹理冗余 glClear(GL_COLOR_BUFFER_BIT) 消除」（实验性状态机）：
 *    Iris 1.4.5 每帧开场会逐个绑定所有已分配的 colortex 清屏 FBO 并执行全屏 3K glClear，
 *    其中绝大多数 colortex（尤其轻中量光影）整帧从未被写入。在 TBDR GPU 上每帧白白
 *    写入数百 MB DDR（实测 31 次 3120x1843 clear 耗掉 ~14ms/帧）。
 *    本模块追踪每张颜色附件纹理的洁净状态与上次清屏 RGBA 浮点位模式：
 *      - 绘制、Blit、CopyTex、Mipmap、TexImage/SubImage、ImageTexture 绑定、删除或未知
 *        状态会保守标脏；但 imageStore/compute/部分 DSA/条件渲染等未全量追踪，故不宣称
 *        对任意 GL 序列严格等价；
 *      - 仅当 glClear 仅清 COLOR（无 DEPTH/STENCIL）、目标为已知离屏 FBO、无 scissor、
 *        colorMask 全开、且当前 drawBuffers 绑定的全部颜色纹理均处于洁净态且上次清屏
 *        RGBA 比特完全一致时，跳过本次冗余 glClear；glColorMaski 一旦使用即永久关闭优化。
 *      - 延迟清屏兑现时保存/恢复 scissor、colorMask、rasterizer discard；drawBuffer 的
 *        真实 slot（含 GL_NONE 空洞）单独记录。
 *
 * 2) MEOW_DEFER_CLEAR=1|0（默认随 skip；需要 skip=1，仅在 QUADS 实际启用时生效）
 *    延迟合并孤立单附件颜色清屏到首个 MRT RenderPass 开头。
 *
 * 3) MEOW_FBO0_INVALIDATE=1|0（默认 0，独立 opt-in）
 *    默认窗口帧缓冲首个全屏无混合覆写前 glInvalidateFramebuffer(GL_COLOR)；仍依赖
 *    “全屏”状态启发式，未覆盖任意 shader discard/stencil 等场景，仅作实验档。
 *
 * 4) MEOW_TBDR_INVALIDATE=1|2（默认 0，独立 opt-in）
 *    离屏 FBO 全屏覆写 pass 前自动 glInvalidateFramebuffer / glClear(COLOR)。
 *
 * 5) MEOW_GL_PROFILE=1|2（默认 0）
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
typedef void (*PerfEnableFn)(unsigned);
typedef void (*PerfInvalidateFboFn)(unsigned, int, const unsigned *);
typedef void (*PerfReadPixelsFn)(int, int, int, int, unsigned, unsigned, void *);
typedef void (*PerfGetTexImageFn)(unsigned, int, unsigned, unsigned, void *);
typedef void (*PerfGenMipmapFn)(unsigned);
typedef void (*PerfCopyTexSub2DFn)(unsigned, int, int, int, int, int, int, int);
typedef void (*PerfCopyTex2DFn)(unsigned, int, unsigned, int, int, int, int, int);
typedef void (*PerfBlitFboFn)(int, int, int, int, int, int, int, int, unsigned, unsigned);
typedef void (*PerfDeleteTexFn)(int, const unsigned *);
typedef void (*PerfDeleteRbsFn)(int, const unsigned *);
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
typedef void (*PerfGetProgIvFn)(unsigned, unsigned, int *);
typedef void (*PerfGetActiveUniformFn)(unsigned, unsigned, int, int *, int *, unsigned *, char *);
typedef int (*PerfGetUniformLocFn)(unsigned, const char *);
typedef void (*PerfGetUniformIvFn)(unsigned, int, int *);
typedef void (*PerfUniform1iFn)(int, int);
typedef void (*PerfUniform1ivFn)(int, int, const int *);
typedef void (*PerfProgUniform1iFn)(unsigned, int, int);
typedef void (*PerfProgUniform1ivFn)(unsigned, int, int, const int *);
typedef void (*PerfLinkProgFn)(unsigned);
typedef void (*PerfDeleteProgFn)(unsigned);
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
    PERF_MAX_TEX_UNITS = 32,
    PERF_MAX_PROGS = 512
};

static int g_perf_skip_clear = 0;  /* 0=关闭, 1=跳过洁净纹理的冗余颜色清屏 */
static int g_perf_skip_clear_stats = 0;
static int g_perf_defer_clear = 0; /* 0=关闭, 1=延迟合并孤立单附件颜色清屏至首个 MRT 绘制 */
static int g_perf_fbo0_inv = 0;    /* 0=关闭, 1=在默认窗口帧缓冲全屏覆写前发 glInvalidateFramebuffer(GL_COLOR) */
static int g_perf_tbdr_mode = 0;   /* 0=关闭, 1=glInvalidateFramebuffer, 2=glClear(COLOR) */
static int g_perf_profile = 0;     /* 0=关闭, 1=汇总耗时, 2=逐调用热点明细 */
static int g_perf_display_list_seen = 0; /* 一旦观察到 glNewList，保守停用本进程的清屏/FBO 优化 */
static int g_logged_perf_ctx_switch = 0; /* 多 context 时一次性告警 */

static PerfBindFboFn g_perf_real_bind_fbo = NULL;
static PerfDeleteFbosFn g_perf_real_delete_fbos = NULL;
static PerfDeleteRbsFn g_perf_real_delete_rbs = NULL;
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
static PerfEnableFn g_perf_real_enable = NULL;
static PerfEnableFn g_perf_real_disable = NULL;
static PerfInvalidateFboFn g_perf_real_invalidate_fbo = NULL;
static PerfReadPixelsFn g_perf_real_read_pixels = NULL;
static PerfGetTexImageFn g_perf_real_get_tex_image = NULL;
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
static PerfGetProgIvFn g_perf_get_prog_iv = NULL;
static PerfGetActiveUniformFn g_perf_get_active_uniform = NULL;
static PerfGetUniformLocFn g_perf_get_uniform_loc = NULL;
static PerfGetUniformIvFn g_perf_get_uniform_iv = NULL;
static PerfUniform1iFn g_perf_real_uniform1i = NULL;
static PerfUniform1ivFn g_perf_real_uniform1iv = NULL;
static PerfProgUniform1iFn g_perf_real_prog_uniform1i = NULL;
static PerfProgUniform1ivFn g_perf_real_prog_uniform1iv = NULL;
static PerfLinkProgFn g_perf_real_link_prog = NULL;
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
    unsigned char pending_clear; /* 已挂起一次整张纹理颜色清屏，待读/写前按需合并兑现 */
    unsigned char pending_slot;  /* 挂起清屏在 GL_DRAW_BUFFER 中的真实 slot */
    uint32_t rgba[4];
    float pending_f[4];
    unsigned pending_fbo;        /* 挂起该清屏时所用的原清屏 FBO（供读取前精确补清） */
    unsigned target;             /* 最近一次 glBindTexture 观察到的 target；0=未知 */
} PerfTexTrack;

/* perf_attach_tex_to_fbo 的安全判定模式：显式 2D 入口可信任 textarget；generic 入口
 * 仅在曾观察到 GL_TEXTURE_2D 且 level==0 时按 2D 跟踪；layer 入口一律标 unsafe。 */
enum {
    PERF_ATTACH_EXPLICIT_2D = 0,
    PERF_ATTACH_GENERIC = 1,
    PERF_ATTACH_LAYER = 2
};

typedef struct {
    unsigned char valid;
    unsigned char unsafe;  /* 含 renderbuffer/非2D纹理/超范围附件时置 1，禁止跳过清屏 */
    unsigned char draw_buf_n;
    unsigned char draw_buf_idx[PERF_MAX_COLOR_ATT]; /* 0..7 对应 COLOR_ATTACHMENT0..7 */
    unsigned char draw_buf_slot[PERF_MAX_COLOR_ATT]; /* 该附件在 GL_DRAW_BUFFERi 中的真实 i */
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
    unsigned char stencil_on;
    unsigned char rasterizer_discard_on;
    unsigned char color_mask_full;
    unsigned char color_maski_seen;
    unsigned char image_bindings_seen;
    unsigned char color_mask[4];
    unsigned char clear_color_known;
    uint32_t clear_rgba[4];
    int draw_buf_n;
    unsigned draw_bufs[8];
    unsigned long long inv_hits;
    unsigned long long inv_skips;
    unsigned long long fbo0_inv_hits;
    unsigned long long clr_skipped;
    unsigned long long clr_executed;
    unsigned long long clr_deferred;
    unsigned long long clr_merged;
    unsigned long long clr_flushed;
    unsigned read_fbo;
    unsigned pending_count;
    int flushing_pending;
    /* 冗余清屏追踪表（每 GL 线程独立） */
    PerfTexTrack texs[PERF_MAX_TEXS];
    PerfFboTrack fbos[PERF_MAX_FBOS];
    uint32_t prog_sampler_mask[PERF_MAX_PROGS]; /* 每个 program 实际引用的 sampler2D 纹理单元掩码 */
    unsigned char prog_sampler_valid[PERF_MAX_PROGS];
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
    int vp_x;
    int vp_y;
    int vp_w;
    int vp_h;
    unsigned char vp_known;
} PerfTlsState;

static _Thread_local PerfTlsState g_perf_tls = {
    .color_mask_full = 1,
    .color_mask = { 1, 1, 1, 1 },
    .clear_color_known = 1,
    .clear_rgba = { 0u, 0u, 0u, 0u },
    .draw_buf_n = 1,
    .draw_bufs = { 0x8CE0u }
};

static inline int perf_active(void) {
    return g_perf_skip_clear || g_perf_defer_clear || g_perf_fbo0_inv || g_perf_tbdr_mode || g_perf_profile;
}

static inline uint32_t perf_f32_bits(float v) {
    /* 将 -0.0f 规范化为 +0.0f，避免同值不同符号位误判 */
    if (v == 0.0f) return 0u;
    uint32_t u = 0;
    memcpy(&u, &v, sizeof(u));
    return u;
}

static void perf_sync_context(PerfTlsState *s) {
    if (!perf_active()) return;
#ifdef MEOW_QUADS_CURRENT_CTX
    void *ctx = MEOW_QUADS_CURRENT_CTX();
    if (s->ctx != NULL && ctx != s->ctx) {
        /* 多 GL context 下状态机无法在当前线程安全迁移/兑现旧 pending；保守停用
         * 本进程的清屏/FBO/TBDR/profile 优化并丢弃挂起清屏（极端多 context 场景）。
         * 正常单 context 路径不会走到这里。 */
        if (!__atomic_exchange_n(&g_logged_perf_ctx_switch, 1, __ATOMIC_RELAXED)) {
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: perf GL context switch detected; disabling clear/FBO/TBDR/profile "
                         "optimizations for this process (pending clears dropped=%{public}u)",
                         s->pending_count);
        }
        g_perf_skip_clear = 0;
        g_perf_defer_clear = 0;
        g_perf_fbo0_inv = 0;
        g_perf_tbdr_mode = 0;
        g_perf_profile = 0;
        s->pending_count = 0;
        s->flushing_pending = 0;
        s->draw_fbo = 0;
        s->read_fbo = 0;
        s->fbo_drawn = 0;
        s->fbo0_seen = 0;
        s->vp_known = 0;
        memset(s->texs, 0, sizeof(s->texs));
        memset(s->fbos, 0, sizeof(s->fbos));
        memset(s->prog_sampler_valid, 0, sizeof(s->prog_sampler_valid));
        memset(s->bound_tex2d_known, 0, sizeof(s->bound_tex2d_known));
        s->ctx = ctx;
        return;
    }
    if (ctx != s->ctx) {
        s->ctx = ctx;
        s->draw_fbo = 0;
        s->read_fbo = 0;
        s->pending_count = 0;
        s->flushing_pending = 0;
        s->fbo_drawn = 0;
        s->fbo0_seen = 0;
        s->vp_known = 0;
        /* color_maski_seen / image_bindings_seen 是保守的“本进程不再优化”开关：
         * 一旦当前或历史 context 用过 per-buffer mask / image binding，就不因
         * 首次 sync 或后续 context 切换而重新启用。 */
        s->color_mask[0] = 1;
        s->color_mask[1] = 1;
        s->color_mask[2] = 1;
        s->color_mask[3] = 1;
        memset(s->texs, 0, sizeof(s->texs));
        memset(s->fbos, 0, sizeof(s->fbos));
        memset(s->prog_sampler_valid, 0, sizeof(s->prog_sampler_valid));
        memset(s->bound_tex2d_known, 0, sizeof(s->bound_tex2d_known));
        if (ctx != NULL && g_perf_is_enabled && g_perf_get_boolv && g_perf_get_floatv) {
            s->scissor_on = g_perf_is_enabled(0x0C11u /* GL_SCISSOR_TEST */) ? 1 : 0;
            s->blend_on = g_perf_is_enabled(0x0BE2u /* GL_BLEND */) ? 1 : 0;
            s->depth_on = g_perf_is_enabled(0x0B71u /* GL_DEPTH_TEST */) ? 1 : 0;
            s->stencil_on = g_perf_is_enabled(0x0B90u /* GL_STENCIL_TEST */) ? 1 : 0;
            s->rasterizer_discard_on =
                g_perf_is_enabled(0x8C89u /* GL_RASTERIZER_DISCARD */) ? 1 : 0;
            unsigned char cm[4] = {0, 0, 0, 0};
            g_perf_get_boolv(0x0C23u /* GL_COLOR_WRITEMASK */, cm);
            s->color_mask[0] = cm[0];
            s->color_mask[1] = cm[1];
            s->color_mask[2] = cm[2];
            s->color_mask[3] = cm[3];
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
            s->color_mask[0] = 0;
            s->color_mask[1] = 0;
            s->color_mask[2] = 0;
            s->color_mask[3] = 0;
            s->scissor_on = 1;
            s->blend_on = 1;
            s->stencil_on = 1;
            s->rasterizer_discard_on = 1;
        }
    }
#else
    (void)s;
#endif
}

static void perf_flush_all_pending(PerfTlsState *s);

static void perf_dirty_all_tex(void) {
    if (!g_perf_skip_clear && !g_perf_defer_clear) return;
    PerfTlsState *s = &g_perf_tls;
    /* 任何“未知写/未知附件”边界先把挂起清屏兑现，避免它们晚于未知写入生效。 */
    if (s->pending_count > 0) perf_flush_all_pending(s);
    for (unsigned i = 0; i < PERF_MAX_TEXS; ++i) {
        s->texs[i].clean = 0;
    }
}

static void perf_dirty_tex(unsigned tex) {
    if (!g_perf_skip_clear && !g_perf_defer_clear) return;
    if (tex > 0 && tex < PERF_MAX_TEXS) {
        g_perf_tls.texs[tex].clean = 0;
    } else if (tex >= PERF_MAX_TEXS) {
        perf_dirty_all_tex();
    }
}

/* 立即兑现某张纹理上挂起的延迟清屏（用原清屏 FBO 补发一次 glClearBufferfv/glClear）。 */
static void perf_flush_tex_pending(PerfTlsState *s, unsigned tex) {
    if (!g_perf_defer_clear || s->flushing_pending || s->pending_count == 0) return;
    if (tex == 0 || tex >= PERF_MAX_TEXS) return;
    PerfTexTrack *tt = &s->texs[tex];
    if (!tt->pending_clear) return;
    unsigned cfbo = tt->pending_fbo;
    unsigned slot = tt->pending_slot;
    float cc[4] = { tt->pending_f[0], tt->pending_f[1], tt->pending_f[2], tt->pending_f[3] };
    if (cfbo == 0 || slot >= PERF_MAX_COLOR_ATT ||
        !g_perf_real_bind_fbo || !g_perf_real_clear_buf_fv ||
        !g_perf_real_color_mask || !g_perf_real_enable || !g_perf_real_disable ||
        !g_perf_get_boolv || !g_perf_is_enabled) {
        /* 控制函数缺失时保留 pending，不在未知状态下静默丢弃/错清。 */
        return;
    }
    tt->pending_clear = 0;
    if (s->pending_count > 0) s->pending_count--;
    s->flushing_pending = 1;
    unsigned prev_fbo = s->draw_fbo;
    int scissor_on = g_perf_is_enabled(0x0C11u /* GL_SCISSOR_TEST */) ? 1 : 0;
    int discard_on = g_perf_is_enabled(0x8C89u /* GL_RASTERIZER_DISCARD */) ? 1 : 0;
    unsigned char cm[4] = { 1, 1, 1, 1 };
    g_perf_get_boolv(0x0C23u /* GL_COLOR_WRITEMASK */, cm);
    if (scissor_on) g_perf_real_disable(0x0C11u /* GL_SCISSOR_TEST */);
    if (discard_on) g_perf_real_disable(0x8C89u /* GL_RASTERIZER_DISCARD */);
    g_perf_real_color_mask(1, 1, 1, 1);
    if (cfbo != prev_fbo) g_perf_real_bind_fbo(0x8CA9u /* GL_DRAW_FRAMEBUFFER */, cfbo);
    g_perf_real_clear_buf_fv(0x1800u /* GL_COLOR */, (int)slot, cc);
    if (cfbo != prev_fbo) g_perf_real_bind_fbo(0x8CA9u, prev_fbo);
    g_perf_real_color_mask(cm[0], cm[1], cm[2], cm[3]);
    if (discard_on) g_perf_real_enable(0x8C89u /* GL_RASTERIZER_DISCARD */);
    if (scissor_on) g_perf_real_enable(0x0C11u /* GL_SCISSOR_TEST */);
    s->clr_flushed++;
    s->flushing_pending = 0;
}

/* 将当前全部挂起的延迟清屏保守兑现（用于全局屏障、未知绑定、删除/切换等边界）。 */
static void perf_flush_all_pending(PerfTlsState *s) {
    if (!g_perf_defer_clear || s->flushing_pending || s->pending_count == 0) return;
    for (unsigned t = 1; t < PERF_MAX_TEXS && s->pending_count > 0; ++t) {
        if (s->texs[t].pending_clear) {
            perf_flush_tex_pending(s, t);
        }
    }
}

/* 仅兑现挂起在指定 FBO 上的清屏（附件变更可能让该 FBO 不完整前先结算）。 */
static void perf_flush_fbo_pending(PerfTlsState *s, unsigned fbo) {
    if (fbo == 0 || s->pending_count == 0) return;
    for (unsigned t = 1; t < PERF_MAX_TEXS && s->pending_count > 0; ++t) {
        if (s->texs[t].pending_clear && s->texs[t].pending_fbo == fbo) {
            perf_flush_tex_pending(s, t);
        }
    }
}

/* 显示列表内的 GL 命令在编译期被录制、回放期绕过 guard；perf 状态机无法完整跟踪。
 * 一旦观察到 glNewList（含 GL_COMPILE_AND_EXECUTE），先兑现已有 pending，然后永久
 * 停用本进程的清屏跳过/延迟/FBO0/TBDR 优化，避免编译期注入或回放后状态错配。 */
static inline void perf_note_display_list(void) {
    if (g_perf_display_list_seen) return;
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
    g_perf_display_list_seen = 1;
    if (g_perf_skip_clear || g_perf_defer_clear || g_perf_fbo0_inv || g_perf_tbdr_mode ||
        g_perf_profile) {
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: display list observed; disabling GLv4 perf optimizations for this process "
                     "(skip=%{public}d defer=%{public}d fbo0=%{public}d tbdr=%{public}d profile=%{public}d)",
                     g_perf_skip_clear, g_perf_defer_clear, g_perf_fbo0_inv, g_perf_tbdr_mode,
                     g_perf_profile);
        g_perf_skip_clear = 0;
        g_perf_defer_clear = 0;
        g_perf_fbo0_inv = 0;
        g_perf_tbdr_mode = 0;
        g_perf_profile = 0;
    }
}

/* 将当前 draw_fbo 所有待写入附件的挂起清屏直接合并到当前 RenderPass 开头（glClearBufferfv），
 * 无需切回原单附件清屏 FBO，从而彻底消除独立 3K Clear RenderPass！ */
static void perf_materialize_draw_fbo_pending(PerfTlsState *s) {
    if (!g_perf_defer_clear || s->flushing_pending || s->pending_count == 0) return;
    unsigned fbo = s->draw_fbo;
    if (fbo == 0 || fbo >= PERF_MAX_FBOS || !s->fbos[fbo].valid ||
        !g_perf_real_clear_buf_fv || s->scissor_on || !s->color_mask_full ||
        s->color_maski_seen || s->image_bindings_seen || s->rasterizer_discard_on) {
        /* 若当前绘制开启了 scissor 或掩码，先安全按原 FBO 兑现其目标附件 */
        if (fbo != 0 && fbo < PERF_MAX_FBOS && s->fbos[fbo].valid) {
            PerfFboTrack *ft = &s->fbos[fbo];
            for (unsigned i = 0; i < ft->draw_buf_n; ++i) {
                unsigned idx = ft->draw_buf_idx[i];
                if (idx < PERF_MAX_COLOR_ATT) perf_flush_tex_pending(s, ft->color_tex[idx]);
            }
        }
        return;
    }
    PerfFboTrack *ft = &s->fbos[fbo];
    s->flushing_pending = 1;
    for (unsigned i = 0; i < ft->draw_buf_n; ++i) {
        unsigned slot = ft->draw_buf_slot[i];
        unsigned idx = ft->draw_buf_idx[i];
        if (slot >= PERF_MAX_COLOR_ATT || idx >= PERF_MAX_COLOR_ATT) continue;
        unsigned tex = ft->color_tex[idx];
        if (tex > 0 && tex < PERF_MAX_TEXS && s->texs[tex].pending_clear) {
            PerfTexTrack *tt = &s->texs[tex];
            float cc[4] = { tt->pending_f[0], tt->pending_f[1], tt->pending_f[2], tt->pending_f[3] };
            tt->pending_clear = 0;
            if (s->pending_count > 0) s->pending_count--;
            g_perf_real_clear_buf_fv(0x1800u /* GL_COLOR */, (int)slot, cc);
            s->clr_merged++;
        }
    }
    s->flushing_pending = 0;
}

static PerfFboTrack *perf_get_fbo_track(PerfTlsState *s, unsigned fbo) {
    if (fbo == 0 || fbo >= PERF_MAX_FBOS) return NULL;
    PerfFboTrack *ft = &s->fbos[fbo];
    if (!ft->valid) {
        memset(ft, 0, sizeof(*ft));
        ft->valid = 1;
        ft->draw_buf_n = 1;
        ft->draw_buf_idx[0] = 0;
        ft->draw_buf_slot[0] = 0;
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

static int perf_is_sampler_type(unsigned type) {
    /* GL_SAMPLER_1D..2D_SHADOW / 2D_ARRAY / CUBE / 2D_RECT / INTEGER_SAMPLER 等全部保守囊括 */
    return (type >= 0x8B5Du && type <= 0x8B66u) ||
           (type >= 0x8DC0u && type <= 0x8DD8u) ||
           (type >= 0x904Du && type <= 0x906Au) ||
           (type >= 0x9108u && type <= 0x910Du);
}

/* 首次遇到某 program 且存在挂起清屏时，冷查询该 program 全部活跃 sampler 绑定的纹理单元掩码。 */
static uint32_t perf_get_prog_sampler_mask(PerfTlsState *s, unsigned prog) {
    if (prog == 0) {
        /* 固定管线仅可能采样纹理单元 0 和 1（MC 贴图/光照图） */
        return 0x3u;
    }
    if (prog >= PERF_MAX_PROGS || !g_perf_get_prog_iv || !g_perf_get_active_uniform ||
        !g_perf_get_uniform_loc || !g_perf_get_uniform_iv) {
        return 0xFFFFFFFFu;
    }
    if (s->prog_sampler_valid[prog]) return s->prog_sampler_mask[prog];
    int n_uni = 0;
    g_perf_get_prog_iv(prog, 0x8B86u /* GL_ACTIVE_UNIFORMS */, &n_uni);
    uint32_t mask = 0u;
    char name[128];
    for (int i = 0; i < n_uni; ++i) {
        int len = 0, size = 0;
        unsigned type = 0;
        g_perf_get_active_uniform(prog, (unsigned)i, (int)sizeof(name), &len, &size, &type, name);
        if (!perf_is_sampler_type(type)) continue;
        /* sampler 数组的每个元素可绑定不同纹理单元；只查首元素会漏清。 */
        if (size > 1) {
            mask = 0xFFFFFFFFu;
            break;
        }
        int loc = g_perf_get_uniform_loc(prog, name);
        if (loc < 0) continue;
        int unit = 0;
        g_perf_get_uniform_iv(prog, loc, &unit);
        if (unit >= 0 && unit < PERF_MAX_TEX_UNITS) {
            mask |= (1u << (unsigned)unit);
        } else {
            mask = 0xFFFFFFFFu;
            break;
        }
    }
    s->prog_sampler_mask[prog] = mask;
    s->prog_sampler_valid[prog] = 1;
    return mask;
}

static void perf_note_draw_to_fbo(void) {
    if (!g_perf_skip_clear && !g_perf_defer_clear && !g_perf_fbo0_inv && !g_perf_tbdr_mode) return;
    PerfTlsState *s = &g_perf_tls;
    /* 首次 bind/clear 之前先 draw 时也要建立 context 快照，避免之后的 sync 清掉 fbo_drawn。 */
    perf_sync_context(s);
    if (!g_perf_skip_clear && !g_perf_defer_clear) {
        s->fbo_drawn = 1;
        return;
    }
    if (g_perf_defer_clear && s->pending_count > 0) {
        /* 先把当前目标 FBO 挂起的清屏就地合并到本 RenderPass 开头 */
        perf_materialize_draw_fbo_pending(s);
        /* 仅检查当前着色器实际引用的采样器纹理单元，避免未用纹理单元里残留的旧绑定误触发补清 */
        if (s->pending_count > 0) {
            uint32_t smask = perf_get_prog_sampler_mask(s, s->cur_prog);
            if (smask == 0xFFFFFFFFu) {
                /* 采样器数组/超范围/未知映射：无法定位具体单元，保守补清全部挂起项。 */
                perf_flush_all_pending(s);
            } else {
                for (unsigned u = 0; u < PERF_MAX_TEX_UNITS && s->pending_count > 0; ++u) {
                    if ((smask & (1u << u)) == 0u) continue;
                    if (!s->bound_tex2d_known[u]) {
                        /* 当前活跃采样器单元绑定未知：保守补清全部挂起项 */
                        perf_flush_all_pending(s);
                        break;
                    }
                    unsigned t = s->bound_tex2d[u];
                    if (t > 0 && t < PERF_MAX_TEXS && s->texs[t].pending_clear) {
                        perf_flush_tex_pending(s, t);
                    }
                }
            }
        }
    }
    if (s->draw_fbo != 0) {
        perf_dirty_fbo_targets(s, s->draw_fbo, 0);
    }
    s->fbo_drawn = 1;
}

static void perf_note_pop_attrib(void) {
    if (!perf_active()) return;
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    perf_flush_all_pending(s);
    s->clear_color_known = 0;
    s->color_mask_full = 0;
    memset(s->color_mask, 0, sizeof(s->color_mask));
    s->scissor_on = 1;
    s->blend_on = 1;
    /* glPopAttrib 可恢复 depth/stencil/rasterizer-discard/viewport/FBO 绑定与 drawBuffers；
     * 未建模的属性栈按“全部可能已变化”保守处理，直到应用重新设置/绑定。 */
    s->depth_on = 1;
    s->stencil_on = 1;
    s->rasterizer_discard_on = 1;
    s->vp_known = 0;
    s->fbo_drawn = 1;
    s->draw_fbo = 0;
    s->read_fbo = 0;
    s->draw_buf_n = 0;
    memset(s->draw_bufs, 0, sizeof(s->draw_bufs));
    memset(s->bound_tex2d_known, 0, sizeof(s->bound_tex2d_known));
    for (unsigned i = 0; i < PERF_MAX_FBOS; ++i) {
        s->fbos[i].unsafe = 1;
        s->fbos[i].draw_buf_n = 0;
    }
}

static void perf_dirty_bound_tex2d(unsigned target) {
    if (!g_perf_skip_clear && !g_perf_defer_clear) return;
    PerfTlsState *s = &g_perf_tls;
    /* TexImage/TexSubImage 的 guard 包装会直接走这里；跨 context 时先同步，
     * 避免把旧 context 的 pending 在新 context 的 draw buffer 上误兑现。 */
    perf_sync_context(s);
    if (target == 0x0DE1u /* GL_TEXTURE_2D */ &&
        s->active_tex_unit < PERF_MAX_TEX_UNITS &&
        s->bound_tex2d_known[s->active_tex_unit]) {
        unsigned t = s->bound_tex2d[s->active_tex_unit];
        if (t != 0) {
            perf_flush_tex_pending(s, t);
            perf_dirty_tex(t);
        }
        return;
    }
    /* 非 2D 纹理（如 1D/3D/Cube）不可能是 2D 颜色附件，仅当 2D 且绑定未知时保守全标脏 */
    if (target == 0x0DE1u) {
        perf_flush_all_pending(s);
        perf_dirty_all_tex();
    }
}

static void perf_note_tex_upload(unsigned target) {
    perf_dirty_bound_tex2d(target);
}

static int perf_env_01(const char *name, const char *value, int dflt) {
    if (value == NULL || value[0] == '\0') return dflt;
    if (strcmp(value, "0") == 0) return 0;
    if (strcmp(value, "1") == 0) return 1;
    OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                 "guard: invalid %{public}s=%{public}s (use 0/1); keeping default %{public}d",
                 name, value, dflt);
    return dflt;
}

static void perf_init(int quads_ok) {
    /* 清屏跳过/延迟合并只在“legacy QUADS + 启动器确认真实光影包”时默认开启：启动器注入
     * MEOW_GL_PERF_DEFAULT=1；原版/无光影不启用状态机（实测 vanilla 无 skip 命中且会增开销）。
     * 显式 MEOW_SKIP_REDUNDANT_CLEAR=1 仍可单独 opt-in；FBO0/TBDR/profile 始终显式 opt-in。 */
    const char *pd = getenv("MEOW_GL_PERF_DEFAULT");
    int perf_default = perf_env_01("MEOW_GL_PERF_DEFAULT", pd, 0);
    const char *sc = getenv("MEOW_SKIP_REDUNDANT_CLEAR");
    g_perf_skip_clear = perf_env_01("MEOW_SKIP_REDUNDANT_CLEAR", sc,
                                    (quads_ok && perf_default) ? 1 : 0);
    const char *scs = getenv("MEOW_SKIP_CLEAR_STATS");
    if (scs != NULL && strcmp(scs, "1") == 0) g_perf_skip_clear_stats = 1;
    const char *dc = getenv("MEOW_DEFER_CLEAR");
    g_perf_defer_clear = perf_env_01("MEOW_DEFER_CLEAR", dc, g_perf_skip_clear);
    if (g_perf_defer_clear && !g_perf_skip_clear) {
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: MEOW_DEFER_CLEAR=1 requires MEOW_SKIP_REDUNDANT_CLEAR=1; disabling defer");
        g_perf_defer_clear = 0;
    }
    const char *f0i = getenv("MEOW_FBO0_INVALIDATE");
    g_perf_fbo0_inv = perf_env_01("MEOW_FBO0_INVALIDATE", f0i, 0);
    if (!quads_ok) {
        if (g_perf_skip_clear || g_perf_defer_clear || g_perf_fbo0_inv) {
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: perf clear options disabled because QUADS is not active");
        }
        g_perf_skip_clear = 0;
        g_perf_defer_clear = 0;
        g_perf_fbo0_inv = 0;
    }

    const char *tbdr = getenv("MEOW_TBDR_INVALIDATE");
    if (tbdr != NULL) {
        if (strcmp(tbdr, "1") == 0) g_perf_tbdr_mode = 1;
        else if (strcmp(tbdr, "2") == 0) g_perf_tbdr_mode = 2;
    }
    if (!quads_ok && g_perf_tbdr_mode) {
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: MEOW_TBDR_INVALIDATE ignored because QUADS is not active");
        g_perf_tbdr_mode = 0;
    }
    const char *prof = getenv("MEOW_GL_PROFILE");
    if (prof != NULL) {
        if (strcmp(prof, "1") == 0) g_perf_profile = 1;
        else if (strcmp(prof, "2") == 0) g_perf_profile = 2;
    }
    if (!perf_active()) return;
    g_perf_real_invalidate_fbo = (PerfInvalidateFboFn)meow_gl_real_proc("glInvalidateFramebuffer");
    g_perf_real_clear = (PerfClearFn)meow_gl_real_proc("glClear");
    g_perf_real_clear_buf_fv = (PerfClearBufFvFn)meow_gl_real_proc("glClearBufferfv");
    g_perf_real_bind_fbo = (PerfBindFboFn)meow_gl_real_proc("glBindFramebuffer");
    g_perf_real_color_mask = (PerfColorMaskFn)meow_gl_real_proc("glColorMask");
    g_perf_real_enable = (PerfEnableFn)meow_gl_real_proc("glEnable");
    g_perf_real_disable = (PerfEnableFn)meow_gl_real_proc("glDisable");
    g_perf_get_intv = (PerfGetIntvFn)meow_gl_real_proc("glGetIntegerv");
    g_perf_get_floatv = (PerfGetFloatvFn)meow_gl_real_proc("glGetFloatv");
    g_perf_is_enabled = (PerfIsEnabledFn)meow_gl_real_proc("glIsEnabled");
    g_perf_get_boolv = (PerfGetBoolvFn)meow_gl_real_proc("glGetBooleanv");
    g_perf_get_prog_iv = (PerfGetProgIvFn)meow_gl_real_proc("glGetProgramiv");
    g_perf_get_active_uniform = (PerfGetActiveUniformFn)meow_gl_real_proc("glGetActiveUniform");
    g_perf_get_uniform_loc = (PerfGetUniformLocFn)meow_gl_real_proc("glGetUniformLocation");
    g_perf_get_uniform_iv = (PerfGetUniformIvFn)meow_gl_real_proc("glGetUniformiv");
    if ((g_perf_skip_clear || g_perf_defer_clear) &&
        (!g_perf_real_clear || !g_perf_real_clear_buf_fv || !g_perf_real_bind_fbo ||
         !g_perf_is_enabled || !g_perf_get_boolv || !g_perf_real_color_mask ||
         !g_perf_real_enable || !g_perf_real_disable)) {
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: perf clear state-control entry points unavailable; disabling clear skip/defer");
        g_perf_skip_clear = 0;
        g_perf_defer_clear = 0;
    }
    if (g_perf_fbo0_inv && !g_perf_real_invalidate_fbo) {
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                     "guard: glInvalidateFramebuffer unavailable; disabling FBO0 invalidation");
        g_perf_fbo0_inv = 0;
    }
    if (g_perf_tbdr_mode == 1 && !g_perf_real_invalidate_fbo) g_perf_tbdr_mode = 0;
    if (g_perf_tbdr_mode == 2 && !g_perf_real_clear) g_perf_tbdr_mode = 0;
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
                 "guard: perf module quads=%{public}d skip_clear=%{public}d defer_clear=%{public}d fbo0_inv=%{public}d tbdr_invalidate=%{public}d (inv_fn=%{public}d) gpu_profile=%{public}d",
                 quads_ok, g_perf_skip_clear, g_perf_defer_clear, g_perf_fbo0_inv, g_perf_tbdr_mode,
                 g_perf_real_invalidate_fbo != NULL, g_perf_profile);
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
    if (g_perf_fbo0_inv && (g_perf_skip_clear_stats || g_perf_profile)) {
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "fbo0_inv (%{public}uf): hits=%{public}llu",
                     s->frames, s->fbo0_inv_hits);
        s->fbo0_inv_hits = 0;
    }
    if (g_perf_skip_clear && (g_perf_skip_clear_stats || g_perf_profile)) {
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "skip_clear (%{public}uf): skipped=%{public}llu executed=%{public}llu defer=%{public}llu merged=%{public}llu flushed=%{public}llu",
                     s->frames, s->clr_skipped, s->clr_executed, s->clr_deferred, s->clr_merged, s->clr_flushed);
        s->clr_skipped = 0;
        s->clr_executed = 0;
        s->clr_deferred = 0;
        s->clr_merged = 0;
        s->clr_flushed = 0;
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
    else if (cap == 0x0B90u /* GL_STENCIL_TEST */) g_perf_tls.stencil_on = (unsigned char)on;
    else if (cap == 0x8C89u /* GL_RASTERIZER_DISCARD */)
        g_perf_tls.rasterizer_discard_on = (unsigned char)on;
}

static void perf_before_fullscreen_draw(unsigned mode, int first, int count) {
    PerfTlsState *s = &g_perf_tls;
    if (!g_perf_fbo0_inv && !g_perf_tbdr_mode) {
        s->fbo_drawn = 1;
        return;
    }
    /* 首次 bind/clear 之前也可能先有 draw；先同步 context，避免随后 sync 清掉 fbo_drawn。 */
    perf_sync_context(s);
    /* ctx 不可用时 skip/defer 已被 s->ctx != NULL 挡住；FBO0/TBDR 也必须同样保守，
     * 否则 opt-in 档可能按未初始化的 TLS 状态发出 invalidate/clear。 */
    if (s->ctx == NULL) {
        s->fbo_drawn = 1;
        return;
    }
    /* 默认窗口帧缓冲(fbo=0)的首次全屏无混合覆写（MC 主 FBO -> 窗口 blit）：
     * 通过 GL_COLOR(0x1800) 通知 Zink/Maleoon TBDR 放弃旧 swapchain Tile Load。 */
    if (g_perf_fbo0_inv && s->draw_fbo == 0 && !s->fbo_drawn && first == 0 && count == 4 &&
        (mode == 7u /* GL_QUADS */ || mode == 5u /* GL_TRIANGLE_STRIP */) &&
        !s->blend_on && !s->scissor_on && !s->depth_on && !s->stencil_on &&
        !s->rasterizer_discard_on && s->color_mask_full && !s->color_maski_seen &&
        s->vp_known && s->vp_x == 0 && s->vp_y == 0 && s->vp_w > 0 && s->vp_h > 0 &&
        g_perf_real_invalidate_fbo != NULL) {
        static const unsigned kColorAtt[1] = { 0x1800u /* GL_COLOR */ };
        g_perf_real_invalidate_fbo(0x8D40u /* GL_FRAMEBUFFER */, 1, kColorAtt);
        s->inv_hits++;
        s->fbo0_inv_hits++;
    }
    if (!g_perf_tbdr_mode) {
        s->fbo_drawn = 1;
        return;
    }
    int is_fs = ((mode == 5u /* GL_TRIANGLE_STRIP */ && first == 0 && count == 4) ||
                 (mode == 4u /* GL_TRIANGLES */ && first == 0 && (count == 3 || count == 6)));
    if (is_fs && s->draw_fbo != 0 && !s->fbo_drawn && s->cur_prog != 0) {
        if (!s->blend_on && !s->scissor_on && s->color_mask_full && !s->color_maski_seen &&
            !s->rasterizer_discard_on && s->draw_buf_n > 0) {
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
                                   unsigned textarget, unsigned texture, int level,
                                   int attach_kind) {
    if (fbo == 0 || fbo >= PERF_MAX_FBOS) return;
    if (s->pending_count > 0 && fbo < PERF_MAX_FBOS && s->fbos[fbo].valid) {
        PerfFboTrack *old_ft = &s->fbos[fbo];
        for (unsigned i = 0; i < PERF_MAX_COLOR_ATT; ++i) {
            if (old_ft->color_tex[i] != 0) perf_flush_tex_pending(s, old_ft->color_tex[i]);
        }
    }
    PerfFboTrack *ft = perf_get_fbo_track(s, fbo);
    if (!ft) return;
    if (attachment >= 0x8CE0u && attachment < 0x8CE0u + PERF_MAX_COLOR_ATT) {
        unsigned idx = attachment - 0x8CE0u;
        if (texture == 0) {
            ft->color_tex[idx] = 0;
            if (attach_kind != PERF_ATTACH_EXPLICIT_2D) ft->unsafe = 1;
        } else if (texture < PERF_MAX_TEXS) {
            /* 即使附件不是可跟踪的 2D/level0（layer/3D/cube/通用 glFramebufferTexture），
             * 也保留纹理映射让后续 draw 把该纹理标脏；同时置 unsafe 禁止该 FBO 跳过/延迟清屏。 */
            int safe_2d;
            if (attach_kind == PERF_ATTACH_LAYER) {
                safe_2d = 0;
            } else if (attach_kind == PERF_ATTACH_GENERIC) {
                /* generic glFramebufferTexture/glNamedFramebufferTexture 可挂 2D/3D/array/cube；
                 * 仅当该纹理曾通过 glBindTexture 暴露为 GL_TEXTURE_2D 且 level==0 时才按 2D。 */
                safe_2d = (level == 0 && s->texs[texture].target == 0x0DE1u /* GL_TEXTURE_2D */);
            } else {
                safe_2d = ((textarget == 0u || textarget == 0x0DE1u) && level == 0);
            }
            ft->color_tex[idx] = texture;
            if (!safe_2d) ft->unsafe = 1;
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
    if (n > PERF_MAX_COLOR_ATT) {
        ft->unsafe = 1;
        ft->draw_buf_n = 0;
        return;
    }
    unsigned char cnt = 0;
    for (int i = 0; i < n; ++i) {
        if (bufs[i] == 0u /* GL_NONE */) continue;
        if (bufs[i] >= 0x8CE0u && bufs[i] < 0x8CE0u + PERF_MAX_COLOR_ATT && cnt < PERF_MAX_COLOR_ATT) {
            ft->draw_buf_idx[cnt] = (unsigned char)(bufs[i] - 0x8CE0u);
            ft->draw_buf_slot[cnt] = (unsigned char)i;
            cnt++;
        } else {
            ft->unsafe = 1;
            ft->draw_buf_n = 0;
            return;
        }
    }
    ft->draw_buf_n = cnt;
}

static void perf_hook_bind_fbo(unsigned target, unsigned fbo) {
    PerfTlsState *s = &g_perf_tls;
    /* 必须先 sync 再记录新绑定：首次 bind/context 切换时 sync 会清空 read_fbo/draw_fbo。 */
    perf_sync_context(s);
    if (target == 0x8D40u || target == 0x8CA8u /* GL_READ_FRAMEBUFFER */) {
        s->read_fbo = fbo;
    }
    if (target == 0x8D40u /* GL_FRAMEBUFFER */ || target == 0x8CA9u /* GL_DRAW_FRAMEBUFFER */) {
        if (fbo == 0 && s->draw_fbo != 0 && !s->fbo0_seen) {
            s->fbo0_seen = 1;
            perf_on_frame_boundary();
        } else if (fbo != 0 && s->draw_fbo == 0) {
            s->fbo0_seen = 0;
        }
        unsigned prev_draw_fbo = s->draw_fbo;
        s->draw_fbo = fbo;
        if (prev_draw_fbo != fbo) s->fbo_drawn = 0;
        if (fbo == 0) {
            s->draw_buf_n = 1;
            s->draw_bufs[0] = 0x1800u /* GL_COLOR */;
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
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
    if (n > 0 && fbos != NULL) {
        for (int i = 0; i < n; ++i) {
            if (fbos[i] > 0 && fbos[i] < PERF_MAX_FBOS) {
                s->fbos[fbos[i]].valid = 0;
            }
        }
    }
    g_perf_real_delete_fbos(n, fbos);
}

static int perf_is_color_attachment(unsigned attachment) {
    return attachment >= 0x8CE0u && attachment <= 0x8CEFu;
}

/* 任意 attachment 变更前先兑现全部 pending；仅颜色附件会破坏颜色清屏映射，
 * 因此只有颜色附件的 read/layer/RB 目标需要标 unsafe。 */
static void perf_note_attachment_change(PerfTlsState *s, unsigned target,
                                        unsigned attachment, int draw_handled) {
    perf_sync_context(s);
    if (!perf_is_color_attachment(attachment)) {
        /* depth/stencil 附件变更也可能让 FBO 不完整；先结算该 FBO 的 pending，
         * 防止之后补清时 FBO 已不完整而丢掉延迟清屏。 */
        if (s->pending_count > 0) {
            if (target == 0x8D40u || target == 0x8CA9u) perf_flush_fbo_pending(s, s->draw_fbo);
            if (target == 0x8D40u || target == 0x8CA8u) perf_flush_fbo_pending(s, s->read_fbo);
        }
        return;
    }
    if (s->pending_count > 0) perf_flush_all_pending(s);
    if ((target == 0x8D40u /* GL_FRAMEBUFFER */ || target == 0x8CA8u /* GL_READ_FRAMEBUFFER */) &&
        s->read_fbo != 0 && (target == 0x8CA8u || s->read_fbo != s->draw_fbo)) {
        PerfFboTrack *rd = perf_get_fbo_track(s, s->read_fbo);
        if (rd) rd->unsafe = 1;
    }
    if (!draw_handled && (target == 0x8D40u || target == 0x8CA9u /* GL_DRAW_FRAMEBUFFER */) &&
        s->draw_fbo != 0) {
        PerfFboTrack *ft = perf_get_fbo_track(s, s->draw_fbo);
        if (ft) ft->unsafe = 1;
    }
}

static void perf_hook_fbo_tex2d(unsigned target, unsigned attachment, unsigned textarget,
                                unsigned texture, int level) {
    PerfTlsState *s = &g_perf_tls;
    perf_note_attachment_change(s, target, attachment, 1);
    if ((target == 0x8D40u || target == 0x8CA9u) && perf_is_color_attachment(attachment)) {
        perf_attach_tex_to_fbo(s, s->draw_fbo, attachment, textarget, texture, level,
                               PERF_ATTACH_EXPLICIT_2D);
    }
    g_perf_real_fbo_tex2d(target, attachment, textarget, texture, level);
}

static void perf_hook_fbo_tex(unsigned target, unsigned attachment, unsigned texture, int level) {
    PerfTlsState *s = &g_perf_tls;
    perf_note_attachment_change(s, target, attachment, 1);
    if ((target == 0x8D40u || target == 0x8CA9u) && perf_is_color_attachment(attachment)) {
        perf_attach_tex_to_fbo(s, s->draw_fbo, attachment, 0u, texture, level,
                               PERF_ATTACH_GENERIC);
    }
    g_perf_real_fbo_tex(target, attachment, texture, level);
}

static void perf_hook_fbo_rb(unsigned target, unsigned attachment, unsigned rbtarget, unsigned rb) {
    PerfTlsState *s = &g_perf_tls;
    perf_note_attachment_change(s, target, attachment, 0);
    g_perf_real_fbo_rb(target, attachment, rbtarget, rb);
}

static void perf_hook_named_fbo_tex(unsigned fbo, unsigned attachment, unsigned texture, int level) {
    PerfTlsState *s = &g_perf_tls;
    if (perf_is_color_attachment(attachment)) {
        perf_sync_context(s);
        if (s->pending_count > 0) perf_flush_all_pending(s);
        perf_attach_tex_to_fbo(s, fbo, attachment, 0u, texture, level, PERF_ATTACH_GENERIC);
    } else {
        perf_sync_context(s);
        if (s->pending_count > 0) perf_flush_fbo_pending(s, fbo);
    }
    g_perf_real_named_fbo_tex(fbo, attachment, texture, level);
}

static void perf_hook_named_fbo_rb(unsigned fbo, unsigned attachment, unsigned rbtarget, unsigned rb) {
    PerfTlsState *s = &g_perf_tls;
    if (perf_is_color_attachment(attachment)) {
        perf_sync_context(s);
        if (s->pending_count > 0) perf_flush_all_pending(s);
        PerfFboTrack *ft = perf_get_fbo_track(s, fbo);
        if (ft) ft->unsafe = 1;
    } else {
        perf_sync_context(s);
        if (s->pending_count > 0) perf_flush_fbo_pending(s, fbo);
    }
    g_perf_real_named_fbo_rb(fbo, attachment, rbtarget, rb);
}

static void perf_hook_named_draw_bufs(unsigned fbo, int n, const unsigned *bufs) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
    perf_set_fbo_draw_bufs(s, fbo, n, bufs);
    g_perf_real_named_draw_bufs(fbo, n, bufs);
}

static void perf_hook_named_draw_buf(unsigned fbo, unsigned buf) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
    perf_set_fbo_draw_bufs(s, fbo, 1, &buf);
    g_perf_real_named_draw_buf(fbo, buf);
}

static void perf_hook_draw_buffers(int n, const unsigned *bufs) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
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
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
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
            !s->scissor_on && s->color_mask_full && !s->color_maski_seen &&
            !s->image_bindings_seen && !s->rasterizer_discard_on && s->clear_color_known) {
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
            /* 延迟合并单附件孤立 glClear(COLOR)：当仅有 1 个颜色附件且尚未开始绘制时，
             * 挂起该清屏，等待首个渲染到该纹理的 MRT Pass 开头用 glClearBufferfv 就地合并，
             * 省去整轮独立 3K Clear RenderPass（若后续先采样/Blit/改绑则自动按原 FBO 补清）。 */
            if (g_perf_defer_clear && (mask == 0x4000u || mask == 0x4100u) && all_known_tex && ft->draw_buf_n == 1 &&
                g_perf_real_clear_buf_fv != NULL && g_perf_real_bind_fbo != NULL) {
                if (mask == 0x4100u /* GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT */) {
                    /* 立即执行深度清屏，仅将颜色清屏挂起合并至后续绘制该纹理的 RenderPass */
                    s->clr_executed++;
                    int q = perf_gpu_begin_ex(PERF_CAT_CLEAR, 0x0100u, 0);
                    g_perf_real_clear(0x0100u);
                    perf_gpu_end(q);
                }
                unsigned tex = ft->color_tex[ft->draw_buf_idx[0]];
                PerfTexTrack *tt = &s->texs[tex];
                if (!tt->pending_clear) s->pending_count++;
                tt->pending_clear = 1;
                tt->pending_fbo = s->draw_fbo;
                tt->pending_slot = ft->draw_buf_slot[0];
                tt->clean = 1;
                for (int c = 0; c < 4; ++c) {
                    tt->rgba[c] = s->clear_rgba[c];
                    float fv = 0.0f;
                    memcpy(&fv, &s->clear_rgba[c], sizeof(fv));
                    tt->pending_f[c] = fv;
                }
                s->clr_deferred++;
                return;
            }
            /* 真正执行 glClear 前，先按原语义兑现全部旧挂起清屏，避免它们晚于新写入生效。 */
            perf_flush_all_pending(s);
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
    perf_flush_all_pending(s);
    s->clr_executed++;
    int q = perf_gpu_begin_ex(PERF_CAT_CLEAR, (unsigned)mask, s->draw_buf_n);
    g_perf_real_clear(mask);
    perf_gpu_end(q);
}

static void perf_hook_color_mask(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    PerfTlsState *s = &g_perf_tls;
    s->color_mask[0] = r;
    s->color_mask[1] = g;
    s->color_mask[2] = b;
    s->color_mask[3] = a;
    s->color_mask_full = (unsigned char)(r && g && b && a && !s->color_maski_seen);
    g_perf_real_color_mask(r, g, b, a);
}

static void perf_hook_color_maski(unsigned idx, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    PerfTlsState *s = &g_perf_tls;
    /* 每 drawBuffer 的写掩码会破坏“全掩码”前提；先兑现已有 pending，本 context 后续不再启用清屏优化。 */
    perf_sync_context(s);
    perf_flush_all_pending(s);
    s->color_maski_seen = 1;
    s->color_mask_full = 0;
    (void)r; (void)g; (void)b; (void)a;
    g_perf_real_color_maski(idx, r, g, b, a);
}

static void perf_hook_delete_tex(int n, const unsigned *texs) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    /* 删除可能作为 depth/stencil 附件的纹理会让 FBO 变不完整；删除是冷路径，
     * 先兑现全部 pending，避免之后补清失败而丢清屏（review5 P2-1 残余）。 */
    if (s->pending_count > 0) perf_flush_all_pending(s);
    if (n > 0 && texs != NULL) {
        for (int i = 0; i < n; ++i) {
            if (texs[i] > 0 && texs[i] < PERF_MAX_TEXS && s->texs[texs[i]].pending_clear) {
                perf_flush_tex_pending(s, texs[i]);
            }
            perf_dirty_tex(texs[i]);
            if (texs[i] > 0 && texs[i] < PERF_MAX_TEXS) s->texs[texs[i]].target = 0;
            if (texs[i] != 0) {
                for (unsigned u = 0; u < PERF_MAX_TEX_UNITS; ++u) {
                    if (s->bound_tex2d[u] == texs[i]) s->bound_tex2d[u] = 0;
                }
            }
        }
    }
    g_perf_real_delete_tex(n, texs);
}

/* glDeleteRenderbuffers 是冷路径；删除前兑现全部 pending，覆盖“删除已挂载 depth/stencil
 * renderbuffer 使 FBO 不完整”的残余路径。 */
static void perf_hook_delete_rbs(int n, const unsigned *rbs) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
    g_perf_real_delete_rbs(n, rbs);
}

static void perf_hook_active_tex(unsigned unit) {
    PerfTlsState *s = &g_perf_tls;
    s->active_tex_unit = (unit >= 0x84C0u) ? (unit - 0x84C0u) : PERF_MAX_TEX_UNITS;
    g_perf_real_active_tex(unit);
}

static void perf_hook_bind_tex(unsigned target, unsigned tex) {
    PerfTlsState *s = &g_perf_tls;
    if (tex > 0 && tex < PERF_MAX_TEXS) s->texs[tex].target = target;
    if (target == 0x0DE1u /* GL_TEXTURE_2D */) {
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
    perf_sync_context(&g_perf_tls);
    perf_flush_tex_pending(&g_perf_tls, tex);
    perf_dirty_tex(tex);
    g_perf_real_gen_tex_mipmap(tex);
}

static void perf_hook_clear_buf_fv(unsigned buffer, int drawbuffer, const float *value) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    perf_flush_all_pending(s);
    if (buffer == 0x1800u /* GL_COLOR */) {
        perf_dirty_fbo_targets(s, s->draw_fbo, 1);
        s->fbo_drawn = 1;
    }
    g_perf_real_clear_buf_fv(buffer, drawbuffer, value);
}

static void perf_hook_clear_buf_iv(unsigned buffer, int drawbuffer, const int *value) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    perf_flush_all_pending(s);
    if (buffer == 0x1800u) {
        perf_dirty_fbo_targets(s, s->draw_fbo, 1);
        s->fbo_drawn = 1;
    }
    g_perf_real_clear_buf_iv(buffer, drawbuffer, value);
}

static void perf_hook_clear_buf_uiv(unsigned buffer, int drawbuffer, const unsigned *value) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    perf_flush_all_pending(s);
    if (buffer == 0x1800u) {
        perf_dirty_fbo_targets(s, s->draw_fbo, 1);
        s->fbo_drawn = 1;
    }
    g_perf_real_clear_buf_uiv(buffer, drawbuffer, value);
}

static void perf_hook_clear_buf_fi(unsigned buffer, int drawbuffer, float depth, int stencil) {
    perf_sync_context(&g_perf_tls);
    perf_flush_all_pending(&g_perf_tls);
    g_perf_real_clear_buf_fi(buffer, drawbuffer, depth, stencil);
}

static void perf_hook_clear_tex_img(unsigned tex, int level, unsigned fmt, unsigned type, const void *data) {
    perf_sync_context(&g_perf_tls);
    perf_flush_tex_pending(&g_perf_tls, tex);
    perf_dirty_tex(tex);
    g_perf_real_clear_tex_img(tex, level, fmt, type, data);
}

static void perf_hook_clear_tex_sub_img(unsigned tex, int level, int x, int y, int z,
                                        int w, int h, int d, unsigned fmt, unsigned type, const void *data) {
    perf_sync_context(&g_perf_tls);
    perf_flush_tex_pending(&g_perf_tls, tex);
    perf_dirty_tex(tex);
    g_perf_real_clear_tex_sub_img(tex, level, x, y, z, w, h, d, fmt, type, data);
}

static void perf_hook_tex_sub_2d_dsa(unsigned tex, int level, int x, int y, int w, int h,
                                     unsigned fmt, unsigned type, const void *pixels) {
    perf_sync_context(&g_perf_tls);
    perf_flush_tex_pending(&g_perf_tls, tex);
    perf_dirty_tex(tex);
    g_perf_real_tex_sub_2d_dsa(tex, level, x, y, w, h, fmt, type, pixels);
}

static void perf_hook_fbo_tex_layer(unsigned target, unsigned attachment, unsigned tex, int level, int layer) {
    PerfTlsState *s = &g_perf_tls;
    perf_note_attachment_change(s, target, attachment, 0);
    if ((target == 0x8D40u || target == 0x8CA9u) && perf_is_color_attachment(attachment)) {
        perf_attach_tex_to_fbo(s, s->draw_fbo, attachment, 0u, tex, level, PERF_ATTACH_LAYER);
    }
    g_perf_real_fbo_tex_layer(target, attachment, tex, level, layer);
}

static void perf_hook_named_fbo_tex_layer(unsigned fbo, unsigned attachment, unsigned tex, int level, int layer) {
    PerfTlsState *s = &g_perf_tls;
    if (perf_is_color_attachment(attachment)) {
        perf_sync_context(s);
        if (s->pending_count > 0) perf_flush_all_pending(s);
        perf_attach_tex_to_fbo(s, fbo, attachment, 0u, tex, level, PERF_ATTACH_LAYER);
    } else {
        perf_sync_context(s);
        if (s->pending_count > 0) perf_flush_fbo_pending(s, fbo);
    }
    g_perf_real_named_fbo_tex_layer(fbo, attachment, tex, level, layer);
}

static void perf_hook_bind_image_tex(unsigned unit, unsigned tex, int level,
                                     unsigned char layered, int layer, unsigned access, unsigned fmt) {
    PerfTlsState *s = &g_perf_tls;
    perf_sync_context(s);
    if (s->pending_count > 0) perf_flush_all_pending(s);
    /* imageLoad/imageStore 之后无法逐帧追踪纹理内容；本 context 后续不再启用清屏跳过/延迟。 */
    s->image_bindings_seen = 1;
    perf_dirty_tex(tex);
    g_perf_real_bind_image_tex(unit, tex, level, layered, layer, access, fmt);
}

static void perf_hook_gen_mipmap(unsigned target) {
    perf_sync_context(&g_perf_tls);
    perf_dirty_bound_tex2d(target);
    int q = perf_gpu_begin(PERF_CAT_MIPMAP, g_perf_tls.cur_prog);
    g_perf_real_gen_mipmap(target);
    perf_gpu_end(q);
}

static void perf_hook_copy_tex_sub2d(unsigned target, int level, int xoff, int yoff,
                                     int x, int y, int w, int h) {
    perf_sync_context(&g_perf_tls);
    perf_dirty_bound_tex2d(target);
    if (g_perf_tls.pending_count > 0) perf_flush_all_pending(&g_perf_tls);
    int q = perf_gpu_begin(PERF_CAT_COPYTEX, g_perf_tls.cur_prog);
    g_perf_real_copy_tex_sub2d(target, level, xoff, yoff, x, y, w, h);
    perf_gpu_end(q);
}

static void perf_hook_copy_tex2d(unsigned target, int level, unsigned ifmt,
                                 int x, int y, int w, int h, int border) {
    perf_sync_context(&g_perf_tls);
    perf_dirty_bound_tex2d(target);
    if (g_perf_tls.pending_count > 0) perf_flush_all_pending(&g_perf_tls);
    g_perf_real_copy_tex2d(target, level, ifmt, x, y, w, h, border);
}

static void perf_hook_blit_fbo(int sx0, int sy0, int sx1, int sy1,
                               int dx0, int dy0, int dx1, int dy1,
                               unsigned mask, unsigned filter) {
    perf_sync_context(&g_perf_tls);
    if (g_perf_tls.pending_count > 0) perf_flush_all_pending(&g_perf_tls);
    if (mask & 0x4000u) {
        perf_dirty_fbo_targets(&g_perf_tls, g_perf_tls.draw_fbo, 1);
        g_perf_tls.fbo_drawn = 1;
    }
    int q = perf_gpu_begin(PERF_CAT_BLIT, g_perf_tls.cur_prog);
    g_perf_real_blit_fbo(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
    perf_gpu_end(q);
}

static void perf_hook_viewport(int x, int y, int w, int h) {
    g_perf_tls.vp_x = x;
    g_perf_tls.vp_y = y;
    g_perf_tls.vp_w = w;
    g_perf_tls.vp_h = h;
    g_perf_tls.vp_known = 1;
    g_perf_real_viewport(x, y, w, h);
}

static void perf_hook_read_pixels(int x, int y, int w, int h, unsigned fmt, unsigned type, void *data) {
    perf_sync_context(&g_perf_tls);
    if (g_perf_tls.pending_count > 0) perf_flush_all_pending(&g_perf_tls);
    g_perf_real_read_pixels(x, y, w, h, fmt, type, data);
}

static void perf_hook_get_tex_image(unsigned target, int level, unsigned fmt, unsigned type, void *pixels) {
    perf_sync_context(&g_perf_tls);
    if (g_perf_tls.pending_count > 0) perf_flush_all_pending(&g_perf_tls);
    g_perf_real_get_tex_image(target, level, fmt, type, pixels);
}

static void perf_invalidate_prog_samplers(unsigned prog) {
    if (prog > 0 && prog < PERF_MAX_PROGS) g_perf_tls.prog_sampler_valid[prog] = 0;
}

static void perf_hook_uniform1i(int loc, int v0) {
    perf_invalidate_prog_samplers(g_perf_tls.cur_prog);
    g_perf_real_uniform1i(loc, v0);
}

static void perf_hook_uniform1iv(int loc, int count, const int *val) {
    perf_invalidate_prog_samplers(g_perf_tls.cur_prog);
    g_perf_real_uniform1iv(loc, count, val);
}

static void perf_hook_prog_uniform1i(unsigned prog, int loc, int v0) {
    perf_invalidate_prog_samplers(prog);
    g_perf_real_prog_uniform1i(prog, loc, v0);
}

static void perf_hook_prog_uniform1iv(unsigned prog, int loc, int count, const int *val) {
    perf_invalidate_prog_samplers(prog);
    g_perf_real_prog_uniform1iv(prog, loc, count, val);
}

static void perf_hook_link_prog(unsigned prog) {
    perf_invalidate_prog_samplers(prog);
    g_perf_real_link_prog(prog);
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
    if (!strcmp(name, "glDeleteRenderbuffers") || !strcmp(name, "glDeleteRenderbuffersEXT")) {
        g_perf_real_delete_rbs = (PerfDeleteRbsFn)real;
        return (GlProc)perf_hook_delete_rbs;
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
    if (!strcmp(name, "glReadPixels")) {
        g_perf_real_read_pixels = (PerfReadPixelsFn)real;
        return (GlProc)perf_hook_read_pixels;
    }
    if (!strcmp(name, "glGetTexImage")) {
        g_perf_real_get_tex_image = (PerfGetTexImageFn)real;
        return (GlProc)perf_hook_get_tex_image;
    }
    if (g_perf_defer_clear) {
        if (!strcmp(name, "glLinkProgram")) {
            g_perf_real_link_prog = (PerfLinkProgFn)real;
            return (GlProc)perf_hook_link_prog;
        }
        /* 仅在 glUniform1i/iv/ProgramUniform1i/iv 修改 sampler location 时置脏，避免普通 int uniform 每帧反复重查 */
        if (!strcmp(name, "glUniform1i") || !strcmp(name, "glUniform1iARB")) {
            g_perf_real_uniform1i = (PerfUniform1iFn)real;
            return (GlProc)perf_hook_uniform1i;
        }
        if (!strcmp(name, "glUniform1iv") || !strcmp(name, "glUniform1ivARB")) {
            g_perf_real_uniform1iv = (PerfUniform1ivFn)real;
            return (GlProc)perf_hook_uniform1iv;
        }
        if (!strcmp(name, "glProgramUniform1i")) {
            g_perf_real_prog_uniform1i = (PerfProgUniform1iFn)real;
            return (GlProc)perf_hook_prog_uniform1i;
        }
        if (!strcmp(name, "glProgramUniform1iv")) {
            g_perf_real_prog_uniform1iv = (PerfProgUniform1ivFn)real;
            return (GlProc)perf_hook_prog_uniform1iv;
        }
    }
    if (g_perf_profile || g_perf_fbo0_inv) {
        if (!strcmp(name, "glViewport")) {
            g_perf_real_viewport = (PerfViewportFn)real;
            return (GlProc)perf_hook_viewport;
        }
    }
    return real;
}
#endif /* MEOW_GL_PERF_H */
