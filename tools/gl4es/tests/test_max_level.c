/* ============================================================================
 * Host test for the pure GL_TEXTURE_MAX_LEVEL decision helpers in
 * deltas/glcore/src/gl/meowtexmax.h (shared with texture_params.c).
 *
 * No EGL/GLES context needed. Example (OHOS SDK clang; any C99 compiler works):
 *
 *   SDK="$HOME/.harmonybrew/opt/ohos-sdk/native"
 *   "$SDK/llvm/bin/clang" --target=aarch64-linux-ohos --sysroot="$SDK/sysroot" \
 *     -I tools/gl4es/deltas/glcore/src/gl \
 *     tools/gl4es/tests/test_max_level.c -o /tmp/test_max_level
 *   /tmp/test_max_level
 *
 * Background (2026-12-24): in FPE mode the bridge sets LIBGL_ES=2, so
 * hardext.esversion is 2; an ES2 EGL context request on this OpenHarmony stack
 * reports "OpenGL ES 3.2" (host EGL probe), hence GL_VERSION must be trusted.
 * On a strict ES2 context without GL_APPLE_texture_max_level, target_for() must
 * return 0 so texture.c keeps the upstream synthesis/glGenerateMipmap fallback.
 * ============================================================================ */
#include <stdio.h>
#include <string.h>

/* Minimal GL enum surface: the header is pure and the test must not depend on
 * ref/gl4es or any GL headers (tools/ must stay self-contained). */
typedef unsigned int GLenum;
#ifndef GL_TEXTURE_1D
#define GL_TEXTURE_1D 0x0DE0
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_TEXTURE_3D
#define GL_TEXTURE_3D 0x806F
#endif
#ifndef GL_TEXTURE_CUBE_MAP
#define GL_TEXTURE_CUBE_MAP 0x8513
#endif
#ifndef GL_TEXTURE_RECTANGLE_ARB
#define GL_TEXTURE_RECTANGLE_ARB 0x84F5
#endif
#ifndef GL_TEXTURE_CUBE_MAP_POSITIVE_X
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_X 0x8516
#define GL_TEXTURE_CUBE_MAP_POSITIVE_Y 0x8517
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Y 0x8518
#define GL_TEXTURE_CUBE_MAP_POSITIVE_Z 0x8519
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Z 0x851A
#endif
#ifndef GL_PROXY_TEXTURE_2D
#define GL_PROXY_TEXTURE_2D 0x8064
#endif

#include "meowtexmax.h"

static int fails = 0;

static void check_int(const char *name, int got, int want)
{
    if (got != want) {
        printf("FAIL %-55s got=%d want=%d\n", name, got, want);
        fails++;
    } else {
        printf("ok   %-55s %d\n", name, got);
    }
}

static void check_target(const char *name, GLenum target, GLenum want)
{
    GLenum got = meow_tex_max_level_target_for(target);
    if (got != want) {
        printf("FAIL %-55s got=0x%x want=0x%x\n", name, (unsigned)got, (unsigned)want);
        fails++;
    } else {
        printf("ok   %-55s 0x%x\n", name, (unsigned)got);
    }
}

int main(void)
{
    const char *apple_ext = "GL_EXT_foo GL_APPLE_texture_max_level GL_BAR";

    /* Extension-token matching: exact tokens only. */
    check_int("ext token present in list",
              meow_tex_ext_token(apple_ext, "GL_APPLE_texture_max_level"), 1);
    check_int("ext token at start",
              meow_tex_ext_token("GL_APPLE_texture_max_level GL_EXT_x", "GL_APPLE_texture_max_level"), 1);
    check_int("ext token at end",
              meow_tex_ext_token("GL_EXT_x GL_APPLE_texture_max_level", "GL_APPLE_texture_max_level"), 1);
    check_int("ext token only",
              meow_tex_ext_token("GL_APPLE_texture_max_level", "GL_APPLE_texture_max_level"), 1);
    check_int("ext token must not match substring",
              meow_tex_ext_token("GL_EXT_GL_APPLE_texture_max_level_SUFFIX", "GL_APPLE_texture_max_level"), 0);
    check_int("ext token empty list",
              meow_tex_ext_token("", "GL_APPLE_texture_max_level"), 0);
    check_int("ext token NULL list",
              meow_tex_ext_token(NULL, "GL_APPLE_texture_max_level"), 0);

    /* Capability decision (mirrors the probe; FPE hardext.esversion is 2). */
    check_int("ES1 + ES2 ver + no ext => unsupported",
              meow_tex_max_level_supported(1, "OpenGL ES 2.0", ""), 0);
    check_int("ES2 + 'OpenGL ES 2.0 Mesa' + no ext => unsupported",
              meow_tex_max_level_supported(2, "OpenGL ES 2.0 Mesa 25.0.1", ""), 0);
    check_int("ES2 + 'OpenGL ES 3.2 B312' + no ext => supported (host observed)",
              meow_tex_max_level_supported(2, "OpenGL ES 3.2 B312", ""), 1);
    check_int("ES2 + 'OpenGL ES 2.0' + GL_APPLE_texture_max_level => supported",
              meow_tex_max_level_supported(2, "OpenGL ES 2.0", apple_ext), 1);
    check_int("ES3 hardext => supported even if GL_VERSION lies",
              meow_tex_max_level_supported(3, "OpenGL ES 2.0", ""), 1);
    check_int("ES2 + NULL version + no ext => unsupported",
              meow_tex_max_level_supported(2, NULL, ""), 0);
    check_int("ES2 + ES3 ver + NULL extensions => supported",
              meow_tex_max_level_supported(2, "OpenGL ES 3.2", NULL), 1);

    /* Target normalization: only forwardable targets return non-zero. */
    check_target("GL_TEXTURE_2D -> 2D", GL_TEXTURE_2D, GL_TEXTURE_2D);
    check_target("GL_TEXTURE_1D -> 2D (emulated)", GL_TEXTURE_1D, GL_TEXTURE_2D);
    check_target("GL_TEXTURE_3D -> 2D (emulated)", GL_TEXTURE_3D, GL_TEXTURE_2D);
    check_target("GL_TEXTURE_RECTANGLE_ARB -> 2D (emulated)", GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_2D);
    check_target("GL_TEXTURE_CUBE_MAP -> CUBE", GL_TEXTURE_CUBE_MAP, GL_TEXTURE_CUBE_MAP);
    check_target("cube face +X -> CUBE", GL_TEXTURE_CUBE_MAP_POSITIVE_X, GL_TEXTURE_CUBE_MAP);
    check_target("cube face -Z -> CUBE", GL_TEXTURE_CUBE_MAP_NEGATIVE_Z, GL_TEXTURE_CUBE_MAP);
    check_target("proxy target -> not forwardable", GL_PROXY_TEXTURE_2D, 0);
    check_target("unknown enum -> not forwardable", 0x1234, 0);

    /* P1-1: mipmap_done at level>=max_level must require a forwarded target. */
    check_int("mark done: ES2 fallback (target_ok=0) at level=max => no",
              meow_tex_mark_mipmap_done(1, 0, 0, 4, 4, 1024, 1024), 0);
    check_int("mark done: forwarded target at level=max => yes",
              meow_tex_mark_mipmap_done(1, 1, 0, 4, 4, 1024, 1024), 1);
    check_int("mark done: ES2 fallback at last full-chain level => no",
              meow_tex_mark_mipmap_done(1, 0, 0, 10, 4, 1024, 1024), 0);
    check_int("mark done: forwarded target at last full-chain level => yes",
              meow_tex_mark_mipmap_done(1, 1, 0, 10, 4, 1024, 1024), 1);
    check_int("mark done: forwarded target below max => no",
              meow_tex_mark_mipmap_done(1, 1, 0, 3, 4, 1024, 1024), 0);
    check_int("mark done: level 0 with max_level=0 => no",
              meow_tex_mark_mipmap_done(1, 1, 0, 0, 0, 1024, 1024), 0);
    check_int("mark done: already done => no change signal",
              meow_tex_mark_mipmap_done(1, 1, 1, 4, 4, 1024, 1024), 0);
    check_int("mark done: MEOW_TEX_MAX_LEVEL=0 (enabled=0) => no",
              meow_tex_mark_mipmap_done(0, 1, 0, 4, 4, 1024, 1024), 0);

    /* MEOW_TEX_MAX_LEVEL=0 + reload boundaries of the level-0 reset. */
    check_int("reset done: disabled + first upload => no (strict upstream)",
              meow_tex_reset_mipmap_done(0, 0, 0, 0, 1024, 1024, -1), 0);
    check_int("reset done: disabled + resize => no (strict upstream)",
              meow_tex_reset_mipmap_done(0, 1, 512, 512, 1024, 1024, 4), 0);
    check_int("reset done: enabled + first upload => yes",
              meow_tex_reset_mipmap_done(1, 0, 0, 0, 1024, 1024, 4), 1);
    check_int("reset done: enabled + same-size reload max_level=4 => no",
              meow_tex_reset_mipmap_done(1, 1, 1024, 1024, 1024, 1024, 4), 0);
    check_int("reset done: enabled + resize => yes",
              meow_tex_reset_mipmap_done(1, 1, 512, 512, 1024, 1024, 4), 1);
    check_int("reset done: enabled + max_level=0 (mm0/reload) => yes",
              meow_tex_reset_mipmap_done(1, 1, 1024, 1024, 1024, 1024, 0), 1);

    /* max_level==0 / base_level default -1 boundary and the A/B escape. */
    check_int("suppress mm0: enabled, max=0, base=-1 (default) => yes",
              meow_tex_suppress_zero_max(1, 0, -1), 1);
    check_int("suppress mm0: enabled, max=0, base=0 => yes",
              meow_tex_suppress_zero_max(1, 0, 0), 1);
    check_int("suppress mm0: enabled, max=0, base=1 => no",
              meow_tex_suppress_zero_max(1, 0, 1), 0);
    check_int("suppress mm0: enabled, max=4, base=-1 => no",
              meow_tex_suppress_zero_max(1, 4, -1), 0);
    check_int("suppress mm0: disabled, max=0, base=-1 => no (upstream)",
              meow_tex_suppress_zero_max(0, 0, -1), 0);
    check_int("suppress mm0: disabled, max=0, base=0 => yes (upstream)",
              meow_tex_suppress_zero_max(0, 0, 0), 1);

    printf("\n%s: %d failure(s)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
