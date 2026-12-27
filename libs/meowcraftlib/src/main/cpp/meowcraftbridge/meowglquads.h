/* GLv4 / Mesa Zink 的 GL_QUADS 兼容绘制规避，供 meowglguard.c 内部使用。
 *
 * 适用范围由 ArkTS `RendererPolicy.isLegacyGlv4CompatVersion` 统一决定（当前 1.15.x / 1.16.x，
 * 固定管线 + compat profile）；本文件只消费布尔开关 `MEOW_GL_QUADS=1`，不解析 MC 版本号。
 * 1.14 及更早的 `ModelRenderer` display list 模型在 guard 之外，不在覆盖范围。
 *
 * 已知症状：legacy GLv4 compat 下原始 GL_QUADS 在目标设备上会错纹理/遮挡错且吞吐很低；
 * Sodium 0.2.0（1.16.5）的 Oneshot（glMultiDrawArrays）会出现山坡缺面，Multidraw
 * （glMultiDrawArraysIndirect）会触发 zink DEVICE LOST。均转换为 GL_TRIANGLES + 静态 GPU EBO。
 */
#ifndef MEOW_GL_QUADS_H
#define MEOW_GL_QUADS_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__OHOS__) && defined(__aarch64__)
enum { MEOW_QUADS_TARGET = 1 };
#else
enum { MEOW_QUADS_TARGET = 0 };
#endif

/* 不依赖桌面 GL 头。真实入口与 guard 其余函数共用 libGLv4 的解析路径。 */
typedef void (*QuadsDrawArrays)(unsigned, int, int);
typedef void (*QuadsMultiDrawArrays)(unsigned, const int *, const int *, int);
typedef void (*QuadsMultiDrawArraysIndirect)(unsigned, const void *, int, int);
typedef void (*QuadsMultiDrawElementsIndirect)(unsigned, unsigned, const void *, int, int);
/* 其他 draw 入口只用于“置 draw_dirty + 透传”，不做 QUADS 转换（1.15/1.16 常见 mod/OptiFine 覆盖）。 */
typedef void (*QuadsDrawElements)(unsigned, int, unsigned, const void *);
typedef void (*QuadsDrawElementsBaseVertex)(unsigned, int, unsigned, const void *, int);
typedef void (*QuadsDrawRangeElements)(unsigned, unsigned, unsigned, int, unsigned, const void *);
typedef void (*QuadsDrawRangeElementsBaseVertex)(unsigned, unsigned, unsigned, int, unsigned, const void *, int);
typedef void (*QuadsDrawArraysInstanced)(unsigned, int, int, int);
typedef void (*QuadsDrawElementsInstanced)(unsigned, int, unsigned, const void *, int);
typedef void (*QuadsDrawArraysIndirect)(unsigned, const void *);
typedef void (*QuadsDrawElementsIndirect)(unsigned, unsigned, const void *);
typedef void (*QuadsMultiDrawElements)(unsigned, const int *, unsigned, const void *const *, int);
typedef void (*QuadsMultiDrawElementsBaseVertex)(unsigned, const int *, unsigned, const void *const *, int, const int *);
typedef void (*QuadsBufferSubData)(unsigned, ptrdiff_t, ptrdiff_t, const void *);
typedef void (*QuadsBufferStorage)(unsigned, ptrdiff_t, const void *, unsigned);
typedef void (*QuadsNamedBufferData)(unsigned, ptrdiff_t, const void *, unsigned);
typedef void (*QuadsNamedBufferSubData)(unsigned, ptrdiff_t, ptrdiff_t, const void *);
typedef void (*QuadsCopyBufferSubData)(unsigned, unsigned, ptrdiff_t, ptrdiff_t, ptrdiff_t);
typedef void (*QuadsCopyNamedBufferSubData)(unsigned, unsigned, ptrdiff_t, ptrdiff_t, ptrdiff_t);
typedef void (*QuadsClearBufferData)(unsigned, unsigned, unsigned, unsigned, const void *);
typedef void (*QuadsClearBufferSubData)(unsigned, unsigned, ptrdiff_t, ptrdiff_t, unsigned, unsigned, const void *);
typedef void (*QuadsClearNamedBufferData)(unsigned, unsigned, unsigned, unsigned, const void *);
typedef void (*QuadsClearNamedBufferSubData)(unsigned, unsigned, ptrdiff_t, ptrdiff_t, unsigned, unsigned, const void *);
typedef void (*QuadsInvalidateBufferData)(unsigned);
typedef void (*QuadsInvalidateBufferSubData)(unsigned, ptrdiff_t, ptrdiff_t);
typedef void (*QuadsFlushMappedBufferRange)(unsigned, ptrdiff_t, ptrdiff_t);
typedef unsigned char (*QuadsUnmapBuffer)(unsigned);
typedef void (*QuadsBindBufferBase)(unsigned, unsigned, unsigned);
typedef void (*QuadsBindBufferRange)(unsigned, unsigned, unsigned, ptrdiff_t, ptrdiff_t);
typedef void *(*QuadsMapBuffer)(unsigned, unsigned);
typedef void *(*QuadsMapBufferRange)(unsigned, ptrdiff_t, ptrdiff_t, unsigned);
typedef void (*QuadsDrawRange)(unsigned, unsigned, unsigned, int, unsigned, const void *, int);
typedef void (*QuadsGetInteger)(unsigned, int *);
typedef const unsigned char *(*QuadsGetString)(unsigned);
typedef void (*QuadsGenBuffers)(int, unsigned *);
typedef void (*QuadsBindBuffer)(unsigned, unsigned);
typedef void (*QuadsBufferData)(unsigned, ptrdiff_t, const void *, unsigned);
typedef void (*QuadsGetBufferParam)(unsigned, unsigned, int *);
typedef unsigned char (*QuadsIsBuffer)(unsigned);
typedef void (*QuadsVoidFn)(void);
typedef void (*QuadsUIntFn)(unsigned);
typedef void (*QuadsUInt2Fn)(unsigned, unsigned);
typedef void (*QuadsDeleteFn)(int, const unsigned *);
typedef void (*QuadsCallListsFn)(int, unsigned, const void *);
typedef int (*QuadsRenderModeFn)(unsigned);

static QuadsDrawArrays quads_original;
static QuadsMultiDrawArrays quads_multi_original;
static QuadsMultiDrawArraysIndirect quads_mdi_original;
static QuadsMultiDrawElementsIndirect quads_mdei;
static QuadsDrawElements quads_real_draw_elements;
static QuadsDrawElementsBaseVertex quads_real_draw_elements_base_vertex;
static QuadsDrawRangeElements quads_real_draw_range_elements;
static QuadsDrawRangeElementsBaseVertex quads_real_draw_range_elements_base_vertex;
static QuadsDrawArraysInstanced quads_real_draw_arrays_instanced;
static QuadsDrawElementsInstanced quads_real_draw_elements_instanced;
static QuadsDrawArraysIndirect quads_real_draw_arrays_indirect;
static QuadsDrawElementsIndirect quads_real_draw_elements_indirect;
static QuadsMultiDrawElements quads_real_multi_draw_elements;
static QuadsMultiDrawElementsBaseVertex quads_real_multi_draw_elements_base_vertex;
static QuadsMultiDrawElementsIndirect quads_real_multi_draw_elements_indirect;
static QuadsUIntFn quads_real_begin;
static QuadsVoidFn quads_real_end;
static QuadsBufferSubData quads_real_buffer_sub_data;
static QuadsBufferStorage quads_real_buffer_storage;
static QuadsNamedBufferData quads_real_named_buffer_data;
static QuadsNamedBufferSubData quads_real_named_buffer_sub_data;
static QuadsNamedBufferData quads_real_named_buffer_storage;
static QuadsCopyBufferSubData quads_real_copy_buffer_sub_data;
static QuadsCopyNamedBufferSubData quads_real_copy_named_buffer_sub_data;
static QuadsBufferData quads_real_buffer_data_arb;
static QuadsBufferSubData quads_real_buffer_sub_data_arb;
static QuadsClearBufferData quads_real_clear_buffer_data;
static QuadsClearBufferSubData quads_real_clear_buffer_sub_data;
static QuadsClearNamedBufferData quads_real_clear_named_buffer_data;
static QuadsClearNamedBufferSubData quads_real_clear_named_buffer_sub_data;
static QuadsInvalidateBufferData quads_real_invalidate_buffer_data;
static QuadsInvalidateBufferSubData quads_real_invalidate_buffer_sub_data;
static QuadsFlushMappedBufferRange quads_real_flush_mapped_buffer_range;
static QuadsFlushMappedBufferRange quads_real_flush_mapped_named_buffer_range;
static QuadsFlushMappedBufferRange quads_real_flush_mapped_named_buffer_range_ext;
static QuadsUnmapBuffer quads_real_unmap_buffer;
static QuadsUnmapBuffer quads_real_unmap_buffer_arb;
static QuadsUnmapBuffer quads_real_unmap_named_buffer;
static QuadsUnmapBuffer quads_real_unmap_named_buffer_ext;
static QuadsBindBufferBase quads_real_bind_buffer_base;
static QuadsBindBufferRange quads_real_bind_buffer_range;
static QuadsBufferStorage quads_real_buffer_storage_ext;
static QuadsNamedBufferData quads_real_named_buffer_data_ext;
static QuadsNamedBufferSubData quads_real_named_buffer_sub_data_ext;
static QuadsNamedBufferData quads_real_named_buffer_storage_ext;
static QuadsMapBuffer quads_real_map_buffer;
static QuadsMapBuffer quads_real_map_buffer_arb;
static QuadsMapBufferRange quads_real_map_buffer_range;
static QuadsMapBuffer quads_real_map_named_buffer;
static QuadsMapBufferRange quads_real_map_named_buffer_range;
static QuadsMapBuffer quads_real_map_named_buffer_ext;
static QuadsMapBufferRange quads_real_map_named_buffer_range_ext;
static QuadsDrawRange quads_range;
static int quads_multi_logged;
static int quads_mdi_logged;

/* draw 追踪：guard 的贴图同步在 quads 启用（1.15/1.16 legacy compat）时采用
 * “draw 后首次上传前 flush 一次”的智能预刷（见 meowglguard.c）；draw 入口置脏，上传前取走。
 * 覆盖 1.15/1.16 vanilla + Sodium + OptiFine 的常见 draw 入口：glDrawArrays、multi/MDI、
 * glBegin/glEnd、glCallList(s) 以及 indexed/instanced/indirect 家族。极端 glRect/glEval/
 * glDrawPixels 等仍未覆盖（见 review M1）；1.15/1.16 jar 本身无 glDrawElements。
 * GL 调用在同一 context 线程串行执行，故普通 int 足够（与 guard 其它全局状态一致）。 */
static int quads_draw_dirty;
static _Thread_local int quads_in_begin = 0;
static _Thread_local int quads_compiling_list = 0;
static inline void quads_note_draw(void) {
    quads_draw_dirty = 1;
#ifdef MEOW_PERF_HOOKS
    /* glBegin/glEnd 之间禁止 glClearBufferfv/glBindFramebuffer/GL 查询；perf 必须在 Begin 前或 End 后做。 */
    if (!quads_in_begin && !quads_compiling_list) perf_note_draw_to_fbo();
#endif
}
static inline int quads_take_draw_dirty(void) {
    int dirty = quads_draw_dirty;
    quads_draw_dirty = 0;
    return dirty;
}
static inline int quads_active(void) { return quads_original != NULL; }

enum {
    QUADS_VAO_CACHE_SLOTS = 32
};

/* 追踪 GL_DRAW_INDIRECT_BUFFER 的 CPU 镜像（Sodium 0.2.0 / 1.16.5 每帧经 ARRAY_BUFFER 上传该缓冲）。 */
typedef struct {
    void *mdi_ctx;
    unsigned tracked_buf;
    unsigned cur_array_buf;
    unsigned cur_indirect_buf;
    unsigned cur_copy_write_buf;
    unsigned char *shadow;
    size_t shadow_cap;
    size_t shadow_size;
    unsigned char shadow_valid;
    unsigned elem_cmd_buf;
    unsigned char elem_cache_valid;
    size_t elem_cache_cmds;
    unsigned char *elem_cache_flags; /* bit0=有效, bit1=需u32索引, bit2=非空绘制 */
    size_t elem_cache_flags_cap;
    uint32_t *elem_cmds;
    size_t elem_cmds_cap;
} QuadsMdiState;
static _Thread_local QuadsMdiState quads_mdi;
/* 单次 glDrawArrays(GL_QUADS) 在 prog!=0 时默认不转换（保持 1.15/1.16 既有行为）；
 * MEOW_GL_QUADS_PROG=1 才启用（6 个索引三角形会改变 gl_VertexID/gl_BaseVertex 等语义）。 */
static int quads_allow_prog_draw = 0;
static int quads_stats_enabled = 0;
static unsigned long long quads_stat_draw_conv, quads_stat_draw_prog_conv, quads_stat_draw_orig;
static unsigned long long quads_stat_mdi_calls, quads_stat_mdi_draws, quads_stat_gl_queries;
static unsigned long long quads_stat_last_report_calls;
static QuadsGetInteger quads_get;
static QuadsGetString quads_string;
static QuadsGenBuffers quads_gen_buffers;
static QuadsBindBuffer quads_bind_buffer;
static QuadsBufferData quads_buffer_data;
static QuadsBufferSubData quads_buffer_sub_data;
static QuadsGetBufferParam quads_get_buffer_param;
static QuadsIsBuffer quads_is_buffer;
static QuadsDeleteFn quads_delete_buffers;

/* 仅拦截会改变 quads_select 所查 11 项状态的 GL 入口，置脏后透传真实函数。 */
static QuadsBindBuffer quads_real_bind_buffer_arb;
static QuadsUIntFn quads_real_bind_vao;
static QuadsUInt2Fn quads_real_vao_ebo;
static QuadsDeleteFn quads_real_delete_buffers;
static QuadsDeleteFn quads_real_delete_buffers_arb;
static QuadsDeleteFn quads_real_delete_vaos;
static QuadsUIntFn quads_real_use_program;
static QuadsUIntFn quads_real_use_program_arb;
static QuadsUIntFn quads_real_delete_program;
static QuadsUIntFn quads_real_delete_object_arb;
static QuadsUIntFn quads_real_bind_pipeline;
static QuadsDeleteFn quads_real_delete_pipelines;
static QuadsUInt2Fn quads_real_polygon_mode;
static QuadsUIntFn quads_real_enable;
static QuadsUIntFn quads_real_disable;
static QuadsUIntFn quads_real_provoking;
static QuadsUIntFn quads_real_provoking_ext;
static QuadsUInt2Fn quads_real_new_list;
static QuadsVoidFn quads_real_end_list;
static QuadsUIntFn quads_real_call_list;
static QuadsCallListsFn quads_real_call_lists;
static QuadsRenderModeFn quads_real_render_mode;
static QuadsUIntFn quads_real_begin_tf;
static QuadsVoidFn quads_real_end_tf;
static QuadsVoidFn quads_real_pause_tf;
static QuadsVoidFn quads_real_resume_tf;
static QuadsUInt2Fn quads_real_bind_tf;
static QuadsVoidFn quads_real_pop_attrib;
static QuadsVoidFn quads_real_pop_client_attrib;

enum {
    QUADS_MAX_VERTICES = 262144,
    /* 65532 顶点的最大索引为 65531（< 0xFFFF），避开任何固定重启值边界，且覆盖几乎全部区块绘制。 */
    QUADS_SHORT_MAX_VERTICES = 65532
};
/* 静态索引源表，未启用时不触页。构造期生成一次，之后进程期只读，用于回退与首次上传静态 EBO。 */
static unsigned quads_indices[2][QUADS_MAX_VERTICES / 4 * 6];
static uint16_t quads_indices_u16[2][QUADS_SHORT_MAX_VERTICES / 4 * 6];

/* 细粒度状态脏位：避免高频 glUseProgram / VAO 切换触发全量 10 次同步 glGetIntegerv 排空 glthread。 */
enum {
    QUADS_DIRTY_PROG    = 1u << 0,
    QUADS_DIRTY_EBO     = 1u << 1,
    QUADS_DIRTY_POLYGON = 1u << 2,
    QUADS_DIRTY_RESTART = 1u << 3,
    QUADS_DIRTY_PV      = 1u << 4,
    QUADS_DIRTY_LIST_RM = 1u << 5,
    QUADS_DIRTY_TF      = 1u << 6,
    QUADS_DIRTY_PIPE    = 1u << 7,
    QUADS_DIRTY_ALL     = 0xFFu
};

typedef struct {
    unsigned vao;
    unsigned ebo;
    unsigned char valid;
} QuadsVaoEboEntry;

/* 每线程缓存当前 EGLContext 的不可变能力、脏状态缓存与静态 GPU EBO。 */
typedef struct {
    void *ctx;
    unsigned char ctx_ok;
    unsigned char ctx_has_fixed_restart;
    unsigned char ctx_quads_follow_pv;
    unsigned char dirty_mask;
    unsigned char safe;
    unsigned char safe_prog;
    unsigned char pv_first;
    unsigned char prog_ok;
    unsigned char ebo_zero;
    unsigned char poly_ok;
    unsigned char restart_ok;
    unsigned char pv_ok;
    unsigned char list_rm_ok;
    unsigned char tf_ok;
    unsigned char pipe_ok;
    unsigned cur_prog;
    unsigned cur_vao;
    unsigned char cur_vao_known;
    QuadsVaoEboEntry vao_ebo[QUADS_VAO_CACHE_SLOTS];
    unsigned ebo16[2];
    unsigned ebo32[2];
    unsigned char ebo16_failed[2];
    unsigned char ebo32_failed[2];
} QuadsThreadCache;

static _Thread_local QuadsThreadCache quads_tls;

static void quads_mark_dirty_bits(unsigned bits) {
    quads_tls.dirty_mask = (unsigned char)(quads_tls.dirty_mask | (unsigned char)bits);
}

static void quads_mark_dirty(void) {
    quads_tls.dirty_mask = QUADS_DIRTY_ALL;
}

static void quads_vao_cache_clear(QuadsThreadCache *c) {
    memset(c->vao_ebo, 0, sizeof(c->vao_ebo));
    c->cur_vao_known = 0;
}

static void quads_vao_cache_set(QuadsThreadCache *c, unsigned vao, unsigned ebo) {
    unsigned slot = vao % QUADS_VAO_CACHE_SLOTS;
    c->vao_ebo[slot].vao = vao;
    c->vao_ebo[slot].ebo = ebo;
    c->vao_ebo[slot].valid = 1;
}

static int quads_vao_cache_get(const QuadsThreadCache *c, unsigned vao, unsigned *out_ebo) {
    unsigned slot = vao % QUADS_VAO_CACHE_SLOTS;
    if (c->vao_ebo[slot].valid && c->vao_ebo[slot].vao == vao) {
        *out_ebo = c->vao_ebo[slot].ebo;
        return 1;
    }
    return 0;
}

static void quads_vao_cache_invalidate_ebo(QuadsThreadCache *c, unsigned buf) {
    for (unsigned i = 0; i < QUADS_VAO_CACHE_SLOTS; ++i) {
        if (c->vao_ebo[i].valid && c->vao_ebo[i].ebo == buf) {
            /* 非当前 VAO 的 EBO 附着不会被 GL 的 glDeleteBuffers 解除；只能用“未知”而不是 0。 */
            c->vao_ebo[i].valid = 0;
        }
    }
}

static void quads_maybe_log_stats(void) {
    if (!quads_stats_enabled) return;
    unsigned long long total = quads_stat_draw_conv + quads_stat_draw_orig + quads_stat_mdi_calls;
    if (total - quads_stat_last_report_calls < 4000ull) return;
    quads_stat_last_report_calls = total;
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: quads stats draw_conv=%{public}llu (prog=%{public}llu) draw_orig=%{public}llu mdi=%{public}llu (draws=%{public}llu) gl_queries=%{public}llu",
                 quads_stat_draw_conv, quads_stat_draw_prog_conv, quads_stat_draw_orig,
                 quads_stat_mdi_calls, quads_stat_mdi_draws, quads_stat_gl_queries);
}

static void quads_reset_mdi_gl_state(void) {
    quads_mdi.mdi_ctx = 0;
    quads_mdi.tracked_buf = 0;
    quads_mdi.cur_array_buf = 0;
    quads_mdi.cur_indirect_buf = 0;
    quads_mdi.cur_copy_write_buf = 0;
    quads_mdi.shadow_size = 0;
    quads_mdi.shadow_valid = 0;
    quads_mdi.elem_cmd_buf = 0;
    quads_mdi.elem_cache_valid = 0;
    quads_mdi.elem_cache_cmds = 0;
}

static void quads_drop_deleted_ebos(int n, const unsigned *ids) {
    if (n <= 0 || !ids) return;
    for (int i = 0; i < n; ++i) {
        unsigned id = ids[i];
        if (!id) continue;
        for (int pv = 0; pv < 2; ++pv) {
            if (quads_tls.ebo16[pv] == id) quads_tls.ebo16[pv] = 0;
            if (quads_tls.ebo32[pv] == id) quads_tls.ebo32[pv] = 0;
        }
        quads_vao_cache_invalidate_ebo(&quads_tls, id);
        if (quads_mdi.tracked_buf == id) {
            quads_mdi.tracked_buf = 0;
            quads_mdi.shadow_size = 0;
            quads_mdi.shadow_valid = 0;
            quads_mdi.elem_cache_valid = 0;
        }
        if (quads_mdi.cur_array_buf == id) quads_mdi.cur_array_buf = 0;
        if (quads_mdi.cur_indirect_buf == id) quads_mdi.cur_indirect_buf = 0;
        if (quads_mdi.cur_copy_write_buf == id) quads_mdi.cur_copy_write_buf = 0;
        if (quads_mdi.elem_cmd_buf == id) {
            quads_mdi.elem_cmd_buf = 0;
            quads_mdi.elem_cache_valid = 0;
        }
    }
}

static void *quads_current_context(void) {
#ifdef MEOW_QUADS_CURRENT_CTX
    return MEOW_QUADS_CURRENT_CTX();
#else
    return NULL;
#endif
}

/* 镜像缓存只对创建它的 context 有效；别的 context 上的状态调用不得改本 context 的缓存。 */
static int quads_cache_context_ok(QuadsThreadCache *c) {
    if (c->ctx == NULL) return 0;
    return quads_current_context() == c->ctx;
}

/* 影子缓冲/跟踪状态按 EGLContext 隔离：某次 hook 发现当前 context 变了就先清空旧状态，
 * 这样新 context 里先 bind/upload 再首次 MDI 时，不会在 MDI 调用点刚建立的状态又被清掉。 */
static void *quads_mdi_note_context(void) {
    void *ctx = quads_current_context();
    if (ctx != NULL && quads_mdi.mdi_ctx != ctx) {
        quads_reset_mdi_gl_state();
        quads_mdi.mdi_ctx = ctx;
    }
    return ctx;
}

/* 仅用于单值查询；未写回时不得把未知状态当作 0。 */
static int quads_integer(unsigned name) {
    int value = -1;
    if (quads_stats_enabled) ++quads_stat_gl_queries;
    quads_get(name, &value);
    return value;
}

static int quads_probe_context(unsigned char *has_fixed_restart, unsigned char *quads_follow_pv) {
    const unsigned char *v = quads_string(0x1F02); /* GL_VERSION */
    if (!v || v[0] != '4' || v[1] != '.' || v[2] < '2' || v[2] > '6' ||
        (v[3] && v[3] != ' ' && v[3] != '.') || quads_integer(0x9126) != 2) { /* CONTEXT_PROFILE_MASK */
        return 0;
    }
    *has_fixed_restart = (unsigned char)(v[2] >= '3');
    *quads_follow_pv = (unsigned char)(quads_integer(0x8E4C) == 1); /* QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION */
    return 1;
}

static int quads_probe_mutable_ex(unsigned char has_fixed_restart, unsigned char quads_follow_pv,
                                  int *out_prog, int *out_pv_first) {
    int prog = quads_integer(0x8B8D); /* CURRENT_PROGRAM */
    if (out_prog) *out_prog = prog;
    if (quads_integer(0x0B33) != 0 ||      /* LIST_INDEX */
        quads_integer(0x0C40) != 0x1C00 || /* RENDER_MODE != RENDER */
        quads_integer(0x8E24) != 0 ||      /* TRANSFORM_FEEDBACK_ACTIVE */
        quads_integer(0x825A) != 0) {      /* PROGRAM_PIPELINE_BINDING */
        return 0;
    }
    int polygon[2] = {-1, -1};
    if (quads_stats_enabled) ++quads_stat_gl_queries;
    quads_get(0x0B40, polygon); /* POLYGON_MODE 同时写入正反面 */
    if (polygon[0] != 0x1B02 || polygon[1] != 0x1B02 || quads_integer(0x0B41) != 0) {
        return 0; /* 只处理 FILL，排除 POLYGON_SMOOTH 引入的对角线 */
    }
    /* 4.2 不查询 4.3 才进入核心的 FIXED_INDEX。 */
    if (quads_integer(0x8F9D) != 0 || (has_fixed_restart && quads_integer(0x8D69) != 0)) {
        return 0;
    }
    int pv = quads_integer(0x8E4F); /* PROVOKING_VERTEX */
    if ((pv != 0x8E4E && pv != 0x8E4D) ||
        (pv == 0x8E4D && !quads_follow_pv)) {
        return 0;
    }
    /* 这是提交前最后一条 GL 查询。EBO 属于当前 VAO，绑定非零时不得篡改或传客户端地址。 */
    if (quads_integer(0x8895) != 0) return 0; /* ELEMENT_ARRAY_BUFFER_BINDING */
    *out_pv_first = (pv == 0x8E4D);
    return 1;
}

static void quads_recompute_safe(QuadsThreadCache *c) {
    unsigned char ok_prog = (unsigned char)(c->list_rm_ok && c->tf_ok && c->pipe_ok &&
                                            c->poly_ok && c->restart_ok && c->pv_ok && c->ebo_zero);
    c->safe_prog = ok_prog;
    c->safe = (unsigned char)(ok_prog && c->prog_ok && c->cur_prog == 0);
}

/* 按脏位增量同步上下文可变状态：仅重查真正变脏的桶，消除高频 glUseProgram/VAO 的同步排空。 */
static int quads_sync_ctx_cache(void *ctx, int need_prog_zero) {
    QuadsThreadCache *c = &quads_tls;
    if (c->ctx != ctx) {
        memset(c, 0, sizeof(*c));
        c->ctx = ctx;
        c->ctx_ok = (unsigned char)quads_probe_context(&c->ctx_has_fixed_restart,
                                                       &c->ctx_quads_follow_pv);
        c->dirty_mask = QUADS_DIRTY_ALL;
    }
    if (!c->ctx_ok) return 0;
    unsigned mask = c->dirty_mask;
    if (mask != 0) {
        if (mask & QUADS_DIRTY_PROG) {
            int prog = quads_integer(0x8B8D);
            c->prog_ok = (unsigned char)(prog >= 0);
            c->cur_prog = prog >= 0 ? (unsigned)prog : 0u;
        }
        if (mask & QUADS_DIRTY_LIST_RM) {
            c->list_rm_ok = (unsigned char)(quads_integer(0x0B33) == 0 &&
                                            quads_integer(0x0C40) == 0x1C00);
        }
        if (mask & QUADS_DIRTY_TF) {
            c->tf_ok = (unsigned char)(quads_integer(0x8E24) == 0);
        }
        if (mask & QUADS_DIRTY_PIPE) {
            c->pipe_ok = (unsigned char)(quads_integer(0x825A) == 0);
        }
        if (mask & QUADS_DIRTY_POLYGON) {
            int polygon[2] = {-1, -1};
            if (quads_stats_enabled) ++quads_stat_gl_queries;
            quads_get(0x0B40, polygon);
            c->poly_ok = (unsigned char)(polygon[0] == 0x1B02 && polygon[1] == 0x1B02 &&
                                         quads_integer(0x0B41) == 0);
        }
        if (mask & QUADS_DIRTY_RESTART) {
            c->restart_ok = (unsigned char)(quads_integer(0x8F9D) == 0 &&
                                            (!c->ctx_has_fixed_restart || quads_integer(0x8D69) == 0));
        }
        if (mask & QUADS_DIRTY_PV) {
            int pv = quads_integer(0x8E4F);
            c->pv_ok = (unsigned char)((pv == 0x8E4E) || (pv == 0x8E4D && c->ctx_quads_follow_pv));
            c->pv_first = (unsigned char)(pv == 0x8E4D);
        }
        if (mask & QUADS_DIRTY_EBO) {
            int ebo = quads_integer(0x8895);
            c->ebo_zero = (unsigned char)(ebo == 0);
            if (ebo >= 0 && c->cur_vao_known) {
                quads_vao_cache_set(c, c->cur_vao, (unsigned)ebo);
            }
        }
        c->dirty_mask = 0;
        quads_recompute_safe(c);
    }
    return need_prog_zero ? (int)c->safe : (int)c->safe_prog;
}

/* 返回 -1 表示回退原 glDrawArrays；返回 0/1 表示激发顶点模式（0=LAST, 1=FIRST）。 */
static int quads_select_mode(int first, int count, void **out_ctx) {
    if (first < 0 || count <= 0 || count > QUADS_MAX_VERTICES || (count & 3) ||
        first > INT_MAX - (count - 1)) {
        return -1;
    }
    void *ctx = quads_current_context();
    if (out_ctx) *out_ctx = ctx;
    if (!ctx) {
        /* 无法识别当前上下文（如宿主桩测试或未加载 EGL）时不启用跨调用缓存，逐次真实查询。 */
        const unsigned char *v = quads_string(0x1F02); /* GL_VERSION */
        if (!v || v[0] != '4' || v[1] != '.' || v[2] < '2' || v[2] > '6' ||
            (v[3] && v[3] != ' ' && v[3] != '.') || quads_integer(0x9126) != 2) {
            return -1;
        }
        if (quads_integer(0x0B33) != 0 ||
            quads_integer(0x0C40) != 0x1C00 ||
            quads_integer(0x8E24) != 0 ||
            (!quads_allow_prog_draw && quads_integer(0x8B8D) != 0) ||
            quads_integer(0x825A) != 0) {
            return -1;
        }
        int polygon[2] = {-1, -1};
        quads_get(0x0B40, polygon);
        if (polygon[0] != 0x1B02 || polygon[1] != 0x1B02 || quads_integer(0x0B41) != 0) {
            return -1;
        }
        if (quads_integer(0x8F9D) != 0 || (v[2] >= '3' && quads_integer(0x8D69) != 0)) {
            return -1;
        }
        int pv = quads_integer(0x8E4F);
        if ((pv != 0x8E4E && pv != 0x8E4D) ||
            (pv == 0x8E4D && quads_integer(0x8E4C) != 1)) {
            return -1;
        }
        if (quads_integer(0x8895) != 0) return -1;
        return pv == 0x8E4D;
    }

    int ok = quads_sync_ctx_cache(ctx, !quads_allow_prog_draw);
    return ok ? (int)quads_tls.pv_first : -1;
}

static unsigned quads_ensure_ebo(QuadsThreadCache *c, int pv_first, int use_short) {
    if (!quads_gen_buffers || !quads_bind_buffer || !quads_buffer_data ||
        !quads_get_buffer_param || !quads_is_buffer) {
        return 0;
    }
    unsigned *slot = use_short ? &c->ebo16[pv_first] : &c->ebo32[pv_first];
    unsigned char *failed = use_short ? &c->ebo16_failed[pv_first] : &c->ebo32_failed[pv_first];
    if (*slot) return *slot;
    if (*failed) return 0;

    unsigned id = 0;
    quads_gen_buffers(1, &id);
    if (!id) {
        *failed = 1;
        return 0;
    }
    const void *src = use_short ? (const void *)quads_indices_u16[pv_first]
                                : (const void *)quads_indices[pv_first];
    ptrdiff_t bytes = use_short ? (ptrdiff_t)sizeof(quads_indices_u16[0])
                                : (ptrdiff_t)sizeof(quads_indices[0]);
    /* 调用点已确保当前 VAO 的 ELEMENT_ARRAY_BUFFER 绑定为 0，上传后立即解绑还原为 0。 */
    quads_bind_buffer(0x8893, id);
    quads_buffer_data(0x8893, bytes, src, 0x88E4); /* GL_STATIC_DRAW */
    int actual = 0;
    quads_get_buffer_param(0x8893, 0x8764, &actual); /* GL_BUFFER_SIZE */
    quads_bind_buffer(0x8893, 0);
    if (!quads_is_buffer(id) || (ptrdiff_t)actual != bytes) {
        if (quads_delete_buffers) {
            unsigned dead = id;
            quads_delete_buffers(1, &dead);
        }
        *failed = 1;
        return 0;
    }
    *slot = id;
    return id;
}

/* 拿不到 EGLContext（无法挂每线程缓存）时的 MDI 临时静态 EBO：每次创建、绘制后删除。
 * 只在上下文探测失败/未接 EGL 时使用，避免 MDI 因拿不到 ctx 直接回退原始 GL_QUADS 调用。 */
static unsigned quads_ensure_temp_ebo(int pv_first, int use_short) {
    if (!quads_gen_buffers || !quads_bind_buffer || !quads_buffer_data ||
        !quads_get_buffer_param || !quads_is_buffer || !quads_delete_buffers) {
        return 0;
    }
    unsigned id = 0;
    quads_gen_buffers(1, &id);
    if (!id) return 0;
    const void *src = use_short ? (const void *)quads_indices_u16[pv_first]
                                : (const void *)quads_indices[pv_first];
    ptrdiff_t bytes = use_short ? (ptrdiff_t)sizeof(quads_indices_u16[0])
                                : (ptrdiff_t)sizeof(quads_indices[0]);
    quads_bind_buffer(0x8893, id);
    quads_buffer_data(0x8893, bytes, src, 0x88E4);
    int actual = 0;
    quads_get_buffer_param(0x8893, 0x8764, &actual);
    quads_bind_buffer(0x8893, 0);
    if (!quads_is_buffer(id) || (ptrdiff_t)actual != bytes) {
        unsigned dead = id;
        quads_delete_buffers(1, &dead);
        return 0;
    }
    return id;
}

static void quads_draw(unsigned mode, int first, int count) {
    /* fbo_drawn 由 perf_note_draw_to_fbo 记录；这里有资格决定“本帧首个全屏 draw”的
     * only-glDrawArrays 入口必须在校验前检查，故先做 before 检查，再登记已绘制。 */
#ifdef MEOW_PERF_HOOKS
    perf_before_fullscreen_draw(mode, first, count);
#endif
    quads_note_draw();
    void *ctx = NULL;
    int pv_first = mode == 7 ? quads_select_mode(first, count, &ctx) : -1;
    if (pv_first < 0) {
        if (quads_stats_enabled && mode == 7) {
            ++quads_stat_draw_orig;
            quads_maybe_log_stats();
        }
#ifdef MEOW_PERF_HOOKS
        int pq = perf_gpu_begin_ex((mode == 5u && first == 0 && count == 4) ||
                                   (mode == 4u && first == 0 && (count == 3 || count == 6))
                                   ? PERF_CAT_FS_STRIP : PERF_CAT_OTHER_DRAW,
                                   quads_tls.cur_prog, count);
#endif
        quads_original(mode, first, count);
#ifdef MEOW_PERF_HOOKS
        perf_gpu_end(pq);
#endif
        return;
    }
    if (quads_stats_enabled) {
        ++quads_stat_draw_conv;
        if (ctx && quads_tls.cur_prog != 0) ++quads_stat_draw_prog_conv;
        quads_maybe_log_stats();
    }
    int use_short = count <= QUADS_SHORT_MAX_VERTICES;
    unsigned index_type = use_short ? 0x1403u : 0x1405u; /* GL_UNSIGNED_SHORT / GL_UNSIGNED_INT */
    int index_count = count / 4 * 6;
#ifdef MEOW_PERF_HOOKS
    int pq = perf_gpu_begin_ex(PERF_CAT_QUADS, quads_tls.cur_prog, count);
#endif
    if (ctx) {
        unsigned ebo = quads_ensure_ebo(&quads_tls, pv_first, use_short);
        if (ebo) {
            /* 静态 GPU EBO：避免每绘制向 Mesa/Zink 拷贝客户端索引并频繁分配/回收临时上传缓冲。 */
            quads_bind_buffer(0x8893, ebo);
            quads_range(4, 0, (unsigned)count - 1, index_count, index_type, (const void *)0, first);
            quads_bind_buffer(0x8893, 0);
#ifdef MEOW_PERF_HOOKS
            perf_gpu_end(pq);
#endif
            return;
        }
    }
    const void *indices = use_short ? (const void *)quads_indices_u16[pv_first]
                                    : (const void *)quads_indices[pv_first];
    /* 回退到进程期只读客户端索引表；first 只作为 baseVertex，不参与索引表寻址。 */
    quads_range(4, 0, (unsigned)count - 1, index_count, index_type, indices, first);
#ifdef MEOW_PERF_HOOKS
    perf_gpu_end(pq);
#endif
}

static unsigned quads_mdi_target_buf(unsigned target) {
    if (target == 0x8F3F) return quads_mdi.cur_indirect_buf;
    if (target == 0x8892) return quads_mdi.cur_array_buf;
    if (target == 0x8F37) return quads_mdi.cur_copy_write_buf;
    return 0;
}

static void quads_mdi_invalidate_target(unsigned target) {
    quads_mdi_note_context();
    unsigned buf = quads_mdi_target_buf(target);
    if (buf && buf == quads_mdi.tracked_buf) {
        quads_mdi.shadow_valid = 0;
        quads_mdi.elem_cache_valid = 0;
    }
}

static void quads_mdi_invalidate_buf(unsigned buf) {
    quads_mdi_note_context();
    if (buf && buf == quads_mdi.tracked_buf) {
        quads_mdi.shadow_valid = 0;
        quads_mdi.elem_cache_valid = 0;
    }
}

static void quads_mdi_shadow_data(unsigned target, ptrdiff_t size, const void *data) {
    quads_mdi_note_context();
    unsigned buf = quads_mdi_target_buf(target);
    if (!buf || buf != quads_mdi.tracked_buf) return;
    if (target != 0x8F3F && target != 0x8892) {
        quads_mdi.shadow_valid = 0;
        quads_mdi.elem_cache_valid = 0;
        return;
    }
    if (size < 0) return;
    if (!data || size == 0) {
        quads_mdi.shadow_size = (size_t)size;
        quads_mdi.shadow_valid = 0;
        quads_mdi.elem_cache_valid = 0;
        return;
    }
    if ((size_t)size > quads_mdi.shadow_cap) {
        size_t new_cap = (size_t)size;
        if (new_cap < 4096) new_cap = 4096;
        unsigned char *nb = (unsigned char *)realloc(quads_mdi.shadow, new_cap);
        if (!nb) {
            quads_mdi.shadow_valid = 0;
            return;
        }
        quads_mdi.shadow = nb;
        quads_mdi.shadow_cap = new_cap;
    }
    memcpy(quads_mdi.shadow, data, (size_t)size);
    quads_mdi.shadow_size = (size_t)size;
    quads_mdi.shadow_valid = 1;
    quads_mdi.elem_cache_valid = 0;
}

static void quads_mdi_shadow_subdata(unsigned target, ptrdiff_t offset, ptrdiff_t size,
                                     const void *data) {
    quads_mdi_note_context();
    unsigned buf = quads_mdi_target_buf(target);
    if (!buf || buf != quads_mdi.tracked_buf) return;
    if ((target != 0x8F3F && target != 0x8892) ||
        !quads_mdi.shadow_valid || !data || offset < 0 || size < 0 ||
        (size_t)offset > quads_mdi.shadow_size ||
        (size_t)size > quads_mdi.shadow_size - (size_t)offset) {
        quads_mdi.shadow_valid = 0;
        return;
    }
    memcpy(quads_mdi.shadow + (size_t)offset, data, (size_t)size);
    quads_mdi.elem_cache_valid = 0;
}

static void quads_hook_buffer_data(unsigned target, ptrdiff_t size, const void *data,
                                   unsigned usage) {
    quads_mdi_shadow_data(target, size, data);
    quads_buffer_data(target, size, data, usage);
}

static void quads_hook_buffer_sub_data(unsigned target, ptrdiff_t offset, ptrdiff_t size,
                                       const void *data) {
    quads_mdi_shadow_subdata(target, offset, size, data);
    quads_real_buffer_sub_data(target, offset, size, data);
}

static void quads_hook_buffer_data_arb(unsigned target, ptrdiff_t size, const void *data,
                                       unsigned usage) {
    quads_mdi_shadow_data(target, size, data);
    quads_real_buffer_data_arb(target, size, data, usage);
}

static void quads_hook_buffer_sub_data_arb(unsigned target, ptrdiff_t offset, ptrdiff_t size,
                                           const void *data) {
    quads_mdi_shadow_subdata(target, offset, size, data);
    quads_real_buffer_sub_data_arb(target, offset, size, data);
}

static void quads_hook_buffer_storage(unsigned target, ptrdiff_t size, const void *data,
                                      unsigned flags) {
    quads_mdi_invalidate_target(target);
    quads_real_buffer_storage(target, size, data, flags);
}

static void quads_hook_named_buffer_data(unsigned buffer, ptrdiff_t size, const void *data,
                                         unsigned usage) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_named_buffer_data(buffer, size, data, usage);
}

static void quads_hook_named_buffer_sub_data(unsigned buffer, ptrdiff_t offset, ptrdiff_t size,
                                             const void *data) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_named_buffer_sub_data(buffer, offset, size, data);
}

static void quads_hook_named_buffer_storage(unsigned buffer, ptrdiff_t size, const void *data,
                                            unsigned flags) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_named_buffer_storage(buffer, size, data, flags);
}

static void quads_hook_copy_buffer_sub_data(unsigned read_target, unsigned write_target,
                                            ptrdiff_t read_off, ptrdiff_t write_off,
                                            ptrdiff_t size) {
    quads_mdi_invalidate_target(write_target);
    quads_real_copy_buffer_sub_data(read_target, write_target, read_off, write_off, size);
}

static void quads_hook_copy_named_buffer_sub_data(unsigned read_buffer, unsigned write_buffer,
                                                  ptrdiff_t read_off, ptrdiff_t write_off,
                                                  ptrdiff_t size) {
    quads_mdi_invalidate_buf(write_buffer);
    quads_real_copy_named_buffer_sub_data(read_buffer, write_buffer, read_off, write_off, size);
}

static void quads_hook_clear_buffer_data(unsigned target, unsigned internalformat,
                                         unsigned format, unsigned type, const void *data) {
    quads_mdi_invalidate_target(target);
    quads_real_clear_buffer_data(target, internalformat, format, type, data);
}

static void quads_hook_clear_buffer_sub_data(unsigned target, unsigned internalformat,
                                             ptrdiff_t offset, ptrdiff_t size,
                                             unsigned format, unsigned type, const void *data) {
    quads_mdi_invalidate_target(target);
    quads_real_clear_buffer_sub_data(target, internalformat, offset, size, format, type, data);
}

static void quads_hook_clear_named_buffer_data(unsigned buffer, unsigned internalformat,
                                               unsigned format, unsigned type, const void *data) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_clear_named_buffer_data(buffer, internalformat, format, type, data);
}

static void quads_hook_clear_named_buffer_sub_data(unsigned buffer, unsigned internalformat,
                                                   ptrdiff_t offset, ptrdiff_t size,
                                                   unsigned format, unsigned type,
                                                   const void *data) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_clear_named_buffer_sub_data(buffer, internalformat, offset, size, format, type, data);
}

static void quads_hook_invalidate_buffer_data(unsigned buffer) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_invalidate_buffer_data(buffer);
}

static void quads_hook_invalidate_buffer_sub_data(unsigned buffer, ptrdiff_t offset,
                                                  ptrdiff_t length) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_invalidate_buffer_sub_data(buffer, offset, length);
}

static void quads_hook_flush_mapped_buffer_range(unsigned target, ptrdiff_t offset,
                                                 ptrdiff_t length) {
    quads_mdi_invalidate_target(target);
    quads_real_flush_mapped_buffer_range(target, offset, length);
}

static void quads_hook_flush_mapped_named_buffer_range(unsigned buffer, ptrdiff_t offset,
                                                       ptrdiff_t length) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_flush_mapped_named_buffer_range(buffer, offset, length);
}

static void quads_hook_flush_mapped_named_buffer_range_ext(unsigned buffer, ptrdiff_t offset,
                                                           ptrdiff_t length) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_flush_mapped_named_buffer_range_ext(buffer, offset, length);
}

static unsigned char quads_hook_unmap_buffer(unsigned target) {
    quads_mdi_invalidate_target(target);
    return quads_real_unmap_buffer(target);
}

static unsigned char quads_hook_unmap_buffer_arb(unsigned target) {
    quads_mdi_invalidate_target(target);
    return quads_real_unmap_buffer_arb(target);
}

static unsigned char quads_hook_unmap_named_buffer(unsigned buffer) {
    quads_mdi_invalidate_buf(buffer);
    return quads_real_unmap_named_buffer(buffer);
}

static unsigned char quads_hook_unmap_named_buffer_ext(unsigned buffer) {
    quads_mdi_invalidate_buf(buffer);
    return quads_real_unmap_named_buffer_ext(buffer);
}

static int quads_is_writable_buffer_target(unsigned target) {
    return target == 0x90D2 || /* GL_SHADER_STORAGE_BUFFER */
           target == 0x8C8E || /* GL_TRANSFORM_FEEDBACK_BUFFER */
           target == 0x92C0;   /* GL_ATOMIC_COUNTER_BUFFER */
}

static void quads_hook_bind_buffer_base(unsigned target, unsigned index, unsigned buffer) {
    if (quads_is_writable_buffer_target(target)) quads_mdi_invalidate_buf(buffer);
    quads_real_bind_buffer_base(target, index, buffer);
}

static void quads_hook_bind_buffer_range(unsigned target, unsigned index, unsigned buffer,
                                         ptrdiff_t offset, ptrdiff_t size) {
    if (quads_is_writable_buffer_target(target)) quads_mdi_invalidate_buf(buffer);
    quads_real_bind_buffer_range(target, index, buffer, offset, size);
}

static void quads_hook_buffer_storage_ext(unsigned target, ptrdiff_t size, const void *data,
                                          unsigned flags) {
    quads_mdi_invalidate_target(target);
    quads_real_buffer_storage_ext(target, size, data, flags);
}

static void quads_hook_named_buffer_data_ext(unsigned buffer, ptrdiff_t size, const void *data,
                                             unsigned usage) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_named_buffer_data_ext(buffer, size, data, usage);
}

static void quads_hook_named_buffer_sub_data_ext(unsigned buffer, ptrdiff_t offset, ptrdiff_t size,
                                                 const void *data) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_named_buffer_sub_data_ext(buffer, offset, size, data);
}

static void quads_hook_named_buffer_storage_ext(unsigned buffer, ptrdiff_t size, const void *data,
                                                unsigned flags) {
    quads_mdi_invalidate_buf(buffer);
    quads_real_named_buffer_storage_ext(buffer, size, data, flags);
}

static void *quads_hook_map_buffer(unsigned target, unsigned access) {
    quads_mdi_invalidate_target(target);
    return quads_real_map_buffer(target, access);
}

static void *quads_hook_map_buffer_arb(unsigned target, unsigned access) {
    quads_mdi_invalidate_target(target);
    return quads_real_map_buffer_arb(target, access);
}

static void *quads_hook_map_buffer_range(unsigned target, ptrdiff_t offset, ptrdiff_t length,
                                         unsigned access) {
    quads_mdi_invalidate_target(target);
    return quads_real_map_buffer_range(target, offset, length, access);
}

static void *quads_hook_map_named_buffer(unsigned buffer, unsigned access) {
    quads_mdi_invalidate_buf(buffer);
    return quads_real_map_named_buffer(buffer, access);
}

static void *quads_hook_map_named_buffer_range(unsigned buffer, ptrdiff_t offset,
                                               ptrdiff_t length, unsigned access) {
    quads_mdi_invalidate_buf(buffer);
    return quads_real_map_named_buffer_range(buffer, offset, length, access);
}

static void *quads_hook_map_named_buffer_ext(unsigned buffer, unsigned access) {
    quads_mdi_invalidate_buf(buffer);
    return quads_real_map_named_buffer_ext(buffer, access);
}

static void *quads_hook_map_named_buffer_range_ext(unsigned buffer, ptrdiff_t offset,
                                                   ptrdiff_t length, unsigned access) {
    quads_mdi_invalidate_buf(buffer);
    return quads_real_map_named_buffer_range_ext(buffer, offset, length, access);
}

static int quads_mdi_fallback_logged;

static void quads_mdi_fallback(unsigned mode, const void *indirect, int drawcount, int stride,
                               const char *reason) {
    if (!quads_mdi_fallback_logged) {
        quads_mdi_fallback_logged = 1;
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "guard: multiDrawArraysIndirect(QUADS) fallback to original (%{public}s) dc=%{public}d",
                     reason, drawcount);
    }
    if (quads_mdi_original)
        quads_mdi_original(mode, indirect, drawcount, stride);
}

static void quads_multi_draw_arrays_indirect(unsigned mode, const void *indirect,
                                             int drawcount, int stride) {
    if (!quads_mdi_original) return;
    quads_note_draw();
    if (mode != 7 || drawcount <= 0 || !quads_mdei || !quads_gen_buffers ||
        !quads_bind_buffer || !quads_buffer_data) {
        quads_mdi_fallback(mode, indirect, drawcount, stride, "unsupported");
        return;
    }
    /* 先按当前 EGLContext 校正影子状态：换上下文后若新上下文里已先 bind/upload，
     * 这里的 note 不会清掉它；只有旧状态跨上下文残留时才会清空并回退。 */
    void *ctx = quads_mdi_note_context();
    if (!quads_mdi.tracked_buf || quads_mdi.cur_indirect_buf != quads_mdi.tracked_buf ||
        !quads_mdi.shadow_valid) {
        quads_mdi_fallback(mode, indirect, drawcount, stride, "no-shadow");
        return;
    }
    size_t step = stride == 0 ? 16u : (size_t)stride;
    size_t off = (size_t)(uintptr_t)indirect;
    if (stride < 0 || step < 16u || (size_t)drawcount > (SIZE_MAX - 16u) / step) {
        quads_mdi_fallback(mode, indirect, drawcount, stride, "stride");
        return;
    }
    size_t need = (size_t)(drawcount - 1) * step + 16u;
    if (off > quads_mdi.shadow_size || need > quads_mdi.shadow_size - off) {
        quads_mdi_fallback(mode, indirect, drawcount, stride, "range");
        return;
    }
    /* 快路径（Sodium 0.2.0 常规形态）：step==16 且偏移 16B 对齐且有 ctx 时，整块 shadow 一次
     * 转换并通过单次 glBufferData(GL_STREAM_DRAW) 上传到 elem_cmd_buf，同帧后续几十次 MDI 直接
     * 按偏移复用该 GPU 缓冲，彻底消除每次 MDI 的 glBufferData 分配与 glBufferSubData stall。 */
    int use_whole_cache = (ctx != NULL && step == 16u && (off & 15u) == 0u &&
                           quads_mdi.shadow_size >= 16u &&
                           quads_mdi.shadow_size <= 4u * 1024u * 1024u);
    uint32_t max_count = 0;
    int any_nonzero = 0;
    int need_u32 = 0;
    size_t dst_count = (size_t)drawcount;
    if (use_whole_cache) {
        size_t total_cmds = quads_mdi.shadow_size / 16u;
        if (!quads_mdi.elem_cache_valid) {
            if (total_cmds > quads_mdi.elem_cmds_cap) {
                size_t new_cap = total_cmds < 256u ? 256u : total_cmds * 2u;
                uint32_t *nb = (uint32_t *)realloc(quads_mdi.elem_cmds, new_cap * 5u * sizeof(uint32_t));
                if (!nb) {
                    use_whole_cache = 0;
                } else {
                    quads_mdi.elem_cmds = nb;
                    quads_mdi.elem_cmds_cap = new_cap;
                }
            }
            if (use_whole_cache && total_cmds > quads_mdi.elem_cache_flags_cap) {
                size_t new_cap = total_cmds < 256u ? 256u : total_cmds * 2u;
                unsigned char *nf = (unsigned char *)realloc(quads_mdi.elem_cache_flags, new_cap);
                if (!nf) {
                    use_whole_cache = 0;
                } else {
                    quads_mdi.elem_cache_flags = nf;
                    quads_mdi.elem_cache_flags_cap = new_cap;
                }
            }
            if (use_whole_cache) {
                if (!quads_mdi.elem_cmd_buf) {
                    quads_gen_buffers(1, &quads_mdi.elem_cmd_buf);
                    if (!quads_mdi.elem_cmd_buf) use_whole_cache = 0;
                }
            }
            if (use_whole_cache) {
                const unsigned char *sbase = quads_mdi.shadow;
                uint32_t *d = quads_mdi.elem_cmds;
                unsigned char *fl = quads_mdi.elem_cache_flags;
                for (size_t i = 0; i < total_cmds; ++i, d += 5) {
                    uint32_t src[4];
                    memcpy(src, sbase + i * 16u, sizeof(src));
                    uint32_t cnt = src[0];
                    unsigned char f = 1u;
                    if (cnt != 0u) {
                        if (cnt > (uint32_t)QUADS_MAX_VERTICES || (cnt & 3u) ||
                            src[2] > (uint32_t)INT_MAX - (cnt - 1u)) {
                            f = 0u;
                        } else {
                            f |= 4u;
                            if (cnt > (uint32_t)QUADS_SHORT_MAX_VERTICES) f |= 2u;
                        }
                    }
                    fl[i] = f;
                    d[0] = (cnt >> 2) * 6u;
                    d[1] = src[1];
                    d[2] = 0u;
                    d[3] = src[2];
                    d[4] = src[3];
                }
                unsigned prev_ind = quads_mdi.cur_indirect_buf;
                quads_bind_buffer(0x8F3F, quads_mdi.elem_cmd_buf);
                quads_buffer_data(0x8F3F, (ptrdiff_t)(total_cmds * 5u * sizeof(uint32_t)),
                              quads_mdi.elem_cmds, 0x88E0); /* GL_STREAM_DRAW 整块单次 orphan 上传 */
                quads_bind_buffer(0x8F3F, prev_ind);
                quads_mdi.elem_cache_cmds = total_cmds;
                quads_mdi.elem_cache_valid = 1;
            }
        }
        if (use_whole_cache) {
            size_t first_idx = off / 16u;
            const unsigned char *fl = quads_mdi.elem_cache_flags + first_idx;
            for (int i = 0; i < drawcount; ++i) {
                unsigned char f = fl[i];
                if (!(f & 1u)) {
                    quads_mdi_fallback(mode, indirect, drawcount, stride, "cmd");
                    return;
                }
                if (f & 4u) any_nonzero = 1;
                if (f & 2u) need_u32 = 1;
            }
            if (!any_nonzero) return;
            max_count = need_u32 ? (uint32_t)QUADS_MAX_VERTICES : (uint32_t)QUADS_SHORT_MAX_VERTICES;
        }
    }
    if (!use_whole_cache) {
        if (dst_count > quads_mdi.elem_cmds_cap) {
            size_t new_cap = dst_count < 256u ? 256u : dst_count * 2u;
            uint32_t *nb = (uint32_t *)realloc(quads_mdi.elem_cmds, new_cap * 5u * sizeof(uint32_t));
            if (!nb) {
                quads_mdi_fallback(mode, indirect, drawcount, stride, "elem-cmds");
                return;
            }
            quads_mdi.elem_cmds = nb;
            quads_mdi.elem_cmds_cap = new_cap;
        }
        const unsigned char *base = quads_mdi.shadow + off;
        uint32_t *dst = quads_mdi.elem_cmds;
        for (int i = 0; i < drawcount; ++i, dst += 5) {
            uint32_t src[4];
            memcpy(src, base + (size_t)i * step, sizeof(src));
            uint32_t cnt = src[0];
            if (cnt != 0) {
                if (cnt > (uint32_t)QUADS_MAX_VERTICES || (cnt & 3u) ||
                    src[2] > (uint32_t)INT_MAX - (cnt - 1u)) {
                    quads_mdi_fallback(mode, indirect, drawcount, stride, "cmd");
                    return;
                }
                if (cnt > max_count) max_count = cnt;
            }
            dst[0] = (cnt >> 2) * 6u;
            dst[1] = src[1];
            dst[2] = 0u;
            dst[3] = src[2];
            dst[4] = src[3];
        }
        if (max_count == 0) return;
        need_u32 = max_count > (uint32_t)QUADS_SHORT_MAX_VERTICES;
    }

    int pv_first = 0, ok = 0, prog = -1;
    if (ctx) {
        ok = quads_sync_ctx_cache(ctx, 0);
        pv_first = quads_tls.pv_first;
        prog = quads_tls.prog_ok ? (int)quads_tls.cur_prog : -1;
    } else {
        /* 拿不到 EGLContext 时仍按次查询 GL 状态，避免整条 MDI 修复永久失效；
         * 索引走临时 EBO（绘制后即删），只在异常探测路径上付出分配成本。 */
        unsigned char has_fixed = 0, follow_pv = 0;
        if (quads_probe_context(&has_fixed, &follow_pv)) {
            ok = quads_probe_mutable_ex(has_fixed, follow_pv, &prog, &pv_first);
        }
    }
    if (!quads_mdi_logged) {
        quads_mdi_logged = 1;
        uint32_t c0[4] = {0, 0, 0, 0};
        memcpy(c0, quads_mdi.shadow + off, sizeof(c0));
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "guard: multiDrawArraysIndirect(QUADS) dc=%{public}d max=%{public}u ok=%{public}d pv=%{public}d prog=%{public}d c0=(%{public}u,%{public}u,%{public}u,%{public}u)",
                     drawcount, max_count, ok, pv_first, prog >= 0 ? prog : quads_integer(0x8B8D),
                     c0[0], c0[1], c0[2], c0[3]);
    }
    if (!ok) {
        quads_mdi_fallback(mode, indirect, drawcount, stride, "state");
        return;
    }

    if (quads_stats_enabled) {
        ++quads_stat_mdi_calls;
        quads_stat_mdi_draws += (unsigned long long)drawcount;
        quads_maybe_log_stats();
    }

    int use_short = !need_u32;
    unsigned index_type = use_short ? 0x1403u : 0x1405u;
    size_t bytes = dst_count * 5u * sizeof(uint32_t);
    unsigned cmd_buf = 0;
    int temp_cmd = 0;
    if (ctx) {
        if (!quads_mdi.elem_cmd_buf) {
            quads_gen_buffers(1, &quads_mdi.elem_cmd_buf);
            if (!quads_mdi.elem_cmd_buf) {
                quads_mdi_fallback(mode, indirect, drawcount, stride, "elem-cmdbuf");
                return;
            }
        }
        cmd_buf = quads_mdi.elem_cmd_buf;
    } else {
        /* 无 EGLContext 时无法安全复用/校验旧 context 的命令缓冲：本调用临时建、画完删。 */
        if (!quads_delete_buffers) {
            quads_mdi_fallback(mode, indirect, drawcount, stride, "elem-cmdbuf");
            return;
        }
        quads_gen_buffers(1, &cmd_buf);
        if (!cmd_buf) {
            quads_mdi_fallback(mode, indirect, drawcount, stride, "elem-cmdbuf");
            return;
        }
        temp_cmd = 1;
    }
    unsigned ebo = ctx ? quads_ensure_ebo(&quads_tls, pv_first, use_short)
                       : quads_ensure_temp_ebo(pv_first, use_short);
    if (!ebo) {
        if (temp_cmd) {
            unsigned dead = cmd_buf;
            quads_delete_buffers(1, &dead);
        }
        quads_mdi_fallback(mode, indirect, drawcount, stride, "ebo");
        return;
    }
    unsigned prev_indirect = quads_mdi.cur_indirect_buf;
    quads_bind_buffer(0x8F3F, cmd_buf);
    const void *mdei_off = (const void *)0;
    if (use_whole_cache) {
        mdei_off = (const void *)(uintptr_t)((off / 16u) * 5u * sizeof(uint32_t));
    } else {
        quads_buffer_data(0x8F3F, (ptrdiff_t)bytes, quads_mdi.elem_cmds, 0x88E0); /* GL_STREAM_DRAW */
        quads_mdi.elem_cache_valid = 0;
    }
    quads_bind_buffer(0x8893, ebo);
#ifdef MEOW_PERF_HOOKS
    int pq = perf_gpu_begin_ex(PERF_CAT_MDI, quads_tls.cur_prog, drawcount);
#endif
    quads_mdei(4, index_type, mdei_off, drawcount, 0);
#ifdef MEOW_PERF_HOOKS
    perf_gpu_end(pq);
#endif
    quads_bind_buffer(0x8893, 0);
    quads_bind_buffer(0x8F3F, prev_indirect);
    if (!ctx) {
        unsigned dead_ebo = ebo;
        unsigned dead_cmd = cmd_buf;
        quads_delete_buffers(1, &dead_ebo);
        quads_delete_buffers(1, &dead_cmd);
    }
}

/* 状态变更钩子：仅置脏并透传；MDI 相关缓冲的写入口同时失效影子并跟踪上下文。 */

static void quads_track_bind_buffer(unsigned target, unsigned buffer) {
    if (target == 0x8893) {
        QuadsThreadCache *c = &quads_tls;
        if (quads_cache_context_ok(c)) {
            c->ebo_zero = (unsigned char)(buffer == 0);
            c->dirty_mask = (unsigned char)(c->dirty_mask & (unsigned char)~QUADS_DIRTY_EBO);
            if (c->cur_vao_known) {
                quads_vao_cache_set(c, c->cur_vao, buffer);
            }
            if (c->dirty_mask == 0) quads_recompute_safe(c);
        } else {
            quads_mark_dirty_bits(QUADS_DIRTY_EBO);
        }
    } else if (target == 0x8892 || target == 0x8F37 || target == 0x8F3F) {
        quads_mdi_note_context();
        if (target == 0x8892) quads_mdi.cur_array_buf = buffer;
        else if (target == 0x8F37) quads_mdi.cur_copy_write_buf = buffer;
        else {
            quads_mdi.cur_indirect_buf = buffer;
            if (buffer != 0 && buffer != quads_mdi.elem_cmd_buf && quads_mdi.tracked_buf != buffer) {
                quads_mdi.tracked_buf = buffer;
                quads_mdi.shadow_size = 0;
                quads_mdi.shadow_valid = 0;
                quads_mdi.elem_cache_valid = 0;
            }
        }
    }
}

static void quads_hook_bind_buffer(unsigned target, unsigned buffer) {
    quads_track_bind_buffer(target, buffer);
    quads_bind_buffer(target, buffer);
}
static void quads_hook_bind_buffer_arb(unsigned target, unsigned buffer) {
    quads_track_bind_buffer(target, buffer);
    quads_real_bind_buffer_arb(target, buffer);
}
static void quads_hook_bind_vao(unsigned array) {
    QuadsThreadCache *c = &quads_tls;
    if (quads_cache_context_ok(c)) {
        c->cur_vao = array;
        c->cur_vao_known = 1;
        unsigned cached_ebo = 0;
        if (quads_vao_cache_get(c, array, &cached_ebo)) {
            c->ebo_zero = (unsigned char)(cached_ebo == 0);
            c->dirty_mask = (unsigned char)(c->dirty_mask & (unsigned char)~QUADS_DIRTY_EBO);
            if (c->dirty_mask == 0) quads_recompute_safe(c);
        } else {
            quads_mark_dirty_bits(QUADS_DIRTY_EBO);
        }
    } else {
        quads_mark_dirty_bits(QUADS_DIRTY_EBO);
    }
    quads_real_bind_vao(array);
}
static void quads_hook_vao_ebo(unsigned vaobj, unsigned buffer) {
    QuadsThreadCache *c = &quads_tls;
    if (quads_cache_context_ok(c)) {
        quads_vao_cache_set(c, vaobj, buffer);
        if (!c->cur_vao_known || c->cur_vao == vaobj) {
            quads_mark_dirty_bits(QUADS_DIRTY_EBO);
        }
    } else {
        quads_mark_dirty_bits(QUADS_DIRTY_EBO);
    }
    quads_real_vao_ebo(vaobj, buffer);
}
static void quads_hook_delete_buffers(int n, const unsigned *buffers) {
    quads_mark_dirty_bits(QUADS_DIRTY_EBO);
    quads_mdi_note_context();
    quads_drop_deleted_ebos(n, buffers);
    quads_real_delete_buffers(n, buffers);
}
static void quads_hook_delete_buffers_arb(int n, const unsigned *buffers) {
    quads_mark_dirty_bits(QUADS_DIRTY_EBO);
    quads_mdi_note_context();
    quads_drop_deleted_ebos(n, buffers);
    quads_real_delete_buffers_arb(n, buffers);
}
static void quads_hook_delete_vaos(int n, const unsigned *arrays) {
    if (n > 0 && arrays != NULL) {
        /* 删除 VAO 会让该名字的缓存立即失效；为覆盖当前/其他槽位与名字复用，直接清整张缓存。 */
        quads_vao_cache_clear(&quads_tls);
        quads_mark_dirty_bits(QUADS_DIRTY_EBO);
    }
    quads_real_delete_vaos(n, arrays);
}
static void quads_mirror_use_program(unsigned program) {
    QuadsThreadCache *c = &quads_tls;
    if (quads_cache_context_ok(c) && c->prog_ok) {
        c->cur_prog = program;
        c->dirty_mask = (unsigned char)(c->dirty_mask & (unsigned char)~QUADS_DIRTY_PROG);
        if (c->dirty_mask == 0) quads_recompute_safe(c);
    } else {
        quads_mark_dirty_bits(QUADS_DIRTY_PROG);
    }
}
static void quads_hook_use_program(unsigned program) {
    quads_mirror_use_program(program);
#ifdef MEOW_PERF_HOOKS
    perf_note_use_program(program);
#endif
    quads_real_use_program(program);
}
static void quads_hook_use_program_arb(unsigned program) {
    quads_mirror_use_program(program);
#ifdef MEOW_PERF_HOOKS
    perf_note_use_program(program);
#endif
    quads_real_use_program_arb(program);
}
static void quads_hook_delete_program(unsigned program) {
    if (program == 0 || quads_tls.cur_prog == program) {
        quads_mark_dirty_bits(QUADS_DIRTY_PROG);
    }
#ifdef MEOW_PERF_HOOKS
    perf_invalidate_prog_samplers(program);
#endif
    quads_real_delete_program(program);
}
static void quads_hook_delete_object_arb(unsigned obj) {
    if (obj == 0 || quads_tls.cur_prog == obj) {
        quads_mark_dirty_bits(QUADS_DIRTY_PROG);
    }
#ifdef MEOW_PERF_HOOKS
    perf_invalidate_prog_samplers(obj);
#endif
    quads_real_delete_object_arb(obj);
}
static void quads_hook_bind_pipeline(unsigned pipeline) {
    quads_mark_dirty_bits(QUADS_DIRTY_PIPE);
    quads_real_bind_pipeline(pipeline);
}
static void quads_hook_delete_pipelines(int n, const unsigned *pipelines) {
    quads_mark_dirty_bits(QUADS_DIRTY_PIPE);
    quads_real_delete_pipelines(n, pipelines);
}
static void quads_hook_polygon_mode(unsigned face, unsigned mode) {
    quads_mark_dirty_bits(QUADS_DIRTY_POLYGON);
    quads_real_polygon_mode(face, mode);
}
static void quads_hook_enable(unsigned cap) {
    if (cap == 0x0B41) quads_mark_dirty_bits(QUADS_DIRTY_POLYGON);
    else if (cap == 0x8F9D || cap == 0x8D69) quads_mark_dirty_bits(QUADS_DIRTY_RESTART);
#ifdef MEOW_PERF_HOOKS
    perf_note_enable(cap, 1);
#endif
    quads_real_enable(cap);
}
static void quads_hook_disable(unsigned cap) {
    if (cap == 0x0B41) quads_mark_dirty_bits(QUADS_DIRTY_POLYGON);
    else if (cap == 0x8F9D || cap == 0x8D69) quads_mark_dirty_bits(QUADS_DIRTY_RESTART);
#ifdef MEOW_PERF_HOOKS
    perf_note_enable(cap, 0);
#endif
    quads_real_disable(cap);
}
static void quads_hook_provoking(unsigned mode) {
    quads_mark_dirty_bits(QUADS_DIRTY_PV);
    quads_real_provoking(mode);
}
static void quads_hook_provoking_ext(unsigned mode) {
    quads_mark_dirty_bits(QUADS_DIRTY_PV);
    quads_real_provoking_ext(mode);
}
static void quads_hook_new_list(unsigned list, unsigned mode) {
    quads_compiling_list = (list != 0 && mode == 0x1300u /* GL_COMPILE */) ? 1 : 0;
#ifdef MEOW_PERF_HOOKS
    /* 显示列表回放绕过 guard；perf 不能安全跟踪，观察到创建即永久停用 perf 优化。 */
    if (list != 0) perf_note_display_list();
#endif
    quads_mark_dirty_bits(QUADS_DIRTY_LIST_RM);
    quads_real_new_list(list, mode);
}
static void quads_hook_end_list(void) {
    quads_compiling_list = 0;
    /* 编译期只记录、不执行状态设置；列表回放时 glCallList 也会置脏。结束编译后全量重新探测。 */
    quads_mark_dirty();
    quads_vao_cache_clear(&quads_tls);
    quads_mdi.shadow_valid = 0;
    quads_mdi.elem_cache_valid = 0;
    quads_real_end_list();
}
static void quads_hook_call_list(unsigned list) {
    quads_mark_dirty();
    quads_vao_cache_clear(&quads_tls);
    quads_note_draw();
    quads_real_call_list(list);
}
static void quads_hook_call_lists(int n, unsigned type, const void *lists) {
    quads_mark_dirty();
    quads_vao_cache_clear(&quads_tls);
    quads_note_draw();
    quads_real_call_lists(n, type, lists);
}
static int quads_hook_render_mode(unsigned mode) {
    quads_mark_dirty_bits(QUADS_DIRTY_LIST_RM);
    return quads_real_render_mode(mode);
}
static void quads_hook_begin_tf(unsigned mode) {
    quads_mark_dirty_bits(QUADS_DIRTY_TF);
    quads_real_begin_tf(mode);
}
static void quads_hook_end_tf(void) {
    quads_mark_dirty_bits(QUADS_DIRTY_TF);
    quads_real_end_tf();
}
static void quads_hook_pause_tf(void) {
    quads_mark_dirty_bits(QUADS_DIRTY_TF);
    quads_real_pause_tf();
}
static void quads_hook_resume_tf(void) {
    quads_mark_dirty_bits(QUADS_DIRTY_TF);
    quads_real_resume_tf();
}
static void quads_hook_bind_tf(unsigned target, unsigned id) {
    quads_mark_dirty_bits(QUADS_DIRTY_TF);
    quads_real_bind_tf(target, id);
}
static void quads_hook_pop_attrib(void) {
    quads_mark_dirty();
    quads_vao_cache_clear(&quads_tls);
#ifdef MEOW_PERF_HOOKS
    perf_note_pop_attrib();
#endif
    quads_real_pop_attrib();
}
static void quads_hook_pop_client_attrib(void) {
    quads_mark_dirty();
    quads_vao_cache_clear(&quads_tls);
    quads_real_pop_client_attrib();
}

/* 环境变量精确匹配（字符串常量）；未设或空串返回 0。 */
static int quads_env_is(const char *name, const char *expected) {
    const char *value = getenv(name);
    return value != NULL && strcmp(value, expected) == 0;
}

/* 唯一启用判定：目标平台 + 应用侧布尔开关 + 桌面 GL + compat 上下文。
 * MC 版本范围由 ArkTS RendererPolicy 统一决定；新增/移除版本不改这里。 */
static int quads_enabled(void) {
    if (!MEOW_QUADS_TARGET) return 0;
    const char *value = getenv("MEOW_GL_QUADS");
    if (value == NULL || value[0] == '\0') return 0;
    if (strcmp(value, "1") != 0) {
        if (strcmp(value, "0") != 0) {
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: MEOW_GL_QUADS=%{public}s ignored (use 1/0; legacy version values are no longer accepted)",
                         value);
        }
        return 0;
    }
    return quads_env_is("MEOWCRAFT_RENDERER", "openglv4")
        && quads_env_is("MEOWCRAFT_GL_PROFILE", "compat");
}

/* 仅在守卫构造期调用一次。未启用或依赖不完整时保留原函数指针。 */
static void quads_init(void) {
    quads_draw_dirty = 0;
    quads_in_begin = 0;
    quads_compiling_list = 0;
    quads_allow_prog_draw = 0;
    if (!quads_enabled()) return;
    {
        const char *qp = getenv("MEOW_GL_QUADS_PROG");
        quads_allow_prog_draw = quads_env_is("MEOW_GL_QUADS_PROG", "1");
        if (qp != NULL && qp[0] != '\0' && !quads_env_is("MEOW_GL_QUADS_PROG", "0") &&
            !quads_env_is("MEOW_GL_QUADS_PROG", "1")) {
            OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG,
                         "guard: MEOW_GL_QUADS_PROG=%{public}s ignored (use 1/0; default 0)", qp);
        }
        quads_stats_enabled = quads_env_is("MEOW_GL_QUADS_STATS", "1");
    }

    QuadsDrawArrays draw = (QuadsDrawArrays)meow_gl_real_proc("glDrawArrays");
    quads_range = (QuadsDrawRange)meow_gl_real_proc("glDrawRangeElementsBaseVertex");
    quads_get = (QuadsGetInteger)meow_gl_real_proc("glGetIntegerv");
    quads_string = (QuadsGetString)meow_gl_real_proc("glGetString");
    if (!draw || draw == quads_draw || !quads_range || !quads_get || !quads_string) return;

    /* 静态 GPU EBO 所需入口（可选；缺失时自动回退到客户端静态索引表）。 */
    quads_gen_buffers = (QuadsGenBuffers)meow_gl_real_proc("glGenBuffers");
    quads_bind_buffer = (QuadsBindBuffer)meow_gl_real_proc("glBindBuffer");
    quads_buffer_data = (QuadsBufferData)meow_gl_real_proc("glBufferData");
    quads_buffer_sub_data = (QuadsBufferSubData)meow_gl_real_proc("glBufferSubData");
    if (!quads_buffer_sub_data)
        quads_buffer_sub_data = (QuadsBufferSubData)meow_gl_real_proc("glBufferSubDataARB");
    quads_get_buffer_param = (QuadsGetBufferParam)meow_gl_real_proc("glGetBufferParameteriv");
    quads_is_buffer = (QuadsIsBuffer)meow_gl_real_proc("glIsBuffer");
    quads_mdei = (QuadsMultiDrawElementsIndirect)meow_gl_real_proc("glMultiDrawElementsIndirect");
    if (!quads_mdei) {
        quads_mdei = (QuadsMultiDrawElementsIndirect)meow_gl_real_proc("glMultiDrawElementsIndirectARB");
    }
    quads_delete_buffers = (QuadsDeleteFn)meow_gl_real_proc("glDeleteBuffers");
    if (!quads_delete_buffers)
        quads_delete_buffers = (QuadsDeleteFn)meow_gl_real_proc("glDeleteBuffersARB");

    /* Mesa 25.0.1 zink_compiler.c 的 mapping_last / mapping_first：既保留激发
     * 顶点，又保留非共面四边形及纹理插值所用的对角线。 */
    static const unsigned char corners[2][6] = {{0, 1, 3, 1, 2, 3}, {0, 1, 2, 0, 2, 3}};
    for (unsigned pv = 0; pv < 2; ++pv) {
        for (unsigned q = 0; q < QUADS_MAX_VERTICES / 4; ++q) {
            for (unsigned j = 0; j < 6; ++j) {
                unsigned idx = q * 4 + corners[pv][j];
                quads_indices[pv][q * 6 + j] = idx;
                if (q < QUADS_SHORT_MAX_VERTICES / 4) {
                    quads_indices_u16[pv][q * 6 + j] = (uint16_t)idx;
                }
            }
        }
    }
    quads_original = draw;
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                 "guard: GLv4 compatibility QUADS enabled (prog_draw=%{public}d, whole_mdi_cache=1)",
                 quads_allow_prog_draw);
}

static void quads_multi_draw_arrays(unsigned mode, const int *first, const int *count,
                                    int drawcount) {
    quads_note_draw();
    if (mode != 7 || !first || !count || drawcount <= 0) {
        quads_multi_original(mode, first, count, drawcount);
        return;
    }
    int max_count = 0;
    for (int i = 0; i < drawcount; ++i) {
        int f = first[i];
        int n = count[i];
        if (n == 0) continue;
        if (f < 0 || n < 0 || n > QUADS_MAX_VERTICES || (n & 3) || f > INT_MAX - (n - 1)) {
            quads_multi_original(mode, first, count, drawcount);
            return;
        }
        if (n > max_count) max_count = n;
    }
    if (max_count == 0) return;

    void *ctx = quads_current_context();
    int pv_first = 0;
    int ok = 0;
    int prog = -1;
    if (ctx) {
        ok = quads_sync_ctx_cache(ctx, 0);
        pv_first = quads_tls.pv_first;
        prog = quads_tls.prog_ok ? (int)quads_tls.cur_prog : -1;
    } else {
        unsigned char has_fixed = 0, follow_pv = 0;
        if (quads_probe_context(&has_fixed, &follow_pv)) {
            ok = quads_probe_mutable_ex(has_fixed, follow_pv, &prog, &pv_first);
        }
    }
    if (!quads_multi_logged) {
        quads_multi_logged = 1;
        OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG,
                     "guard: multiDrawArrays(QUADS) dc=%{public}d max=%{public}d ok=%{public}d pv=%{public}d prog=%{public}d",
                     drawcount, max_count, ok, pv_first, prog >= 0 ? prog : quads_integer(0x8B8D));
    }
    if (!ok) {
        quads_multi_original(mode, first, count, drawcount);
        return;
    }

    int use_short = max_count <= QUADS_SHORT_MAX_VERTICES;
    unsigned index_type = use_short ? 0x1403u : 0x1405u;
    unsigned ebo = ctx ? quads_ensure_ebo(&quads_tls, pv_first, use_short) : 0;
    const void *client_indices = use_short ? (const void *)quads_indices_u16[pv_first]
                                           : (const void *)quads_indices[pv_first];
    if (ebo) {
        quads_bind_buffer(0x8893, ebo);
        for (int i = 0; i < drawcount; ++i) {
            int n = count[i];
            if (n == 0) continue;
            quads_range(4, 0, (unsigned)n - 1, n / 4 * 6, index_type, (const void *)0, first[i]);
        }
        quads_bind_buffer(0x8893, 0);
        return;
    }
    for (int i = 0; i < drawcount; ++i) {
        int n = count[i];
        if (n == 0) continue;
        quads_range(4, 0, (unsigned)n - 1, n / 4 * 6, index_type, client_indices, first[i]);
    }
}

/* 以下入口不参与 QUADS 转换，只在真正 submit 时置 draw_dirty 供 guard 智能预刷；
 * 覆盖 1.15/1.16 常见 mod/OptiFine 路径（立即模式、indexed/instanced/indirect）。
 * 极端入口（glRect、glEval、glDrawPixels 等）仍不在覆盖内，见 M1 review 记录。 */
static void quads_hook_draw_elements(unsigned mode, int count, unsigned type, const void *indices) {
    quads_note_draw();
    quads_real_draw_elements(mode, count, type, indices);
}
static void quads_hook_draw_elements_base_vertex(unsigned mode, int count, unsigned type,
                                                 const void *indices, int basevertex) {
    quads_note_draw();
    quads_real_draw_elements_base_vertex(mode, count, type, indices, basevertex);
}
static void quads_hook_draw_range_elements(unsigned mode, unsigned start, unsigned end, int count,
                                           unsigned type, const void *indices) {
    quads_note_draw();
    quads_real_draw_range_elements(mode, start, end, count, type, indices);
}
static void quads_hook_draw_range_elements_base_vertex(unsigned mode, unsigned start, unsigned end,
                                                       int count, unsigned type, const void *indices,
                                                       int basevertex) {
    quads_note_draw();
    quads_real_draw_range_elements_base_vertex(mode, start, end, count, type, indices, basevertex);
}
static void quads_hook_draw_arrays_instanced(unsigned mode, int first, int count, int instancecount) {
    quads_note_draw();
    quads_real_draw_arrays_instanced(mode, first, count, instancecount);
}
static void quads_hook_draw_elements_instanced(unsigned mode, int count, unsigned type,
                                               const void *indices, int instancecount) {
    quads_note_draw();
    quads_real_draw_elements_instanced(mode, count, type, indices, instancecount);
}
static void quads_hook_draw_arrays_indirect(unsigned mode, const void *indirect) {
    quads_note_draw();
    quads_real_draw_arrays_indirect(mode, indirect);
}
static void quads_hook_draw_elements_indirect(unsigned mode, unsigned type, const void *indirect) {
    quads_note_draw();
    quads_real_draw_elements_indirect(mode, type, indirect);
}
static void quads_hook_multi_draw_elements(unsigned mode, const int *count, unsigned type,
                                           const void *const *indices, int drawcount) {
    quads_note_draw();
    quads_real_multi_draw_elements(mode, count, type, indices, drawcount);
}
static void quads_hook_multi_draw_elements_base_vertex(unsigned mode, const int *count, unsigned type,
                                                       const void *const *indices, int drawcount,
                                                       const int *basevertex) {
    quads_note_draw();
    quads_real_multi_draw_elements_base_vertex(mode, count, type, indices, drawcount, basevertex);
}
static void quads_hook_multi_draw_elements_indirect(unsigned mode, unsigned type, const void *indirect,
                                                    int drawcount, int stride) {
    quads_note_draw();
    quads_real_multi_draw_elements_indirect(mode, type, indirect, drawcount, stride);
}
static void quads_hook_begin(unsigned mode) {
    /* 在 Begin 之前做 perf/pending 处理；Begin 内再触发的 glCallList 由 quads_in_begin 拦住。 */
    quads_note_draw();
    quads_in_begin = 1;
    quads_real_begin(mode);
}
static void quads_hook_end(void) {
    quads_real_end();
    quads_in_begin = 0;
}

static GlProc quads_wrap(const char *name, GlProc real) {
    if (!quads_original || !name || !real) return real;
    if (real == (GlProc)quads_original && !strcmp(name, "glDrawArrays")) {
        return (GlProc)quads_draw;
    }
    if (!strcmp(name, "glMultiDrawArrays")) {
        quads_multi_original = (QuadsMultiDrawArrays)real;
        return (GlProc)quads_multi_draw_arrays;
    }
    if (!strcmp(name, "glMultiDrawArraysIndirect") || !strcmp(name, "glMultiDrawArraysIndirectARB")) {
        quads_mdi_original = (QuadsMultiDrawArraysIndirect)real;
        return (GlProc)quads_multi_draw_arrays_indirect;
    }
    if (!strcmp(name, "glDrawElements")) {
        quads_real_draw_elements = (QuadsDrawElements)real;
        return (GlProc)quads_hook_draw_elements;
    }
    if (!strcmp(name, "glDrawElementsBaseVertex")) {
        quads_real_draw_elements_base_vertex = (QuadsDrawElementsBaseVertex)real;
        return (GlProc)quads_hook_draw_elements_base_vertex;
    }
    if (!strcmp(name, "glDrawRangeElements")) {
        quads_real_draw_range_elements = (QuadsDrawRangeElements)real;
        return (GlProc)quads_hook_draw_range_elements;
    }
    if (!strcmp(name, "glDrawRangeElementsBaseVertex")) {
        quads_real_draw_range_elements_base_vertex = (QuadsDrawRangeElementsBaseVertex)real;
        return (GlProc)quads_hook_draw_range_elements_base_vertex;
    }
    if (!strcmp(name, "glDrawArraysInstanced")) {
        quads_real_draw_arrays_instanced = (QuadsDrawArraysInstanced)real;
        return (GlProc)quads_hook_draw_arrays_instanced;
    }
    if (!strcmp(name, "glDrawElementsInstanced")) {
        quads_real_draw_elements_instanced = (QuadsDrawElementsInstanced)real;
        return (GlProc)quads_hook_draw_elements_instanced;
    }
    if (!strcmp(name, "glDrawArraysIndirect")) {
        quads_real_draw_arrays_indirect = (QuadsDrawArraysIndirect)real;
        return (GlProc)quads_hook_draw_arrays_indirect;
    }
    if (!strcmp(name, "glDrawElementsIndirect")) {
        quads_real_draw_elements_indirect = (QuadsDrawElementsIndirect)real;
        return (GlProc)quads_hook_draw_elements_indirect;
    }
    if (!strcmp(name, "glMultiDrawElements")) {
        quads_real_multi_draw_elements = (QuadsMultiDrawElements)real;
        return (GlProc)quads_hook_multi_draw_elements;
    }
    if (!strcmp(name, "glMultiDrawElementsBaseVertex")) {
        quads_real_multi_draw_elements_base_vertex = (QuadsMultiDrawElementsBaseVertex)real;
        return (GlProc)quads_hook_multi_draw_elements_base_vertex;
    }
    if (!strcmp(name, "glMultiDrawElementsIndirect")) {
        quads_real_multi_draw_elements_indirect = (QuadsMultiDrawElementsIndirect)real;
        return (GlProc)quads_hook_multi_draw_elements_indirect;
    }
    if (!strcmp(name, "glBegin")) {
        quads_real_begin = (QuadsUIntFn)real;
        return (GlProc)quads_hook_begin;
    }
    if (!strcmp(name, "glEnd")) {
        quads_real_end = (QuadsVoidFn)real;
        return (GlProc)quads_hook_end;
    }
    if (!strcmp(name, "glBufferData")) {
        if (!quads_buffer_data) quads_buffer_data = (QuadsBufferData)real;
        return (GlProc)quads_hook_buffer_data;
    }
    if (!strcmp(name, "glBufferSubData")) {
        quads_real_buffer_sub_data = (QuadsBufferSubData)real;
        if (!quads_buffer_sub_data) quads_buffer_sub_data = (QuadsBufferSubData)real;
        return (GlProc)quads_hook_buffer_sub_data;
    }
    if (!strcmp(name, "glBufferDataARB")) {
        quads_real_buffer_data_arb = (QuadsBufferData)real;
        return (GlProc)quads_hook_buffer_data_arb;
    }
    if (!strcmp(name, "glBufferSubDataARB")) {
        quads_real_buffer_sub_data_arb = (QuadsBufferSubData)real;
        return (GlProc)quads_hook_buffer_sub_data_arb;
    }
    if (!strcmp(name, "glBufferStorage")) { quads_real_buffer_storage = (QuadsBufferStorage)real; return (GlProc)quads_hook_buffer_storage; }
    if (!strcmp(name, "glBufferStorageEXT")) { quads_real_buffer_storage_ext = (QuadsBufferStorage)real; return (GlProc)quads_hook_buffer_storage_ext; }
    if (!strcmp(name, "glNamedBufferData")) { quads_real_named_buffer_data = (QuadsNamedBufferData)real; return (GlProc)quads_hook_named_buffer_data; }
    if (!strcmp(name, "glNamedBufferSubData")) { quads_real_named_buffer_sub_data = (QuadsNamedBufferSubData)real; return (GlProc)quads_hook_named_buffer_sub_data; }
    if (!strcmp(name, "glNamedBufferStorage")) { quads_real_named_buffer_storage = (QuadsNamedBufferData)real; return (GlProc)quads_hook_named_buffer_storage; }
    if (!strcmp(name, "glNamedBufferDataEXT")) { quads_real_named_buffer_data_ext = (QuadsNamedBufferData)real; return (GlProc)quads_hook_named_buffer_data_ext; }
    if (!strcmp(name, "glNamedBufferSubDataEXT")) { quads_real_named_buffer_sub_data_ext = (QuadsNamedBufferSubData)real; return (GlProc)quads_hook_named_buffer_sub_data_ext; }
    if (!strcmp(name, "glNamedBufferStorageEXT")) { quads_real_named_buffer_storage_ext = (QuadsNamedBufferData)real; return (GlProc)quads_hook_named_buffer_storage_ext; }
    if (!strcmp(name, "glCopyBufferSubData")) { quads_real_copy_buffer_sub_data = (QuadsCopyBufferSubData)real; return (GlProc)quads_hook_copy_buffer_sub_data; }
    if (!strcmp(name, "glCopyNamedBufferSubData")) { quads_real_copy_named_buffer_sub_data = (QuadsCopyNamedBufferSubData)real; return (GlProc)quads_hook_copy_named_buffer_sub_data; }
    if (!strcmp(name, "glClearBufferData")) { quads_real_clear_buffer_data = (QuadsClearBufferData)real; return (GlProc)quads_hook_clear_buffer_data; }
    if (!strcmp(name, "glClearBufferSubData")) { quads_real_clear_buffer_sub_data = (QuadsClearBufferSubData)real; return (GlProc)quads_hook_clear_buffer_sub_data; }
    if (!strcmp(name, "glClearNamedBufferData")) { quads_real_clear_named_buffer_data = (QuadsClearNamedBufferData)real; return (GlProc)quads_hook_clear_named_buffer_data; }
    if (!strcmp(name, "glClearNamedBufferSubData")) { quads_real_clear_named_buffer_sub_data = (QuadsClearNamedBufferSubData)real; return (GlProc)quads_hook_clear_named_buffer_sub_data; }
    if (!strcmp(name, "glInvalidateBufferData")) { quads_real_invalidate_buffer_data = (QuadsInvalidateBufferData)real; return (GlProc)quads_hook_invalidate_buffer_data; }
    if (!strcmp(name, "glInvalidateBufferSubData")) { quads_real_invalidate_buffer_sub_data = (QuadsInvalidateBufferSubData)real; return (GlProc)quads_hook_invalidate_buffer_sub_data; }
    if (!strcmp(name, "glFlushMappedBufferRange")) { quads_real_flush_mapped_buffer_range = (QuadsFlushMappedBufferRange)real; return (GlProc)quads_hook_flush_mapped_buffer_range; }
    if (!strcmp(name, "glFlushMappedNamedBufferRange")) { quads_real_flush_mapped_named_buffer_range = (QuadsFlushMappedBufferRange)real; return (GlProc)quads_hook_flush_mapped_named_buffer_range; }
    if (!strcmp(name, "glFlushMappedNamedBufferRangeEXT")) { quads_real_flush_mapped_named_buffer_range_ext = (QuadsFlushMappedBufferRange)real; return (GlProc)quads_hook_flush_mapped_named_buffer_range_ext; }
    if (!strcmp(name, "glUnmapBuffer")) { quads_real_unmap_buffer = (QuadsUnmapBuffer)real; return (GlProc)quads_hook_unmap_buffer; }
    if (!strcmp(name, "glUnmapBufferARB")) { quads_real_unmap_buffer_arb = (QuadsUnmapBuffer)real; return (GlProc)quads_hook_unmap_buffer_arb; }
    if (!strcmp(name, "glUnmapNamedBuffer")) { quads_real_unmap_named_buffer = (QuadsUnmapBuffer)real; return (GlProc)quads_hook_unmap_named_buffer; }
    if (!strcmp(name, "glUnmapNamedBufferEXT")) { quads_real_unmap_named_buffer_ext = (QuadsUnmapBuffer)real; return (GlProc)quads_hook_unmap_named_buffer_ext; }
    if (!strcmp(name, "glBindBufferBase")) { quads_real_bind_buffer_base = (QuadsBindBufferBase)real; return (GlProc)quads_hook_bind_buffer_base; }
    if (!strcmp(name, "glBindBufferRange")) { quads_real_bind_buffer_range = (QuadsBindBufferRange)real; return (GlProc)quads_hook_bind_buffer_range; }
    if (!strcmp(name, "glMapBuffer")) { quads_real_map_buffer = (QuadsMapBuffer)real; return (GlProc)quads_hook_map_buffer; }
    if (!strcmp(name, "glMapBufferARB")) { quads_real_map_buffer_arb = (QuadsMapBuffer)real; return (GlProc)quads_hook_map_buffer_arb; }
    if (!strcmp(name, "glMapBufferRange")) { quads_real_map_buffer_range = (QuadsMapBufferRange)real; return (GlProc)quads_hook_map_buffer_range; }
    if (!strcmp(name, "glMapNamedBuffer")) { quads_real_map_named_buffer = (QuadsMapBuffer)real; return (GlProc)quads_hook_map_named_buffer; }
    if (!strcmp(name, "glMapNamedBufferRange")) { quads_real_map_named_buffer_range = (QuadsMapBufferRange)real; return (GlProc)quads_hook_map_named_buffer_range; }
    if (!strcmp(name, "glMapNamedBufferEXT")) { quads_real_map_named_buffer_ext = (QuadsMapBuffer)real; return (GlProc)quads_hook_map_named_buffer_ext; }
    if (!strcmp(name, "glMapNamedBufferRangeEXT")) { quads_real_map_named_buffer_range_ext = (QuadsMapBufferRange)real; return (GlProc)quads_hook_map_named_buffer_range_ext; }
    if (!strcmp(name, "glBindBuffer")) {
        if (!quads_bind_buffer) quads_bind_buffer = (QuadsBindBuffer)real;
        return (GlProc)quads_hook_bind_buffer;
    }
    if (!strcmp(name, "glBindBufferARB")) { quads_real_bind_buffer_arb = (QuadsBindBuffer)real; return (GlProc)quads_hook_bind_buffer_arb; }
    if (!strcmp(name, "glBindVertexArray")) { quads_real_bind_vao = (QuadsUIntFn)real; return (GlProc)quads_hook_bind_vao; }
    if (!strcmp(name, "glVertexArrayElementBuffer")) { quads_real_vao_ebo = (QuadsUInt2Fn)real; return (GlProc)quads_hook_vao_ebo; }
    if (!strcmp(name, "glDeleteBuffers")) { quads_real_delete_buffers = (QuadsDeleteFn)real; return (GlProc)quads_hook_delete_buffers; }
    if (!strcmp(name, "glDeleteBuffersARB")) { quads_real_delete_buffers_arb = (QuadsDeleteFn)real; return (GlProc)quads_hook_delete_buffers_arb; }
    if (!strcmp(name, "glDeleteVertexArrays")) { quads_real_delete_vaos = (QuadsDeleteFn)real; return (GlProc)quads_hook_delete_vaos; }
    if (!strcmp(name, "glUseProgram")) { quads_real_use_program = (QuadsUIntFn)real; return (GlProc)quads_hook_use_program; }
    if (!strcmp(name, "glUseProgramObjectARB")) { quads_real_use_program_arb = (QuadsUIntFn)real; return (GlProc)quads_hook_use_program_arb; }
    if (!strcmp(name, "glDeleteProgram")) { quads_real_delete_program = (QuadsUIntFn)real; return (GlProc)quads_hook_delete_program; }
    if (!strcmp(name, "glDeleteObjectARB")) { quads_real_delete_object_arb = (QuadsUIntFn)real; return (GlProc)quads_hook_delete_object_arb; }
    if (!strcmp(name, "glBindProgramPipeline")) { quads_real_bind_pipeline = (QuadsUIntFn)real; return (GlProc)quads_hook_bind_pipeline; }
    if (!strcmp(name, "glDeleteProgramPipelines")) { quads_real_delete_pipelines = (QuadsDeleteFn)real; return (GlProc)quads_hook_delete_pipelines; }
    if (!strcmp(name, "glPolygonMode")) { quads_real_polygon_mode = (QuadsUInt2Fn)real; return (GlProc)quads_hook_polygon_mode; }
    if (!strcmp(name, "glEnable")) { quads_real_enable = (QuadsUIntFn)real; return (GlProc)quads_hook_enable; }
    if (!strcmp(name, "glDisable")) { quads_real_disable = (QuadsUIntFn)real; return (GlProc)quads_hook_disable; }
    if (!strcmp(name, "glProvokingVertex")) { quads_real_provoking = (QuadsUIntFn)real; return (GlProc)quads_hook_provoking; }
    if (!strcmp(name, "glProvokingVertexEXT")) { quads_real_provoking_ext = (QuadsUIntFn)real; return (GlProc)quads_hook_provoking_ext; }
    if (!strcmp(name, "glNewList")) { quads_real_new_list = (QuadsUInt2Fn)real; return (GlProc)quads_hook_new_list; }
    if (!strcmp(name, "glEndList")) { quads_real_end_list = (QuadsVoidFn)real; return (GlProc)quads_hook_end_list; }
    if (!strcmp(name, "glCallList")) { quads_real_call_list = (QuadsUIntFn)real; return (GlProc)quads_hook_call_list; }
    if (!strcmp(name, "glCallLists")) { quads_real_call_lists = (QuadsCallListsFn)real; return (GlProc)quads_hook_call_lists; }
    if (!strcmp(name, "glRenderMode")) { quads_real_render_mode = (QuadsRenderModeFn)real; return (GlProc)quads_hook_render_mode; }
    if (!strcmp(name, "glBeginTransformFeedback")) { quads_real_begin_tf = (QuadsUIntFn)real; return (GlProc)quads_hook_begin_tf; }
    if (!strcmp(name, "glEndTransformFeedback")) { quads_real_end_tf = (QuadsVoidFn)real; return (GlProc)quads_hook_end_tf; }
    if (!strcmp(name, "glPauseTransformFeedback")) { quads_real_pause_tf = (QuadsVoidFn)real; return (GlProc)quads_hook_pause_tf; }
    if (!strcmp(name, "glResumeTransformFeedback")) { quads_real_resume_tf = (QuadsVoidFn)real; return (GlProc)quads_hook_resume_tf; }
    if (!strcmp(name, "glBindTransformFeedback")) { quads_real_bind_tf = (QuadsUInt2Fn)real; return (GlProc)quads_hook_bind_tf; }
    if (!strcmp(name, "glPopAttrib")) { quads_real_pop_attrib = (QuadsVoidFn)real; return (GlProc)quads_hook_pop_attrib; }
    if (!strcmp(name, "glPopClientAttrib")) { quads_real_pop_client_attrib = (QuadsVoidFn)real; return (GlProc)quads_hook_pop_client_attrib; }
    return real;
}
#endif /* MEOW_GL_QUADS_H */
