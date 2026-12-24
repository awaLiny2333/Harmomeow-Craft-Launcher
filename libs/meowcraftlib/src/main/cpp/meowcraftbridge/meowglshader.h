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
} MeowShaderRewrite;

/*
 * Rewrite a GLSL source.
 *
 * fix_scalar: promote Iris 1.4.5 centerDepth's `out float outputColor` to
 *             `out vec4 outputColor` (target is R32F; extra components are
 *             discarded by GL).
 * fix_nan:    insert `if (f > 4.0) return vec3(0.0);` after Spheremap
 *             decode's `float f = dot(fenc, fenc);` (returns vec3 only).
 *
 * Returns 1 and fills *out when the source changed (caller frees with
 * meow_shader_rewrite_free). Returns 0 and leaves *out zeroed when unchanged
 * or when no safe rewrite applies. Allocation failures also return 0.
 */
int meow_shader_rewrite(const char *source, size_t len,
                        int fix_scalar, int fix_nan,
                        MeowShaderRewrite *out);

void meow_shader_rewrite_free(MeowShaderRewrite *out);

#ifdef __cplusplus
}
#endif

#endif /* MEOWGLSHADER_H */
