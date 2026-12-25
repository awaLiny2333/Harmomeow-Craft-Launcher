/*
 * meowglshader.h - pure GLSL source rewrites used by the GL guard's cold
 * glShaderSource path (Maleoon BiSheng compiler workarounds).
 *
 * Kept free of OHOS/GL dependencies so the exact rewrite logic can be covered
 * by a host C regression test (tools/glv4/shader-rewrite-test/).
 */
#ifndef MEOWGLSHADER_H
#define MEOWGLSHADER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *data;          /* rewritten NUL-terminated source; NULL when unchanged */
    size_t len;          /* length without the trailing NUL */
    int scalar_promoted; /* 1 when the Iris 1.4.5 centerDepth rewrite ran */
    int nan_guards;      /* number of Spheremap decode guards inserted */
    int gpu4_ext;        /* 1 when the GL_EXT_gpu_shader4 header was injected */
    int gpu4_mode;       /* 0 none, 1 comment slot, 2 blank slot, 3 inserted */
} MeowShaderRewrite;

/*
 * Rewrite a GLSL source.
 *
 * fix_scalar: promote Iris 1.4.5 centerDepth's `out float outputColor` to
 *             `out vec4 outputColor` (target is R32F; extra components are
 *             discarded by GL).
 * fix_nan:    insert `if (f > 4.0) return vec3(0.0);` after Spheremap
 *             decode's `float f = dot(fenc, fenc);` (returns vec3 only).
 * fix_gpu4:   for `#version 110/120` sources that declare `flat` or
 *             `noperspective` on `varying`, or call `GL_EXT_gpu_shader4`-only
 *             texture built-ins (e.g. `texelFetch2D`, `textureSize2D`,
 *             `texture2DGrad`) without defining them locally, inject
 *             `#extension GL_EXT_gpu_shader4 : enable` after the version line.
 *             This is the compatibility-profile extension that adds those
 *             GLSL 1.30 qualifiers and built-ins to GLSL 1.10/1.20; it keeps
 *             `__VERSION__` and legacy built-ins intact. Only run it on a
 *             Compatibility context (the guard checks the profile).
 *
 * Returns 1 and fills *out when the source changed (caller frees with
 * meow_shader_rewrite_free). Returns 0 and leaves *out zeroed when unchanged
 * or when no safe rewrite applies. Allocation failures also return 0.
 */
int meow_shader_rewrite(const char *source, size_t len,
                        int fix_scalar, int fix_nan, int fix_gpu4,
                        MeowShaderRewrite *out);

void meow_shader_rewrite_free(MeowShaderRewrite *out);

#ifdef __cplusplus
}
#endif

#endif /* MEOWGLSHADER_H */
