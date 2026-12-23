/* ============================================================================
 * Meowcraft delta helper: pure GL_TEXTURE_MAX_LEVEL capability/target logic.
 *
 * Kept header-only so tools/gl4es/tests/test_max_level.c can host-test the
 * decisions without a GLES context. texture_params.c uses these helpers for the
 * real probe/forwarding; texture.c uses the returned target to decide whether
 * clamping (>max_level synthesis skip / mipmap_done) is allowed.
 *
 * A target returning 0 means "cannot forward MAX_LEVEL here": the caller MUST
 * keep the upstream fallback (synthesise the chain and let realize_textures
 * call glGenerateMipmap) so levels above max_level are never left undefined
 * (pure ES2 / no GL_APPLE_texture_max_level).
 * ============================================================================ */
#ifndef MEOWTEXMAX_H
#define MEOWTEXMAX_H

#include <stddef.h>
#include <string.h>

/* GL_TEXTURE_RECTANGLE_ARB is not in every GL header set. */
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

/* Exact whitespace-delimited extension-token match (GL_EXTENSIONS is a
 * space-separated list; avoid matching GL_APPLE_texture_max_level_EXT etc.). */
static inline int meow_tex_ext_token(const char *exts, const char *name)
{
    size_t len;
    const char *p;
    if (!exts || !name) return 0;
    len = strlen(name);
    p = exts;
    while ((p = strstr(p, name)) != NULL) {
        int left_ok = (p == exts || p[-1] == ' ');
        int right_ok = (p[len] == '\0' || p[len] == ' ');
        if (left_ok && right_ok) return 1;
        p += len;
    }
    return 0;
}

/* Capability decision used by meow_gles_has_tex_max_level().
 * hardext.esversion is 2 in FPE mode (LIBGL_ES=2), so GL_VERSION must be
 * consulted: an ES2 context request on the OpenHarmony stack was observed to
 * report "OpenGL ES 3.2". GL_APPLE_texture_max_level covers ES2 drivers that
 * expose the extension instead. */
static inline int meow_tex_max_level_supported(int esversion, const char *ver, const char *exts)
{
    int es3 = (esversion >= 3) ? 1 : 0;
    int apple_ext = exts ? meow_tex_ext_token(exts, "GL_APPLE_texture_max_level") : 0;
    if (!es3 && ver && strstr(ver, "OpenGL ES 3.") != NULL)
        es3 = 1;
    return (es3 || apple_ext) ? 1 : 0;
}

/* Normalized GLES target on which GL_TEXTURE_MAX_LEVEL must be set for a
 * desktop target, or 0 when this target must keep the upstream fallback.
 * 1D/3D/RECT are emulated on 2D by gl4es; cube faces address the cube object. */
static inline GLenum meow_tex_max_level_target_for(GLenum target)
{
    switch (target) {
        case GL_TEXTURE_1D:
        case GL_TEXTURE_2D:
        case GL_TEXTURE_3D:
        case GL_TEXTURE_RECTANGLE_ARB:
            return GL_TEXTURE_2D;
        case GL_TEXTURE_CUBE_MAP:
        case GL_TEXTURE_CUBE_MAP_POSITIVE_X:
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_X:
        case GL_TEXTURE_CUBE_MAP_POSITIVE_Y:
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_Y:
        case GL_TEXTURE_CUBE_MAP_POSITIVE_Z:
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_Z:
            return GL_TEXTURE_CUBE_MAP;
        default:
            return 0;
    }
}

/* Same recurrence as gl4es' static maxlevel(w,h) in texture.c. */
static inline int meow_tex_maxlevel(int w, int h)
{
    int mlevel = 0;
    while (w != 1 || h != 1) {
        w >>= 1; h >>= 1;
        if (!w) w = 1;
        if (!h) h = 1;
        ++mlevel;
    }
    return mlevel;
}

/* P1-1 gate: mark mipmap_done at level>=max_level ONLY when MAX_LEVEL is
 * actually forwarded for this target. On pure ES2 (target_ok==0) this returns
 * 0 so realize_textures(1) still calls glGenerateMipmap and fills >max levels;
 * otherwise MC's per-sprite 1x1 level-max upload would leave them undefined. */
static inline int meow_tex_mark_mipmap_done(int enabled, int target_ok, int done,
                                            int level, int max_level, int w, int h)
{
    if (!enabled || !target_ok || done || level <= 0)
        return 0;
    return ((max_level > 0 && level >= max_level)
            || level == meow_tex_maxlevel(w, h)) ? 1 : 0;
}

/* Part of the MAX_LEVEL fix set: reset mipmap_done on level-0 (re)allocation.
 * Gated by `enabled` so MEOW_TEX_MAX_LEVEL=0 restores upstream state handling
 * (upstream only resets for automipmap==5). */
static inline int meow_tex_reset_mipmap_done(int enabled, int valid,
                                             int old_w, int old_h, int new_w, int new_h,
                                             int max_level)
{
    if (!enabled)
        return 0;
    return (!valid || old_w != new_w || old_h != new_h || max_level == 0) ? 1 : 0;
}

/* max_level==0 suppression; base_level defaults to -1 (not 0), so the upstream
 * `max_level==base_level && max_level==0` test never fires. Disabled -> exact
 * upstream expression for the A/B escape. */
static inline int meow_tex_suppress_zero_max(int enabled, int max_level, int base_level)
{
    if (!enabled)
        return (max_level == base_level && max_level == 0) ? 1 : 0;
    return (base_level <= 0 && max_level == 0) ? 1 : 0;
}

#endif /* MEOWTEXMAX_H */
