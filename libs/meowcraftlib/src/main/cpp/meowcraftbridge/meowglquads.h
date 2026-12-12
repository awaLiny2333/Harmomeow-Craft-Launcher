/* GLv4 / Mesa Zink 的 GL_QUADS 兼容绘制规避，供 meowglguard.c 内部使用。
 * 1.16.5 的固定管线在目标设备上走 QUADS 时标题叠绘、云水穿地且吞吐很低。
 * 只改已确认安全的 glDrawArrays；不改 GL 状态、纹理上传同步或应用错误队列。
 */
#ifndef MEOW_GL_QUADS_H
#define MEOW_GL_QUADS_H

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#if defined(__OHOS__) && defined(__aarch64__)
enum { MEOW_QUADS_TARGET = 1 };
#else
enum { MEOW_QUADS_TARGET = 0 };
#endif

/* 不依赖桌面 GL 头。真实入口与 guard 其余函数共用 libGLv4 的解析路径。 */
typedef void (*QuadsDrawArrays)(unsigned, int, int);
typedef void (*QuadsDrawRange)(unsigned, unsigned, unsigned, int, unsigned, const void *, int);
typedef void (*QuadsGetInteger)(unsigned, int *);
typedef const unsigned char *(*QuadsGetString)(unsigned);
static QuadsDrawArrays quads_original;
static QuadsDrawRange quads_range;
static QuadsGetInteger quads_get;
static QuadsGetString quads_string;

enum { QUADS_MAX_VERTICES = 262144 };
/* 两表共 3 MiB，未启用时不触页。构造期生成一次，之后进程期只读，允许驱动延后读取。 */
static unsigned quads_indices[2][QUADS_MAX_VERTICES / 4 * 6];

/* 仅用于单值查询；未写回时不得把未知状态当作 0。 */
static int quads_integer(unsigned name) {
    int value = -1;
    quads_get(name, &value);
    return value;
}

static const unsigned *quads_select(int first, int count) {
    if (first < 0 || count <= 0 || count > QUADS_MAX_VERTICES || (count & 3) ||
        first > INT_MAX - (count - 1)) {
        return NULL;
    }
    /* 同一线程也可切换或重建上下文。先验证真实桌面版本，再查 4.2+ 兼容状态。 */
    const unsigned char *v = quads_string(0x1F02); /* GL_VERSION */
    if (!v || v[0] != '4' || v[1] != '.' || v[2] < '2' || v[2] > '6' ||
        (v[3] && v[3] != ' ' && v[3] != '.') || quads_integer(0x9126) != 2) { /* CONTEXT_PROFILE_MASK */
        return NULL;
    }
    if (quads_integer(0x0B33) != 0 ||      /* LIST_INDEX */
        quads_integer(0x0C40) != 0x1C00 || /* RENDER_MODE != RENDER */
        quads_integer(0x8E24) != 0 ||      /* TRANSFORM_FEEDBACK_ACTIVE */
        quads_integer(0x8B8D) != 0 ||      /* CURRENT_PROGRAM */
        quads_integer(0x825A) != 0) {      /* PROGRAM_PIPELINE_BINDING */
        return NULL;
    }
    int polygon[2] = {-1, -1};
    quads_get(0x0B40, polygon); /* POLYGON_MODE 同时写入正反面 */
    if (polygon[0] != 0x1B02 || polygon[1] != 0x1B02 || quads_integer(0x0B41) != 0) {
        return NULL; /* 只处理 FILL，排除 POLYGON_SMOOTH 引入的对角线 */
    }
    /* 4.2 不查询 4.3 才进入核心的 FIXED_INDEX。即使扩展开启，uint 索引也
     * 不可能达到固定重启值 0xffffffff，且重启比较在加 baseVertex 之前。 */
    if (quads_integer(0x8F9D) != 0 || (v[2] >= '3' && quads_integer(0x8D69) != 0)) {
        return NULL;
    }
    int pv = quads_integer(0x8E4F); /* PROVOKING_VERTEX */
    if ((pv != 0x8E4E && pv != 0x8E4D) ||
        (pv == 0x8E4D && quads_integer(0x8E4C) != 1)) { /* QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION */
        return NULL;
    }
    /* 这是提交前最后一条 GL 查询。EBO 属于当前 VAO，绑定非零时 indices 是字节
     * 偏移，绝不能传客户端地址；不解绑、不缓存推测状态。 */
    if (quads_integer(0x8895) != 0) return NULL; /* ELEMENT_ARRAY_BUFFER_BINDING */
    return quads_indices[pv == 0x8E4D];
}

static void quads_draw(unsigned mode, int first, int count) {
    const unsigned *indices = mode == 7 ? quads_select(first, count) : NULL;
    if (!indices) {
        quads_original(mode, first, count);
        return;
    }
    /* GL_TRIANGLES + GL_UNSIGNED_INT，first 只作为 baseVertex，不参与索引表寻址。 */
    quads_range(4, 0, (unsigned)count - 1, count / 4 * 6, 0x1405, indices, first);
}

/* 仅在守卫构造期调用一次。未启用或依赖不完整时保留原函数指针。 */
static void quads_init(void) {
    if (!MEOW_QUADS_TARGET) return;
    const char *version = getenv("MEOW_GL_QUADS");
    if (!version || strcmp(version, "1.16.5")) return;
    const char *renderer = getenv("MEOWCRAFT_RENDERER");
    const char *profile = getenv("MEOWCRAFT_GL_PROFILE");
    if (!renderer || strcmp(renderer, "openglv4") || !profile || strcmp(profile, "compat")) return;

    QuadsDrawArrays draw = (QuadsDrawArrays)meow_gl_real_proc("glDrawArrays");
    quads_range = (QuadsDrawRange)meow_gl_real_proc("glDrawRangeElementsBaseVertex");
    quads_get = (QuadsGetInteger)meow_gl_real_proc("glGetIntegerv");
    quads_string = (QuadsGetString)meow_gl_real_proc("glGetString");
    if (!draw || draw == quads_draw || !quads_range || !quads_get || !quads_string) return;

    /* Mesa 25.0.1 zink_compiler.c 的 mapping_last / mapping_first：既保留激发
     * 顶点，又保留非共面四边形及纹理插值所用的对角线。 */
    static const unsigned char corners[2][6] = {{0, 1, 3, 1, 2, 3}, {0, 1, 2, 0, 2, 3}};
    for (unsigned pv = 0; pv < 2; ++pv) {
        for (unsigned q = 0; q < QUADS_MAX_VERTICES / 4; ++q) {
            for (unsigned j = 0; j < 6; ++j) {
                quads_indices[pv][q * 6 + j] = q * 4 + corners[pv][j];
            }
        }
    }
    quads_original = draw;
    OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG, "guard: GLv4 compatibility QUADS enabled for 1.16.5");
}

static GlProc quads_wrap(const char *name, GlProc real) {
    if (quads_original && real == (GlProc)quads_original && !strcmp(name, "glDrawArrays")) {
        return (GlProc)quads_draw;
    }
    return real;
}
#endif /* MEOW_GL_QUADS_H */
