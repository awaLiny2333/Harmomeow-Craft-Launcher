/*
 * Host-only C11 regression for meowglperf.h clear skip/defer state machine.
 *
 * Included directly from the production tree (no device, no OpenGL, no OHOS
 * headers).  A small fake GL state machine records mutating calls and models
 * draw-buffer mappings so a flush can be checked for both call order and
 * effective attachment targeting.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*GlProc)(void);

/* ------------------------------------------------------------------ */
/* GL constants used by meowglperf.h and this test                     */
/* ------------------------------------------------------------------ */
enum {
    GL_NONE = 0x0000,
    GL_COLOR_BUFFER_BIT = 0x4000,
    GL_DEPTH_BUFFER_BIT = 0x0100,
    GL_FRAMEBUFFER = 0x8D40,
    GL_DRAW_FRAMEBUFFER = 0x8CA9,
    GL_READ_FRAMEBUFFER = 0x8CA8,
    GL_FRAMEBUFFER_BINDING = 0x8CA6,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_COLOR = 0x1800,
    GL_COLOR_WRITEMASK = 0x0C23,
    GL_COLOR_CLEAR_VALUE = 0x0C22,
    GL_SCISSOR_TEST = 0x0C11,
    GL_RASTERIZER_DISCARD = 0x8C89,
    GL_BLEND = 0x0BE2,
    GL_DEPTH_TEST = 0x0B71,
    GL_STENCIL_TEST = 0x0B90,
    GL_TEXTURE_2D = 0x0DE1,
    GL_TEXTURE_3D = 0x806F,
    GL_TEXTURE0 = 0x84C0,
    GL_RGBA = 0x1908,
    GL_FLOAT = 0x1406,
    GL_RGBA8 = 0x8058,
    GL_READ_ONLY = 0x8BAA,
    GL_RENDERBUFFER = 0x8D41,
    GL_DEPTH_ATTACHMENT = 0x8D00,
    GL_STENCIL_ATTACHMENT = 0x8D20,
    GL_SAMPLER_2D = 0x8B5E,
    GL_ACTIVE_UNIFORMS = 0x8B86,
    GL_NEAREST = 0x2600,
    GL_TRIANGLES = 4,
    GL_QUADS = 7
};

/* ------------------------------------------------------------------ */
/* Fake GL state and call log                                          */
/* ------------------------------------------------------------------ */
#define FG_MAX_FBO 33
#define FG_MAX_TEX 16
#define FG_MAX_ATT 8
#define FG_MAX_EVENTS 256
#define FG_MAX_PROGS 16
#define FG_MAX_UNIFORMS 4

enum {
    FG_EV_ENABLE = 1,
    FG_EV_DISABLE,
    FG_EV_COLOR_MASK,
    FG_EV_COLOR_MASKI,
    FG_EV_CLEAR,
    FG_EV_CLEAR_BUF_FV,
    FG_EV_BIND_FBO,
    FG_EV_DRAW_BUFFERS,
    FG_EV_BIND_IMAGE_TEX,
    FG_EV_READ_PIXELS,
    FG_EV_INVALIDATE_FBO,
    FG_EV_FBO_TEX2D,
    FG_EV_FBO_RB,
    FG_EV_FBO_TEX_LAYER,
    FG_EV_BLIT,
    FG_EV_FBO_TEX,
    FG_EV_NAMED_FBO_TEX,
    FG_EV_NAMED_FBO_RB,
    FG_EV_NAMED_FBO_TEX_LAYER,
    FG_EV_DELETE_TEX,
    FG_EV_DELETE_FBOS,
    FG_EV_DELETE_RBS,
    FG_EV_GEN_MIPMAP,
    FG_EV_GEN_TEX_MIPMAP,
    FG_EV_COPY_TEX_SUB2D,
    FG_EV_COPY_TEX2D
};

typedef struct {
    unsigned attachment_tex[FG_MAX_ATT];   /* attachment index -> texture id */
    unsigned char attachment_kind[FG_MAX_ATT]; /* 0 none, 1 2D texture, 2 RB, 3 texture layer */
    unsigned attachment_layer[FG_MAX_ATT]; /* layer index for a layered attachment */
    unsigned draw_buf_map[FG_MAX_ATT];     /* GL_DRAW_BUFFERi -> attachment enum / GL_NONE */
} FgFrame;

typedef struct {
    int clear_count;
    float last_clear[4];
    int last_clear_fbo;
    int last_clear_slot;
} FgTex;

typedef struct {
    int type;
    unsigned a;
    unsigned b;
    unsigned char mask[4];
    int scissor_on;
    int discard_on;
    unsigned fbo;
    unsigned slot;
    float value[4];
} FgEvent;

typedef struct {
    unsigned type; /* GL_SAMPLER_2D etc. */
    int size;      /* uniform array size from glGetActiveUniform */
    int unit;      /* sampler value from glGetUniformiv */
    char name[32];
} FgUniform;

typedef struct {
    int count;
    FgUniform u[FG_MAX_UNIFORMS];
} FgProg;

typedef struct {
    FgFrame frames[FG_MAX_FBO];
    FgTex texs[FG_MAX_TEX];
    FgProg progs[FG_MAX_PROGS];
    unsigned draw_fbo;
    unsigned read_fbo;
    int scissor_on;
    int discard_on;
    int blend_on;
    int depth_on;
    int stencil_on;
    unsigned char color_mask[4];
    float clear_color[4];
    unsigned rb_clear_count;
    unsigned layer_clear_count;
    unsigned layer_clear_tex;
    int layer_clear_layer;
    FgEvent events[FG_MAX_EVENTS];
    int nevents;
    int event_overflow;
} FgState;

static FgState fg;
static FgEvent fg_dummy;

static void fg_reset(void) {
    memset(&fg, 0, sizeof(fg));
    memset(&fg_dummy, 0, sizeof(fg_dummy));
    fg.color_mask[0] = 1;
    fg.color_mask[1] = 1;
    fg.color_mask[2] = 1;
    fg.color_mask[3] = 1;
    for (int f = 0; f < FG_MAX_FBO; ++f) {
        fg.frames[f].draw_buf_map[0] = GL_COLOR_ATTACHMENT0;
        for (int i = 1; i < FG_MAX_ATT; ++i) fg.frames[f].draw_buf_map[i] = GL_NONE;
    }
}

static void fg_log_reset(void) {
    fg.nevents = 0;
    fg.event_overflow = 0;
}

static FgEvent *fg_push_event(int type) {
    if (fg.nevents >= FG_MAX_EVENTS) {
        fg.event_overflow = 1;
        return &fg_dummy;
    }
    FgEvent *e = &fg.events[fg.nevents++];
    memset(e, 0, sizeof(*e));
    e->type = type;
    e->fbo = fg.draw_fbo;
    e->scissor_on = fg.scissor_on;
    e->discard_on = fg.discard_on;
    memcpy(e->mask, fg.color_mask, sizeof(e->mask));
    return e;
}

static void fg_mark_cleared(unsigned tex, const float *rgba, unsigned fbo, unsigned slot) {
    if (tex == 0 || tex >= FG_MAX_TEX) return;
    FgTex *t = &fg.texs[tex];
    t->clear_count++;
    t->last_clear_fbo = (int)fbo;
    t->last_clear_slot = (int)slot;
    for (int c = 0; c < 4; ++c) t->last_clear[c] = rgba ? rgba[c] : 0.0f;
}

static void fg_clear_target(FgFrame *fr, unsigned idx, const float *rgba, unsigned fbo,
                            unsigned slot) {
    if (fr == NULL || idx >= FG_MAX_ATT) return;
    switch (fr->attachment_kind[idx]) {
        case 1:
            fg_mark_cleared(fr->attachment_tex[idx], rgba, fbo, slot);
            break;
        case 2:
            fg.rb_clear_count++;
            break;
        case 3:
            fg.layer_clear_count++;
            fg.layer_clear_tex = fr->attachment_tex[idx];
            fg.layer_clear_layer = (int)fr->attachment_layer[idx];
            break;
        default:
            break;
    }
}

static FgFrame *fg_target_frame(unsigned target) {
    if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) {
        return (fg.draw_fbo < FG_MAX_FBO) ? &fg.frames[fg.draw_fbo] : NULL;
    }
    if (target == GL_READ_FRAMEBUFFER) {
        return (fg.read_fbo < FG_MAX_FBO) ? &fg.frames[fg.read_fbo] : NULL;
    }
    return NULL;
}

static void fg_set_cap(unsigned cap, int on) {
    switch (cap) {
        case GL_SCISSOR_TEST: fg.scissor_on = on; break;
        case GL_RASTERIZER_DISCARD: fg.discard_on = on; break;
        case GL_BLEND: fg.blend_on = on; break;
        case GL_DEPTH_TEST: fg.depth_on = on; break;
        case GL_STENCIL_TEST: fg.stencil_on = on; break;
        default: break;
    }
}

static void fg_bind_fbo(unsigned target, unsigned fbo) {
    if (target == GL_FRAMEBUFFER) {
        fg.draw_fbo = fbo;
        fg.read_fbo = fbo;
    } else if (target == GL_DRAW_FRAMEBUFFER) {
        fg.draw_fbo = fbo;
    } else if (target == GL_READ_FRAMEBUFFER) {
        fg.read_fbo = fbo;
    }
    FgEvent *e = fg_push_event(FG_EV_BIND_FBO);
    e->a = target;
    e->b = fbo;
    e->fbo = fg.draw_fbo;
}

static void fg_clear(unsigned mask) {
    FgEvent *e = fg_push_event(FG_EV_CLEAR);
    e->a = mask;
    if ((mask & GL_COLOR_BUFFER_BIT) != 0u && fg.draw_fbo < FG_MAX_FBO) {
        FgFrame *fr = &fg.frames[fg.draw_fbo];
        for (int slot = 0; slot < FG_MAX_ATT; ++slot) {
            unsigned buf = fr->draw_buf_map[slot];
            if (buf >= GL_COLOR_ATTACHMENT0 && buf < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
                fg_clear_target(fr, buf - GL_COLOR_ATTACHMENT0, fg.clear_color, fg.draw_fbo,
                                (unsigned)slot);
            }
        }
    }
}

static void fg_clear_buf_fv(unsigned buffer, int drawbuffer, const float *value) {
    FgEvent *e = fg_push_event(FG_EV_CLEAR_BUF_FV);
    e->a = buffer;
    e->slot = (drawbuffer >= 0) ? (unsigned)drawbuffer : 0xFFFFFFFFu;
    e->fbo = fg.draw_fbo;
    if (value != NULL) memcpy(e->value, value, sizeof(e->value));
    if (buffer == GL_COLOR && drawbuffer >= 0 && drawbuffer < FG_MAX_ATT && fg.draw_fbo < FG_MAX_FBO) {
        FgFrame *fr = &fg.frames[fg.draw_fbo];
        unsigned buf = fr->draw_buf_map[drawbuffer];
        if (buf >= GL_COLOR_ATTACHMENT0 && buf < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
            fg_clear_target(fr, buf - GL_COLOR_ATTACHMENT0, value, fg.draw_fbo,
                            (unsigned)drawbuffer);
        }
    }
}

static void fg_clear_color(float r, float g, float b, float a) {
    fg.clear_color[0] = r;
    fg.clear_color[1] = g;
    fg.clear_color[2] = b;
    fg.clear_color[3] = a;
}

static void fg_color_mask(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    FgEvent *e = fg_push_event(FG_EV_COLOR_MASK);
    e->mask[0] = r;
    e->mask[1] = g;
    e->mask[2] = b;
    e->mask[3] = a;
    fg.color_mask[0] = r;
    fg.color_mask[1] = g;
    fg.color_mask[2] = b;
    fg.color_mask[3] = a;
}

static void fg_color_maski(unsigned idx, unsigned char r, unsigned char g, unsigned char b,
                           unsigned char a) {
    FgEvent *e = fg_push_event(FG_EV_COLOR_MASKI);
    e->a = idx;
    e->mask[0] = r;
    e->mask[1] = g;
    e->mask[2] = b;
    e->mask[3] = a;
}

static void fg_enable(unsigned cap) {
    FgEvent *e = fg_push_event(FG_EV_ENABLE);
    e->a = cap;
    fg_set_cap(cap, 1);
}

static void fg_disable(unsigned cap) {
    FgEvent *e = fg_push_event(FG_EV_DISABLE);
    e->a = cap;
    fg_set_cap(cap, 0);
}

static unsigned char fg_is_enabled(unsigned cap) {
    switch (cap) {
        case GL_SCISSOR_TEST: return fg.scissor_on ? 1 : 0;
        case GL_RASTERIZER_DISCARD: return fg.discard_on ? 1 : 0;
        case GL_BLEND: return fg.blend_on ? 1 : 0;
        case GL_DEPTH_TEST: return fg.depth_on ? 1 : 0;
        case GL_STENCIL_TEST: return fg.stencil_on ? 1 : 0;
        default: return 0;
    }
}

static void fg_get_boolv(unsigned pname, unsigned char *out) {
    if (out == NULL) return;
    if (pname == GL_COLOR_WRITEMASK) {
        memcpy(out, fg.color_mask, sizeof(fg.color_mask));
        return;
    }
    out[0] = 0;
    out[1] = 0;
    out[2] = 0;
    out[3] = 0;
}

static void fg_get_floatv(unsigned pname, float *out) {
    if (out == NULL) return;
    if (pname == GL_COLOR_CLEAR_VALUE) {
        memcpy(out, fg.clear_color, sizeof(fg.clear_color));
        return;
    }
    out[0] = 0.0f;
    out[1] = 0.0f;
    out[2] = 0.0f;
    out[3] = 0.0f;
}

static void fg_get_intv(unsigned pname, int *out) {
    if (out == NULL) return;
    if (pname == GL_FRAMEBUFFER_BINDING) {
        *out = (int)fg.draw_fbo;
        return;
    }
    *out = 0;
}

static void fg_fbo_tex2d(unsigned target, unsigned attachment, unsigned textarget, unsigned texture,
                         int level) {
    (void)textarget;
    FgFrame *fr = fg_target_frame(target);
    if (fr != NULL && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        fr->attachment_tex[idx] = texture;
        fr->attachment_kind[idx] = (unsigned char)(texture != 0 ? 1 : 0);
        fr->attachment_layer[idx] = 0;
    }
    FgEvent *e = fg_push_event(FG_EV_FBO_TEX2D);
    e->a = attachment;
    e->b = texture;
    e->slot = (unsigned)level;
    e->fbo = (target == GL_READ_FRAMEBUFFER && fg.read_fbo < FG_MAX_FBO) ? fg.read_fbo : fg.draw_fbo;
}

static void fg_fbo_rb(unsigned target, unsigned attachment, unsigned rbtarget, unsigned rb) {
    (void)rbtarget;
    FgFrame *fr = fg_target_frame(target);
    if (fr != NULL && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        fr->attachment_tex[idx] = 0;
        fr->attachment_kind[idx] = (unsigned char)(rb != 0 ? 2 : 0);
        fr->attachment_layer[idx] = 0;
    }
    FgEvent *e = fg_push_event(FG_EV_FBO_RB);
    e->a = attachment;
    e->b = rb;
    e->fbo = (target == GL_READ_FRAMEBUFFER && fg.read_fbo < FG_MAX_FBO) ? fg.read_fbo : fg.draw_fbo;
}

static void fg_fbo_tex_layer(unsigned target, unsigned attachment, unsigned texture, int level,
                             int layer) {
    (void)level;
    FgFrame *fr = fg_target_frame(target);
    if (fr != NULL && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        fr->attachment_tex[idx] = texture;
        fr->attachment_kind[idx] = (unsigned char)(texture != 0 ? 3 : 0);
        fr->attachment_layer[idx] = (unsigned)layer;
    }
    FgEvent *e = fg_push_event(FG_EV_FBO_TEX_LAYER);
    e->a = attachment;
    e->b = texture;
    e->slot = (unsigned)layer;
    e->fbo = (target == GL_READ_FRAMEBUFFER && fg.read_fbo < FG_MAX_FBO) ? fg.read_fbo : fg.draw_fbo;
}

/* Generic glFramebufferTexture: texture target/2D-ness is recorded by the header
 * through glBindTexture; the fake only stores the direct texture attachment. */
static void fg_fbo_tex(unsigned target, unsigned attachment, unsigned texture, int level) {
    FgFrame *fr = fg_target_frame(target);
    if (fr != NULL && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        fr->attachment_tex[idx] = texture;
        fr->attachment_kind[idx] = (unsigned char)(texture != 0 ? 1 : 0);
        fr->attachment_layer[idx] = 0;
    }
    FgEvent *e = fg_push_event(FG_EV_FBO_TEX);
    e->a = attachment;
    e->b = texture;
    e->slot = (unsigned)level;
    e->fbo = (target == GL_READ_FRAMEBUFFER && fg.read_fbo < FG_MAX_FBO) ? fg.read_fbo : fg.draw_fbo;
}

static void fg_named_fbo_tex(unsigned fbo, unsigned attachment, unsigned texture, int level) {
    if (fbo < FG_MAX_FBO && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        FgFrame *fr = &fg.frames[fbo];
        fr->attachment_tex[idx] = texture;
        fr->attachment_kind[idx] = (unsigned char)(texture != 0 ? 1 : 0);
        fr->attachment_layer[idx] = 0;
    }
    FgEvent *e = fg_push_event(FG_EV_NAMED_FBO_TEX);
    e->a = attachment;
    e->b = texture;
    e->slot = (unsigned)level;
    e->fbo = fbo;
}

static void fg_named_fbo_rb(unsigned fbo, unsigned attachment, unsigned rbtarget, unsigned rb) {
    (void)rbtarget;
    if (fbo < FG_MAX_FBO && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        FgFrame *fr = &fg.frames[fbo];
        fr->attachment_tex[idx] = 0;
        fr->attachment_kind[idx] = (unsigned char)(rb != 0 ? 2 : 0);
        fr->attachment_layer[idx] = 0;
    }
    FgEvent *e = fg_push_event(FG_EV_NAMED_FBO_RB);
    e->a = attachment;
    e->b = rb;
    e->fbo = fbo;
}

static void fg_named_fbo_tex_layer(unsigned fbo, unsigned attachment, unsigned texture, int level,
                                   int layer) {
    (void)level;
    if (fbo < FG_MAX_FBO && attachment >= GL_COLOR_ATTACHMENT0 &&
        attachment < GL_COLOR_ATTACHMENT0 + FG_MAX_ATT) {
        unsigned idx = attachment - GL_COLOR_ATTACHMENT0;
        FgFrame *fr = &fg.frames[fbo];
        fr->attachment_tex[idx] = texture;
        fr->attachment_kind[idx] = (unsigned char)(texture != 0 ? 3 : 0);
        fr->attachment_layer[idx] = (unsigned)layer;
    }
    FgEvent *e = fg_push_event(FG_EV_NAMED_FBO_TEX_LAYER);
    e->a = attachment;
    e->b = texture;
    e->slot = (unsigned)layer;
    e->fbo = fbo;
}

static void fg_draw_buffers(int n, const unsigned *bufs) {
    if (fg.draw_fbo < FG_MAX_FBO) {
        FgFrame *fr = &fg.frames[fg.draw_fbo];
        for (int i = 0; i < FG_MAX_ATT; ++i) fr->draw_buf_map[i] = GL_NONE;
        if (n > 0 && bufs != NULL) {
            int c = (n < FG_MAX_ATT) ? n : FG_MAX_ATT;
            for (int i = 0; i < c; ++i) fr->draw_buf_map[i] = bufs[i];
        }
    }
    FgEvent *e = fg_push_event(FG_EV_DRAW_BUFFERS);
    e->a = (unsigned)(n > 0 ? n : 0);
    e->b = (n > 0 && bufs != NULL) ? bufs[0] : GL_NONE;
}

static void fg_bind_image_tex(unsigned unit, unsigned tex, int level, unsigned char layered, int layer,
                              unsigned access, unsigned fmt) {
    (void)level;
    (void)layered;
    (void)layer;
    (void)access;
    (void)fmt;
    FgEvent *e = fg_push_event(FG_EV_BIND_IMAGE_TEX);
    e->a = unit;
    e->b = tex;
}

static void fg_read_pixels(int x, int y, int w, int h, unsigned fmt, unsigned type, void *data) {
    (void)x;
    (void)y;
    (void)fmt;
    (void)type;
    (void)data;
    FgEvent *e = fg_push_event(FG_EV_READ_PIXELS);
    e->a = (unsigned)(w > 0 ? w : 0);
    e->b = (unsigned)(h > 0 ? h : 0);
}

static void fg_invalidate_fbo(unsigned target, int count, const unsigned *atts) {
    FgEvent *e = fg_push_event(FG_EV_INVALIDATE_FBO);
    e->a = target;
    e->b = (unsigned)(count > 0 ? count : 0);
    e->slot = (count > 0 && atts != NULL) ? atts[0] : GL_NONE;
}

static void fg_blit_fbo(int sx0, int sy0, int sx1, int sy1, int dx0, int dy0, int dx1, int dy1,
                        unsigned mask, unsigned filter) {
    (void)sx0;
    (void)sy0;
    (void)sx1;
    (void)sy1;
    (void)dx0;
    (void)dy0;
    (void)dx1;
    (void)dy1;
    FgEvent *e = fg_push_event(FG_EV_BLIT);
    e->a = mask;
    e->b = filter;
}

static void fg_delete_tex(int n, const unsigned *texs) {
    FgEvent *e = fg_push_event(FG_EV_DELETE_TEX);
    e->a = (unsigned)(n > 0 ? n : 0);
    e->b = (n > 0 && texs != NULL) ? texs[0] : 0;
}

static void fg_delete_fbos(int n, const unsigned *fbos) {
    FgEvent *e = fg_push_event(FG_EV_DELETE_FBOS);
    e->a = (unsigned)(n > 0 ? n : 0);
    e->b = (n > 0 && fbos != NULL) ? fbos[0] : 0;
}

static void fg_delete_rbs(int n, const unsigned *rbs) {
    FgEvent *e = fg_push_event(FG_EV_DELETE_RBS);
    e->a = (unsigned)(n > 0 ? n : 0);
    e->b = (n > 0 && rbs != NULL) ? rbs[0] : 0;
}

static void fg_gen_mipmap(unsigned target) {
    FgEvent *e = fg_push_event(FG_EV_GEN_MIPMAP);
    e->a = target;
}

static void fg_gen_tex_mipmap(unsigned tex) {
    FgEvent *e = fg_push_event(FG_EV_GEN_TEX_MIPMAP);
    e->a = tex;
}

static void fg_copy_tex_sub2d(unsigned target, int level, int xoff, int yoff, int x, int y,
                              int w, int h) {
    (void)xoff;
    (void)yoff;
    (void)x;
    (void)y;
    (void)h;
    FgEvent *e = fg_push_event(FG_EV_COPY_TEX_SUB2D);
    e->a = target;
    e->b = (unsigned)(w > 0 ? w : 0);
    e->slot = (unsigned)(level >= 0 ? level : 0);
}

static void fg_copy_tex2d(unsigned target, int level, unsigned ifmt, int x, int y, int w,
                          int h, int border) {
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    (void)border;
    FgEvent *e = fg_push_event(FG_EV_COPY_TEX2D);
    e->a = target;
    e->b = ifmt;
    e->slot = (unsigned)(level >= 0 ? level : 0);
}

static void fg_active_tex(unsigned unit) { (void)unit; }
static void fg_bind_tex(unsigned target, unsigned tex) {
    (void)target;
    (void)tex;
}

static void fg_prog_add_uniform(unsigned prog, unsigned type, int size, int unit, const char *name) {
    if (prog >= FG_MAX_PROGS) return;
    FgProg *p = &fg.progs[prog];
    if (p->count >= FG_MAX_UNIFORMS) return;
    FgUniform *u = &p->u[p->count];
    u->type = type;
    u->size = size;
    u->unit = unit;
    snprintf(u->name, sizeof(u->name), "%s", name != NULL ? name : "");
    p->count++;
}

static void fg_get_prog_iv(unsigned prog, unsigned pname, int *out) {
    if (out == NULL) return;
    if (prog < FG_MAX_PROGS && pname == GL_ACTIVE_UNIFORMS) {
        *out = fg.progs[prog].count;
        return;
    }
    *out = 0;
}

static void fg_get_active_uniform(unsigned prog, unsigned idx, int bufsize, int *length, int *size,
                                  unsigned *type, char *name) {
    int found = 0;
    if (prog < FG_MAX_PROGS && idx < (unsigned)fg.progs[prog].count) {
        const FgUniform *u = &fg.progs[prog].u[idx];
        if (length != NULL) *length = (int)strlen(u->name);
        if (size != NULL) *size = u->size;
        if (type != NULL) *type = u->type;
        if (name != NULL && bufsize > 0) snprintf(name, (size_t)bufsize, "%s", u->name);
        found = 1;
    }
    if (!found) {
        if (length != NULL) *length = 0;
        if (size != NULL) *size = 0;
        if (type != NULL) *type = 0;
        if (name != NULL && bufsize > 0) name[0] = '\0';
    }
}

static int fg_get_uniform_loc(unsigned prog, const char *name) {
    if (prog >= FG_MAX_PROGS || name == NULL) return -1;
    const FgProg *p = &fg.progs[prog];
    for (int i = 0; i < p->count; ++i) {
        if (strcmp(p->u[i].name, name) == 0) return i;
    }
    return -1;
}

static void fg_get_uniform_iv(unsigned prog, int loc, int *out) {
    if (out == NULL) return;
    if (prog < FG_MAX_PROGS && loc >= 0 && loc < fg.progs[prog].count) {
        *out = fg.progs[prog].u[loc].unit;
        return;
    }
    *out = 0;
}

static void fg_gen_queries(int n, unsigned *ids) {
    for (int i = 0; i < n && ids != NULL; ++i) ids[i] = (unsigned)(1000 + i);
}

static void fg_begin_query(unsigned target, unsigned id) {
    (void)target;
    (void)id;
}

static void fg_end_query(unsigned target) { (void)target; }

static void fg_get_query_obj64(unsigned id, unsigned pname, uint64_t *out) {
    (void)id;
    (void)pname;
    if (out != NULL) *out = 0;
}

static void fg_get_query_obj_int(unsigned id, unsigned pname, int *out) {
    (void)id;
    (void)pname;
    if (out != NULL) *out = 0;
}

/* ------------------------------------------------------------------ */
/* Fake OH_LOG_Print + quads context                                   */
/* ------------------------------------------------------------------ */
enum {
    LOG_APP = 0,
    LOG_INFO = 0,
    LOG_WARN = 1,
    LOG_ERROR = 2,
    LOG_DOMAIN = 0
};
static const char LOG_TAG[] = "MeowGlGuard";

#define MAX_LOGS 128
typedef struct {
    int level;
    char msg[256];
} LogRecord;
static LogRecord g_logs[MAX_LOGS];
static int g_log_count;

static int OH_LOG_Print(int app, int level, int domain, const char *tag, const char *fmt, ...) {
    (void)app;
    (void)domain;
    (void)tag;
    if (g_log_count >= MAX_LOGS) return 0;
    char clean[200];
    size_t j = 0;
    for (size_t i = 0; fmt[i] != '\0' && j + 2 < sizeof(clean); ++i) {
        if (fmt[i] == '%' && strncmp(fmt + i, "%{public}", 9) == 0) {
            clean[j++] = '%';
            i += 8;
        } else {
            clean[j++] = fmt[i];
        }
    }
    clean[j] = '\0';
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_logs[g_log_count].msg, sizeof(g_logs[g_log_count].msg), clean, ap);
    va_end(ap);
    g_logs[g_log_count].level = level;
    g_log_count++;
    return 0;
}

static void *g_mock_ctx = NULL;
static void *mock_current_ctx(void) { return g_mock_ctx; }

static GlProc meow_gl_real_proc(const char *name) {
    if (name == NULL) return NULL;
    if (strcmp(name, "glInvalidateFramebuffer") == 0) return (GlProc)fg_invalidate_fbo;
    if (strcmp(name, "glClear") == 0) return (GlProc)fg_clear;
    if (strcmp(name, "glClearBufferfv") == 0) return (GlProc)fg_clear_buf_fv;
    if (strcmp(name, "glBindFramebuffer") == 0) return (GlProc)fg_bind_fbo;
    if (strcmp(name, "glColorMask") == 0) return (GlProc)fg_color_mask;
    if (strcmp(name, "glEnable") == 0) return (GlProc)fg_enable;
    if (strcmp(name, "glDisable") == 0) return (GlProc)fg_disable;
    if (strcmp(name, "glGetIntegerv") == 0) return (GlProc)fg_get_intv;
    if (strcmp(name, "glGetFloatv") == 0) return (GlProc)fg_get_floatv;
    if (strcmp(name, "glIsEnabled") == 0) return (GlProc)fg_is_enabled;
    if (strcmp(name, "glGetBooleanv") == 0) return (GlProc)fg_get_boolv;
    if (strcmp(name, "glGetProgramiv") == 0) return (GlProc)fg_get_prog_iv;
    if (strcmp(name, "glGetActiveUniform") == 0) return (GlProc)fg_get_active_uniform;
    if (strcmp(name, "glGetUniformLocation") == 0) return (GlProc)fg_get_uniform_loc;
    if (strcmp(name, "glGetUniformiv") == 0) return (GlProc)fg_get_uniform_iv;
    if (strcmp(name, "glGenQueries") == 0) return (GlProc)fg_gen_queries;
    if (strcmp(name, "glBeginQuery") == 0) return (GlProc)fg_begin_query;
    if (strcmp(name, "glEndQuery") == 0) return (GlProc)fg_end_query;
    if (strcmp(name, "glGetQueryObjectui64v") == 0) return (GlProc)fg_get_query_obj64;
    if (strcmp(name, "glGetQueryObjectiv") == 0) return (GlProc)fg_get_query_obj_int;
    if (strcmp(name, "glDeleteRenderbuffers") == 0) return (GlProc)fg_delete_rbs;
    if (strcmp(name, "glDeleteRenderbuffersEXT") == 0) return (GlProc)fg_delete_rbs;
    if (strcmp(name, "glGenerateMipmap") == 0 || strcmp(name, "glGenerateMipmapEXT") == 0)
        return (GlProc)fg_gen_mipmap;
    if (strcmp(name, "glGenerateTextureMipmap") == 0) return (GlProc)fg_gen_tex_mipmap;
    if (strcmp(name, "glCopyTexSubImage2D") == 0) return (GlProc)fg_copy_tex_sub2d;
    if (strcmp(name, "glCopyTexImage2D") == 0) return (GlProc)fg_copy_tex2d;
    return NULL;
}

#define MEOW_QUADS_CURRENT_CTX mock_current_ctx
#include "meowglperf.h"

/* ------------------------------------------------------------------ */
/* Test harness                                                        */
/* ------------------------------------------------------------------ */
static const char *g_scenario = "?";
static char g_scenario_buf[96];
static int g_checks = 0;

#define CHECK(cond)                                                               \
    do {                                                                          \
        g_checks++;                                                               \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL [%s] line %d: %s\n", g_scenario, __LINE__, #cond); \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

typedef void (*FnBindFbo)(unsigned, unsigned);
typedef void (*FnFboTex2D)(unsigned, unsigned, unsigned, unsigned, int);
typedef void (*FnDrawBuffers)(int, const unsigned *);
typedef void (*FnClear)(unsigned);
typedef void (*FnClearColor)(float, float, float, float);
typedef void (*FnColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);
typedef void (*FnColorMaski)(unsigned, unsigned char, unsigned char, unsigned char, unsigned char);
typedef void (*FnBindImageTex)(unsigned, unsigned, int, unsigned char, int, unsigned, unsigned);
typedef void (*FnReadPixels)(int, int, int, int, unsigned, unsigned, void *);
typedef void (*FnActiveTex)(unsigned);
typedef void (*FnBindTex)(unsigned, unsigned);
typedef void (*FnFboRb)(unsigned, unsigned, unsigned, unsigned);
typedef void (*FnFboTexLayer)(unsigned, unsigned, unsigned, int, int);
typedef void (*FnClearBufFv)(unsigned, int, const float *);
typedef void (*FnBlitFbo)(int, int, int, int, int, int, int, int, unsigned, unsigned);
typedef void (*FnFboTex)(unsigned, unsigned, unsigned, int);
typedef void (*FnNamedFboTex)(unsigned, unsigned, unsigned, int);
typedef void (*FnNamedFboRb)(unsigned, unsigned, unsigned, unsigned);
typedef void (*FnNamedFboTexLayer)(unsigned, unsigned, unsigned, int, int);
typedef void (*FnDeleteTex)(int, const unsigned *);
typedef void (*FnDeleteFbos)(int, const unsigned *);
typedef void (*FnDeleteRbs)(int, const unsigned *);
typedef void (*FnGenMipmap)(unsigned);
typedef void (*FnCopyTexSub2D)(unsigned, int, int, int, int, int, int, int);
typedef void (*FnCopyTex2D)(unsigned, int, unsigned, int, int, int, int, int);

static FnBindFbo app_bind_fbo;
static FnFboTex2D app_fbo_tex2d;
static FnDrawBuffers app_draw_buffers;
static FnClear app_clear;
static FnClearColor app_clear_color;
static FnColorMask app_color_mask;
static FnColorMaski app_color_maski;
static FnBindImageTex app_bind_image_tex;
static FnReadPixels app_read_pixels;
static FnActiveTex app_active_tex;
static FnBindTex app_bind_tex;
static FnFboRb app_fbo_rb;
static FnFboTexLayer app_fbo_tex_layer;
static FnClearBufFv app_clear_buf_fv;
static FnBlitFbo app_blit_fbo;
static FnFboTex app_fbo_tex;
static FnNamedFboTex app_named_fbo_tex;
static FnNamedFboRb app_named_fbo_rb;
static FnNamedFboTexLayer app_named_fbo_tex_layer;
static FnDeleteTex app_delete_tex;
static FnDeleteFbos app_delete_fbos;
static FnDeleteRbs app_delete_rbs;
static FnDeleteRbs app_delete_rbs_ext;
static FnGenMipmap app_gen_mipmap;
static FnGenMipmap app_gen_tex_mipmap;
static FnCopyTexSub2D app_copy_tex_sub2d;
static FnCopyTex2D app_copy_tex2d;
static int g_ctx_token;
static int g_ctx_pool[8];

static const FgEvent *ev_find(int type, int nth) {
    int seen = 0;
    for (int i = 0; i < fg.nevents; ++i) {
        if (fg.events[i].type == type) {
            if (seen == nth) return &fg.events[i];
            ++seen;
        }
    }
    return NULL;
}

static int ev_count(int type) {
    int n = 0;
    for (int i = 0; i < fg.nevents; ++i) {
        if (fg.events[i].type == type) ++n;
    }
    return n;
}

static void dump_events(const char *what) {
    fprintf(stderr, "events for %s (%d, overflow=%d):\n", what, fg.nevents, fg.event_overflow);
    for (int i = 0; i < fg.nevents; ++i) {
        const FgEvent *e = &fg.events[i];
        fprintf(stderr,
                "  [%d] type=%d a=0x%x b=0x%x fbo=%u slot=%u scissor=%d discard=%d "
                "mask=%u%u%u%u\n",
                i, e->type, e->a, e->b, e->fbo, e->slot, e->scissor_on, e->discard_on,
                (unsigned)e->mask[0], (unsigned)e->mask[1], (unsigned)e->mask[2],
                (unsigned)e->mask[3]);
    }
}

static void expect_events(const char *what, const int *types, int n) {
    CHECK(!fg.event_overflow);
    if (fg.nevents != n) {
        dump_events(what);
        CHECK(fg.nevents == n);
    }
    for (int i = 0; i < n; ++i) {
        if (fg.events[i].type != types[i]) {
            dump_events(what);
            fprintf(stderr, "event[%d] mismatch for %s: got %d want %d\n", i, what,
                    fg.events[i].type, types[i]);
            CHECK(0);
        }
    }
}

static void expect_mask(const FgEvent *e, unsigned char r, unsigned char g, unsigned char b,
                        unsigned char a) {
    CHECK(e != NULL);
    CHECK(e->mask[0] == r && e->mask[1] == g && e->mask[2] == b && e->mask[3] == a);
}

static void expect_tex_clear(unsigned tex, float r, float g, float b, float a, int expected_count) {
    CHECK(tex > 0 && tex < FG_MAX_TEX);
    const FgTex *t = &fg.texs[tex];
    CHECK(t->clear_count == expected_count);
    CHECK(t->last_clear[0] == r);
    CHECK(t->last_clear[1] == g);
    CHECK(t->last_clear[2] == b);
    CHECK(t->last_clear[3] == a);
}

static void expect_clear_event(const FgEvent *clr, unsigned fbo, unsigned slot, float r, float g,
                               float b, float a) {
    CHECK(clr != NULL);
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == slot);
    CHECK(clr->fbo == fbo);
    CHECK(clr->scissor_on == 0);
    CHECK(clr->discard_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(clr->value[0] == r && clr->value[1] == g && clr->value[2] == b && clr->value[3] == a);
}

static const char *log_find_from(int start, const char *needle) {
    for (int i = start; i < g_log_count; ++i) {
        if (strstr(g_logs[i].msg, needle) != NULL) return g_logs[i].msg;
    }
    return NULL;
}

static int log_count_warn_from(int start) {
    int n = 0;
    for (int i = start; i < g_log_count; ++i) {
        if (g_logs[i].level == LOG_WARN) n++;
    }
    return n;
}

static const char *warn_find_from(int start, const char *needle) {
    for (int i = start; i < g_log_count; ++i) {
        if (g_logs[i].level == LOG_WARN && strstr(g_logs[i].msg, needle) != NULL) {
            return g_logs[i].msg;
        }
    }
    return NULL;
}

static void app_enable(unsigned cap, int on) {
    /* quads forwards glEnable/glDisable to perf_note_enable before the real call. */
    perf_note_enable(cap, on);
    if (on) {
        fg_enable(cap);
    } else {
        fg_disable(cap);
    }
}

static void runtime_init(int expect_fbo0) {
    fg_reset();
    memset(&g_perf_tls, 0, sizeof(g_perf_tls));
    g_perf_tls.color_mask_full = 1;
    g_perf_tls.color_mask[0] = 1;
    g_perf_tls.color_mask[1] = 1;
    g_perf_tls.color_mask[2] = 1;
    g_perf_tls.color_mask[3] = 1;
    g_perf_tls.clear_color_known = 1;
    g_perf_tls.draw_buf_n = 1;
    g_perf_tls.draw_bufs[0] = GL_COLOR_ATTACHMENT0;
    g_log_count = 0;
    g_mock_ctx = &g_ctx_token;

    perf_init(1);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_fbo0_inv == expect_fbo0);

    app_bind_fbo = (FnBindFbo)perf_wrap("glBindFramebuffer", (GlProc)fg_bind_fbo);
    app_fbo_tex2d = (FnFboTex2D)perf_wrap("glFramebufferTexture2D", (GlProc)fg_fbo_tex2d);
    app_draw_buffers = (FnDrawBuffers)perf_wrap("glDrawBuffers", (GlProc)fg_draw_buffers);
    app_clear = (FnClear)perf_wrap("glClear", (GlProc)fg_clear);
    app_clear_color = (FnClearColor)perf_wrap("glClearColor", (GlProc)fg_clear_color);
    app_color_mask = (FnColorMask)perf_wrap("glColorMask", (GlProc)fg_color_mask);
    app_color_maski = (FnColorMaski)perf_wrap("glColorMaski", (GlProc)fg_color_maski);
    app_bind_image_tex = (FnBindImageTex)perf_wrap("glBindImageTexture", (GlProc)fg_bind_image_tex);
    app_read_pixels = (FnReadPixels)perf_wrap("glReadPixels", (GlProc)fg_read_pixels);
    app_active_tex = (FnActiveTex)perf_wrap("glActiveTexture", (GlProc)fg_active_tex);
    app_bind_tex = (FnBindTex)perf_wrap("glBindTexture", (GlProc)fg_bind_tex);
    app_fbo_rb = (FnFboRb)perf_wrap("glFramebufferRenderbuffer", (GlProc)fg_fbo_rb);
    app_fbo_tex_layer =
        (FnFboTexLayer)perf_wrap("glFramebufferTextureLayer", (GlProc)fg_fbo_tex_layer);
    app_clear_buf_fv = (FnClearBufFv)perf_wrap("glClearBufferfv", (GlProc)fg_clear_buf_fv);
    app_blit_fbo = (FnBlitFbo)perf_wrap("glBlitFramebuffer", (GlProc)fg_blit_fbo);
    app_fbo_tex = (FnFboTex)perf_wrap("glFramebufferTexture", (GlProc)fg_fbo_tex);
    app_named_fbo_tex = (FnNamedFboTex)perf_wrap("glNamedFramebufferTexture", (GlProc)fg_named_fbo_tex);
    app_named_fbo_rb =
        (FnNamedFboRb)perf_wrap("glNamedFramebufferRenderbuffer", (GlProc)fg_named_fbo_rb);
    app_named_fbo_tex_layer = (FnNamedFboTexLayer)perf_wrap("glNamedFramebufferTextureLayer",
                                                           (GlProc)fg_named_fbo_tex_layer);
    app_delete_tex = (FnDeleteTex)perf_wrap("glDeleteTextures", (GlProc)fg_delete_tex);
    app_delete_fbos = (FnDeleteFbos)perf_wrap("glDeleteFramebuffers", (GlProc)fg_delete_fbos);
    app_delete_rbs = (FnDeleteRbs)perf_wrap("glDeleteRenderbuffers", (GlProc)fg_delete_rbs);
    app_delete_rbs_ext =
        (FnDeleteRbs)perf_wrap("glDeleteRenderbuffersEXT", (GlProc)fg_delete_rbs);
    app_gen_mipmap = (FnGenMipmap)perf_wrap("glGenerateMipmap", (GlProc)fg_gen_mipmap);
    app_gen_tex_mipmap =
        (FnGenMipmap)perf_wrap("glGenerateTextureMipmap", (GlProc)fg_gen_tex_mipmap);
    app_copy_tex_sub2d =
        (FnCopyTexSub2D)perf_wrap("glCopyTexSubImage2D", (GlProc)fg_copy_tex_sub2d);
    app_copy_tex2d = (FnCopyTex2D)perf_wrap("glCopyTexImage2D", (GlProc)fg_copy_tex2d);

    CHECK(app_bind_fbo != NULL && app_bind_fbo != (FnBindFbo)fg_bind_fbo);
    CHECK(app_fbo_tex2d != NULL && app_fbo_tex2d != (FnFboTex2D)fg_fbo_tex2d);
    CHECK(app_draw_buffers != NULL && app_draw_buffers != (FnDrawBuffers)fg_draw_buffers);
    CHECK(app_clear != NULL && app_clear != (FnClear)fg_clear);
    CHECK(app_clear_color != NULL && app_clear_color != (FnClearColor)fg_clear_color);
    CHECK(app_color_mask != NULL && app_color_mask != (FnColorMask)fg_color_mask);
    CHECK(app_color_maski != NULL && app_color_maski != (FnColorMaski)fg_color_maski);
    CHECK(app_bind_image_tex != NULL && app_bind_image_tex != (FnBindImageTex)fg_bind_image_tex);
    CHECK(app_read_pixels != NULL && app_read_pixels != (FnReadPixels)fg_read_pixels);
    CHECK(app_active_tex != NULL && app_active_tex != (FnActiveTex)fg_active_tex);
    CHECK(app_bind_tex != NULL && app_bind_tex != (FnBindTex)fg_bind_tex);
    CHECK(app_fbo_rb != NULL && app_fbo_rb != (FnFboRb)fg_fbo_rb);
    CHECK(app_fbo_tex_layer != NULL && app_fbo_tex_layer != (FnFboTexLayer)fg_fbo_tex_layer);
    CHECK(app_clear_buf_fv != NULL && app_clear_buf_fv != (FnClearBufFv)fg_clear_buf_fv);
    CHECK(app_blit_fbo != NULL && app_blit_fbo != (FnBlitFbo)fg_blit_fbo);
    CHECK(app_fbo_tex != NULL && app_fbo_tex != (FnFboTex)fg_fbo_tex);
    CHECK(app_named_fbo_tex != NULL && app_named_fbo_tex != (FnNamedFboTex)fg_named_fbo_tex);
    CHECK(app_named_fbo_rb != NULL && app_named_fbo_rb != (FnNamedFboRb)fg_named_fbo_rb);
    CHECK(app_named_fbo_tex_layer != NULL &&
          app_named_fbo_tex_layer != (FnNamedFboTexLayer)fg_named_fbo_tex_layer);
    CHECK(app_delete_tex != NULL && app_delete_tex != (FnDeleteTex)fg_delete_tex);
    CHECK(app_delete_fbos != NULL && app_delete_fbos != (FnDeleteFbos)fg_delete_fbos);
    CHECK(app_delete_rbs != NULL && app_delete_rbs != (FnDeleteRbs)fg_delete_rbs);
    CHECK(app_delete_rbs_ext != NULL && app_delete_rbs_ext != (FnDeleteRbs)fg_delete_rbs);
    CHECK(app_gen_mipmap != NULL && app_gen_mipmap != (FnGenMipmap)fg_gen_mipmap);
    CHECK(app_gen_tex_mipmap != NULL && app_gen_tex_mipmap != (FnGenMipmap)fg_gen_tex_mipmap);
    CHECK(app_copy_tex_sub2d != NULL &&
          app_copy_tex_sub2d != (FnCopyTexSub2D)fg_copy_tex_sub2d);
    CHECK(app_copy_tex2d != NULL && app_copy_tex2d != (FnCopyTex2D)fg_copy_tex2d);

    perf_note_use_program(0);
}

static void setup_single_att(unsigned fbo, unsigned tex, int hole) {
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };
    unsigned two[2] = { GL_NONE, GL_COLOR_ATTACHMENT0 };
    app_bind_fbo(GL_FRAMEBUFFER, fbo);
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (hole) {
        app_draw_buffers(2, two);
    } else {
        app_draw_buffers(1, one);
    }
}

static void setup_pending_clear(unsigned fbo, unsigned tex, int hole, float r, float g, float b,
                                float a) {
    setup_single_att(fbo, tex, hole);
    app_clear_color(r, g, b, a);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.texs[tex].clear_count == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[tex].pending_clear == 1);
    CHECK(g_perf_tls.texs[tex].pending_fbo == fbo);
    CHECK(g_perf_tls.texs[tex].clean == 1);
}

/* Mark every sampler unit as known with texture 0, then callers override the
 * units they care about.  This lets a test distinguish "flushed because the
 * sampler mapping is conservative" from "flushed because an arbitrary unit
 * was still unknown". */
static void bind_known_empty_units(void) {
    for (unsigned u = 0; u < PERF_MAX_TEX_UNITS; ++u) {
        app_active_tex(GL_TEXTURE0 + u);
        app_bind_tex(GL_TEXTURE_2D, 0);
    }
}

static void scenario_flush_scissor(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.25f, 0.5f, 0.75f, 1.0f);
    CHECK(g_perf_tls.texs[1].pending_slot == 0);

    app_enable(GL_SCISSOR_TEST, 1);
    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_DISABLE, FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                        FG_EV_ENABLE };
    expect_events("flush-scissor", seq, 5);
    CHECK(fg.events[0].a == GL_SCISSOR_TEST);
    expect_mask(&fg.events[1], 1, 1, 1, 1);
    const FgEvent *clr = &fg.events[2];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    CHECK(clr->discard_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(clr->value[0] == 0.25f && clr->value[1] == 0.5f && clr->value[2] == 0.75f &&
          clr->value[3] == 1.0f);
    expect_mask(&fg.events[3], 1, 1, 1, 1);
    CHECK(fg.events[4].a == GL_SCISSOR_TEST);

    expect_tex_clear(1, 0.25f, 0.5f, 0.75f, 1.0f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.texs[1].pending_clear == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_merged == 0);
    CHECK(fg.scissor_on == 1);
    CHECK(fg.color_mask[0] == 1 && fg.color_mask[1] == 1 && fg.color_mask[2] == 1 &&
          fg.color_mask[3] == 1);
    CHECK(fg.draw_fbo == 10);
    CHECK(g_perf_tls.scissor_on == 1);
}

static void scenario_flush_mask(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.125f, 0.25f, 0.5f, 0.75f);

    app_color_mask(1, 1, 1, 0);
    CHECK(g_perf_tls.color_mask_full == 0);
    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK };
    expect_events("flush-mask", seq, 3);
    expect_mask(&fg.events[0], 1, 1, 1, 1);
    const FgEvent *clr = &fg.events[1];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    CHECK(clr->discard_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(clr->value[0] == 0.125f && clr->value[1] == 0.25f && clr->value[2] == 0.5f &&
          clr->value[3] == 0.75f);
    expect_mask(&fg.events[2], 1, 1, 1, 0);

    expect_tex_clear(1, 0.125f, 0.25f, 0.5f, 0.75f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_merged == 0);
    CHECK(g_perf_tls.color_mask_full == 0);
    CHECK(fg.color_mask[0] == 1 && fg.color_mask[1] == 1 && fg.color_mask[2] == 1 &&
          fg.color_mask[3] == 0);
    CHECK(fg.scissor_on == 0);
    CHECK(fg.draw_fbo == 10);
}

static void scenario_flush_restore(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.5f, 0.25f, 0.125f, 1.0f);

    app_enable(GL_SCISSOR_TEST, 1);
    app_color_mask(1, 0, 1, 0);
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    fg_log_reset();
    app_read_pixels(0, 0, 32, 32, GL_RGBA, GL_FLOAT, NULL);

    const int seq[] = { FG_EV_DISABLE,        FG_EV_COLOR_MASK, FG_EV_BIND_FBO,
                        FG_EV_CLEAR_BUF_FV,   FG_EV_BIND_FBO,   FG_EV_COLOR_MASK,
                        FG_EV_ENABLE,         FG_EV_READ_PIXELS };
    expect_events("flush-restore", seq, 8);
    CHECK(fg.events[0].a == GL_SCISSOR_TEST);
    expect_mask(&fg.events[1], 1, 1, 1, 1);
    CHECK(fg.events[2].a == GL_DRAW_FRAMEBUFFER && fg.events[2].b == 10);
    const FgEvent *clr = &fg.events[3];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    CHECK(clr->discard_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(fg.events[4].a == GL_DRAW_FRAMEBUFFER && fg.events[4].b == 20);
    expect_mask(&fg.events[5], 1, 0, 1, 0);
    CHECK(fg.events[6].a == GL_SCISSOR_TEST);

    expect_tex_clear(1, 0.5f, 0.25f, 0.125f, 1.0f, 1);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(fg.draw_fbo == 20);
    CHECK(fg.scissor_on == 1);
    CHECK(fg.color_mask[0] == 1 && fg.color_mask[1] == 0 && fg.color_mask[2] == 1 &&
          fg.color_mask[3] == 0);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_merged == 0);
}

static void scenario_hole_materialize(void) {
    runtime_init(0);
    setup_single_att(10, 1, 1);
    CHECK(g_perf_tls.fbos[10].draw_buf_n == 1);
    CHECK(g_perf_tls.fbos[10].draw_buf_idx[0] == 0);
    CHECK(g_perf_tls.fbos[10].draw_buf_slot[0] == 1);
    CHECK(fg.frames[10].draw_buf_map[0] == GL_NONE);
    CHECK(fg.frames[10].draw_buf_map[1] == GL_COLOR_ATTACHMENT0);

    app_clear_color(0.1f, 0.2f, 0.3f, 0.4f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 1);
    CHECK(g_perf_tls.texs[1].pending_slot == 1);
    CHECK(g_perf_tls.texs[1].pending_fbo == 10);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(fg.texs[1].clear_count == 0);

    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_CLEAR_BUF_FV };
    expect_events("hole-materialize", seq, 1);
    const FgEvent *clr = &fg.events[0];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 1);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    CHECK(clr->discard_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(clr->value[0] == 0.1f && clr->value[1] == 0.2f && clr->value[2] == 0.3f &&
          clr->value[3] == 0.4f);
    CHECK(ev_find(FG_EV_CLEAR_BUF_FV, 1) == NULL);

    expect_tex_clear(1, 0.1f, 0.2f, 0.3f, 0.4f, 1);
    CHECK(fg.texs[1].last_clear_slot == 1);
    CHECK(fg.texs[1].last_clear_fbo == 10);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.texs[1].pending_clear == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_merged == 1);
    CHECK(g_perf_tls.clr_flushed == 0);
}

static void scenario_hole_flush(void) {
    runtime_init(0);
    setup_single_att(10, 1, 1);
    app_clear_color(0.6f, 0.7f, 0.8f, 0.9f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_slot == 1);
    CHECK(fg.texs[1].clear_count == 0);

    fg_log_reset();
    app_read_pixels(0, 0, 16, 16, GL_RGBA, GL_FLOAT, NULL);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                        FG_EV_READ_PIXELS };
    expect_events("hole-flush", seq, 4);
    const FgEvent *clr = &fg.events[1];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 1);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    CHECK(clr->discard_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(ev_count(FG_EV_CLEAR_BUF_FV) == 1);

    expect_tex_clear(1, 0.6f, 0.7f, 0.8f, 0.9f, 1);
    CHECK(fg.texs[1].last_clear_slot == 1);
    CHECK(fg.texs[1].last_clear_fbo == 10);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_merged == 0);
    CHECK(g_perf_tls.draw_fbo == 10);
    CHECK(fg.draw_fbo == 10);
}

static void scenario_colormaski(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.2f, 0.4f, 0.6f, 0.8f);
    app_enable(GL_SCISSOR_TEST, 1);

    fg_log_reset();
    app_color_maski(0, 1, 1, 1, 1);

    const int seq[] = { FG_EV_DISABLE,   FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV,
                        FG_EV_COLOR_MASK, FG_EV_ENABLE,    FG_EV_COLOR_MASKI };
    expect_events("colormaski flush", seq, 6);
    CHECK(fg.events[0].a == GL_SCISSOR_TEST);
    const FgEvent *clr = &fg.events[2];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(fg.events[5].a == 0);
    expect_mask(&fg.events[5], 1, 1, 1, 1);

    expect_tex_clear(1, 0.2f, 0.4f, 0.6f, 0.8f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.color_maski_seen == 1);
    CHECK(g_perf_tls.color_mask_full == 0);
    CHECK(fg.scissor_on == 1);

    /* Restore every ordinary clear precondition; glColorMaski must still keep
     * the optimization off for the rest of the context. */
    app_enable(GL_SCISSOR_TEST, 0);
    app_color_mask(1, 1, 1, 1);
    CHECK(g_perf_tls.scissor_on == 0);
    CHECK(g_perf_tls.color_mask_full == 0);
    app_clear_color(0.9f, 0.8f, 0.7f, 0.6f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);

    const int seq2[] = { FG_EV_CLEAR };
    expect_events("colormaski future clear", seq2, 1);
    CHECK(fg.events[0].a == GL_COLOR_BUFFER_BIT);
    expect_tex_clear(1, 0.9f, 0.8f, 0.7f, 0.6f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);
    CHECK(g_perf_tls.texs[1].clean == 0);
}

static void scenario_bindimage(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.3f, 0.5f, 0.7f, 0.9f);

    fg_log_reset();
    app_bind_image_tex(0, 1, 0, 0, 0, GL_READ_ONLY, GL_RGBA8);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                        FG_EV_BIND_IMAGE_TEX };
    expect_events("bindimage flush", seq, 4);
    const FgEvent *clr = &fg.events[1];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    CHECK(fg.events[3].a == 0);
    CHECK(fg.events[3].b == 1);

    expect_tex_clear(1, 0.3f, 0.5f, 0.7f, 0.9f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.image_bindings_seen == 1);
    CHECK(g_perf_tls.texs[1].clean == 0);

    app_clear_color(0.8f, 0.6f, 0.4f, 0.2f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int seq2[] = { FG_EV_CLEAR };
    expect_events("bindimage future clear", seq2, 1);
    expect_tex_clear(1, 0.8f, 0.6f, 0.4f, 0.2f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);

    /* A second identical clear must execute too (no redundant-clear skip). */
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("bindimage second identical clear", seq2, 1);
    expect_tex_clear(1, 0.8f, 0.6f, 0.4f, 0.2f, 3);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 2);
}

static void scenario_popattrib(void) {
    runtime_init(1);
    setup_single_att(20, 2, 0);
    setup_pending_clear(10, 1, 0, 0.4f, 0.3f, 0.2f, 0.1f);
    app_enable(GL_SCISSOR_TEST, 1);

    fg_log_reset();
    perf_note_pop_attrib();

    const int seq[] = { FG_EV_DISABLE, FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV,
                        FG_EV_COLOR_MASK, FG_EV_ENABLE };
    expect_events("popattrib flush", seq, 5);
    const FgEvent *clr = &fg.events[2];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    expect_tex_clear(1, 0.4f, 0.3f, 0.2f, 0.1f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clear_color_known == 0);
    CHECK(g_perf_tls.color_mask_full == 0);
    CHECK(g_perf_tls.color_mask[0] == 0);
    CHECK(g_perf_tls.color_mask[1] == 0);
    CHECK(g_perf_tls.color_mask[2] == 0);
    CHECK(g_perf_tls.color_mask[3] == 0);
    CHECK(g_perf_tls.scissor_on == 1);
    CHECK(g_perf_tls.blend_on == 1);
    CHECK(g_perf_tls.depth_on == 1);
    CHECK(g_perf_tls.stencil_on == 1);
    CHECK(g_perf_tls.rasterizer_discard_on == 1);
    CHECK(g_perf_tls.vp_known == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);
    CHECK(g_perf_tls.draw_fbo == 0);
    CHECK(g_perf_tls.read_fbo == 0);
    CHECK(g_perf_tls.draw_buf_n == 0);
    for (int i = 0; i < 8; ++i) CHECK(g_perf_tls.draw_bufs[i] == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(g_perf_tls.fbos[10].draw_buf_n == 0);
    CHECK(g_perf_tls.fbos[20].unsafe == 1);
    CHECK(g_perf_tls.fbos[20].draw_buf_n == 0);
    for (unsigned u = 0; u < PERF_MAX_TEX_UNITS; ++u) {
        CHECK(g_perf_tls.bound_tex2d_known[u] == 0);
    }
    CHECK(fg.scissor_on == 1);

    /* glPopAttrib may restore depth/stencil/discard/viewport/FBO state; the
     * conservative snapshot must suppress the next FBO0 fullscreen invalidation. */
    CHECK(g_perf_fbo0_inv == 1);
    fg_log_reset();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);

    /* State after glPopAttrib is unknown to perf, so a later clear must run
     * immediately instead of being deferred/skipped. */
    app_clear_color(0.7f, 0.6f, 0.5f, 0.4f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int seq2[] = { FG_EV_CLEAR };
    expect_events("popattrib future clear", seq2, 1);
    expect_tex_clear(1, 0.7f, 0.6f, 0.5f, 0.4f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);
}

static void scenario_upload(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.15f, 0.35f, 0.55f, 0.75f);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 1);
    CHECK(g_perf_tls.active_tex_unit == 0);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1);
    CHECK(g_perf_tls.bound_tex2d[0] == 1);

    fg_log_reset();
    perf_note_tex_upload(GL_TEXTURE_2D);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK };
    expect_events("upload flush", seq, 3);
    const FgEvent *clr = &fg.events[1];
    CHECK(clr->a == GL_COLOR);
    CHECK(clr->slot == 0);
    CHECK(clr->fbo == 10);
    CHECK(clr->scissor_on == 0);
    expect_mask(clr, 1, 1, 1, 1);
    expect_tex_clear(1, 0.15f, 0.35f, 0.55f, 0.75f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.texs[1].clean == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
}

static void setup_fbo0_fullscreen(void) {
    app_bind_fbo(GL_FRAMEBUFFER, 0);
    app_enable(GL_BLEND, 0);
    app_enable(GL_SCISSOR_TEST, 0);
    app_enable(GL_DEPTH_TEST, 0);
    app_enable(GL_STENCIL_TEST, 0);
    app_enable(GL_RASTERIZER_DISCARD, 0);
    app_color_mask(1, 1, 1, 1);
    g_perf_tls.vp_x = 0;
    g_perf_tls.vp_y = 0;
    g_perf_tls.vp_w = 640;
    g_perf_tls.vp_h = 480;
    g_perf_tls.vp_known = 1;
    g_perf_tls.fbo_drawn = 0;
    CHECK(g_perf_tls.draw_fbo == 0);
    CHECK(g_perf_tls.color_mask_full == 1);
    CHECK(g_perf_tls.color_maski_seen == 0);
    CHECK(g_perf_tls.stencil_on == 0);
    CHECK(g_perf_tls.rasterizer_discard_on == 0);
    fg_log_reset();
}

static void scenario_fbo0_off(void) {
    runtime_init(0);
    setup_fbo0_fullscreen();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);
}

static void scenario_fbo0_on(void) {
    runtime_init(1);
    setup_fbo0_fullscreen();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 1);
    const FgEvent *inv = ev_find(FG_EV_INVALIDATE_FBO, 0);
    CHECK(inv != NULL);
    CHECK(inv->a == GL_FRAMEBUFFER);
    CHECK(inv->b == 1);
    CHECK(inv->slot == GL_COLOR);
    CHECK(g_perf_tls.inv_hits == 1);
    CHECK(g_perf_tls.fbo0_inv_hits == 1);
    CHECK(g_perf_tls.fbo_drawn == 1);
}

/* ---- review2 P2-2: sticky opt-outs set before the first sync ---- */
static void scenario_sticky_colormaski(void) {
    runtime_init(0);
    CHECK(g_perf_tls.ctx == NULL);
    CHECK(g_perf_tls.color_maski_seen == 0);

    app_color_maski(0, 1, 1, 1, 0);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_perf_tls.color_maski_seen == 1);
    CHECK(g_perf_tls.color_mask_full == 0);

    setup_single_att(10, 1, 0);
    /* The first bind above triggered perf_sync_context; sticky opt-out must survive. */
    CHECK(g_perf_tls.color_maski_seen == 1);
    CHECK(g_perf_tls.color_mask_full == 0);

    app_clear_color(0.2f, 0.4f, 0.6f, 0.8f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int seq[] = { FG_EV_CLEAR };
    expect_events("sticky colormaski clear", seq, 1);
    expect_tex_clear(1, 0.2f, 0.4f, 0.6f, 0.8f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);

    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("sticky colormaski repeat", seq, 1);
    expect_tex_clear(1, 0.2f, 0.4f, 0.6f, 0.8f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 2);

    /* The sticky opt-out must also survive a context switch. */
    static int other_ctx_token;
    g_mock_ctx = &other_ctx_token;
    setup_single_att(10, 1, 0);
    CHECK(g_perf_tls.ctx == &other_ctx_token);
    CHECK(g_perf_tls.color_maski_seen == 1);
    app_clear_color(0.25f, 0.35f, 0.45f, 0.55f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("sticky colormaski ctx switch", seq, 1);
    expect_tex_clear(1, 0.25f, 0.35f, 0.45f, 0.55f, 3);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 3);
}

static void scenario_sticky_bindimage(void) {
    runtime_init(0);
    CHECK(g_perf_tls.ctx == NULL);
    CHECK(g_perf_tls.image_bindings_seen == 0);

    app_bind_image_tex(0, 1, 0, 0, 0, GL_READ_ONLY, GL_RGBA8);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_perf_tls.image_bindings_seen == 1);

    setup_single_att(10, 1, 0);
    CHECK(g_perf_tls.image_bindings_seen == 1);

    app_clear_color(0.3f, 0.5f, 0.7f, 0.9f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int seq[] = { FG_EV_CLEAR };
    expect_events("sticky bindimage clear", seq, 1);
    expect_tex_clear(1, 0.3f, 0.5f, 0.7f, 0.9f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);

    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("sticky bindimage repeat", seq, 1);
    expect_tex_clear(1, 0.3f, 0.5f, 0.7f, 0.9f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 2);

    /* The sticky opt-out must also survive a context switch. */
    static int other_ctx_token;
    g_mock_ctx = &other_ctx_token;
    setup_single_att(10, 1, 0);
    CHECK(g_perf_tls.ctx == &other_ctx_token);
    CHECK(g_perf_tls.image_bindings_seen == 1);
    app_clear_color(0.35f, 0.45f, 0.55f, 0.65f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("sticky bindimage ctx switch", seq, 1);
    expect_tex_clear(1, 0.35f, 0.45f, 0.55f, 0.65f, 3);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 3);
}

/* ---- review2 P2-1: attachment changes flush pending and mark unsafe ---- */
static void scenario_attach_rb(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.11f, 0.22f, 0.33f, 0.44f);

    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, 7);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK, FG_EV_FBO_RB };
    expect_events("attach-rb", seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.11f, 0.22f, 0.33f, 0.44f);
    CHECK(fg.events[3].a == GL_COLOR_ATTACHMENT0);
    CHECK(fg.events[3].b == 7);

    expect_tex_clear(1, 0.11f, 0.22f, 0.33f, 0.44f, 1);
    CHECK(fg.rb_clear_count == 0);
    CHECK(fg.frames[10].attachment_kind[0] == 2);
    CHECK(fg.frames[10].attachment_tex[0] == 0);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(g_perf_tls.clr_flushed == 1);

    /* Subsequent draw/readback must not replay the pending clear onto the new RB. */
    fg_log_reset();
    perf_note_draw_to_fbo();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    const int post_seq[] = { FG_EV_READ_PIXELS };
    expect_events("attach-rb post", post_seq, 1);
    CHECK(fg.rb_clear_count == 0);
    expect_tex_clear(1, 0.11f, 0.22f, 0.33f, 0.44f, 1);

    /* unsafe FBO: a clear executes immediately and targets the renderbuffer. */
    app_clear_color(0.55f, 0.66f, 0.77f, 0.88f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int immediate_seq[] = { FG_EV_CLEAR };
    expect_events("attach-rb immediate clear", immediate_seq, 1);
    CHECK(fg.rb_clear_count == 1);
    expect_tex_clear(1, 0.11f, 0.22f, 0.33f, 0.44f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
}

static void scenario_attach_layer(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.12f, 0.23f, 0.34f, 0.45f);

    fg_log_reset();
    app_fbo_tex_layer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 3, 0, 2);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                        FG_EV_FBO_TEX_LAYER };
    expect_events("attach-layer", seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.12f, 0.23f, 0.34f, 0.45f);
    CHECK(fg.events[3].a == GL_COLOR_ATTACHMENT0);
    CHECK(fg.events[3].b == 3);
    CHECK(fg.events[3].slot == 2);

    expect_tex_clear(1, 0.12f, 0.23f, 0.34f, 0.45f, 1);
    CHECK(fg.layer_clear_count == 0);
    CHECK(fg.frames[10].attachment_kind[0] == 3);
    CHECK(fg.frames[10].attachment_tex[0] == 3);
    CHECK(fg.frames[10].attachment_layer[0] == 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 3);
    CHECK(g_perf_tls.clr_flushed == 1);

    g_perf_tls.texs[3].clean = 1;
    fg_log_reset();
    perf_note_draw_to_fbo();
    CHECK(g_perf_tls.texs[3].clean == 0);
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    const int post_seq[] = { FG_EV_READ_PIXELS };
    expect_events("attach-layer post", post_seq, 1);
    CHECK(fg.layer_clear_count == 0);
    expect_tex_clear(1, 0.12f, 0.23f, 0.34f, 0.45f, 1);

    app_clear_color(0.51f, 0.62f, 0.73f, 0.84f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int immediate_seq[] = { FG_EV_CLEAR };
    expect_events("attach-layer immediate clear", immediate_seq, 1);
    CHECK(fg.layer_clear_count == 1);
    CHECK(fg.layer_clear_tex == 3);
    CHECK(fg.layer_clear_layer == 2);
    expect_tex_clear(1, 0.12f, 0.23f, 0.34f, 0.45f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
}

static void scenario_attach_read(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.13f, 0.24f, 0.35f, 0.46f);
    CHECK(g_perf_tls.draw_fbo == 10);
    CHECK(g_perf_tls.read_fbo == 10);

    fg_log_reset();
    app_fbo_tex2d(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 9, 0);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                        FG_EV_FBO_TEX2D };
    expect_events("attach-read", seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.13f, 0.24f, 0.35f, 0.46f);
    CHECK(fg.events[3].a == GL_COLOR_ATTACHMENT0);
    CHECK(fg.events[3].b == 9);
    CHECK(fg.events[3].fbo == 10);

    expect_tex_clear(1, 0.13f, 0.24f, 0.35f, 0.46f, 1);
    CHECK(fg.texs[9].clear_count == 0);
    CHECK(fg.frames[10].attachment_kind[0] == 1);
    CHECK(fg.frames[10].attachment_tex[0] == 9);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(g_perf_tls.clr_flushed == 1);

    fg_log_reset();
    perf_note_draw_to_fbo();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    const int post_seq[] = { FG_EV_READ_PIXELS };
    expect_events("attach-read post", post_seq, 1);
    CHECK(fg.texs[9].clear_count == 0);
    expect_tex_clear(1, 0.13f, 0.24f, 0.35f, 0.46f, 1);

    app_clear_color(0.47f, 0.58f, 0.69f, 0.70f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int immediate_seq[] = { FG_EV_CLEAR };
    expect_events("attach-read immediate clear", immediate_seq, 1);
    expect_tex_clear(9, 0.47f, 0.58f, 0.69f, 0.70f, 1);
    expect_tex_clear(1, 0.13f, 0.24f, 0.35f, 0.46f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
}

static void scenario_attach_read_other(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.14f, 0.25f, 0.36f, 0.47f);
    app_bind_fbo(GL_READ_FRAMEBUFFER, 20);
    CHECK(g_perf_tls.draw_fbo == 10);
    CHECK(g_perf_tls.read_fbo == 20);

    fg_log_reset();
    app_fbo_tex2d(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 9, 0);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                        FG_EV_FBO_TEX2D };
    expect_events("attach-read-other", seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.14f, 0.25f, 0.36f, 0.47f);
    CHECK(fg.events[3].a == GL_COLOR_ATTACHMENT0);
    CHECK(fg.events[3].b == 9);
    CHECK(fg.events[3].fbo == 20);

    expect_tex_clear(1, 0.14f, 0.25f, 0.36f, 0.47f, 1);
    CHECK(fg.texs[9].clear_count == 0);
    CHECK(fg.frames[20].attachment_kind[0] == 1);
    CHECK(fg.frames[20].attachment_tex[0] == 9);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[20].unsafe == 1);
    CHECK(g_perf_tls.clr_flushed == 1);

    app_bind_fbo(GL_DRAW_FRAMEBUFFER, 20);
    app_clear_color(0.50f, 0.61f, 0.72f, 0.83f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int immediate_seq[] = { FG_EV_CLEAR };
    expect_events("attach-read-other immediate clear", immediate_seq, 1);
    expect_tex_clear(9, 0.50f, 0.61f, 0.72f, 0.83f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
}

/* ---- review2 P2-4: FBO0 fbo_drawn via clearBuffer/blit and stats ---- */
static void scenario_fbo0_clearbuf_blit(void) {
    runtime_init(1);
    CHECK(g_perf_fbo0_inv == 1);

    setup_fbo0_fullscreen();
    const float cv[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    app_clear_buf_fv(GL_COLOR, 0, cv);
    CHECK(g_perf_tls.fbo_drawn == 1);
    CHECK(ev_count(FG_EV_CLEAR_BUF_FV) == 1);
    fg_log_reset();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);

    /* A bind round-trip resets fbo_drawn; a color blit must set it again. */
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_bind_fbo(GL_FRAMEBUFFER, 0);
    CHECK(g_perf_tls.fbo_drawn == 0);
    fg_log_reset();
    app_blit_fbo(0, 0, 1, 1, 0, 0, 1, 1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    CHECK(g_perf_tls.fbo_drawn == 1);
    CHECK(ev_count(FG_EV_BLIT) == 1);
    fg_log_reset();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);
}

static void scenario_fbo0_stats(void) {
    runtime_init(1);
    CHECK(g_perf_fbo0_inv == 1);
    CHECK(g_perf_skip_clear_stats == 1);

    setup_fbo0_fullscreen();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(g_perf_tls.inv_hits == 1);
    CHECK(g_perf_tls.fbo0_inv_hits == 1);

    const int base_logs = g_log_count;
    for (int i = 0; i < 119; ++i) {
        app_bind_fbo(GL_FRAMEBUFFER, 10);
        app_bind_fbo(GL_FRAMEBUFFER, 0);
    }
    CHECK(log_find_from(base_logs, "fbo0_inv (") == NULL);
    CHECK(g_perf_tls.frames == 119);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_bind_fbo(GL_FRAMEBUFFER, 0);
    const char *fbo0_line = log_find_from(base_logs, "fbo0_inv (");
    CHECK(fbo0_line != NULL);
    CHECK(strstr(fbo0_line, "hits=1") != NULL);
    CHECK(strstr(fbo0_line, "120f") != NULL);
    CHECK(g_perf_tls.frames == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
}

/* ---- review2 P2-6: dirty_all / unknown FBO flush pending first ---- */
static void scenario_dirty_all_tex(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.21f, 0.31f, 0.41f, 0.51f);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 2000); /* >= PERF_MAX_TEXS(1024) */
    CHECK(g_perf_tls.active_tex_unit == 0);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1);
    CHECK(g_perf_tls.bound_tex2d[0] == 2000);

    fg_log_reset();
    perf_note_tex_upload(GL_TEXTURE_2D);

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK };
    expect_events("dirty-all upload", seq, 3);
    expect_clear_event(&fg.events[1], 10, 0, 0.21f, 0.31f, 0.41f, 0.51f);
    expect_tex_clear(1, 0.21f, 0.31f, 0.41f, 0.51f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    for (unsigned t = 1; t < 8; ++t) CHECK(g_perf_tls.texs[t].clean == 0);
}

static void scenario_unknown_fbo(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.22f, 0.32f, 0.42f, 0.52f);
    perf_note_use_program(1); /* fake program 1 has no samplers -> mask 0 */
    app_bind_fbo(GL_FRAMEBUFFER, 500); /* within table range but untracked */
    CHECK(g_perf_tls.draw_fbo == 500);
    CHECK(g_perf_tls.fbos[500].valid == 0);

    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                        FG_EV_BIND_FBO, FG_EV_COLOR_MASK };
    expect_events("unknown-fbo", seq, 5);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 10);
    expect_clear_event(&fg.events[2], 10, 0, 0.22f, 0.32f, 0.42f, 0.52f);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 500);
    expect_tex_clear(1, 0.22f, 0.32f, 0.42f, 0.52f, 1);
    CHECK(fg.draw_fbo == 500);
    CHECK(g_perf_tls.draw_fbo == 500);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_merged == 0);
    for (unsigned t = 1; t < 8; ++t) CHECK(g_perf_tls.texs[t].clean == 0);
}

/* ---- review2 P2-7: sampler arrays / unit >= 32 flush all pending ---- */
static void scenario_sampler_array(void) {
    runtime_init(0);
    fg_prog_add_uniform(7, GL_SAMPLER_2D, 4, 0, "texArr[0]");
    setup_single_att(20, 2, 0);
    setup_pending_clear(10, 1, 0, 0.31f, 0.32f, 0.33f, 0.34f);
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    bind_known_empty_units();
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 2);
    app_active_tex(GL_TEXTURE0 + 1);
    app_bind_tex(GL_TEXTURE_2D, 1);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1 && g_perf_tls.bound_tex2d[0] == 2);
    CHECK(g_perf_tls.bound_tex2d_known[1] == 1 && g_perf_tls.bound_tex2d[1] == 1);
    CHECK(g_perf_tls.bound_tex2d_known[31] == 1 && g_perf_tls.bound_tex2d[31] == 0);
    perf_note_use_program(7);

    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                        FG_EV_BIND_FBO, FG_EV_COLOR_MASK };
    expect_events("sampler-array", seq, 5);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 10);
    expect_clear_event(&fg.events[2], 10, 0, 0.31f, 0.32f, 0.33f, 0.34f);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 20);
    expect_tex_clear(1, 0.31f, 0.32f, 0.33f, 0.34f, 1);
    CHECK(fg.texs[2].clear_count == 0);
    CHECK(fg.draw_fbo == 20);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.prog_sampler_valid[7] == 1);
    CHECK(g_perf_tls.prog_sampler_mask[7] == 0xFFFFFFFFu);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_merged == 0);
}

static void scenario_sampler_unit40(void) {
    runtime_init(0);
    fg_prog_add_uniform(8, GL_SAMPLER_2D, 1, 40, "tex");
    setup_single_att(20, 2, 0);
    setup_pending_clear(10, 1, 0, 0.41f, 0.42f, 0.43f, 0.44f);
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    bind_known_empty_units();
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1 && g_perf_tls.bound_tex2d[0] == 0);
    CHECK(g_perf_tls.bound_tex2d_known[31] == 1 && g_perf_tls.bound_tex2d[31] == 0);
    perf_note_use_program(8);

    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                        FG_EV_BIND_FBO, FG_EV_COLOR_MASK };
    expect_events("sampler-unit40", seq, 5);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 10);
    expect_clear_event(&fg.events[2], 10, 0, 0.41f, 0.42f, 0.43f, 0.44f);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 20);
    expect_tex_clear(1, 0.41f, 0.42f, 0.43f, 0.44f, 1);
    CHECK(fg.texs[2].clear_count == 0);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.prog_sampler_valid[8] == 1);
    CHECK(g_perf_tls.prog_sampler_mask[8] == 0xFFFFFFFFu);
    CHECK(g_perf_tls.clr_flushed == 1);
}

/* ---- review2 P2-3: display lists permanently disable perf optimizations ---- */
static void scenario_display_list(void) {
    runtime_init(1);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_fbo0_inv == 1);
    CHECK(g_perf_tbdr_mode == 1);
    CHECK(g_perf_profile == 1);
    CHECK(g_perf_display_list_seen == 0);

    setup_pending_clear(10, 1, 0, 0.61f, 0.62f, 0.63f, 0.64f);
    const int base_logs = g_log_count;
    fg_log_reset();
    perf_note_display_list();

    const int seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK };
    expect_events("display-list flush", seq, 3);
    expect_clear_event(&fg.events[1], 10, 0, 0.61f, 0.62f, 0.63f, 0.64f);
    expect_tex_clear(1, 0.61f, 0.62f, 0.63f, 0.64f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_display_list_seen == 1);
    CHECK(g_perf_skip_clear == 0);
    CHECK(g_perf_defer_clear == 0);
    CHECK(g_perf_fbo0_inv == 0);
    CHECK(g_perf_tbdr_mode == 0);
    CHECK(g_perf_profile == 0);
    CHECK(!perf_active());
    const char *warn_line =
        log_find_from(base_logs, "display list observed; disabling GLv4 perf optimizations");
    CHECK(warn_line != NULL);
    CHECK(strstr(warn_line, "skip=1 defer=1 fbo0=1 tbdr=1 profile=1") != NULL);
    CHECK(log_count_warn_from(base_logs) == 1);

    /* One-shot: a second observation must neither withdraw more pending nor log again. */
    const int logs_after_first = g_log_count;
    fg_log_reset();
    perf_note_display_list();
    CHECK(g_log_count == logs_after_first);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_display_list_seen == 1);
    CHECK(!perf_active());

    /* Permanently disabled: app clears run immediately instead of deferring/skipping. */
    app_clear_color(0.71f, 0.72f, 0.73f, 0.74f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int seq2[] = { FG_EV_CLEAR };
    expect_events("display-list future clear", seq2, 1);
    expect_tex_clear(1, 0.71f, 0.72f, 0.73f, 0.74f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(perf_wrap("glBindFramebuffer", (GlProc)fg_bind_fbo) == (GlProc)fg_bind_fbo);
}

/* Auxiliary: rasterizer discard is saved/restored around an injected clear. */
static void scenario_flush_discard(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.15f, 0.25f, 0.35f, 0.45f);
    app_enable(GL_RASTERIZER_DISCARD, 1);

    fg_log_reset();
    perf_note_draw_to_fbo();

    const int seq[] = { FG_EV_DISABLE, FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV,
                        FG_EV_COLOR_MASK, FG_EV_ENABLE };
    expect_events("flush-discard", seq, 5);
    CHECK(fg.events[0].a == GL_RASTERIZER_DISCARD);
    expect_clear_event(&fg.events[2], 10, 0, 0.15f, 0.25f, 0.35f, 0.45f);
    CHECK(fg.events[4].a == GL_RASTERIZER_DISCARD);
    expect_tex_clear(1, 0.15f, 0.25f, 0.35f, 0.45f, 1);
    CHECK(fg.discard_on == 1);
    CHECK(g_perf_tls.rasterizer_discard_on == 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
}

/* ---- review3 P2-1: non-color attachments on other FBOs keep pending/safe ---- */
static void check_noncolor_pending_kept(void) {
    CHECK(g_perf_tls.fbos[10].unsafe == 0);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 1);
    CHECK(g_perf_tls.fbos[10].draw_buf_n == 1);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 1);
    CHECK(fg.texs[1].clear_count == 0);
}

static void scenario_noncolor_attachments(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.11f, 0.21f, 0.31f, 0.41f);
    check_noncolor_pending_kept();

    /* Move draw/read targets to a different FBO (20): non-color attachment
     * changes on FBO 20/30 must leave the pending clear on FBO 10 untouched. */
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(g_perf_tls.read_fbo == 20);
    check_noncolor_pending_kept();

    const int seq_rb[] = { FG_EV_FBO_RB };
    const int seq_layer[] = { FG_EV_FBO_TEX_LAYER };
    const int seq_tex2d[] = { FG_EV_FBO_TEX2D };
    const int seq_tex[] = { FG_EV_FBO_TEX };
    const int seq_named_rb[] = { FG_EV_NAMED_FBO_RB };
    const int seq_named_layer[] = { FG_EV_NAMED_FBO_TEX_LAYER };
    const int seq_named_tex[] = { FG_EV_NAMED_FBO_TEX };

    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 7);
    expect_events("noncolor other-fbo depth rb", seq_rb, 1);
    check_noncolor_pending_kept();
    CHECK(g_perf_tls.fbos[20].unsafe == 0);

    fg_log_reset();
    app_fbo_rb(GL_DRAW_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 8);
    expect_events("noncolor draw-target stencil rb", seq_rb, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_fbo_tex_layer(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, 5, 0, 1);
    expect_events("noncolor read-target depth layer", seq_layer, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    expect_events("noncolor other-fbo depth tex2d", seq_tex2d, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, 5, 0);
    expect_events("noncolor other-fbo stencil generic tex", seq_tex, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_named_fbo_rb(20, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 10);
    expect_events("noncolor named other depth rb", seq_named_rb, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_named_fbo_tex_layer(20, GL_STENCIL_ATTACHMENT, 5, 0, 1);
    expect_events("noncolor named other stencil layer", seq_named_layer, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_named_fbo_tex(20, GL_DEPTH_ATTACHMENT, 5, 0);
    expect_events("noncolor named other depth tex", seq_named_tex, 1);
    check_noncolor_pending_kept();

    fg_log_reset();
    app_named_fbo_tex_layer(30, GL_DEPTH_ATTACHMENT, 5, 0, 1);
    expect_events("noncolor named untracked stencil layer", seq_named_layer, 1);
    check_noncolor_pending_kept();

    /* Target filtering: a READ-target attach on FBO 20 must not flush pending
     * on DRAW FBO 10, and a DRAW-target attach on FBO 20 must not flush
     * pending on READ FBO 10. */
    app_bind_fbo(GL_DRAW_FRAMEBUFFER, 10);
    app_bind_fbo(GL_READ_FRAMEBUFFER, 20);
    CHECK(g_perf_tls.draw_fbo == 10);
    CHECK(g_perf_tls.read_fbo == 20);
    check_noncolor_pending_kept();
    fg_log_reset();
    app_fbo_rb(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 9);
    expect_events("noncolor read-other draw-same depth rb", seq_rb, 1);
    check_noncolor_pending_kept();

    app_bind_fbo(GL_DRAW_FRAMEBUFFER, 20);
    app_bind_fbo(GL_READ_FRAMEBUFFER, 10);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(g_perf_tls.read_fbo == 10);
    check_noncolor_pending_kept();
    fg_log_reset();
    app_fbo_tex2d(GL_DRAW_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    expect_events("noncolor draw-other read-same stencil tex2d", seq_tex2d, 1);
    check_noncolor_pending_kept();

    /* A named non-color attach on a different FBO while the pending FBO is the
     * draw target must also keep the pending clear. */
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    CHECK(g_perf_tls.draw_fbo == 10);
    CHECK(g_perf_tls.read_fbo == 10);
    fg_log_reset();
    app_named_fbo_rb(20, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 11);
    expect_events("noncolor named different fbo kept", seq_named_rb, 1);
    check_noncolor_pending_kept();

    /* The pending color clear was neither flushed nor cancelled by other-FBO
     * non-color attaches. */
    const int flush_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_READ_PIXELS };
    fg_log_reset();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    expect_events("noncolor flush pending", flush_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.11f, 0.21f, 0.31f, 0.41f);
    expect_tex_clear(1, 0.11f, 0.21f, 0.31f, 0.41f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_deferred == 1);

    /* Skip still works: same-color clear on the tracked color attachment is skipped. */
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    expect_tex_clear(1, 0.11f, 0.21f, 0.31f, 0.41f, 1);

    /* Defer still works for a different color. */
    app_clear_color(0.91f, 0.81f, 0.71f, 0.61f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 1);
    CHECK(g_perf_tls.clr_deferred == 2);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);
    expect_tex_clear(1, 0.11f, 0.21f, 0.31f, 0.41f, 1);

    fg_log_reset();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    expect_events("noncolor flush deferred", flush_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.91f, 0.81f, 0.71f, 0.61f);
    expect_tex_clear(1, 0.91f, 0.81f, 0.71f, 0.61f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 2);
    CHECK(g_perf_tls.clr_flushed == 2);
}

/* ---- non-color attach on the pending FBO flushes it before the attach ---- */
static void check_flush_before_attach(const char *what, const int *seq, int n, int clear_idx,
                                      unsigned fbo, unsigned slot, float r, float g, float b,
                                      float a, unsigned tex, int expected_tex_clears) {
    expect_events(what, seq, n);
    CHECK(ev_count(FG_EV_CLEAR_BUF_FV) == 1);
    expect_clear_event(&fg.events[clear_idx], fbo, slot, r, g, b, a);
    expect_tex_clear(tex, r, g, b, a, expected_tex_clears);
}

static void scenario_noncolor_same_fbo_flush(void) {
    runtime_init(0);

    const int seq_rb[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                           FG_EV_FBO_RB };
    const int seq_tex2d[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_FBO_TEX2D };
    const int seq_tex[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                            FG_EV_FBO_TEX };
    const int seq_layer[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_FBO_TEX_LAYER };
    const int seq_named_rb[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                                 FG_EV_NAMED_FBO_RB };
    const int seq_named_tex[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                                  FG_EV_NAMED_FBO_TEX };
    const int seq_named_layer[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                                    FG_EV_NAMED_FBO_TEX_LAYER };
    const int seq_read_flush[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                                   FG_EV_BIND_FBO,   FG_EV_COLOR_MASK, FG_EV_FBO_TEX2D };
    const int seq_named_flush[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                                    FG_EV_BIND_FBO,   FG_EV_COLOR_MASK, FG_EV_NAMED_FBO_RB };

    /* 1) GL_FRAMEBUFFER depth RB on the pending FBO: flush happens before attach. */
    setup_pending_clear(12, 1, 0, 0.10f, 0.20f, 0.30f, 0.40f);
    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 7);
    check_flush_before_attach("same-fbo depth rb", seq_rb, 4, 1, 12, 0, 0.10f, 0.20f, 0.30f,
                              0.40f, 1, 1);
    CHECK(fg.events[3].a == GL_DEPTH_ATTACHMENT && fg.events[3].b == 7);
    CHECK(fg.events[3].fbo == 12);
    CHECK(fg.rb_clear_count == 0);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.fbos[12].color_tex[0] == 1);
    CHECK(g_perf_tls.fbos[12].draw_buf_n == 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_flushed == 1);

    /* A follow-up non-color attach with no pending emits no clear. */
    fg_log_reset();
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    const int plain_tex2d[] = { FG_EV_FBO_TEX2D };
    expect_events("same-fbo depth tex2d no pending", plain_tex2d, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 1);

    /* Skip/defer remain usable after the non-color flush. */
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    expect_tex_clear(1, 0.10f, 0.20f, 0.30f, 0.40f, 1);

    app_clear_color(0.15f, 0.25f, 0.35f, 0.45f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.clr_deferred == 2);
    const int flush_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_READ_PIXELS };
    fg_log_reset();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    expect_events("same-fbo deferred flush", flush_seq, 4);
    expect_clear_event(&fg.events[1], 12, 0, 0.15f, 0.25f, 0.35f, 0.45f);
    expect_tex_clear(1, 0.15f, 0.25f, 0.35f, 0.45f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 2);
    CHECK(g_perf_tls.clr_deferred == 2);
    CHECK(g_perf_tls.clr_skipped == 1);

    /* 2) Generic glFramebufferTexture non-color on the pending FBO. */
    setup_pending_clear(12, 2, 0, 0.21f, 0.22f, 0.23f, 0.24f);
    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, 5, 0);
    check_flush_before_attach("same-fbo stencil generic tex", seq_tex, 4, 1, 12, 0, 0.21f,
                              0.22f, 0.23f, 0.24f, 2, 1);
    CHECK(fg.events[3].a == GL_STENCIL_ATTACHMENT && fg.events[3].b == 5);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 3);
    CHECK(g_perf_tls.clr_deferred == 3);

    /* 3) glFramebufferTextureLayer non-color on the pending FBO. */
    setup_pending_clear(12, 3, 0, 0.31f, 0.32f, 0.33f, 0.34f);
    fg_log_reset();
    app_fbo_tex_layer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, 5, 0, 1);
    check_flush_before_attach("same-fbo depth layer", seq_layer, 4, 1, 12, 0, 0.31f, 0.32f,
                              0.33f, 0.34f, 3, 1);
    CHECK(fg.events[3].a == GL_DEPTH_ATTACHMENT && fg.events[3].b == 5);
    CHECK(fg.events[3].slot == 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 4);

    /* 4) glFramebufferTexture2D non-color on the pending FBO. */
    setup_pending_clear(12, 4, 0, 0.41f, 0.42f, 0.43f, 0.44f);
    fg_log_reset();
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    check_flush_before_attach("same-fbo depth tex2d", seq_tex2d, 4, 1, 12, 0, 0.41f, 0.42f,
                              0.43f, 0.44f, 4, 1);
    CHECK(fg.events[3].a == GL_DEPTH_ATTACHMENT && fg.events[3].b == 6);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 5);

    /* 5) GL_DRAW_FRAMEBUFFER target when DRAW FBO is the pending FBO. */
    setup_pending_clear(12, 5, 0, 0.51f, 0.52f, 0.53f, 0.54f);
    fg_log_reset();
    app_fbo_tex2d(GL_DRAW_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    check_flush_before_attach("same-fbo draw-target stencil tex2d", seq_tex2d, 4, 1, 12, 0,
                              0.51f, 0.52f, 0.53f, 0.54f, 5, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 6);

    /* 6) Named non-color attach on the pending FBO. */
    setup_pending_clear(12, 6, 0, 0.61f, 0.62f, 0.63f, 0.64f);
    fg_log_reset();
    app_named_fbo_rb(12, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 10);
    check_flush_before_attach("same-fbo named depth rb", seq_named_rb, 4, 1, 12, 0, 0.61f,
                              0.62f, 0.63f, 0.64f, 6, 1);
    CHECK(fg.events[3].a == GL_DEPTH_ATTACHMENT && fg.events[3].b == 10);
    CHECK(fg.events[3].fbo == 12);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 7);

    setup_pending_clear(12, 7, 0, 0.71f, 0.72f, 0.73f, 0.74f);
    fg_log_reset();
    app_named_fbo_tex(12, GL_DEPTH_ATTACHMENT, 5, 0);
    check_flush_before_attach("same-fbo named depth tex", seq_named_tex, 4, 1, 12, 0, 0.71f,
                              0.72f, 0.73f, 0.74f, 7, 1);
    CHECK(fg.events[3].a == GL_DEPTH_ATTACHMENT && fg.events[3].b == 5);
    CHECK(fg.events[3].fbo == 12);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 8);

    setup_pending_clear(12, 8, 0, 0.75f, 0.76f, 0.77f, 0.78f);
    fg_log_reset();
    app_named_fbo_tex_layer(12, GL_STENCIL_ATTACHMENT, 5, 0, 1);
    check_flush_before_attach("same-fbo named stencil layer", seq_named_layer, 4, 1, 12, 0,
                              0.75f, 0.76f, 0.77f, 0.78f, 8, 1);
    CHECK(fg.events[3].a == GL_STENCIL_ATTACHMENT && fg.events[3].b == 5);
    CHECK(fg.events[3].slot == 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 9);

    /* 7) READ target is the pending FBO while DRAW target is another FBO:
     *    the flush must switch to the pending FBO and restore the draw FBO. */
    setup_pending_clear(20, 9, 0, 0.80f, 0.81f, 0.82f, 0.83f);
    app_bind_fbo(GL_FRAMEBUFFER, 30);
    app_bind_fbo(GL_READ_FRAMEBUFFER, 20);
    CHECK(g_perf_tls.draw_fbo == 30);
    CHECK(g_perf_tls.read_fbo == 20);
    CHECK(g_perf_tls.pending_count == 1);
    fg_log_reset();
    app_fbo_tex2d(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    check_flush_before_attach("same-fbo read-target depth tex2d", seq_read_flush, 6, 2, 20, 0,
                              0.80f, 0.81f, 0.82f, 0.83f, 9, 1);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 20);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 30);
    CHECK(fg.events[5].a == GL_DEPTH_ATTACHMENT && fg.events[5].b == 6);
    CHECK(fg.events[5].fbo == 20);
    CHECK(fg.draw_fbo == 30);
    CHECK(g_perf_tls.draw_fbo == 30);
    CHECK(g_perf_tls.read_fbo == 20);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[20].unsafe == 0);
    CHECK(g_perf_tls.fbos[30].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 10);

    /* 8) Named non-color attach on the pending FBO while DRAW is another FBO. */
    setup_pending_clear(20, 10, 0, 0.90f, 0.91f, 0.92f, 0.93f);
    app_bind_fbo(GL_FRAMEBUFFER, 30);
    CHECK(g_perf_tls.draw_fbo == 30);
    CHECK(g_perf_tls.pending_count == 1);
    fg_log_reset();
    app_named_fbo_rb(20, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 11);
    check_flush_before_attach("same-fbo named depth rb other draw", seq_named_flush, 6, 2, 20, 0,
                              0.90f, 0.91f, 0.92f, 0.93f, 10, 1);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 20);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 30);
    CHECK(fg.events[5].a == GL_DEPTH_ATTACHMENT && fg.events[5].b == 11);
    CHECK(fg.events[5].fbo == 20);
    CHECK(fg.draw_fbo == 30);
    CHECK(g_perf_tls.draw_fbo == 30);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[20].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 11);

    /* 9) DRAW target is the pending FBO while READ target is another FBO. */
    setup_pending_clear(20, 11, 0, 0.95f, 0.96f, 0.97f, 0.98f);
    app_bind_fbo(GL_FRAMEBUFFER, 30);
    app_bind_fbo(GL_DRAW_FRAMEBUFFER, 20);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(g_perf_tls.read_fbo == 30);
    CHECK(g_perf_tls.pending_count == 1);
    fg_log_reset();
    app_fbo_tex_layer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, 5, 0, 1);
    check_flush_before_attach("same-fbo draw-target depth layer", seq_layer, 4, 1, 20, 0,
                              0.95f, 0.96f, 0.97f, 0.98f, 11, 1);
    CHECK(fg.events[3].a == GL_DEPTH_ATTACHMENT && fg.events[3].b == 5);
    CHECK(fg.events[3].fbo == 20);
    CHECK(fg.draw_fbo == 20);
    CHECK(g_perf_tls.draw_fbo == 20);
    CHECK(g_perf_tls.read_fbo == 30);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[20].unsafe == 0);
    CHECK(g_perf_tls.clr_flushed == 12);

    CHECK(g_perf_tls.clr_deferred == 12);
    CHECK(g_perf_tls.clr_flushed == 12);
    CHECK(g_perf_tls.clr_skipped == 1);
    CHECK(g_perf_tls.clr_executed == 0);
}

/* ---- multi-pending: targeted non-color flush leaves other FBOs pending ---- */
static void scenario_noncolor_multi_pending(void) {
    runtime_init(0);

    /* Two FBOs each get a deferred clear.  Attach color targets first so the
     * color-attachment hook's own flush-all path does not create the pending. */
    setup_single_att(10, 1, 0);
    setup_single_att(20, 2, 0);
    CHECK(g_perf_tls.pending_count == 0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_clear_color(0.10f, 0.20f, 0.30f, 0.40f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    app_clear_color(0.11f, 0.21f, 0.31f, 0.41f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 2);
    CHECK(g_perf_tls.texs[1].pending_clear == 1 && g_perf_tls.texs[1].pending_fbo == 10);
    CHECK(g_perf_tls.texs[2].pending_clear == 1 && g_perf_tls.texs[2].pending_fbo == 20);
    CHECK(g_perf_tls.clr_deferred == 2);

    /* Same-FBO non-color attach on FBO 10 flushes only FBO 10's pending. */
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    CHECK(g_perf_tls.draw_fbo == 10 && g_perf_tls.read_fbo == 10);
    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 7);
    const int same_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                             FG_EV_FBO_RB };
    expect_events("multi-pending same-fbo depth rb", same_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.10f, 0.20f, 0.30f, 0.40f);
    expect_tex_clear(1, 0.10f, 0.20f, 0.30f, 0.40f, 1);
    CHECK(fg.texs[2].clear_count == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 0);
    CHECK(g_perf_tls.texs[2].pending_clear == 1);
    CHECK(g_perf_tls.texs[2].pending_fbo == 20);
    CHECK(g_perf_tls.clr_deferred == 2);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);

    /* A named non-color attach on FBO 20 flushes the remaining pending FBO 20
     * and restores draw FBO 10; the attach event is last. */
    fg_log_reset();
    app_named_fbo_rb(20, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 8);
    const int named_seq[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                              FG_EV_BIND_FBO, FG_EV_COLOR_MASK, FG_EV_NAMED_FBO_RB };
    expect_events("multi-pending named fbo depth rb", named_seq, 6);
    expect_clear_event(&fg.events[2], 20, 0, 0.11f, 0.21f, 0.31f, 0.41f);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 20);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 10);
    CHECK(fg.events[5].a == GL_DEPTH_ATTACHMENT && fg.events[5].b == 8);
    CHECK(fg.events[5].fbo == 20);
    expect_tex_clear(2, 0.11f, 0.21f, 0.31f, 0.41f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 2);
    CHECK(fg.draw_fbo == 10);
    CHECK(g_perf_tls.draw_fbo == 10);
    CHECK(g_perf_tls.read_fbo == 10);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);
    CHECK(g_perf_tls.fbos[20].unsafe == 0);

    /* GL_NONE slot 1 pending + same-FBO non-color attach. */
    setup_pending_clear(12, 5, 1, 0.50f, 0.51f, 0.52f, 0.53f);
    CHECK(g_perf_tls.texs[5].pending_slot == 1);
    CHECK(g_perf_tls.texs[5].pending_fbo == 12);
    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 9);
    const int hole_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                             FG_EV_FBO_RB };
    expect_events("multi-pending hole-slot depth rb", hole_seq, 4);
    expect_clear_event(&fg.events[1], 12, 1, 0.50f, 0.51f, 0.52f, 0.53f);
    expect_tex_clear(5, 0.50f, 0.51f, 0.52f, 0.53f, 1);
    CHECK(fg.texs[5].last_clear_slot == 1);
    CHECK(fg.texs[5].last_clear_fbo == 12);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);

    /* Hole-slot pending on FBO 12, named non-color attach while draw is FBO 30:
     * the flush binds FBO 12, clears slot 1, and restores draw FBO 30. */
    setup_pending_clear(12, 6, 1, 0.60f, 0.61f, 0.62f, 0.63f);
    CHECK(g_perf_tls.texs[6].pending_slot == 1);
    app_bind_fbo(GL_FRAMEBUFFER, 30);
    CHECK(g_perf_tls.draw_fbo == 30);
    fg_log_reset();
    app_named_fbo_rb(12, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 10);
    const int hole_named_seq[] = { FG_EV_COLOR_MASK, FG_EV_BIND_FBO, FG_EV_CLEAR_BUF_FV,
                                   FG_EV_BIND_FBO, FG_EV_COLOR_MASK, FG_EV_NAMED_FBO_RB };
    expect_events("multi-pending hole-slot named depth rb", hole_named_seq, 6);
    expect_clear_event(&fg.events[2], 12, 1, 0.60f, 0.61f, 0.62f, 0.63f);
    CHECK(fg.events[1].a == GL_DRAW_FRAMEBUFFER && fg.events[1].b == 12);
    CHECK(fg.events[3].a == GL_DRAW_FRAMEBUFFER && fg.events[3].b == 30);
    CHECK(fg.events[5].a == GL_DEPTH_ATTACHMENT && fg.events[5].b == 10);
    CHECK(fg.events[5].fbo == 12);
    expect_tex_clear(6, 0.60f, 0.61f, 0.62f, 0.63f, 1);
    CHECK(fg.texs[6].last_clear_slot == 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(fg.draw_fbo == 30);
    CHECK(g_perf_tls.draw_fbo == 30);
    CHECK(g_perf_tls.fbos[12].unsafe == 0);

    /* Two pending clears survive a non-color attach on an unrelated FBO. */
    setup_single_att(10, 7, 0);
    setup_single_att(20, 8, 0);
    CHECK(g_perf_tls.pending_count == 0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_clear_color(0.70f, 0.71f, 0.72f, 0.73f);
    app_clear(GL_COLOR_BUFFER_BIT);
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    app_clear_color(0.80f, 0.81f, 0.82f, 0.83f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 2);
    CHECK(g_perf_tls.clr_deferred == 6);
    CHECK(g_perf_tls.clr_flushed == 4);
    app_bind_fbo(GL_FRAMEBUFFER, 30);
    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 11);
    const int other_seq[] = { FG_EV_FBO_RB };
    expect_events("multi-pending unrelated fbo depth rb", other_seq, 1);
    CHECK(fg.texs[7].clear_count == 0);
    CHECK(fg.texs[8].clear_count == 0);
    CHECK(g_perf_tls.pending_count == 2);
    CHECK(g_perf_tls.texs[7].pending_clear == 1 && g_perf_tls.texs[7].pending_fbo == 10);
    CHECK(g_perf_tls.texs[8].pending_clear == 1 && g_perf_tls.texs[8].pending_fbo == 20);
    CHECK(g_perf_tls.clr_deferred == 6);
    CHECK(g_perf_tls.clr_flushed == 4);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 0);
}

/* ---- deletion hardening: flush ALL pending before deleting depth attachments ---- */
static void scenario_delete_hardening(void) {
    runtime_init(0);

    /* 1) Depth texture attached to FBO 10; pending color clear on FBO 10. */
    setup_single_att(10, 1, 0);
    fg_log_reset();
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 5, 0);
    const int depth_tex_attach[] = { FG_EV_FBO_TEX2D };
    expect_events("delete-tex depth attach", depth_tex_attach, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);
    app_clear_color(0.10f, 0.20f, 0.30f, 0.40f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 1);
    CHECK(g_perf_tls.texs[1].pending_fbo == 10);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(fg.texs[1].clear_count == 0);

    fg_log_reset();
    unsigned del_depth_tex = 5;
    app_delete_tex(1, &del_depth_tex);
    const int delete_tex_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                                   FG_EV_DELETE_TEX };
    expect_events("delete-tex flush before delete", delete_tex_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.10f, 0.20f, 0.30f, 0.40f);
    CHECK(fg.events[3].a == 1 && fg.events[3].b == 5);
    expect_tex_clear(1, 0.10f, 0.20f, 0.30f, 0.40f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);

    /* Reattach depth; the already-flushed clear must not replay or be lost. */
    fg_log_reset();
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 6, 0);
    const int reattach_tex[] = { FG_EV_FBO_TEX2D };
    expect_events("delete-tex reattach depth", reattach_tex, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    expect_tex_clear(1, 0.10f, 0.20f, 0.30f, 0.40f, 1);
    app_clear_color(0.10f, 0.20f, 0.30f, 0.40f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 1);
    expect_tex_clear(1, 0.10f, 0.20f, 0.30f, 0.40f, 1);

    /* 2) Depth renderbuffer on FBO 20; pending color clear on FBO 20. */
    setup_single_att(20, 2, 0);
    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 7);
    const int depth_rb_attach[] = { FG_EV_FBO_RB };
    expect_events("delete-rb depth attach", depth_rb_attach, 1);
    CHECK(g_perf_tls.pending_count == 0);
    app_clear_color(0.21f, 0.31f, 0.41f, 0.51f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.clr_deferred == 2);
    CHECK(fg.texs[2].clear_count == 0);

    fg_log_reset();
    unsigned del_depth_rb = 7;
    app_delete_rbs(1, &del_depth_rb);
    const int delete_rb_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                                  FG_EV_DELETE_RBS };
    expect_events("delete-rb flush before delete", delete_rb_seq, 4);
    expect_clear_event(&fg.events[1], 20, 0, 0.21f, 0.31f, 0.41f, 0.51f);
    CHECK(fg.events[3].a == 1 && fg.events[3].b == 7);
    expect_tex_clear(2, 0.21f, 0.31f, 0.41f, 0.51f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 2);
    CHECK(g_perf_tls.clr_deferred == 2);

    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 8);
    const int reattach_rb[] = { FG_EV_FBO_RB };
    expect_events("delete-rb reattach depth", reattach_rb, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 2);
    expect_tex_clear(2, 0.21f, 0.31f, 0.41f, 0.51f, 1);
    app_clear_color(0.21f, 0.31f, 0.41f, 0.51f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 2);

    /* 3) Same deletion via the glDeleteRenderbuffersEXT alias. */
    setup_single_att(30, 3, 0);
    fg_log_reset();
    app_fbo_rb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 9);
    expect_events("delete-rb-ext depth attach", depth_rb_attach, 1);
    app_clear_color(0.31f, 0.41f, 0.51f, 0.61f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.clr_deferred == 3);
    CHECK(fg.texs[3].clear_count == 0);
    fg_log_reset();
    unsigned del_ext_rb = 9;
    app_delete_rbs_ext(1, &del_ext_rb);
    const int delete_rb_ext_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                                      FG_EV_DELETE_RBS };
    expect_events("delete-rb-ext flush before delete", delete_rb_ext_seq, 4);
    expect_clear_event(&fg.events[1], 30, 0, 0.31f, 0.41f, 0.51f, 0.61f);
    CHECK(fg.events[3].a == 1 && fg.events[3].b == 9);
    expect_tex_clear(3, 0.31f, 0.41f, 0.51f, 0.61f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 3);
    CHECK(g_perf_tls.clr_deferred == 3);

    /* 4) Delete flushes ALL pending, including clears on other FBOs. */
    setup_single_att(25, 4, 0);
    setup_single_att(26, 5, 0);
    app_bind_fbo(GL_FRAMEBUFFER, 25);
    app_clear_color(0.40f, 0.41f, 0.42f, 0.43f);
    app_clear(GL_COLOR_BUFFER_BIT);
    app_bind_fbo(GL_FRAMEBUFFER, 26);
    app_clear_color(0.50f, 0.51f, 0.52f, 0.53f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 2);
    CHECK(g_perf_tls.clr_deferred == 5);
    app_bind_fbo(GL_FRAMEBUFFER, 25);
    fg_log_reset();
    unsigned unused_tex = 79;
    app_delete_tex(1, &unused_tex);
    const int delete_multi_seq[] = { FG_EV_COLOR_MASK,   FG_EV_CLEAR_BUF_FV,
                                     FG_EV_COLOR_MASK,   FG_EV_COLOR_MASK,
                                     FG_EV_BIND_FBO,     FG_EV_CLEAR_BUF_FV,
                                     FG_EV_BIND_FBO,     FG_EV_COLOR_MASK,
                                     FG_EV_DELETE_TEX };
    expect_events("delete-tex flush all multi-pending", delete_multi_seq, 9);
    expect_clear_event(&fg.events[1], 25, 0, 0.40f, 0.41f, 0.42f, 0.43f);
    expect_clear_event(&fg.events[5], 26, 0, 0.50f, 0.51f, 0.52f, 0.53f);
    CHECK(fg.events[4].a == GL_DRAW_FRAMEBUFFER && fg.events[4].b == 26);
    CHECK(fg.events[6].a == GL_DRAW_FRAMEBUFFER && fg.events[6].b == 25);
    CHECK(fg.events[8].a == 1 && fg.events[8].b == 79);
    expect_tex_clear(4, 0.40f, 0.41f, 0.42f, 0.43f, 1);
    expect_tex_clear(5, 0.50f, 0.51f, 0.52f, 0.53f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 5);
    CHECK(g_perf_tls.clr_deferred == 5);
    CHECK(fg.draw_fbo == 25);
    CHECK(g_perf_tls.draw_fbo == 25);

    /* 5) Normal deletes with no pending still forward and update tracking. */
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 77);
    CHECK(g_perf_tls.texs[77].target == GL_TEXTURE_2D);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1 && g_perf_tls.bound_tex2d[0] == 77);
    fg_log_reset();
    unsigned del_plain_tex = 77;
    app_delete_tex(1, &del_plain_tex);
    const int normal_del_tex[] = { FG_EV_DELETE_TEX };
    expect_events("normal delete tex", normal_del_tex, 1);
    CHECK(fg.events[0].a == 1 && fg.events[0].b == 77);
    CHECK(g_perf_tls.texs[77].target == 0);
    CHECK(g_perf_tls.bound_tex2d[0] == 0);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 5);

    fg_log_reset();
    unsigned del_plain_rb = 88;
    app_delete_rbs(1, &del_plain_rb);
    const int normal_del_rb[] = { FG_EV_DELETE_RBS };
    expect_events("normal delete rb", normal_del_rb, 1);
    CHECK(fg.events[0].a == 1 && fg.events[0].b == 88);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 5);
    CHECK(g_perf_tls.clr_skipped == 2);
    CHECK(g_perf_tls.clr_executed == 0);
}

/* ---- review3 P2-3: generic glFramebufferTexture target tracking ---- */
static void scenario_generic_2d(void) {
    runtime_init(0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 1);
    CHECK(g_perf_tls.texs[1].target == GL_TEXTURE_2D);
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };

    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 1, 0);
    app_draw_buffers(1, one);
    const int attach_seq[] = { FG_EV_FBO_TEX, FG_EV_DRAW_BUFFERS };
    expect_events("generic-2d attach", attach_seq, 2);
    CHECK(g_perf_tls.fbos[10].valid == 1);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 1);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);
    CHECK(g_perf_tls.fbos[10].draw_buf_n == 1);
    CHECK(fg.frames[10].attachment_kind[0] == 1);
    CHECK(fg.frames[10].attachment_tex[0] == 1);

    app_clear_color(0.12f, 0.22f, 0.32f, 0.42f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 1);
    CHECK(g_perf_tls.clr_deferred == 1);

    const int flush_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_READ_PIXELS };
    fg_log_reset();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    expect_events("generic-2d flush", flush_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.12f, 0.22f, 0.32f, 0.42f);
    expect_tex_clear(1, 0.12f, 0.22f, 0.32f, 0.42f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);

    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 1);
    expect_tex_clear(1, 0.12f, 0.22f, 0.32f, 0.42f, 1);
}

static void scenario_generic_3d(void) {
    runtime_init(0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_3D, 2);
    CHECK(g_perf_tls.texs[2].target == GL_TEXTURE_3D);
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };

    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 2, 0);
    app_draw_buffers(1, one);
    const int attach_seq[] = { FG_EV_FBO_TEX, FG_EV_DRAW_BUFFERS };
    expect_events("generic-3d attach", attach_seq, 2);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 2);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(fg.frames[10].attachment_kind[0] == 1);
    CHECK(fg.frames[10].attachment_tex[0] == 2);

    app_clear_color(0.13f, 0.23f, 0.33f, 0.43f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int clear_seq[] = { FG_EV_CLEAR };
    expect_events("generic-3d immediate clear", clear_seq, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);

    /* The generic attachment still records color_tex so draws mark it dirty. */
    g_perf_tls.texs[2].clean = 1;
    fg_log_reset();
    perf_note_draw_to_fbo();
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.texs[2].clean == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
}

static void scenario_generic_unknown(void) {
    runtime_init(0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    CHECK(g_perf_tls.texs[3].target == 0);
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };

    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 3, 0);
    app_draw_buffers(1, one);
    const int attach_seq[] = { FG_EV_FBO_TEX, FG_EV_DRAW_BUFFERS };
    expect_events("generic-unknown attach", attach_seq, 2);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 3);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(fg.frames[10].attachment_kind[0] == 1);
    CHECK(fg.frames[10].attachment_tex[0] == 3);

    app_clear_color(0.14f, 0.24f, 0.34f, 0.44f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int clear_seq[] = { FG_EV_CLEAR };
    expect_events("generic-unknown immediate clear", clear_seq, 1);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);

    g_perf_tls.texs[3].clean = 1;
    fg_log_reset();
    perf_note_draw_to_fbo();
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.texs[3].clean == 0);
}

static void scenario_generic_detach(void) {
    runtime_init(0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 1);
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };
    app_fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 1, 0);
    app_draw_buffers(1, one);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 1);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);

    app_clear_color(0.15f, 0.25f, 0.35f, 0.45f);
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.texs[1].pending_clear == 1);

    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0);
    const int detach_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                               FG_EV_FBO_TEX };
    expect_events("generic-detach", detach_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.15f, 0.25f, 0.35f, 0.45f);
    expect_tex_clear(1, 0.15f, 0.25f, 0.35f, 0.45f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(fg.frames[10].attachment_kind[0] == 0);
    CHECK(fg.frames[10].attachment_tex[0] == 0);

    /* Detaching again keeps unsafe set and issues no clear. */
    fg_log_reset();
    app_fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0);
    const int detach_only[] = { FG_EV_FBO_TEX };
    expect_events("generic-detach repeat", detach_only, 1);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);

    app_clear_color(0.55f, 0.65f, 0.75f, 0.85f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int clear_seq[] = { FG_EV_CLEAR };
    expect_events("generic-detach immediate clear", clear_seq, 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
}

/* ---- review3 P2-3 / test item 4: named FBO attachment variants ---- */
static void scenario_named_generic_2d(void) {
    runtime_init(0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 1);
    CHECK(g_perf_tls.texs[1].target == GL_TEXTURE_2D);
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };

    fg_log_reset();
    app_named_fbo_tex(10, GL_COLOR_ATTACHMENT0, 1, 0);
    app_draw_buffers(1, one);
    const int attach_seq[] = { FG_EV_NAMED_FBO_TEX, FG_EV_DRAW_BUFFERS };
    expect_events("named-generic-2d attach", attach_seq, 2);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 1);
    CHECK(g_perf_tls.fbos[10].unsafe == 0);
    CHECK(fg.frames[10].attachment_kind[0] == 1);
    CHECK(fg.frames[10].attachment_tex[0] == 1);

    app_clear_color(0.16f, 0.26f, 0.36f, 0.46f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.clr_deferred == 1);

    const int flush_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_READ_PIXELS };
    fg_log_reset();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    expect_events("named-generic-2d flush", flush_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.16f, 0.26f, 0.36f, 0.46f);
    expect_tex_clear(1, 0.16f, 0.26f, 0.36f, 0.46f, 1);
    CHECK(g_perf_tls.clr_flushed == 1);

    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 1);
}

static void scenario_named_generic_3d(void) {
    runtime_init(0);
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_3D, 2);
    CHECK(g_perf_tls.texs[2].target == GL_TEXTURE_3D);
    unsigned one[1] = { GL_COLOR_ATTACHMENT0 };

    fg_log_reset();
    app_named_fbo_tex(10, GL_COLOR_ATTACHMENT0, 2, 0);
    app_draw_buffers(1, one);
    const int attach_seq[] = { FG_EV_NAMED_FBO_TEX, FG_EV_DRAW_BUFFERS };
    expect_events("named-generic-3d attach", attach_seq, 2);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 2);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);
    CHECK(fg.frames[10].attachment_kind[0] == 1);
    CHECK(fg.frames[10].attachment_tex[0] == 2);

    app_clear_color(0.17f, 0.27f, 0.37f, 0.47f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int clear_seq[] = { FG_EV_CLEAR };
    expect_events("named-generic-3d immediate clear", clear_seq, 1);
    CHECK(g_perf_tls.clr_deferred == 0);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == 1);

    g_perf_tls.texs[2].clean = 1;
    fg_log_reset();
    perf_note_draw_to_fbo();
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.texs[2].clean == 0);
}

static void scenario_named_layer(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.18f, 0.28f, 0.38f, 0.48f);

    fg_log_reset();
    app_named_fbo_tex_layer(10, GL_COLOR_ATTACHMENT0, 4, 0, 1);
    const int attach_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                               FG_EV_NAMED_FBO_TEX_LAYER };
    expect_events("named-layer attach", attach_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.18f, 0.28f, 0.38f, 0.48f);
    expect_tex_clear(1, 0.18f, 0.28f, 0.38f, 0.48f, 1);
    CHECK(fg.layer_clear_count == 0);
    CHECK(fg.frames[10].attachment_kind[0] == 3);
    CHECK(fg.frames[10].attachment_tex[0] == 4);
    CHECK(fg.frames[10].attachment_layer[0] == 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 4);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);

    g_perf_tls.texs[4].clean = 1;
    fg_log_reset();
    perf_note_draw_to_fbo();
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.texs[4].clean == 0);

    app_clear_color(0.19f, 0.29f, 0.39f, 0.49f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int clear_seq[] = { FG_EV_CLEAR };
    expect_events("named-layer immediate clear", clear_seq, 1);
    CHECK(fg.layer_clear_count == 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
}

static void scenario_named_color_rb(void) {
    runtime_init(0);
    setup_pending_clear(10, 1, 0, 0.20f, 0.30f, 0.40f, 0.50f);

    fg_log_reset();
    app_named_fbo_rb(10, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, 7);
    const int attach_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                               FG_EV_NAMED_FBO_RB };
    expect_events("named-color-rb attach", attach_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.20f, 0.30f, 0.40f, 0.50f);
    expect_tex_clear(1, 0.20f, 0.30f, 0.40f, 0.50f, 1);
    CHECK(fg.rb_clear_count == 0);
    CHECK(fg.frames[10].attachment_kind[0] == 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.fbos[10].unsafe == 1);

    app_clear_color(0.21f, 0.31f, 0.41f, 0.51f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    const int clear_seq[] = { FG_EV_CLEAR };
    expect_events("named-color-rb immediate clear", clear_seq, 1);
    CHECK(fg.rb_clear_count == 1);
    expect_tex_clear(1, 0.20f, 0.30f, 0.40f, 0.50f, 1);
    CHECK(g_perf_tls.clr_deferred == 1);
    CHECK(g_perf_tls.clr_executed == 1);
    CHECK(g_perf_tls.clr_skipped == 0);
}

/* ---- review3 P2-4 / ctx switch: permanently disable all perf optimizations ---- */
typedef enum {
    CTX_ENTRY_READPIXELS,
    CTX_ENTRY_DELETE_TEX,
    CTX_ENTRY_DRAW_BUFFERS,
    CTX_ENTRY_DELETE_FBOS,
    CTX_ENTRY_CLEAR_BUFFER,
    CTX_ENTRY_BLIT,
    CTX_ENTRY_UPLOAD,
    CTX_ENTRY_NAMED_DEPTH_TEX,
    CTX_ENTRY_NAMED_DEPTH_RB,
    CTX_ENTRY_NAMED_STENCIL_LAYER,
    CTX_ENTRY_DRAW,
    CTX_ENTRY_FULLSCREEN_DRAW,
    CTX_ENTRY_CLEAR,
    CTX_ENTRY_BIND_FBO,
    CTX_ENTRY_DELETE_RBS,
    CTX_ENTRY_GEN_MIPMAP,
    CTX_ENTRY_GEN_TEX_MIPMAP,
    CTX_ENTRY_COPY_TEX_SUB2D,
    CTX_ENTRY_COPY_TEX2D,
    CTX_ENTRY_POP_ATTRIB,
    CTX_ENTRY_DISPLAY_LIST
} CtxSwitchEntry;

static void check_ctx_switch_disabled(int expect_fbo_drawn, unsigned expect_draw_fbo,
                                      unsigned expect_read_fbo) {
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_perf_skip_clear == 0);
    CHECK(g_perf_defer_clear == 0);
    CHECK(g_perf_fbo0_inv == 0);
    CHECK(g_perf_tbdr_mode == 0);
    CHECK(g_perf_profile == 0);
    CHECK(!perf_active());
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.flushing_pending == 0);
    CHECK(g_perf_tls.texs[1].pending_clear == 0);
    CHECK(g_perf_tls.texs[1].clean == 0);
    CHECK(g_perf_tls.texs[1].rgba[0] == 0);
    CHECK(g_perf_tls.clr_flushed == 0);
    CHECK(g_perf_tls.clr_merged == 0);
    CHECK(fg.texs[1].clear_count == 0);
    CHECK(g_perf_tls.draw_fbo == expect_draw_fbo);
    CHECK(g_perf_tls.read_fbo == expect_read_fbo);
    CHECK(g_perf_tls.fbo_drawn == (unsigned char)expect_fbo_drawn);
    CHECK(g_perf_tls.fbo0_seen == 0);
    CHECK(g_perf_tls.vp_known == 0);
    CHECK(g_perf_tls.fbos[10].valid == 0);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 0);
    CHECK(g_perf_tls.fbos[10].draw_buf_n == 0);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 0);
    CHECK(g_perf_tls.prog_sampler_valid[7] == 0);
}

static void scenario_ctx_switch(const char *entry) {
    CtxSwitchEntry kind;
    if (strcmp(entry, "readpixels") == 0) kind = CTX_ENTRY_READPIXELS;
    else if (strcmp(entry, "delete-tex") == 0) kind = CTX_ENTRY_DELETE_TEX;
    else if (strcmp(entry, "draw-buffers") == 0) kind = CTX_ENTRY_DRAW_BUFFERS;
    else if (strcmp(entry, "delete-fbos") == 0) kind = CTX_ENTRY_DELETE_FBOS;
    else if (strcmp(entry, "clear-buffer") == 0) kind = CTX_ENTRY_CLEAR_BUFFER;
    else if (strcmp(entry, "blit") == 0) kind = CTX_ENTRY_BLIT;
    else if (strcmp(entry, "upload") == 0) kind = CTX_ENTRY_UPLOAD;
    else if (strcmp(entry, "named-depth-tex") == 0) kind = CTX_ENTRY_NAMED_DEPTH_TEX;
    else if (strcmp(entry, "named-depth-rb") == 0) kind = CTX_ENTRY_NAMED_DEPTH_RB;
    else if (strcmp(entry, "named-stencil-layer") == 0) kind = CTX_ENTRY_NAMED_STENCIL_LAYER;
    else if (strcmp(entry, "draw") == 0) kind = CTX_ENTRY_DRAW;
    else if (strcmp(entry, "fullscreen-draw") == 0) kind = CTX_ENTRY_FULLSCREEN_DRAW;
    else if (strcmp(entry, "clear") == 0) kind = CTX_ENTRY_CLEAR;
    else if (strcmp(entry, "bind-fbo") == 0) kind = CTX_ENTRY_BIND_FBO;
    else if (strcmp(entry, "delete-rbs") == 0) kind = CTX_ENTRY_DELETE_RBS;
    else if (strcmp(entry, "gen-mipmap") == 0) kind = CTX_ENTRY_GEN_MIPMAP;
    else if (strcmp(entry, "gen-tex-mipmap") == 0) kind = CTX_ENTRY_GEN_TEX_MIPMAP;
    else if (strcmp(entry, "copy-tex-sub2d") == 0) kind = CTX_ENTRY_COPY_TEX_SUB2D;
    else if (strcmp(entry, "copy-tex2d") == 0) kind = CTX_ENTRY_COPY_TEX2D;
    else if (strcmp(entry, "pop-attrib") == 0) kind = CTX_ENTRY_POP_ATTRIB;
    else if (strcmp(entry, "display-list") == 0) kind = CTX_ENTRY_DISPLAY_LIST;
    else {
        fprintf(stderr, "unknown ctx-switch entry: %s\n", entry);
        exit(2);
    }

    /* The named non-color hooks sync unconditionally, so they must detect a
     * context switch even when no pending clear exists. */
    const int with_pending =
        !(kind == CTX_ENTRY_NAMED_DEPTH_TEX || kind == CTX_ENTRY_NAMED_DEPTH_RB ||
          kind == CTX_ENTRY_NAMED_STENCIL_LAYER);

    runtime_init(1);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_fbo0_inv == 1);
    CHECK(g_perf_tbdr_mode == 1);
    CHECK(g_perf_profile == 1);
    CHECK(g_perf_tls.ctx == NULL);

    if (with_pending) {
        setup_pending_clear(10, 1, 0, 0.10f, 0.20f, 0.30f, 0.40f);
        CHECK(g_perf_tls.pending_count == 1);
        CHECK(g_perf_tls.texs[1].pending_clear == 1);
        CHECK(g_perf_tls.texs[1].clean == 1);
        CHECK(g_perf_tls.texs[1].rgba[0] != 0);
        CHECK(g_perf_tls.clr_deferred == 1);
    } else {
        setup_single_att(10, 1, 0);
        CHECK(g_perf_tls.pending_count == 0);
        CHECK(g_perf_tls.texs[1].pending_clear == 0);
        CHECK(g_perf_tls.clr_deferred == 0);
        /* Give the tracking tables a non-zero checkpoint to verify clearing. */
        g_perf_tls.texs[1].clean = 1;
        g_perf_tls.texs[1].rgba[0] = 0x3F800000u;
    }
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_logged_perf_ctx_switch == 0);
    CHECK(warn_find_from(0, "perf GL context switch detected") == NULL);
    CHECK(log_count_warn_from(0) == 0);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 1);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1);
    CHECK(g_perf_tls.bound_tex2d[0] == 1);
    CHECK(g_perf_tls.fbos[10].valid == 1);
    CHECK(g_perf_tls.fbos[10].color_tex[0] == 1);
    g_perf_tls.prog_sampler_valid[7] = 1;
    g_perf_tls.fbo0_seen = 1;
    g_perf_tls.vp_known = 1;
    g_perf_tls.vp_w = 640;
    g_perf_tls.vp_h = 480;
    if (with_pending) {
        CHECK(g_perf_tls.fbo_drawn == 1);
    } else {
        CHECK(g_perf_tls.fbo_drawn == 0);
        g_perf_tls.fbo_drawn = 1;
    }

    const int base_logs = g_log_count;
    g_mock_ctx = &g_ctx_pool[0];
    /* Model the new GL context's default fake state (FBO 0 bound, no events). */
    fg_reset();
    CHECK(g_perf_tls.ctx != g_mock_ctx);

    int expect_fbo_drawn = 0;
    unsigned expect_draw_fbo = 0;
    unsigned expect_read_fbo = 0;
    switch (kind) {
        case CTX_ENTRY_READPIXELS: {
            app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
            const int seq[] = { FG_EV_READ_PIXELS };
            expect_events("ctx-switch readpixels", seq, 1);
            CHECK(fg.events[0].a == 8 && fg.events[0].b == 8);
            break;
        }
        case CTX_ENTRY_DELETE_TEX: {
            unsigned tex = 77;
            app_delete_tex(1, &tex);
            const int seq[] = { FG_EV_DELETE_TEX };
            expect_events("ctx-switch delete-tex", seq, 1);
            CHECK(fg.events[0].a == 1 && fg.events[0].b == 77);
            break;
        }
        case CTX_ENTRY_DRAW_BUFFERS: {
            unsigned att = GL_COLOR_ATTACHMENT0;
            app_draw_buffers(1, &att);
            const int seq[] = { FG_EV_DRAW_BUFFERS };
            expect_events("ctx-switch draw-buffers", seq, 1);
            CHECK(g_perf_tls.draw_buf_n == 1 &&
                  g_perf_tls.draw_bufs[0] == GL_COLOR_ATTACHMENT0);
            break;
        }
        case CTX_ENTRY_DELETE_FBOS: {
            unsigned fbo = 10;
            app_delete_fbos(1, &fbo);
            const int seq[] = { FG_EV_DELETE_FBOS };
            expect_events("ctx-switch delete-fbos", seq, 1);
            CHECK(fg.events[0].a == 1 && fg.events[0].b == 10);
            break;
        }
        case CTX_ENTRY_CLEAR_BUFFER: {
            const float cv[4] = { 0.25f, 0.50f, 0.75f, 1.00f };
            app_clear_buf_fv(GL_COLOR, 0, cv);
            const int seq[] = { FG_EV_CLEAR_BUF_FV };
            expect_events("ctx-switch clear-buffer", seq, 1);
            CHECK(fg.events[0].a == GL_COLOR && fg.events[0].slot == 0 &&
                  fg.events[0].fbo == 0);
            expect_fbo_drawn = 1;
            break;
        }
        case CTX_ENTRY_BLIT: {
            app_blit_fbo(0, 0, 1, 1, 0, 0, 1, 1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            const int seq[] = { FG_EV_BLIT };
            expect_events("ctx-switch blit", seq, 1);
            CHECK(fg.events[0].a == GL_COLOR_BUFFER_BIT && fg.events[0].fbo == 0);
            expect_fbo_drawn = 1;
            break;
        }
        case CTX_ENTRY_UPLOAD: {
            perf_note_tex_upload(GL_TEXTURE_2D);
            expect_events("ctx-switch upload", NULL, 0);
            break;
        }
        case CTX_ENTRY_NAMED_DEPTH_TEX: {
            app_named_fbo_tex(10, GL_DEPTH_ATTACHMENT, 5, 0);
            const int seq[] = { FG_EV_NAMED_FBO_TEX };
            expect_events("ctx-switch named-depth-tex", seq, 1);
            CHECK(fg.events[0].a == GL_DEPTH_ATTACHMENT && fg.events[0].b == 5);
            CHECK(fg.events[0].fbo == 10);
            break;
        }
        case CTX_ENTRY_NAMED_DEPTH_RB: {
            app_named_fbo_rb(10, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 7);
            const int seq[] = { FG_EV_NAMED_FBO_RB };
            expect_events("ctx-switch named-depth-rb", seq, 1);
            CHECK(fg.events[0].a == GL_DEPTH_ATTACHMENT && fg.events[0].b == 7);
            CHECK(fg.events[0].fbo == 10);
            break;
        }
        case CTX_ENTRY_NAMED_STENCIL_LAYER: {
            app_named_fbo_tex_layer(10, GL_STENCIL_ATTACHMENT, 5, 0, 1);
            const int seq[] = { FG_EV_NAMED_FBO_TEX_LAYER };
            expect_events("ctx-switch named-stencil-layer", seq, 1);
            CHECK(fg.events[0].a == GL_STENCIL_ATTACHMENT && fg.events[0].b == 5);
            CHECK(fg.events[0].slot == 1);
            CHECK(fg.events[0].fbo == 10);
            break;
        }
        case CTX_ENTRY_DRAW: {
            /* Quads calls these draw hooks before the real draw; the switch
             * must be detected before pending clears can be materialized in
             * the new context. */
            perf_note_draw_to_fbo();
            expect_events("ctx-switch draw", NULL, 0);
            expect_fbo_drawn = 1;
            break;
        }
        case CTX_ENTRY_FULLSCREEN_DRAW: {
            /* quads_draw() calls perf_before_fullscreen_draw() before
             * quads_note_draw()/perf_note_draw_to_fbo(); this isolates the
             * fullscreen draw hook as the first post-switch sync entry. */
            perf_before_fullscreen_draw(GL_QUADS, 0, 4);
            expect_events("ctx-switch fullscreen-draw", NULL, 0);
            expect_fbo_drawn = 1;
            break;
        }
        case CTX_ENTRY_CLEAR: {
            /* glClear is one of the most likely first calls on a new context:
             * the switch must be detected before any skip/defer classification,
             * then the application's own clear runs unoptimized. */
            app_clear(GL_COLOR_BUFFER_BIT);
            const int seq[] = { FG_EV_CLEAR };
            expect_events("ctx-switch clear", seq, 1);
            CHECK(fg.events[0].a == GL_COLOR_BUFFER_BIT);
            CHECK(fg.events[0].fbo == 0);
            expect_fbo_drawn = 1;
            break;
        }
        case CTX_ENTRY_BIND_FBO: {
            /* glBindFramebuffer must not replay any old-FBO bind/flush before
             * binding the application's new target. */
            app_bind_fbo(GL_FRAMEBUFFER, 30);
            const int seq[] = { FG_EV_BIND_FBO };
            expect_events("ctx-switch bind-fbo", seq, 1);
            CHECK(fg.events[0].a == GL_FRAMEBUFFER && fg.events[0].b == 30);
            expect_fbo_drawn = 0;
            expect_draw_fbo = 30;
            expect_read_fbo = 30;
            break;
        }
        case CTX_ENTRY_DELETE_RBS: {
            unsigned rb = 7;
            app_delete_rbs(1, &rb);
            const int seq[] = { FG_EV_DELETE_RBS };
            expect_events("ctx-switch delete-rbs", seq, 1);
            CHECK(fg.events[0].a == 1 && fg.events[0].b == 7);
            break;
        }
        case CTX_ENTRY_GEN_MIPMAP: {
            app_gen_mipmap(GL_TEXTURE_2D);
            const int seq[] = { FG_EV_GEN_MIPMAP };
            expect_events("ctx-switch gen-mipmap", seq, 1);
            CHECK(fg.events[0].a == GL_TEXTURE_2D);
            break;
        }
        case CTX_ENTRY_GEN_TEX_MIPMAP: {
            /* Target the pending texture so a missed sync would flush it. */
            app_gen_tex_mipmap(1);
            const int seq[] = { FG_EV_GEN_TEX_MIPMAP };
            expect_events("ctx-switch gen-tex-mipmap", seq, 1);
            CHECK(fg.events[0].a == 1);
            break;
        }
        case CTX_ENTRY_COPY_TEX_SUB2D: {
            app_copy_tex_sub2d(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 8, 8);
            const int seq[] = { FG_EV_COPY_TEX_SUB2D };
            expect_events("ctx-switch copy-tex-sub2d", seq, 1);
            CHECK(fg.events[0].a == GL_TEXTURE_2D);
            CHECK(fg.events[0].b == 8 && fg.events[0].slot == 0);
            break;
        }
        case CTX_ENTRY_COPY_TEX2D: {
            app_copy_tex2d(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, 8, 8, 0);
            const int seq[] = { FG_EV_COPY_TEX2D };
            expect_events("ctx-switch copy-tex2d", seq, 1);
            CHECK(fg.events[0].a == GL_TEXTURE_2D);
            CHECK(fg.events[0].b == GL_RGBA8 && fg.events[0].slot == 0);
            break;
        }
        case CTX_ENTRY_POP_ATTRIB: {
            perf_note_pop_attrib();
            expect_events("ctx-switch pop-attrib", NULL, 0);
            CHECK(g_perf_tls.fbo_drawn == 1);
            CHECK(g_perf_tls.fbos[10].unsafe == 1);
            expect_fbo_drawn = 1;
            break;
        }
        case CTX_ENTRY_DISPLAY_LIST: {
            perf_note_display_list();
            expect_events("ctx-switch display-list", NULL, 0);
            CHECK(g_perf_display_list_seen == 1);
            break;
        }
    }

    const unsigned long long base_deferred = (unsigned long long)(with_pending ? 1u : 0u);
    const unsigned long long base_executed = g_perf_tls.clr_executed;
    const char *switch_warn = warn_find_from(base_logs, "perf GL context switch detected");
    CHECK(switch_warn != NULL);
    {
        char dropped[64];
        snprintf(dropped, sizeof(dropped), "pending clears dropped=%d", with_pending ? 1 : 0);
        CHECK(strstr(switch_warn, dropped) != NULL);
    }
    CHECK(log_count_warn_from(base_logs) == 1);
    CHECK(log_count_warn_from(0) == 1);
    CHECK(g_logged_perf_ctx_switch == 1);
    check_ctx_switch_disabled(expect_fbo_drawn, expect_draw_fbo, expect_read_fbo);

    /* A second context change must not log again nor flush old pending. */
    const int logs_after_first = g_log_count;
    const int warns_after_first = log_count_warn_from(0);
    g_mock_ctx = &g_ctx_pool[1];
    fg_reset();
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    const int bind_seq[] = { FG_EV_BIND_FBO };
    expect_events("ctx-switch second bind", bind_seq, 1);
    CHECK(fg.events[0].a == GL_FRAMEBUFFER && fg.events[0].b == 20);
    CHECK(g_log_count == logs_after_first);
    CHECK(log_count_warn_from(0) == warns_after_first);
    CHECK(warn_find_from(logs_after_first, "perf GL context switch detected") == NULL);
    CHECK(g_logged_perf_ctx_switch == 1);
    CHECK(fg.texs[1].clear_count == 0);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 0);

    /* Subsequent hooks must not execute clear optimization (no skip/defer). */
    app_bind_fbo(GL_FRAMEBUFFER, 10);
    app_fbo_tex2d(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 2, 0);
    const unsigned one[1] = { GL_COLOR_ATTACHMENT0 };
    app_draw_buffers(1, one);
    app_clear_color(0.11f, 0.22f, 0.33f, 0.44f);
    const int clr_seq[] = { FG_EV_CLEAR };
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("ctx-switch future clear", clr_seq, 1);
    CHECK(fg.events[0].a == GL_COLOR_BUFFER_BIT);
    expect_tex_clear(2, 0.11f, 0.22f, 0.33f, 0.44f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    /* clr_deferred stays at the pre-switch value: no new deferral happened. */
    CHECK(g_perf_tls.clr_deferred == base_deferred);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == base_executed + 1);

    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    expect_events("ctx-switch future repeat clear", clr_seq, 1);
    expect_tex_clear(2, 0.11f, 0.22f, 0.33f, 0.44f, 2);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_deferred == base_deferred);
    CHECK(g_perf_tls.clr_skipped == 0);
    CHECK(g_perf_tls.clr_executed == base_executed + 2);
    CHECK(perf_wrap("glBindFramebuffer", (GlProc)fg_bind_fbo) == (GlProc)fg_bind_fbo);
    CHECK(perf_wrap("glClear", (GlProc)fg_clear) == (GlProc)fg_clear);
    CHECK(perf_wrap("glReadPixels", (GlProc)fg_read_pixels) == (GlProc)fg_read_pixels);
    CHECK(log_count_warn_from(0) == warns_after_first);
}

/* Token -> NULL is also a context switch; later NULL/token transitions must
 * not log again or flush old-context pending. */
static void scenario_ctx_switch_to_null(void) {
    runtime_init(1);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_fbo0_inv == 1);
    CHECK(g_perf_tbdr_mode == 1);
    CHECK(g_perf_profile == 1);
    CHECK(g_perf_tls.ctx == NULL);

    setup_pending_clear(10, 1, 0, 0.10f, 0.20f, 0.30f, 0.40f);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    app_active_tex(GL_TEXTURE0);
    app_bind_tex(GL_TEXTURE_2D, 1);
    CHECK(g_perf_tls.bound_tex2d_known[0] == 1);
    CHECK(g_perf_tls.fbos[10].valid == 1);
    CHECK(g_perf_tls.pending_count == 1);
    g_perf_tls.prog_sampler_valid[7] = 1;
    g_perf_tls.fbo0_seen = 1;
    g_perf_tls.vp_known = 1;
    g_perf_tls.vp_w = 640;
    g_perf_tls.vp_h = 480;
    CHECK(g_perf_tls.fbo_drawn == 1);

    const int base_logs = g_log_count;
    g_mock_ctx = NULL;
    fg_reset();
    CHECK(g_perf_tls.ctx != g_mock_ctx); /* token -> NULL */
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    const int rp_seq[] = { FG_EV_READ_PIXELS };
    expect_events("ctx-switch-to-null readpixels", rp_seq, 1);

    const char *switch_warn = warn_find_from(base_logs, "perf GL context switch detected");
    CHECK(switch_warn != NULL);
    CHECK(strstr(switch_warn, "pending clears dropped=1") != NULL);
    CHECK(log_count_warn_from(base_logs) == 1);
    CHECK(log_count_warn_from(0) == 1);
    CHECK(g_logged_perf_ctx_switch == 1);
    check_ctx_switch_disabled(0, 0, 0);

    /* Second call while still NULL, then NULL -> token, then token -> NULL:
     * none of these may log again or issue a GL flush. */
    const int logs_after_first = g_log_count;
    const int warns_after_first = log_count_warn_from(0);
    g_mock_ctx = NULL;
    fg_log_reset();
    app_read_pixels(0, 0, 4, 4, GL_RGBA, GL_FLOAT, NULL);
    const int rp_seq2[] = { FG_EV_READ_PIXELS };
    expect_events("ctx-switch-to-null second null readpixels", rp_seq2, 1);
    CHECK(g_log_count == logs_after_first);
    CHECK(log_count_warn_from(0) == warns_after_first);

    g_mock_ctx = &g_ctx_pool[3];
    fg_log_reset();
    app_bind_fbo(GL_FRAMEBUFFER, 20);
    const int bind_seq[] = { FG_EV_BIND_FBO };
    expect_events("ctx-switch-to-null null-to-token bind", bind_seq, 1);
    CHECK(fg.events[0].a == GL_FRAMEBUFFER && fg.events[0].b == 20);
    CHECK(g_log_count == logs_after_first);
    CHECK(log_count_warn_from(0) == warns_after_first);

    g_mock_ctx = NULL;
    fg_log_reset();
    app_read_pixels(0, 0, 2, 2, GL_RGBA, GL_FLOAT, NULL);
    expect_events("ctx-switch-to-null relog check", rp_seq2, 1);
    CHECK(warn_find_from(logs_after_first, "perf GL context switch detected") == NULL);
    CHECK(g_log_count == logs_after_first);
    CHECK(log_count_warn_from(0) == warns_after_first);
    CHECK(g_logged_perf_ctx_switch == 1);
    CHECK(g_perf_skip_clear == 0 && g_perf_defer_clear == 0);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 0);
    CHECK(fg.texs[1].clear_count == 0);
}

/* A normal first context (NULL -> token) must initialize, not disable. */
static void scenario_first_context(void) {
    runtime_init(0);
    CHECK(g_perf_tls.ctx == NULL);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_fbo0_inv == 0);
    CHECK(log_count_warn_from(0) == 0);

    /* A named non-color attach is the very first hook here: its unconditional
     * sync must initialize the first context without disabling optimizations. */
    const int first_named_seq[] = { FG_EV_NAMED_FBO_RB };
    fg_log_reset();
    app_named_fbo_rb(20, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 9);
    expect_events("first-context named noncolor", first_named_seq, 1);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_logged_perf_ctx_switch == 0);
    CHECK(warn_find_from(0, "perf GL context switch detected") == NULL);
    CHECK(log_count_warn_from(0) == 0);

    setup_pending_clear(10, 1, 0, 0.05f, 0.15f, 0.25f, 0.35f);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_logged_perf_ctx_switch == 0);
    CHECK(warn_find_from(0, "perf GL context switch detected") == NULL);
    CHECK(log_count_warn_from(0) == 0);

    const int flush_seq[] = { FG_EV_COLOR_MASK, FG_EV_CLEAR_BUF_FV, FG_EV_COLOR_MASK,
                              FG_EV_READ_PIXELS };
    fg_log_reset();
    app_read_pixels(0, 0, 8, 8, GL_RGBA, GL_FLOAT, NULL);
    expect_events("first-context flush", flush_seq, 4);
    expect_clear_event(&fg.events[1], 10, 0, 0.05f, 0.15f, 0.25f, 0.35f);
    expect_tex_clear(1, 0.05f, 0.15f, 0.25f, 0.35f, 1);
    CHECK(g_perf_tls.pending_count == 0);
    CHECK(g_perf_tls.clr_flushed == 1);
    CHECK(g_perf_tls.clr_deferred == 1);

    /* Optimization remains active: identical clear skipped, new color deferred. */
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.clr_skipped == 1);
    CHECK(g_perf_tls.clr_deferred == 1);

    app_clear_color(0.55f, 0.65f, 0.75f, 0.85f);
    fg_log_reset();
    app_clear(GL_COLOR_BUFFER_BIT);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.pending_count == 1);
    CHECK(g_perf_tls.clr_deferred == 2);
    CHECK(g_perf_tls.clr_skipped == 1);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_logged_perf_ctx_switch == 0);
    CHECK(log_count_warn_from(0) == 0);
}

/* ---- review5 P2-5: no FBO0/TBDR invalidation on uninitialized context ---- */
static void scenario_uninit_ctx_guard(int tbdr_mode) {
    CHECK(tbdr_mode == 1 || tbdr_mode == 2);
    runtime_init(1);
    CHECK(g_perf_skip_clear == 1);
    CHECK(g_perf_defer_clear == 1);
    CHECK(g_perf_fbo0_inv == 1);
    CHECK(g_perf_tbdr_mode == tbdr_mode);
    CHECK(g_perf_tls.ctx == NULL);

    /* Current-context token unavailable (NULL): the opt-in FBO0/TBDR paths must
     * not act on uninitialized TLS state. */
    g_mock_ctx = NULL;
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(g_perf_tls.draw_fbo == 0);
    CHECK(g_perf_tls.fbo_drawn == 0);
    CHECK(g_perf_tls.color_mask_full == 1);
    CHECK(!g_perf_tls.blend_on && !g_perf_tls.scissor_on && !g_perf_tls.depth_on &&
          !g_perf_tls.stencil_on && !g_perf_tls.rasterizer_discard_on);
    /* Make the FBO0 fullscreen heuristic otherwise eligible. */
    g_perf_tls.vp_x = 0;
    g_perf_tls.vp_y = 0;
    g_perf_tls.vp_w = 640;
    g_perf_tls.vp_h = 480;
    g_perf_tls.vp_known = 1;
    fg_log_reset();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(fg.nevents == 0);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 0);
    CHECK(ev_count(FG_EV_CLEAR) == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);
    CHECK(g_perf_tls.ctx == NULL);

    /* Also make the TBDR fullscreen heuristic eligible on an offscreen FBO. */
    fg_log_reset();
    app_bind_fbo(GL_FRAMEBUFFER, 5);
    const int bind_seq[] = { FG_EV_BIND_FBO };
    expect_events("uninit-ctx null bind", bind_seq, 1);
    CHECK(g_perf_tls.draw_fbo == 5);
    CHECK(g_perf_tls.fbo_drawn == 0);
    CHECK(g_perf_tls.ctx == NULL);
    perf_note_use_program(7);
    g_perf_tls.fbo_drawn = 0;
    fg_log_reset();
    perf_before_fullscreen_draw(GL_TRIANGLES, 0, 3);
    CHECK(fg.nevents == 0);
    CHECK(ev_count(FG_EV_INVALIDATE_FBO) == 0);
    CHECK(ev_count(FG_EV_CLEAR) == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.fbo0_inv_hits == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);
    CHECK(g_perf_tls.ctx == NULL);

    /* Once a valid first context token is available, normal invalidation resumes. */
    g_mock_ctx = &g_ctx_token;
    fg_log_reset();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
    CHECK(fg.nevents == 0);
    CHECK(g_perf_tls.inv_hits == 0);
    CHECK(g_perf_tls.vp_known == 0);
    CHECK(g_perf_tls.draw_fbo == 0);
    CHECK(g_perf_tls.fbo_drawn == 1);

    g_perf_tls.vp_x = 0;
    g_perf_tls.vp_y = 0;
    g_perf_tls.vp_w = 640;
    g_perf_tls.vp_h = 480;
    g_perf_tls.vp_known = 1;
    g_perf_tls.fbo_drawn = 0;
    fg_log_reset();
    perf_before_fullscreen_draw(GL_QUADS, 0, 4);
    const int fbo0_seq[] = { FG_EV_INVALIDATE_FBO };
    expect_events("uninit-ctx normal fbo0 invalidation", fbo0_seq, 1);
    CHECK(fg.events[0].a == GL_FRAMEBUFFER);
    CHECK(fg.events[0].b == 1);
    CHECK(fg.events[0].slot == GL_COLOR);
    CHECK(g_perf_tls.inv_hits == 1);
    CHECK(g_perf_tls.fbo0_inv_hits == 1);
    CHECK(g_perf_tls.fbo_drawn == 1);

    /* TBDR normal invalidate (mode 1) or clear (mode 2) on an offscreen FBO. */
    fg_log_reset();
    app_bind_fbo(GL_FRAMEBUFFER, 5);
    const int bind_seq2[] = { FG_EV_BIND_FBO };
    expect_events("uninit-ctx token bind", bind_seq2, 1);
    CHECK(g_perf_tls.draw_fbo == 5);
    CHECK(g_perf_tls.fbo_drawn == 0);
    perf_note_use_program(7);
    fg_log_reset();
    perf_before_fullscreen_draw(GL_TRIANGLES, 0, 3);
    if (tbdr_mode == 1) {
        const int tbdr_seq[] = { FG_EV_INVALIDATE_FBO };
        expect_events("uninit-ctx normal tbdr invalidate", tbdr_seq, 1);
        CHECK(fg.events[0].a == GL_FRAMEBUFFER);
        CHECK(fg.events[0].b == 1);
        CHECK(fg.events[0].slot == GL_COLOR_ATTACHMENT0);
    } else {
        const int tbdr_seq[] = { FG_EV_CLEAR };
        expect_events("uninit-ctx normal tbdr clear", tbdr_seq, 1);
        CHECK(fg.events[0].a == GL_COLOR_BUFFER_BIT);
        CHECK(fg.events[0].fbo == 5);
    }
    CHECK(g_perf_tls.inv_hits == 2);
    CHECK(g_perf_tls.fbo0_inv_hits == 1);
    CHECK(g_perf_tls.fbo_drawn == 1);
    CHECK(g_perf_tls.ctx == g_mock_ctx);
}

static void init_case(int argc, char **argv) {
    /* test init <quads_ok> <exp_skip> <exp_defer> <exp_fbo0> <expected_log_substr|-> */
    CHECK(argc == 7);
    int quads_ok = atoi(argv[2]);
    int exp_skip = atoi(argv[3]);
    int exp_defer = atoi(argv[4]);
    int exp_fbo0 = atoi(argv[5]);
    const char *expect = argv[6];

    fg_reset();
    memset(&g_perf_tls, 0, sizeof(g_perf_tls));
    g_log_count = 0;
    g_mock_ctx = &g_ctx_token;
    perf_init(quads_ok);

    CHECK(g_perf_skip_clear == exp_skip);
    CHECK(g_perf_defer_clear == exp_defer);
    CHECK(g_perf_fbo0_inv == exp_fbo0);
    CHECK(perf_active() == (exp_skip || exp_defer || exp_fbo0));

    if (exp_skip || exp_defer || exp_fbo0) {
        char want[160];
        snprintf(want, sizeof(want), "quads=%d skip_clear=%d defer_clear=%d fbo0_inv=%d",
                 quads_ok, exp_skip, exp_defer, exp_fbo0);
        int found = 0;
        for (int i = 0; i < g_log_count; ++i) {
            if (strstr(g_logs[i].msg, "guard: perf module") != NULL &&
                strstr(g_logs[i].msg, want) != NULL) {
                found = 1;
            }
        }
        CHECK(found);
    }

    if (strcmp(expect, "-") == 0) {
        int warns = 0;
        for (int i = 0; i < g_log_count; ++i) {
            if (g_logs[i].level == LOG_WARN) warns++;
        }
        CHECK(warns == 0);
    } else {
        int found = 0;
        for (int i = 0; i < g_log_count; ++i) {
            if (strstr(g_logs[i].msg, expect) != NULL) found = 1;
        }
        if (!found) {
            fprintf(stderr, "expected log not found: %s\n", expect);
            for (int i = 0; i < g_log_count; ++i) {
                fprintf(stderr, "  [%d] %s\n", g_logs[i].level, g_logs[i].msg);
            }
        }
        CHECK(found);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <scenario> [args]\n", argv[0]);
        return 2;
    }
    g_scenario = argv[1];
    g_mock_ctx = &g_ctx_token;

    if (strcmp(argv[1], "init") == 0) {
        init_case(argc, argv);
        printf("perf-test init(quads_ok=%d, skip=%d, defer=%d, fbo0=%d): %d checks PASS\n",
               atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), g_checks);
        return 0;
    } else if (strcmp(argv[1], "flush-scissor") == 0) {
        scenario_flush_scissor();
    } else if (strcmp(argv[1], "flush-mask") == 0) {
        scenario_flush_mask();
    } else if (strcmp(argv[1], "flush-restore") == 0) {
        scenario_flush_restore();
    } else if (strcmp(argv[1], "hole-materialize") == 0) {
        scenario_hole_materialize();
    } else if (strcmp(argv[1], "hole-flush") == 0) {
        scenario_hole_flush();
    } else if (strcmp(argv[1], "colormaski") == 0) {
        scenario_colormaski();
    } else if (strcmp(argv[1], "bindimage") == 0) {
        scenario_bindimage();
    } else if (strcmp(argv[1], "popattrib") == 0) {
        scenario_popattrib();
    } else if (strcmp(argv[1], "upload") == 0) {
        scenario_upload();
    } else if (strcmp(argv[1], "fbo0-off") == 0) {
        scenario_fbo0_off();
    } else if (strcmp(argv[1], "fbo0-on") == 0) {
        scenario_fbo0_on();
    } else if (strcmp(argv[1], "sticky-colormaski") == 0) {
        scenario_sticky_colormaski();
    } else if (strcmp(argv[1], "sticky-bindimage") == 0) {
        scenario_sticky_bindimage();
    } else if (strcmp(argv[1], "attach-rb") == 0) {
        scenario_attach_rb();
    } else if (strcmp(argv[1], "attach-layer") == 0) {
        scenario_attach_layer();
    } else if (strcmp(argv[1], "attach-read") == 0) {
        scenario_attach_read();
    } else if (strcmp(argv[1], "attach-read-other") == 0) {
        scenario_attach_read_other();
    } else if (strcmp(argv[1], "fbo0-clearbuf-blit") == 0) {
        scenario_fbo0_clearbuf_blit();
    } else if (strcmp(argv[1], "fbo0-stats") == 0) {
        scenario_fbo0_stats();
    } else if (strcmp(argv[1], "dirty-all-tex") == 0) {
        scenario_dirty_all_tex();
    } else if (strcmp(argv[1], "unknown-fbo") == 0) {
        scenario_unknown_fbo();
    } else if (strcmp(argv[1], "sampler-array") == 0) {
        scenario_sampler_array();
    } else if (strcmp(argv[1], "sampler-unit40") == 0) {
        scenario_sampler_unit40();
    } else if (strcmp(argv[1], "display-list") == 0) {
        scenario_display_list();
    } else if (strcmp(argv[1], "flush-discard") == 0) {
        scenario_flush_discard();
    } else if (strcmp(argv[1], "noncolor-attachments") == 0) {
        scenario_noncolor_attachments();
    } else if (strcmp(argv[1], "noncolor-same-fbo-flush") == 0) {
        scenario_noncolor_same_fbo_flush();
    } else if (strcmp(argv[1], "noncolor-multi-pending") == 0) {
        scenario_noncolor_multi_pending();
    } else if (strcmp(argv[1], "delete-hardening") == 0) {
        scenario_delete_hardening();
    } else if (strcmp(argv[1], "generic-2d") == 0) {
        scenario_generic_2d();
    } else if (strcmp(argv[1], "generic-3d") == 0) {
        scenario_generic_3d();
    } else if (strcmp(argv[1], "generic-unknown") == 0) {
        scenario_generic_unknown();
    } else if (strcmp(argv[1], "generic-detach") == 0) {
        scenario_generic_detach();
    } else if (strcmp(argv[1], "named-generic-2d") == 0) {
        scenario_named_generic_2d();
    } else if (strcmp(argv[1], "named-generic-3d") == 0) {
        scenario_named_generic_3d();
    } else if (strcmp(argv[1], "named-layer") == 0) {
        scenario_named_layer();
    } else if (strcmp(argv[1], "named-color-rb") == 0) {
        scenario_named_color_rb();
    } else if (strcmp(argv[1], "ctx-switch") == 0) {
        if (argc != 3) {
            fprintf(stderr, "usage: %s ctx-switch <entry>\n", argv[0]);
            return 2;
        }
        snprintf(g_scenario_buf, sizeof(g_scenario_buf), "ctx-switch-%s", argv[2]);
        g_scenario = g_scenario_buf;
        scenario_ctx_switch(argv[2]);
    } else if (strcmp(argv[1], "ctx-switch-to-null") == 0) {
        scenario_ctx_switch_to_null();
    } else if (strcmp(argv[1], "first-context") == 0) {
        scenario_first_context();
    } else if (strcmp(argv[1], "uninit-ctx") == 0) {
        if (argc != 3) {
            fprintf(stderr, "usage: %s uninit-ctx <tbdr-mode>\n", argv[0]);
            return 2;
        }
        int tbdr_mode = atoi(argv[2]);
        snprintf(g_scenario_buf, sizeof(g_scenario_buf), "uninit-ctx-tbdr%d", tbdr_mode);
        g_scenario = g_scenario_buf;
        scenario_uninit_ctx_guard(tbdr_mode);
    } else {
        fprintf(stderr, "unknown scenario: %s\n", argv[1]);
        return 2;
    }

    printf("perf-test %s: %d checks PASS\n", g_scenario, g_checks);
    return 0;
}
