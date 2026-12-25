#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef void *GLvoid;

enum {
    GL_TEXTURE_2D = 0x0DE1,
    GL_RENDERBUFFER = 0x8D41,
    GL_TEXTURE_BINDING_2D = 0x8069,
    GL_RENDERBUFFER_BINDING = 0x8CA7,
    GL_DRAW_FRAMEBUFFER_BINDING = 0x8CA6,
    GL_READ_FRAMEBUFFER_BINDING = 0x8CAA,
    GL_FRAMEBUFFER = 0x8D40,
    GL_DRAW_FRAMEBUFFER = 0x8CA9,
    GL_READ_FRAMEBUFFER = 0x8CA8,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GL_FRAMEBUFFER_UNSUPPORTED = 0x8CDD,
    GL_RGBA = 0x1908,
    GL_UNSIGNED_BYTE = 0x1401,
};

#define MAX_OBJ 64
static GLuint g_tex = 0;
static GLuint g_tex_fmt[MAX_OBJ];
static GLuint g_rb = 0;
static GLuint g_rb_fmt[MAX_OBJ];
static GLuint g_fbo = 0;
static GLuint g_attached_fmt = 0;
static GLuint g_draw_fbo = 0, g_read_fbo = 0;
static GLuint g_bound_tex = 0, g_bound_rb = 0;
static GLuint g_last_internal = 0;
static GLuint g_pending_err = 0;
static int g_call = 0;
int fake_gl_native_snorm = 0;

int fake_gl_call_count(void) { return g_call; }
void fake_gl_set_error(GLuint e) { g_pending_err = e; }
GLuint fake_gl_pending_error(void) { return g_pending_err; }
GLuint fake_gl_last_internal(void) { return g_last_internal; }
void fake_gl_reset(void) { g_pending_err = 0; g_last_internal = 0; g_call = 0; }
void fake_gl_set_bindings(GLuint tex, GLuint draw, GLuint read, GLuint rb) {
    g_bound_tex = tex; g_draw_fbo = draw; g_read_fbo = read; g_bound_rb = rb;
}
void fake_gl_get_bindings(GLuint *tex, GLuint *draw, GLuint *read, GLuint *rb) {
    if (tex) *tex = g_bound_tex;
    if (draw) *draw = g_draw_fbo;
    if (read) *read = g_read_fbo;
    if (rb) *rb = g_bound_rb;
}

static int is_snorm(GLuint f) { return f >= 0x8F94 && f <= 0x8F9B; }
static int supported(GLuint f) { return !is_snorm(f) || fake_gl_native_snorm; }

void glGenTextures(GLsizei n, GLuint *t) { for (int i = 0; i < n; i++) t[i] = ++g_tex; }
void glBindTexture(GLenum target, GLuint t) { (void)target; g_bound_tex = t; }
void glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }
void glTexImage2D(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *pixels) {
    (void)target; (void)level; (void)w; (void)h; (void)border; (void)format; (void)type; (void)pixels; g_call++; g_last_internal = (GLuint)internal;
    if (g_bound_tex < MAX_OBJ) g_tex_fmt[g_bound_tex] = (GLuint)internal;
}
void glTexStorage2D(GLenum target, GLint levels, GLenum internal, GLsizei w, GLsizei h) {
    (void)target; (void)levels; (void)w; (void)h; g_call++; g_last_internal = internal;
    if (g_bound_tex < MAX_OBJ) g_tex_fmt[g_bound_tex] = internal;
}
void glGenFramebuffers(GLsizei n, GLuint *f) { for (int i = 0; i < n; i++) f[i] = ++g_fbo; }
void glBindFramebuffer(GLenum target, GLuint f) {
    if (target == GL_DRAW_FRAMEBUFFER) g_draw_fbo = f;
    else if (target == GL_READ_FRAMEBUFFER) g_read_fbo = f;
    else { g_draw_fbo = f; g_read_fbo = f; }
}
void glFramebufferTexture2D(GLenum target, GLenum att, GLenum textarget, GLuint tex, GLint level) {
    (void)target; (void)att; (void)textarget; (void)level; g_attached_fmt = (tex < MAX_OBJ) ? g_tex_fmt[tex] : 0;
}
void glFramebufferRenderbuffer(GLenum target, GLenum att, GLenum rbtarget, GLuint rb) {
    (void)target; (void)att; (void)rbtarget; g_attached_fmt = (rb < MAX_OBJ) ? g_rb_fmt[rb] : 0;
}
void glDrawBuffers(GLsizei n, const GLuint *bufs) { (void)n; (void)bufs; }
GLenum glCheckFramebufferStatus(GLenum target) { (void)target; return supported(g_attached_fmt) ? GL_FRAMEBUFFER_COMPLETE : GL_FRAMEBUFFER_UNSUPPORTED; }
void glDeleteFramebuffers(GLsizei n, const GLuint *f) { (void)n; (void)f; }
void glGenRenderbuffers(GLsizei n, GLuint *r) { for (int i = 0; i < n; i++) r[i] = ++g_rb; }
void glBindRenderbuffer(GLenum target, GLuint r) { (void)target; g_bound_rb = r; }
void glRenderbufferStorage(GLenum target, GLenum internal, GLsizei w, GLsizei h) {
    (void)target; (void)w; (void)h; g_call++; g_last_internal = internal;
    if (g_bound_rb < MAX_OBJ) g_rb_fmt[g_bound_rb] = internal;
}
void glRenderbufferStorageMultisample(GLenum target, GLsizei samples, GLenum internal, GLsizei w, GLsizei h) {
    (void)samples; glRenderbufferStorage(target, internal, w, h);
}
void glDeleteRenderbuffers(GLsizei n, const GLuint *r) { (void)n; (void)r; }
GLenum glGetError(void) {
    if (g_pending_err) { GLuint e = g_pending_err; g_pending_err = 0; return e; }
    return 0;
}
const unsigned char *glGetString(GLenum name) { (void)name; return (const unsigned char *)"fake"; }
void glGetIntegerv(GLenum pname, GLint *params) {
    GLint v = 0;
    switch (pname) {
    case GL_TEXTURE_BINDING_2D: v = (GLint)g_bound_tex; break;
    case GL_RENDERBUFFER_BINDING: v = (GLint)g_bound_rb; break;
    case GL_DRAW_FRAMEBUFFER_BINDING: v = (GLint)g_draw_fbo; break;
    case GL_READ_FRAMEBUFFER_BINDING: v = (GLint)g_read_fbo; break;
    default: v = 0; break;
    }
    if (params) *params = v;
}
void glFlush(void) {}
void glFinish(void) {}
static void *resolve(const char *name) {
#define M(fn) if (strcmp(name, #fn) == 0) return (void *)fn
    M(glGenTextures); M(glBindTexture); M(glDeleteTextures); M(glTexImage2D); M(glTexStorage2D);
    M(glGenFramebuffers); M(glBindFramebuffer); M(glFramebufferTexture2D); M(glFramebufferRenderbuffer);
    M(glDrawBuffers); M(glCheckFramebufferStatus); M(glDeleteFramebuffers);
    M(glGenRenderbuffers); M(glBindRenderbuffer); M(glRenderbufferStorage); M(glRenderbufferStorageMultisample);
    M(glDeleteRenderbuffers); M(glGetError); M(glGetIntegerv); M(glGetString); M(glFlush); M(glFinish);
#undef M
    return 0;
}
void *glXGetProcAddress(const char *name) { return resolve(name); }
void *glXGetProcAddressARB(const char *name) { return resolve(name); }
__attribute__((constructor)) static void fake_init(void) {
    const char *e = getenv("FAKE_SNORM_NATIVE");
    if (e && e[0] == '1') fake_gl_native_snorm = 1;
}
