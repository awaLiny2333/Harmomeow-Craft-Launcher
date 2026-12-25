#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef void *GLvoid;
typedef void (*FnTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void (*FnTexStorage2D)(GLenum, GLint, GLenum, GLsizei, GLsizei);
typedef void (*FnRenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
typedef void (*FnRenderbufferStorageMultisample)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);

/* guard resolves this from RTLD_DEFAULT; mutable so tests can switch contexts. */
static int g_ctx0;
static void *g_test_ctx = &g_ctx0;
void *eglGetCurrentContext(void) { return g_test_ctx; }
void fake_egl_set_context(void *ctx) { g_test_ctx = ctx; }

extern int fake_gl_native_snorm;
extern GLuint fake_gl_last_internal(void);
extern void fake_gl_reset(void);
extern void fake_gl_set_error(GLuint e);
extern GLuint fake_gl_pending_error(void);
extern void fake_gl_set_bindings(GLuint tex, GLuint draw, GLuint read, GLuint rb);
extern void fake_gl_get_bindings(GLuint *tex, GLuint *draw, GLuint *read, GLuint *rb);

static int fails = 0, checks = 0;
#define CHECK(c, m) do { checks++; if (!(c)) { fails++; printf("FAIL: %s\n", m); } } while (0)

static void *guard = NULL;
static void *(*getproc)(const char *) = NULL;

static void init_guard(const char *mode, int native) {
    setenv("MEOW_FIX_SNORM_RT", mode, 1);
    setenv("FAKE_SNORM_NATIVE", native ? "1" : "0", 1);
    fake_gl_native_snorm = native;
    fake_egl_set_context(&g_ctx0);
    const char *so = getenv("MEOW_GUARD_SO");
    if (so == NULL || so[0] == '\0') so = "/tmp/meow-snorm-guard/libmeowglguard.so";
    guard = dlopen(so, RTLD_NOW | RTLD_GLOBAL);
    if (!guard) { fprintf(stderr, "dlopen: %s\n", dlerror()); exit(2); }
    getproc = (void *(*)(const char *))dlsym(guard, "glXGetProcAddress");
    if (!getproc) { fprintf(stderr, "no glXGetProcAddress\n"); exit(2); }
}
static FnTexImage2D tex_image(void) { return (FnTexImage2D)getproc("glTexImage2D"); }
static FnTexStorage2D tex_storage(void) { return (FnTexStorage2D)getproc("glTexStorage2D"); }
static FnRenderbufferStorage rb_storage(void) { return (FnRenderbufferStorage)getproc("glRenderbufferStorage"); }
static FnRenderbufferStorageMultisample rb_storage_ms(void) {
    return (FnRenderbufferStorageMultisample)getproc("glRenderbufferStorageMultisample");
}

static void call_tex(GLuint ifmt, int data) {
    FnTexImage2D f = tex_image();
    static char dummy[4];
    f(0x0DE1, 0, (GLint)ifmt, 4, 4, 0, 0x1908, 0x1401, data ? dummy : NULL);
}
static void call_storage(GLuint ifmt) { tex_storage()(0x0DE1, 1, ifmt, 4, 4); }
static void call_rb(GLuint ifmt) { rb_storage()(0x8D41, ifmt, 4, 4); }
static void call_rb_ms(GLuint ifmt) { rb_storage_ms()(0x8D41, 4, ifmt, 4, 4); }

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "auto";
    int native = argc > 2 ? atoi(argv[2]) : 0;
    init_guard(mode, native);

    if (strcmp(mode, "auto") == 0 && !native) {
        GLuint tex, draw, read, rb;
        fake_gl_reset();
        fake_gl_set_bindings(900, 901, 902, 903);
        call_tex(0x8F97, 0);
        CHECK(fake_gl_last_internal() == 0x881A, "auto unsupported RGBA8_SNORM -> RGBA16F");
        fake_gl_get_bindings(&tex, &draw, &read, &rb);
        CHECK(tex == 900 && draw == 901 && read == 902 && rb == 903,
              "auto probe restores texture/draw/read/RB bindings");
        fake_gl_reset(); call_storage(0x8F96);
        CHECK(fake_gl_last_internal() == 0x881B, "auto unsupported RGB8_SNORM storage -> RGB16F");
        fake_gl_reset(); call_rb(0x8F97);
        CHECK(fake_gl_last_internal() == 0x881A, "auto unsupported RGBA8_SNORM RB -> RGBA16F");
        fake_gl_reset(); call_rb_ms(0x8F97);
        CHECK(fake_gl_last_internal() == 0x881A, "auto unsupported RGBA8_SNORM MSAA RB -> RGBA16F");
        fake_gl_reset(); call_tex(0x8F97, 1);
        CHECK(fake_gl_last_internal() == 0x8F97, "data-bearing SNORM not remapped");
        fake_gl_reset(); call_tex(0x8058, 0);
        CHECK(fake_gl_last_internal() == 0x8058, "non-SNORM untouched");
        /* auto probe drains a pre-existing error once and still maps. */
        fake_gl_reset(); fake_gl_set_error(0x0500); call_tex(0x8F9B, 0);
        CHECK(fake_gl_last_internal() == 0x8814, "auto maps despite pre-existing error");
        CHECK(fake_gl_pending_error() == 0, "auto probe consumes pre-existing error");
        /* P1-1: 17 distinct contexts exceed the 16-slot table; the 17th must
         * still map conservatively instead of silently keeping native SNORM. */
        for (int i = 0; i <= 16; i++) {
            static int extra_ctx[16];
            fake_egl_set_context(i == 0 ? &g_ctx0 : &extra_ctx[i - 1]);
            fake_gl_reset();
            call_tex(0x8F97, 0);
            if (fake_gl_last_internal() != 0x881A) {
                char msg[96];
                snprintf(msg, sizeof(msg), "auto context %d mapped conservatively on table full", i);
                CHECK(0, msg);
            }
        }
        CHECK(1, "auto 17 contexts all map");
        /* P1-1: no current EGL context must also fail toward mapping. Use a
         * fresh format so the one-time "state unavailable" log slot is free. */
        fake_egl_set_context(NULL);
        fake_gl_reset(); call_tex(0x8F98, 0);
        CHECK(fake_gl_last_internal() == 0x822E, "auto null EGL context maps conservatively");
        fake_egl_set_context(&g_ctx0);
    } else if (strcmp(mode, "auto") == 0 && native) {
        fake_gl_reset(); call_tex(0x8F97, 0);
        CHECK(fake_gl_last_internal() == 0x8F97, "auto native keeps RGBA8_SNORM");
        fake_gl_reset(); call_storage(0x8F96);
        CHECK(fake_gl_last_internal() == 0x8F96, "auto native keeps RGB8_SNORM storage");
        fake_gl_reset(); call_rb(0x8F97);
        CHECK(fake_gl_last_internal() == 0x8F97, "auto native keeps RB SNORM");
        /* With a native-capable driver but no state/context, AUTO fails toward
         * mapping (documented conservative direction). */
        fake_egl_set_context(NULL);
        fake_gl_reset(); call_tex(0x8F98, 0);
        CHECK(fake_gl_last_internal() == 0x822E, "auto native null-context maps conservatively");
        fake_egl_set_context(&g_ctx0);
    } else if (strcmp(mode, "1") == 0) {
        fake_gl_reset(); call_tex(0x8F97, 0);
        CHECK(fake_gl_last_internal() == 0x881A, "force maps RGBA8_SNORM even if native");
        fake_gl_reset(); call_storage(0x8F96);
        CHECK(fake_gl_last_internal() == 0x881B, "force maps RGB8_SNORM storage");
        fake_gl_reset(); call_rb(0x8F97);
        CHECK(fake_gl_last_internal() == 0x881A, "force maps RGBA8_SNORM RB");
        fake_gl_reset(); fake_gl_set_error(0x0500); call_tex(0x8F97, 0);
        CHECK(fake_gl_pending_error() == 0x0500, "force does not touch pre-existing error");
        /* P1-1: FORCE_ON must not depend on the per-context table or EGL context. */
        for (int i = 1; i <= 17; i++) {
            static int force_ctx[17];
            fake_egl_set_context(&force_ctx[i - 1]);
            fake_gl_reset();
            call_tex(0x8F97, 0);
            if (fake_gl_last_internal() != 0x881A) {
                char msg[96];
                snprintf(msg, sizeof(msg), "force context %d mapped regardless of table", i);
                CHECK(0, msg);
            }
        }
        CHECK(1, "force maps across 17 contexts");
        fake_egl_set_context(NULL);
        fake_gl_reset(); call_tex(0x8F97, 0);
        CHECK(fake_gl_last_internal() == 0x881A, "force maps with null EGL context");
        fake_egl_set_context(&g_ctx0);
    } else if (strcmp(mode, "0") == 0) {
        fake_gl_reset(); call_tex(0x8F97, 0);
        CHECK(fake_gl_last_internal() == 0x8F97, "off keeps RGBA8_SNORM");
        fake_gl_reset(); call_storage(0x8F96);
        CHECK(fake_gl_last_internal() == 0x8F96, "off keeps RGB8_SNORM storage");
        fake_gl_reset(); call_rb(0x8F97);
        CHECK(fake_gl_last_internal() == 0x8F97, "off keeps RB SNORM");
        fake_gl_reset(); fake_gl_set_error(0x0500); call_tex(0x8F97, 0);
        CHECK(fake_gl_pending_error() == 0x0500, "off does not touch pre-existing error");
    }
    printf("MODE=%s native=%d checks=%d fails=%d\n", mode, native, checks, fails);
    return fails ? 1 : 0;
}
