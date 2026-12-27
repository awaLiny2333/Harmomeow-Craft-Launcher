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

/* Why GL_EXT_gpu_shader4 was injected (or would have been injected). When
 * several paths apply, gpu4_trigger reports the first in this order:
 * flat/noperspective, non-Lod builtin, Lod-only. */
enum {
    MEOW_GPU4_TRIGGER_NONE = 0,
    MEOW_GPU4_TRIGGER_FLAT = 1,     /* flat/noperspective on a varying */
    MEOW_GPU4_TRIGGER_BUILTIN = 2,  /* non-Lod EXT_gpu_shader4 builtin call */
    MEOW_GPU4_TRIGGER_LOD_ONLY = 3  /* only pre-existing *Lod calls; ARB absent */
};

/* Why an eligible-looking legacy source was left unchanged, for one-shot
 * diagnostics in the guard. */
enum {
    MEOW_GPU4_SKIP_NONE = 0,
    MEOW_GPU4_SKIP_OTHER_PP = 1, /* raw #define/#include/#if/#line etc. */
    MEOW_GPU4_SKIP_ARB_LOD = 2   /* *Lod-only trigger already covered by ARB */
};

/* Longest builtin table name is 27 characters ("texture2DRectProjGradOffset"). */
#define MEOW_GPU4_FIRST_BUILTIN_MAX 32

typedef struct {
    char *data;          /* rewritten NUL-terminated source; NULL when unchanged */
    size_t len;          /* length without the trailing NUL */
    int scalar_promoted; /* 1 when the Iris 1.4.5 centerDepth rewrite ran */
    int nan_guards;      /* number of Spheremap decode guards inserted */
    int gpu4_ext;        /* 1 when the GL_EXT_gpu_shader4 header was injected */
    int gpu4_mode;       /* 0 none, 1 comment slot, 2 blank slot, 3 inserted */
    int gpu4_trigger;    /* MEOW_GPU4_TRIGGER_*; populated when analysis ran */
    int gpu4_skip;       /* MEOW_GPU4_SKIP_*; nonzero for logged skip reasons */
    char gpu4_first_builtin[MEOW_GPU4_FIRST_BUILTIN_MAX];
                         /* earliest effective gpu4 builtin call, "" if none */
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
 *             `noperspective` on `varying`, or call a `GL_EXT_gpu_shader4`
 *             texture built-in without defining it locally, inject
 *             `#extension GL_EXT_gpu_shader4 : enable` after the version line.
 *             Recognized built-ins are the full EXT_gpu_shader4 texture surface
 *             (texelFetch and textureSize families, Array/rect/shadowCube
 *             lookups, Offset/LodOffset/Grad/GradOffset families) plus the
 *             pre-existing absolute-LOD (`*Lod`) lookups that the extension
 *             unlocks in fragment shaders; ARB-suffixed names and pre-existing
 *             core lookup names (e.g. `texture2D`) are excluded. The 11 `*Lod`
 *             lookups are ARB-aware: `#extension GL_ARB_shader_texture_lod` is
 *             parsed too, and when it is enabled/required while *Lod calls are
 *             the only trigger, the source is left unchanged
 *             (gpu4_skip = MEOW_GPU4_SKIP_ARB_LOD). Flat/noperspective or any
 *             other gpu4 builtin still injects regardless of ARB. This is the
 *             compatibility-profile extension that adds those GLSL 1.30
 *             qualifiers and built-ins to GLSL 1.10/1.20; it keeps
 *             `__VERSION__` and legacy built-ins intact. Only run it on a
 *             Compatibility context (the guard checks the profile).
 *             The source is expected to be preprocessed (Iris/Jcpp) so only
 *             #version/#extension/#pragma remain; raw sources that still carry
 *             other preprocessor directives (including #line) are declined
 *             unchanged by design (gpu4_skip = MEOW_GPU4_SKIP_OTHER_PP).
 *             gpu4_trigger, gpu4_skip and gpu4_first_builtin are populated even
 *             when the call returns 0, so callers can log one-shot diagnostics;
 *             on unchanged results the payload fields stay zeroed.
 *
 * Returns 1 and fills *out when the source changed (caller frees with
 * meow_shader_rewrite_free). Returns 0 when unchanged or when no safe rewrite
 * applies; payload fields are zeroed, while gpu4_trigger/gpu4_skip/
 * gpu4_first_builtin may carry diagnostic metadata (see above). Allocation
 * failures also return 0.
 */
int meow_shader_rewrite(const char *source, size_t len,
                        int fix_scalar, int fix_nan, int fix_gpu4,
                        MeowShaderRewrite *out);

void meow_shader_rewrite_free(MeowShaderRewrite *out);

#ifdef __cplusplus
}
#endif

#endif /* MEOWGLSHADER_H */
