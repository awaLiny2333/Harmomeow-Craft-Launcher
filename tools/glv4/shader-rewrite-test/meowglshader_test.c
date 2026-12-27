/*
 * Host regression for meowglshader.c (pure C; no device, GL, or OHOS headers).
 *
 * Covers the three GLv4 shader-source workarounds and the safety boundaries:
 *   - Iris 1.4.5 centerDepth scalar out float -> out vec4
 *   - Spheremap decode f>4 guard only in vec3-returning functions
 *   - legacy #version 110/120 flat/noperspective varying or GL_EXT_gpu_shader4
 *     texture built-ins (full extension surface incl. the *Lod lookups it
 *     unlocks in fragment shaders) ->
 *     `#extension GL_EXT_gpu_shader4 : enable`
 *   - GL_ARB_shader_texture_lod-aware *Lod-only gating (declined when ARB is
 *     enabled/required) plus trigger/skip diagnostics in MeowShaderRewrite
 *   - comments stripped for matching but preserved in output
 *   - all matching vec3 functions rewritten; non-vec3 / inner-block skipped
 *   - header injection boundaries (versions, ES, directives, identifiers,
 *     flat out/in, centroid, existing extension directives, line numbering,
 *     raw preprocessor directives skipped by design, preprocessed-source shape)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglshader.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond, label) do { \
    g_checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", label, __FILE__, __LINE__); \
        g_failures++; \
    } \
} while (0)

static int contains(const char *hay, const char *needle) {
    return hay != NULL && strstr(hay, needle) != NULL;
}

static size_t count_occurrences(const char *hay, const char *needle) {
    size_t n = 0;
    size_t nl = strlen(needle);
    if (hay == NULL || nl == 0) {
        return 0;
    }
    while ((hay = strstr(hay, needle)) != NULL) {
        n++;
        hay += nl;
    }
    return n;
}

static MeowShaderRewrite run_flags(const char *src, int fix_scalar, int fix_nan,
                                   int fix_gpu4) {
    MeowShaderRewrite out;
    memset(&out, 0, sizeof(out));
    int rc = meow_shader_rewrite(src, strlen(src), fix_scalar, fix_nan, fix_gpu4, &out);
    if (rc != (out.data != NULL)) {
        fprintf(stderr, "FAIL: return/data mismatch\n");
        g_failures++;
    }
    if (out.data != NULL) {
        CHECK(out.len == strlen(out.data), "out.len excludes NUL");
    } else {
        /* Unchanged results keep payload fields zeroed; gpu4_trigger/gpu4_skip/
         * gpu4_first_builtin may carry diagnostics and are asserted by the
         * dedicated tests below. */
        CHECK(out.len == 0 && out.scalar_promoted == 0 && out.nan_guards == 0 &&
                  out.gpu4_ext == 0 && out.gpu4_mode == 0,
              "unchanged payload is zeroed");
    }
    return out;
}

/* Existing PR #11 tests run with the new opt-in pass off, so their expected
 * outputs are unchanged; the new tests below call run_flags explicitly. */
static MeowShaderRewrite run(const char *src, int fix_scalar, int fix_nan) {
    return run_flags(src, fix_scalar, fix_nan, 0);
}

static int line_count(const char *s) {
    int n = 0;
    for (; *s != '\0'; s++) {
        if (*s == '\n') {
            n++;
        }
    }
    return n;
}

static int line_number_of(const char *s, const char *needle) {
    int line = 1;
    for (const char *p = s; p < needle; p++) {
        if (*p == '\n') {
            line++;
        }
    }
    return line;
}

static void check_gpu4_unchanged(const char *label, const char *src) {
    MeowShaderRewrite r = run_flags(src, 1, 1, 1);
    CHECK(r.data == NULL, label);
    if (r.data != NULL) {
        meow_shader_rewrite_free(&r);
    }
}

/* The 11 pre-existing absolute-LOD names that ARB_shader_texture_lod also
 * unlocks in fragment shaders (unsuffixed). EXT_gpu_shader4 injection is
 * declined for a Lod-only trigger when that ARB extension is enabled/required. */
static const char *const kArbLodTextureNames[] = {
    "shadow1DLod",
    "shadow1DProjLod",
    "shadow2DLod",
    "shadow2DProjLod",
    "texture1DLod",
    "texture1DProjLod",
    "texture2DLod",
    "texture2DProjLod",
    "texture3DLod",
    "texture3DProjLod",
    "textureCubeLod",
};

static int test_is_arb_lod_name(const char *name) {
    for (size_t i = 0;
         i < sizeof(kArbLodTextureNames) / sizeof(kArbLodTextureNames[0]); i++) {
        if (strcmp(name, kArbLodTextureNames[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

/* `name(s)` in a minimal #version 120 fragment shader must be recognized as a
 * GL_EXT_gpu_shader4 texture built-in. The rewriter is lexical, so arguments
 * are not type-checked; realistic shapes are covered separately below. */
static void check_gpu4_ext_builtin(const char *name) {
    char src[512];
    char label[128];
    int n = snprintf(src, sizeof(src),
                     "#version 120\nuniform sampler2D s;\n"
                     "void main() { gl_FragColor = %s(s); }\n", name);
    int l = snprintf(label, sizeof(label),
                     "gpu4 EXT_gpu_shader4 builtin %s accepted", name);
    if (n <= 0 || (size_t)n >= sizeof(src) ||
        l <= 0 || (size_t)l >= sizeof(label)) {
        CHECK(0, "EXT builtin fixture fits");
        return;
    }
    MeowShaderRewrite r = run_flags(src, 1, 1, 1);
    int want_trigger = test_is_arb_lod_name(name)
        ? MEOW_GPU4_TRIGGER_LOD_ONLY : MEOW_GPU4_TRIGGER_BUILTIN;
    CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 3 &&
              r.gpu4_trigger == want_trigger &&
              r.gpu4_skip == MEOW_GPU4_SKIP_NONE &&
              strcmp(r.gpu4_first_builtin, name) == 0,
          label);
    if (r.data != NULL) {
        meow_shader_rewrite_free(&r);
    }
}

/* A name that is not an EXT_gpu_shader4 texture built-in must not trigger. */
static void check_gpu4_non_ext_builtin(const char *name) {
    char src[512];
    char label[128];
    int n = snprintf(src, sizeof(src),
                     "#version 120\nuniform sampler2D s;\n"
                     "void main() { gl_FragColor = %s(s); }\n", name);
    int l = snprintf(label, sizeof(label),
                     "gpu4 non-EXT_gpu_shader4 name %s untouched", name);
    if (n <= 0 || (size_t)n >= sizeof(src) ||
        l <= 0 || (size_t)l >= sizeof(label)) {
        CHECK(0, "non-EXT fixture fits");
        return;
    }
    check_gpu4_unchanged(label, src);
}

/* Realistic statement shapes for the newly covered families (array/rect/cube/
 * Offset/LodOffset/Grad/GradOffset, standalone calls, initializers). */
static void check_gpu4_ext_call(const char *label, const char *call) {
    char src[512];
    int n = snprintf(src, sizeof(src),
                     "#version 120\n"
                     "uniform sampler2D s;\nuniform sampler2DArray sa;\n"
                     "void main() {\n    %s;\n}\n", call);
    if (n <= 0 || (size_t)n >= sizeof(src)) {
        CHECK(0, label);
        return;
    }
    MeowShaderRewrite r = run_flags(src, 1, 1, 1);
    CHECK(r.data != NULL && r.gpu4_ext == 1, label);
    if (r.data != NULL) {
        meow_shader_rewrite_free(&r);
    }
}

/* Assert an unchanged result was declined for a specific diagnostics reason. */
static void check_gpu4_skip_meta(const char *label, const char *src,
                                 int want_skip, int want_trigger,
                                 const char *want_first) {
    char detail[256];
    snprintf(detail, sizeof(detail), "%s [skip=%d trigger=%d first=%s]",
             label, want_skip, want_trigger, want_first);
    MeowShaderRewrite r = run_flags(src, 1, 1, 1);
    CHECK(r.data == NULL, label);
    CHECK(r.gpu4_skip == want_skip && r.gpu4_trigger == want_trigger &&
              strcmp(r.gpu4_first_builtin, want_first) == 0,
          detail);
    if (r.data != NULL) {
        meow_shader_rewrite_free(&r);
    }
}

/* Assert an injected result reports the expected trigger classification and
 * earliest effective builtin name. */
static void check_gpu4_trigger_meta(const char *label, const char *src,
                                    int want_trigger, const char *want_first) {
    char detail[256];
    snprintf(detail, sizeof(detail), "%s [trigger=%d first=%s]",
             label, want_trigger, want_first);
    MeowShaderRewrite r = run_flags(src, 1, 1, 1);
    CHECK(r.data != NULL && r.gpu4_ext == 1 &&
              r.gpu4_mode >= 1 && r.gpu4_mode <= 3 &&
              r.gpu4_skip == MEOW_GPU4_SKIP_NONE &&
              r.gpu4_trigger == want_trigger &&
              strcmp(r.gpu4_first_builtin, want_first) == 0,
          detail);
    if (r.data != NULL) {
        meow_shader_rewrite_free(&r);
    }
}

static const char kCenterDepth[] =
    "#version 150 compatibility\n"
    "uniform sampler2D depth;\n"
    "uniform sampler2D altDepth;\n"
    "uniform float lastFrameTime;\n"
    "uniform float decay;\n"
    "out float outputColor;\n"
    "void main() {\n"
    "    float currentDepth = texture2D(depth, vec2(0.5)).r;\n"
    "    float decay2 = 1.0 - exp(-decay * lastFrameTime);\n"
    "    float oldDepth = texture2D(altDepth, vec2(0.5)).r;\n"
    "    if (isnan(oldDepth)) { oldDepth = currentDepth; }\n"
    "    // outputColor = mix(oldDepth, currentDepth, decay2);\n"
    "    outputColor = mix(oldDepth, currentDepth, decay2);\n"
    "}\n";

static const char kChocapicDecode[] =
    "#version 400 compatibility\n"
    "vec3 decode (vec2 enc)\n"
    "{\n"
    "    vec2 fenc = enc*4-2;\n"
    "    float f = dot(fenc,fenc);\n"
    "    float g = sqrt(1-f/4.0);\n"
    "    vec3 n;\n"
    "    n.xy = fenc*g;\n"
    "    n.z = 1-f/2;\n"
    "    return n;\n"
    "}\n"
    "void main() { gl_FragColor = vec4(decode(gl_TexCoord[0].xy), 1.0); }\n";

/* Every texture built-in name that GL_EXT_gpu_shader4 adds or unlocks, per the
 * Khronos EXT_gpu_shader4 spec: the "Add the following new texture lookup
 * functions" section (texelFetch/textureSize/Array/rect/shadowCube plus the
 * Offset/LodOffset/Grad/GradOffset families) and the 11 pre-existing
 * absolute-LOD lookups that the extension allows in fragment shaders.
 * Mirrors kGpu4Builtins in meowglshader.c. */
static const char *const kExtGpu4TextureBuiltins[] = {
    "shadow1DArray",
    "shadow1DArrayGrad",
    "shadow1DArrayGradOffset",
    "shadow1DArrayLod",
    "shadow1DArrayLodOffset",
    "shadow1DArrayOffset",
    "shadow1DGrad",
    "shadow1DGradOffset",
    "shadow1DLod",
    "shadow1DLodOffset",
    "shadow1DOffset",
    "shadow1DProjGrad",
    "shadow1DProjGradOffset",
    "shadow1DProjLod",
    "shadow1DProjLodOffset",
    "shadow1DProjOffset",
    "shadow2DArray",
    "shadow2DArrayGrad",
    "shadow2DArrayGradOffset",
    "shadow2DArrayOffset",
    "shadow2DGrad",
    "shadow2DGradOffset",
    "shadow2DLod",
    "shadow2DLodOffset",
    "shadow2DOffset",
    "shadow2DProjGrad",
    "shadow2DProjGradOffset",
    "shadow2DProjLod",
    "shadow2DProjLodOffset",
    "shadow2DProjOffset",
    "shadow2DRectGrad",
    "shadow2DRectGradOffset",
    "shadow2DRectOffset",
    "shadow2DRectProjGrad",
    "shadow2DRectProjGradOffset",
    "shadow2DRectProjOffset",
    "shadowCube",
    "shadowCubeGrad",
    "texelFetch1D",
    "texelFetch1DArray",
    "texelFetch1DArrayOffset",
    "texelFetch1DOffset",
    "texelFetch2D",
    "texelFetch2DArray",
    "texelFetch2DArrayOffset",
    "texelFetch2DOffset",
    "texelFetch2DRect",
    "texelFetch2DRectOffset",
    "texelFetch3D",
    "texelFetch3DOffset",
    "texelFetchBuffer",
    "texture1DArray",
    "texture1DArrayGrad",
    "texture1DArrayGradOffset",
    "texture1DArrayLod",
    "texture1DArrayLodOffset",
    "texture1DArrayOffset",
    "texture1DGrad",
    "texture1DGradOffset",
    "texture1DLod",
    "texture1DLodOffset",
    "texture1DOffset",
    "texture1DProjGrad",
    "texture1DProjGradOffset",
    "texture1DProjLod",
    "texture1DProjLodOffset",
    "texture1DProjOffset",
    "texture2DArray",
    "texture2DArrayGrad",
    "texture2DArrayGradOffset",
    "texture2DArrayLod",
    "texture2DArrayLodOffset",
    "texture2DArrayOffset",
    "texture2DGrad",
    "texture2DGradOffset",
    "texture2DLod",
    "texture2DLodOffset",
    "texture2DOffset",
    "texture2DProjGrad",
    "texture2DProjGradOffset",
    "texture2DProjLod",
    "texture2DProjLodOffset",
    "texture2DProjOffset",
    "texture2DRectGrad",
    "texture2DRectGradOffset",
    "texture2DRectOffset",
    "texture2DRectProjGrad",
    "texture2DRectProjGradOffset",
    "texture2DRectProjOffset",
    "texture3DGrad",
    "texture3DGradOffset",
    "texture3DLod",
    "texture3DLodOffset",
    "texture3DOffset",
    "texture3DProjGrad",
    "texture3DProjGradOffset",
    "texture3DProjLod",
    "texture3DProjLodOffset",
    "texture3DProjOffset",
    "textureCubeGrad",
    "textureCubeLod",
    "textureSize1D",
    "textureSize1DArray",
    "textureSize2D",
    "textureSize2DArray",
    "textureSize2DRect",
    "textureSize3D",
    "textureSizeBuffer",
    "textureSizeCube",
};

/* Names that must NOT be treated as GL_EXT_gpu_shader4 evidence: pre-existing
 * core lookups (the extension keeps their names), ARB-suffixed
 * ARB_shader_texture_lod functions, Proj variants of array lookups and
 * cube/buffer offsets (not provided by EXT_gpu_shader4), and lookalikes. */
static const char *const kNonExtGpu4TextureNames[] = {
    "texture1D",
    "texture1DProj",
    "texture2D",
    "texture2DProj",
    "texture3D",
    "texture3DProj",
    "textureCube",
    "texture2DRect",
    "texture2DRectProj",
    "shadow1D",
    "shadow1DProj",
    "shadow2D",
    "shadow2DProj",
    "shadow2DRect",
    "shadow2DRectProj",
    "texture1DGradARB",
    "texture2DGradARB",
    "texture2DProjGradARB",
    "texture3DGradARB",
    "textureCubeGradARB",
    "shadow2DGradARB",
    "texture2DLodARB",
    "texture2DProjLodARB",
    "texture3DLodARB",
    "textureCubeLodARB",
    "shadow2DLodARB",
    "texture1DArrayGradARB",
    "texture2DArrayProj",
    "texture2DArrayProjLod",
    "texture1DArrayProj",
    "shadow1DArrayProj",
    "shadow1DArrayProjLod",
    "shadow2DArrayProj",
    "shadow2DArrayLod",
    "textureBuffer",
    "textureCubeOffset",
    "textureCubeLodOffset",
    "textureCubeGradOffset",
    "shadow1DArrayProjGrad",
    "texture",
    "texelFetch",
    "TexelFetch2D",
    "xtexture2DGrad",
    "texture2DArrayOffsetExtra",
    "texelFetch2DArrayShadow",
    "textureSizeCubeArray",
    "shadowCubeLod",
    "texture1DLodProj",
    "shadow1DArrayLodX",
};

int main(void) {
    /* 1. Iris 1.4.5 centerDepth: scalar -> vec4, comments ignored. */
    {
        MeowShaderRewrite r = run(kCenterDepth, 1, 1);
        CHECK(r.data != NULL, "centerDepth changed");
        CHECK(r.scalar_promoted == 1, "centerDepth scalar_promoted");
        CHECK(r.nan_guards == 0, "centerDepth no nan guard");
        CHECK(contains(r.data, "out vec4 outputColor;"), "centerDepth vec4 decl");
        CHECK(contains(r.data,
                       "outputColor = vec4(mix(oldDepth, currentDepth, decay2), 0.0, 0.0, 1.0);"),
              "centerDepth vec4 assignment");
        CHECK(contains(r.data, "// outputColor = mix(oldDepth, currentDepth, decay2);"),
              "centerDepth comment preserved");
        CHECK(count_occurrences(r.data, "outputColor = vec4(mix(") == 1,
              "centerDepth one rewritten assignment");
        meow_shader_rewrite_free(&r);
        CHECK(r.data == NULL && r.len == 0, "free clears result");
    }

    /* 2. Scalar fix off -> untouched; nan fix cannot match it. */
    {
        MeowShaderRewrite r = run(kCenterDepth, 0, 1);
        CHECK(r.data == NULL, "centerDepth disabled unchanged");
    }

    /* 3. Only the known Iris 1.4.5 variable name is promoted. */
    {
        static const char kOther[] =
            "#version 150 core\n"
            "uniform sampler2D altDepth;\n"
            "out float iris_fragColor;\n"
            "void main() {\n"
            "  float oldDepth = 0.0, currentDepth = 1.0, decay2 = 0.5;\n"
            "  iris_fragColor = mix(oldDepth, currentDepth, decay2);\n"
            "}\n";
        MeowShaderRewrite r = run(kOther, 1, 1);
        CHECK(r.data == NULL, "iris_fragColor not matched by 1.4.5 fix");
    }

    /* 4. Chocapic/BSL-style vec3 decode: one guard inserted. */
    {
        MeowShaderRewrite r = run(kChocapicDecode, 1, 1);
        CHECK(r.data != NULL, "decode changed");
        CHECK(r.scalar_promoted == 0, "decode not scalar");
        CHECK(r.nan_guards == 1, "decode one guard");
        CHECK(contains(r.data,
                       "float f = dot(fenc,fenc); if (f > 4.0) return vec3(0.0);\n"
                       "    float g = sqrt(1-f/4.0);"),
              "decode guard inserted after dot");
        meow_shader_rewrite_free(&r);
    }

    /* 5. Non-vec3 decode is deliberately left alone (the PR #11 regression). */
    {
        static const char kVec4Decode[] =
            "#version 120\n"
            "vec4 decodeNormal(vec2 enc) {\n"
            "    vec2 fenc = enc * 4.0 - 2.0;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n;\n"
            "    n.xy = fenc * g;\n"
            "    n.z = 1.0 - f / 2.0;\n"
            "    return vec4(n, 1.0);\n"
            "}\n";
        MeowShaderRewrite r = run(kVec4Decode, 1, 1);
        CHECK(r.data == NULL, "vec4 decode unchanged (no invalid return vec3)");
    }

    /* 6. Comment between the two declarations must not defeat matching. */
    {
        static const char kCommentDecode[] =
            "vec3 decode (vec2 enc)\n"
            "{\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc, fenc); // sentinel decodes to f=8\n"
            "    /* the sqrt becomes NaN for f>4 */\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n;\n"
            "    n.xy = fenc * g;\n"
            "    n.z = 1.0 - f / 2.0;\n"
            "    return n;\n"
            "}\n";
        MeowShaderRewrite r = run(kCommentDecode, 1, 1);
        CHECK(r.data != NULL && r.nan_guards == 1, "comment-separated decode guarded");
        CHECK(contains(r.data, "if (f > 4.0) return vec3(0.0); // sentinel decodes to f=8"),
              "guard inserted before inline comment");
        CHECK(contains(r.data, "/* the sqrt becomes NaN for f>4 */"),
              "block comment preserved");
        meow_shader_rewrite_free(&r);
    }

    /* 7. Multiple vec3 decodes in one shader: all are guarded. */
    {
        static const char kTwo[] =
            "vec3 decodeA(vec2 enc) {\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n; n.xy = fenc*g; n.z = 1.0 - f/2.0; return n;\n"
            "}\n"
            "vec3 decodeB(vec2 enc) {\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc,fenc);\n"
            "    float g = sqrt(1.0 - f/4.0);\n"
            "    vec3 n; n.xy = fenc*g; n.z = 1.0 - f/2.0; return n;\n"
            "}\n";
        MeowShaderRewrite r = run(kTwo, 1, 1);
        CHECK(r.data != NULL && r.nan_guards == 2, "two vec3 decodes both guarded");
        CHECK(count_occurrences(r.data, "if (f > 4.0) return vec3(0.0);") == 2,
              "two guards present");
        meow_shader_rewrite_free(&r);
    }

    /* 8. A match inside an inner block does not resolve to a vec3 function. */
    {
        static const char kInner[] =
            "vec3 decode(vec2 enc) {\n"
            "    if (enc.x > 0.0) {\n"
            "        vec2 fenc = enc*4-2;\n"
            "        float f = dot(fenc, fenc);\n"
            "        float g = sqrt(1.0 - f / 4.0);\n"
            "        vec3 n; n.xy = fenc*g; n.z = 1.0 - f/2.0; return n;\n"
            "    }\n"
            "    return vec3(0.0);\n"
            "}\n";
        MeowShaderRewrite r = run(kInner, 1, 1);
        CHECK(r.data == NULL, "inner-block decode left unchanged");
    }

    /* 9. Far-away n.xy is not treated as the Spheremap decode. */
    {
        static const char kFar[] =
            "vec3 decode (vec2 enc) {\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    float padding = 0.0; float padding2 = 0.0; float padding3 = 0.0;\n"
            "    float padding4 = 0.0; float padding5 = 0.0; float padding6 = 0.0;\n"
            "    vec3 n; n.xy = fenc * g; n.z = 1.0 - f / 2.0; return n;\n"
            "}\n";
        MeowShaderRewrite r = run(kFar, 1, 1);
        CHECK(r.data == NULL, "n.xy beyond 160 chars not matched");
    }

    /* 10. nan switch off -> untouched. */
    {
        MeowShaderRewrite r = run(kChocapicDecode, 1, 0);
        CHECK(r.data == NULL, "decode disabled unchanged");
    }

    /* 11. Whitespace/newline signature and highp qualifier are still vec3. */
    {
        static const char kMultiline[] =
            "highp vec3\n"
            "decode(\n"
            "    vec2 enc\n"
            ")\n"
            "{\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n; n.xy = fenc*g; n.z = 1.0 - f/2.0; return n;\n"
            "}\n";
        MeowShaderRewrite r = run(kMultiline, 1, 1);
        CHECK(r.data != NULL && r.nan_guards == 1, "multiline highp vec3 decode guarded");
        meow_shader_rewrite_free(&r);
    }

    /* 12. A scalar declaration that exists only in a comment must not trigger. */
    {
        static const char kCommentOnly[] =
            "// out float outputColor;\n"
            "uniform sampler2D altDepth;\n"
            "void main() {\n"
            "  // outputColor = mix(oldDepth, currentDepth, decay2);\n"
            "}\n";
        MeowShaderRewrite r = run(kCommentOnly, 1, 1);
        CHECK(r.data == NULL, "comment-only centerDepth shape unchanged");
    }

    /* 13. Block comments between decode tokens are ignored for matching. */
    {
        static const char kTokenComment[] =
            "vec3 decode (vec2 enc) {\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(/* normal */ fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n; n.xy = fenc*g; n.z = 1.0 - f/2.0; return n;\n"
            "}\n";
        MeowShaderRewrite r = run(kTokenComment, 1, 1);
        CHECK(r.data != NULL && r.nan_guards == 1, "comment inside dot tokens guarded");
        meow_shader_rewrite_free(&r);
    }

    /* 14. Identifier boundary: position.xy / n.xyz are not the decode result. */
    {
        static const char kOtherIdent[] =
            "vec3 decode (vec2 enc) {\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 position = vec3(fenc*g, 1.0 - f/2.0);\n"
            "    position.xy = position.xy * g;\n"
            "    return position;\n"
            "}\n";
        MeowShaderRewrite r = run(kOtherIdent, 1, 1);
        CHECK(r.data == NULL, "position.xy not treated as n.xy");
        static const char kLongerIdent[] =
            "vec3 decode (vec2 enc) {\n"
            "    vec2 fenc = enc*4-2;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n = vec3(fenc*g, 1.0 - f/2.0);\n"
            "    n.xyz = vec3(fenc*g, 1.0 - f/2.0);\n"
            "    return n;\n"
            "}\n";
        r = run(kLongerIdent, 1, 1);
        CHECK(r.data == NULL, "n.xyz not treated as n.xy");
    }

    /* 15. BSL/shape: comment slot replaced, comment + line numbers preserved. */
    {
        static const char kGpu4Bsl[] =
            "#version 120\n"
            "// Generated by glsl-transformer\n"
            "const int shadowMapResolution = 2048;\n"
            "varying vec3 normal;\n"
            "flat varying vec4 color;\n"
            "void main() { gl_Position = ftransform(); }\n";
        MeowShaderRewrite r = run_flags(kGpu4Bsl, 1, 1, 1);
        CHECK(r.data != NULL, "gpu4 BSL-shaped source changed");
        CHECK(r.gpu4_ext == 1 && r.gpu4_mode == 1, "gpu4 comment-slot mode");
        CHECK(r.scalar_promoted == 0 && r.nan_guards == 0, "gpu4 only fields");
        CHECK(contains(r.data,
                       "#extension GL_EXT_gpu_shader4 : enable "
                       "// Generated by glsl-transformer\n"),
              "gpu4 extension + original comment preserved");
        CHECK(line_count(r.data) == line_count(kGpu4Bsl),
              "gpu4 comment-slot line count preserved");
        const char *flat = strstr(r.data, "flat varying vec4 color;");
        CHECK(flat != NULL && line_number_of(r.data, flat) == 5,
              "gpu4 flat declaration line number preserved");
        CHECK(r.len == strlen(r.data), "gpu4 out.len matches data");
        meow_shader_rewrite_free(&r);
        CHECK(r.data == NULL && r.len == 0 && r.gpu4_ext == 0 && r.gpu4_mode == 0,
              "gpu4 free clears result");
    }

    /* 16. Disabled switch: the same source is forwarded unchanged. */
    {
        static const char kGpu4Bsl[] =
            "#version 120\n"
            "// Generated by glsl-transformer\n"
            "flat varying vec4 color;\n"
            "void main() { gl_Position = ftransform(); }\n";
        MeowShaderRewrite r = run_flags(kGpu4Bsl, 1, 1, 0);
        CHECK(r.data == NULL, "gpu4 disabled unchanged");
    }

    /* 17. No comment/blank slot: extension inserted; line count grows by one. */
    {
        static const char kGpu4Insert[] =
            "#version 120\n"
            "flat varying vec4 color;\n"
            "void main() { gl_Position = ftransform(); }\n";
        MeowShaderRewrite r = run_flags(kGpu4Insert, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 3,
              "gpu4 insert mode");
        CHECK(contains(r.data,
                       "#version 120\n#extension GL_EXT_gpu_shader4 : enable\n"
                       "flat varying vec4 color;\n"),
              "gpu4 inserted directly after #version");
        CHECK(line_count(r.data) == line_count(kGpu4Insert) + 1,
              "gpu4 insert grows line count by one");
        meow_shader_rewrite_free(&r);
    }

    /* 18. Blank slot is replaced, keeping line count. */
    {
        static const char kGpu4Blank[] =
            "#version 120\n"
            "\n"
            "flat varying vec4 color;\n";
        MeowShaderRewrite r = run_flags(kGpu4Blank, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 2,
              "gpu4 blank-slot mode");
        CHECK(contains(r.data,
                       "#version 120\n#extension GL_EXT_gpu_shader4 : enable\n"
                       "flat varying vec4 color;\n"),
              "gpu4 blank line replaced");
        CHECK(line_count(r.data) == line_count(kGpu4Blank),
              "gpu4 blank-slot line count preserved");
        meow_shader_rewrite_free(&r);
    }

    /* 19. Other accepting shapes: 110, noperspective, invariant flat, CRLF,
     * multiple declarations, and comment/blank lines before #version. */
    {
        MeowShaderRewrite r = run_flags(
            "#version 110\nflat varying vec4 c;\nvoid main() {}\n", 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 3,
              "gpu4 version 110 accepted");
        meow_shader_rewrite_free(&r);

        r = run_flags("#version 120\nnoperspective varying vec4 c;\n", 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1, "gpu4 noperspective accepted");
        meow_shader_rewrite_free(&r);

        r = run_flags("#version 120\nnoperspective centroid varying vec4 c;\n", 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1,
              "gpu4 noperspective centroid accepted");
        meow_shader_rewrite_free(&r);

        r = run_flags("#version 120\ncentroid noperspective varying vec4 c;\n", 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1,
              "gpu4 prefix centroid + noperspective accepted");
        meow_shader_rewrite_free(&r);

        r = run_flags("#version 120\ninvariant flat varying vec4 c;\n", 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1, "gpu4 invariant flat accepted");
        meow_shader_rewrite_free(&r);

        static const char kGpu4Crlf[] =
            "#version 120\r\n"
            "// Generated by glsl-transformer\r\n"
            "flat varying vec4 c;\r\n"
            "void main() {}\r\n";
        r = run_flags(kGpu4Crlf, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_mode == 1,
              "gpu4 CRLF comment slot rewritten");
        CHECK(contains(r.data,
                       "#extension GL_EXT_gpu_shader4 : enable "
                       "// Generated by glsl-transformer\r\n"),
              "gpu4 CRLF comment + EOL preserved");
        CHECK(line_count(r.data) == line_count(kGpu4Crlf),
              "gpu4 CRLF line count preserved");
        meow_shader_rewrite_free(&r);

        r = run_flags(
            "// leading comment\n\n#version 120\n// keep\nflat varying vec4 c;\n",
            1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_mode == 1 &&
                  contains(r.data,
                           "#extension GL_EXT_gpu_shader4 : enable // keep\n"),
              "gpu4 comment line after version replaced, comment before preserved");
        meow_shader_rewrite_free(&r);

        r = run_flags(
            "#version 120\nflat varying vec4 a;\nflat varying vec4 b;\n",
            1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 &&
                  count_occurrences(r.data, "#extension GL_EXT_gpu_shader4") == 1,
              "gpu4 multiple flat declarations inject once");
        meow_shader_rewrite_free(&r);
    }

    /* 20. Boundary matrix: unsupported/ambiguous shapes must pass through. */
    {
        check_gpu4_unchanged("gpu4 130 untouched",
            "#version 130\nflat varying vec4 c;\nvoid main() {}\n");
        check_gpu4_unchanged("gpu4 ES 100 untouched",
            "#version 100\nflat varying vec4 c;\nvoid main() {}\n");
        check_gpu4_unchanged("gpu4 version core suffix untouched",
            "#version 120 core\nflat varying vec4 c;\nvoid main() {}\n");
        check_gpu4_unchanged("gpu4 comment-only flat untouched",
            "#version 120\n// flat varying vec4 c;\nvarying vec4 c;\n");
        check_gpu4_unchanged("gpu4 flat identifier untouched",
            "#version 120\nfloat flat = 1.0;\nflat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 member .flat untouched",
            "#version 120\nvoid f(){ o.flat = 1.0; }\nflat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 #define untouched",
            "#version 120\n#define X flat\nflat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 #if untouched",
            "#version 120\n#if 1\nflat varying vec4 c;\n#endif\n");
        check_gpu4_unchanged("gpu4 #line untouched",
            "#version 120\n#line 1\nflat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 existing enable untouched",
            "#version 120\n#extension GL_EXT_gpu_shader4 : enable\n"
            "flat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 existing disable untouched",
            "#version 120\n#extension GL_EXT_gpu_shader4 : disable\n"
            "flat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 centroid-only untouched",
            "#version 120\ncentroid varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 invariant-only untouched",
            "#version 120\ninvariant varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 flat out untouched",
            "#version 120\nflat out vec4 c;\nvoid main() {}\n");
        check_gpu4_unchanged("gpu4 smooth varying untouched",
            "#version 120\nsmooth varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 flat+centroid untouched",
            "#version 120\nflat centroid varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 centroid+flat untouched",
            "#version 120\ncentroid flat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 flat+noperspective untouched",
            "#version 120\nflat noperspective varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 noperspective+flat untouched",
            "#version 120\nnoperspective flat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 duplicate flat untouched",
            "#version 120\nflat flat varying vec4 c;\n");
        check_gpu4_unchanged("gpu4 duplicate noperspective untouched",
            "#version 120\nnoperspective noperspective varying vec4 c;\n");
        /* GLSL splices backslash-newline before comment removal: the next line
         * is still part of the // comment and must not trigger the rewrite. */
        {
            static const char kLineCont[] =
                "#version 120\n"
                "// keep going \\" "\n"
                "flat varying vec4 c;\n"
                "float uvec2 = 1.0;\n"
                "void main() {}\n";
            check_gpu4_unchanged("gpu4 // continuation untouched", kLineCont);
            static const char kLineContCrlf[] =
                "#version 120\r\n"
                "// keep going \\" "\r\n"
                "flat varying vec4 c;\r\n"
                "float uvec2 = 1.0;\r\n"
                "void main() {}\r\n";
            check_gpu4_unchanged("gpu4 // CRLF continuation untouched", kLineContCrlf);
        }
        /* Preprocessor directive lines are not GLSL declarations. */
        check_gpu4_unchanged("gpu4 #pragma flat varying untouched",
            "#version 120\n#pragma foo flat varying bar\nvoid main() {}\n");
        check_gpu4_unchanged("gpu4 #pragma noperspective untouched",
            "#version 120\n#pragma noperspective centroid varying\nvoid main() {}\n");
        check_gpu4_unchanged("gpu4 version+profile untouched",
            "#version 120 compatibility\nflat varying vec4 c;\n");
    }

    /* 21. Header injection composes with the existing rewrite passes. */
    {
        static const char kGpu4PlusNan[] =
            "#version 120\n"
            "flat varying vec4 color;\n"
            "vec3 decode(vec2 enc) {\n"
            "    vec2 fenc = enc*4.0-2.0;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f/4.0);\n"
            "    vec3 n; n.xy = fenc*g; n.z = 1.0 - f/2.0; return n;\n"
            "}\n"
            "void main() { gl_FragData[0] = vec4(decode(vec2(0.0)), 1.0); }\n";
        MeowShaderRewrite r = run_flags(kGpu4PlusNan, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.nan_guards == 1,
              "gpu4 composes with Spheremap decode guard");
        CHECK(contains(r.data, "#extension GL_EXT_gpu_shader4 : enable") &&
                  contains(r.data, "if (f > 4.0) return vec3(0.0);"),
              "gpu4 + nan both present");
        meow_shader_rewrite_free(&r);

        static const char kGpu4PlusScalar[] =
            "#version 120\n"
            "uniform sampler2D altDepth;\n"
            "out float outputColor;\n"
            "flat varying vec4 color;\n"
            "void main() {\n"
            "    float oldDepth = 0.0, currentDepth = 1.0, decay2 = 0.5;\n"
            "    outputColor = mix(oldDepth, currentDepth, decay2);\n"
            "}\n";
        r = run_flags(kGpu4PlusScalar, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.scalar_promoted == 1,
              "gpu4 composes with scalar promotion");
        CHECK(contains(r.data, "#extension GL_EXT_gpu_shader4 : enable") &&
                  contains(r.data, "out vec4 outputColor;"),
              "gpu4 + scalar both present");
        meow_shader_rewrite_free(&r);
    }

    /* 22. GL_EXT_gpu_shader4 texture built-ins (Bliss deferred1.fsh, Continuum). */
    {
        static const char kBlissDeferred1[] =
            "#version 120\n"
            "// Generated by glsl-transformer\n"
            "uniform sampler2D colortex4;\n"
            "uniform sampler2D depthtex1;\n"
            "void main() {\n"
            "    vec3 oldTex = texelFetch2D(colortex4, ivec2(gl_FragCoord.xy), 0).xyz;\n"
            "    float newTex = texelFetch2D(depthtex1, ivec2(gl_FragCoord.xy * 4.0), 0).x;\n"
            "    gl_FragData[0] = vec4(oldTex, newTex);\n"
            "}\n";
        MeowShaderRewrite r = run_flags(kBlissDeferred1, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 1,
              "gpu4 Bliss texelFetch2D comment-slot rewritten");
        CHECK(contains(r.data,
                       "#extension GL_EXT_gpu_shader4 : enable "
                       "// Generated by glsl-transformer\n"),
              "gpu4 Bliss comment preserved");
        CHECK(line_count(r.data) == line_count(kBlissDeferred1),
              "gpu4 Bliss line count preserved");
        meow_shader_rewrite_free(&r);

        r = run_flags(kBlissDeferred1, 1, 1, 0);
        CHECK(r.data == NULL, "gpu4 Bliss disabled unchanged");

        r = run_flags(
            "#version 120\n\nuniform sampler2D s;\n"
            "ivec2 sz() { return textureSize2D(s, 0); }\n",
            1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 2,
              "gpu4 return textureSize2D(...) accepted");
        meow_shader_rewrite_free(&r);

        r = run_flags(
            "#version 110\nuniform sampler2D s;\n"
            "void main() { gl_FragColor = texture2DGrad (s, vec2(0.0), vec2(0.0), vec2(0.0)); }\n",
            1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 3,
              "gpu4 version 110 texture2DGrad with space before ( accepted");
        meow_shader_rewrite_free(&r);

        r = run_flags(
            "#version 120\nuniform sampler2D s;\n"
            "void main() { gl_FragColor = texelFetch2DOffset(s, ivec2(0), 0, ivec2(1, 0)); }\n",
            1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1,
              "gpu4 texelFetch2DOffset accepted");
        meow_shader_rewrite_free(&r);

        /* Negative cases for built-in detection. */
        check_gpu4_unchanged("gpu4 user polyfill texelFetch2D untouched",
            "#version 120\n"
            "vec4 texelFetch2D(sampler2D s, ivec2 p, int lod) { return vec4(0.0); }\n"
            "void main() { gl_FragColor = texelFetch2D(colortex0, ivec2(0), 0); }\n");
        check_gpu4_unchanged("gpu4 prototype-only polyfill texelFetch2D untouched",
            "#version 120\n"
            "vec4 texelFetch2D(sampler2D s, ivec2 p, int lod);\n"
            "void main() { gl_FragColor = texelFetch2D(colortex0, ivec2(0), 0); }\n");
        check_gpu4_unchanged("gpu4 variable named texelFetch2D untouched",
            "#version 120\n"
            "void main() { float texelFetch2D = 1.0; gl_FragColor = vec4(texelFetch2D); }\n");
        check_gpu4_unchanged("gpu4 member .texelFetch2D() untouched",
            "#version 120\n"
            "void main() { vec4 c = obj.texelFetch2D(s, ivec2(0), 0); }\n");
        check_gpu4_unchanged("gpu4 comment-only texelFetch2D untouched",
            "#version 120\n"
            "// texelFetch2D(s, ivec2(0), 0)\n"
            "void main() {}\n");
        check_gpu4_unchanged("gpu4 // continuation texelFetch2D untouched",
            "#version 120\n"
            "// keep going \\" "\n"
            "vec4 c = texelFetch2D(s, ivec2(0), 0);\n"
            "void main() {}\n");
        check_gpu4_unchanged("gpu4 #pragma texelFetch2D untouched",
            "#version 120\n"
            "#pragma opt texelFetch2D(a, b, 0)\n"
            "void main() {}\n");
        check_gpu4_unchanged("gpu4 130 texelFetch2D untouched",
            "#version 130\n"
            "void main() { vec4 c = texelFetch2D(s, ivec2(0), 0); }\n");
        /* texture2DLod is pre-existing GLSL 1.20 but restricted to vertex
         * shaders; EXT_gpu_shader4 lifts that restriction (as does
         * ARB_shader_texture_lod). With ARB absent, a fragment shader calling it
         * needs the EXT extension; stage is not known from source text, so it
         * is accepted whenever ARB is absent/disabled. */
        {
            MeowShaderRewrite lod_r = run_flags(
                "#version 120\n"
                "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
                1, 1, 1);
            CHECK(lod_r.data != NULL && lod_r.gpu4_ext == 1 &&
                      lod_r.gpu4_mode == 3 &&
                      lod_r.gpu4_trigger == MEOW_GPU4_TRIGGER_LOD_ONLY &&
                      lod_r.gpu4_skip == MEOW_GPU4_SKIP_NONE &&
                      strcmp(lod_r.gpu4_first_builtin, "texture2DLod") == 0 &&
                      contains(lod_r.data, "#extension GL_EXT_gpu_shader4 : enable\n"),
                  "gpu4 fragment texture2DLod accepted (EXT_gpu_shader4 unlocks it)");
            meow_shader_rewrite_free(&lod_r);
        }
        check_gpu4_unchanged("gpu4 flat identifier blocks builtin injection",
            "#version 120\n"
            "float flat = 1.0;\n"
            "void main() { gl_FragColor = texelFetch2D(s, ivec2(0), 0) * flat; }\n");

        /* Composes with Spheremap decode guard (Bliss is a Chocapic13 derivative). */
        static const char kBlissPlusNan[] =
            "#version 120\n"
            "uniform sampler2D colortex1;\n"
            "vec3 decode(vec2 enc) {\n"
            "    vec2 fenc = enc * 4.0 - 2.0;\n"
            "    float f = dot(fenc, fenc);\n"
            "    float g = sqrt(1.0 - f / 4.0);\n"
            "    vec3 n; n.xy = fenc * g; n.z = 1.0 - f / 2.0; return n;\n"
            "}\n"
            "void main() {\n"
            "    vec2 enc = texelFetch2D(colortex1, ivec2(gl_FragCoord.xy), 0).xy;\n"
            "    gl_FragData[0] = vec4(decode(enc), 1.0);\n"
            "}\n";
        r = run_flags(kBlissPlusNan, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.nan_guards == 1,
              "gpu4 builtin composes with Spheremap decode guard");
        meow_shader_rewrite_free(&r);
    }

    /* 23. Expanded GL_EXT_gpu_shader4 texture built-in surface (F1): every
     * name added/unlocked by the extension is accepted; unrelated names are
     * not; raw preprocessor directives still decline by design (F2); and a
     * preprocessed-source pack shape is rewritten in the comment slot (F3). */
    {
        const size_t n_ext = sizeof(kExtGpu4TextureBuiltins) /
                             sizeof(kExtGpu4TextureBuiltins[0]);
        CHECK(n_ext == 109, "EXT_gpu_shader4 texture name list covers full spec");
        for (size_t i = 0; i < n_ext; i++) {
            check_gpu4_ext_builtin(kExtGpu4TextureBuiltins[i]);
        }

        /* Realistic family call shapes (not just `name(s)`), including
         * standalone statements and initializers. */
        check_gpu4_ext_call("gpu4 texture2DArray accepted",
            "gl_FragColor = texture2DArray(sa, vec3(0.0))");
        check_gpu4_ext_call("gpu4 shadow2DArray accepted",
            "gl_FragColor = shadow2DArray(sa, vec4(0.0))");
        check_gpu4_ext_call("gpu4 texture2DOffset accepted",
            "gl_FragColor = texture2DOffset(s, vec2(0.0), ivec2(0))");
        check_gpu4_ext_call("gpu4 texture2DArrayGrad accepted",
            "gl_FragColor = texture2DArrayGrad(sa, vec3(0.0), vec2(0.0), vec2(0.0))");
        check_gpu4_ext_call("gpu4 shadow1DArrayGrad accepted",
            "gl_FragColor = shadow1DArrayGrad(sa, vec3(0.0), 0.0, 0.0)");
        check_gpu4_ext_call("gpu4 texture2DGradOffset accepted",
            "gl_FragColor = texture2DGradOffset(s, vec2(0.0), vec2(0.0), vec2(0.0), ivec2(0))");
        check_gpu4_ext_call("gpu4 texture2DRectGrad accepted",
            "gl_FragColor = texture2DRectGrad(s, vec2(0.0), vec2(0.0), vec2(0.0))");
        check_gpu4_ext_call("gpu4 shadowCube accepted",
            "gl_FragColor = shadowCube(s, vec4(0.0))");
        check_gpu4_ext_call("gpu4 texelFetch2DArray standalone call accepted",
            "texelFetch2DArray(sa, ivec3(0), 0)");
        check_gpu4_ext_call("gpu4 textureSize2DArray initializer accepted",
            "ivec3 dims = textureSize2DArray(sa, 0)");
        check_gpu4_ext_call("gpu4 texture2DLod fragment call accepted",
            "gl_FragColor = texture2DLod(s, vec2(0.0), 0.0)");

        /* Negative: names that are not EXT_gpu_shader4 texture built-ins. */
        const size_t n_non = sizeof(kNonExtGpu4TextureNames) /
                             sizeof(kNonExtGpu4TextureNames[0]);
        CHECK(n_non == 49, "non-EXT negative name list matches README");
        for (size_t i = 0; i < n_non; i++) {
            check_gpu4_non_ext_builtin(kNonExtGpu4TextureNames[i]);
        }

        /* Conservative detection also holds for the new names. */
        check_gpu4_unchanged("gpu4 user polyfill texture2DLod untouched",
            "#version 120\n"
            "vec4 texture2DLod(sampler2D s, vec2 p, float lod) { return vec4(0.0); }\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n");
        check_gpu4_unchanged("gpu4 prototype-only texture2DArray untouched",
            "#version 120\n"
            "vec4 texture2DArray(sampler2DArray s, vec3 p);\n"
            "void main() { gl_FragColor = texture2DArray(s, vec3(0.0)); }\n");
        check_gpu4_unchanged("gpu4 variable named texture2DLod untouched",
            "#version 120\n"
            "void main() { float texture2DLod = 1.0; gl_FragColor = vec4(texture2DLod); }\n");
        check_gpu4_unchanged("gpu4 member .texture2DArray() untouched",
            "#version 120\n"
            "void main() { vec4 c = obj.texture2DArray(s, vec3(0.0)); }\n");
        check_gpu4_unchanged("gpu4 comment-only texture2DArray untouched",
            "#version 120\n"
            "// texture2DArray(s, vec3(0.0))\n"
            "void main() {}\n");
        check_gpu4_unchanged("gpu4 #pragma texture2DArray untouched",
            "#version 120\n"
            "#pragma opt texture2DArray(a, b)\n"
            "void main() {}\n");
        check_gpu4_unchanged("gpu4 130 texture2DLod untouched",
            "#version 130\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n");
        check_gpu4_unchanged("gpu4 ES 100 texture2DArray untouched",
            "#version 100\n"
            "void main() { gl_FragColor = texture2DArray(s, vec3(0.0)); }\n");
        check_gpu4_unchanged("gpu4 existing enable + texture2DArray untouched",
            "#version 120\n"
            "#extension GL_EXT_gpu_shader4 : enable\n"
            "void main() { gl_FragColor = texture2DArray(s, vec3(0.0)); }\n");

        /* Raw/un-preprocessed pack sources are declined by design: Iris 1.4.5
         * runs Jcpp before glShaderSource, so #define/#include/#if/#line never
         * reach the guard on the target path (see meowglshader.c contract).
         * They report skip=OTHER_PP for the guard's one-shot diagnostic. */
        check_gpu4_skip_meta("gpu4 raw #include texture2DArray skipped by design",
            "#version 120\n"
            "#include \"/lib/settings.glsl\"\n"
            "uniform sampler2DArray s;\n"
            "void main() { gl_FragColor = texture2DArray(s, vec3(0.0)); }\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 raw #define texture2DLod skipped by design",
            "#version 120\n"
            "#define USE_LOD\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 raw #if texture2DGradOffset skipped by design",
            "#version 120\n"
            "#if 1\n"
            "void main() { gl_FragColor = texture2DGradOffset(s, vec2(0.0), vec2(0.0), vec2(0.0), ivec2(0)); }\n"
            "#endif\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 #line texture2DArray skipped by design",
            "#version 120\n"
            "#line 10\n"
            "void main() { gl_FragColor = texture2DArray(s, vec3(0.0)); }\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");

        /* Preprocessed shape as delivered by Iris 1.4.5: generated comment on
         * line 2, hoisted unrelated extension, macro-expanded settings and no
         * #define/#include/#if left. Injection still uses the comment slot and
         * preserves line count and the existing extension line. */
        static const char kPreprocessedPack[] =
            "#version 120\n"
            "// Generated by glsl-transformer\n"
            "#extension GL_ARB_texture_rectangle : enable\n"
            "const int shadowMapResolution = 2048;\n"
            "uniform sampler2D colortex4;\n"
            "uniform sampler2DArray gaux1;\n"
            "void main() {\n"
            "    vec3 oldTex = texelFetch2D(colortex4, ivec2(gl_FragCoord.xy), 0).xyz;\n"
            "    vec4 arr = texture2DArray(gaux1, vec3(gl_TexCoord[0].xy, 0.0));\n"
            "    gl_FragData[0] = vec4(oldTex, arr.a);\n"
            "}\n";
        MeowShaderRewrite r = run_flags(kPreprocessedPack, 1, 1, 1);
        CHECK(r.data != NULL && r.gpu4_ext == 1 && r.gpu4_mode == 1,
              "gpu4 preprocessed pack shape injected in comment slot");
        CHECK(contains(r.data,
                       "#extension GL_EXT_gpu_shader4 : enable "
                       "// Generated by glsl-transformer\n"),
              "gpu4 preprocessed pack preserves generated comment");
        CHECK(contains(r.data,
                       "#extension GL_ARB_texture_rectangle : enable\n"),
              "gpu4 preprocessed pack keeps hoisted unrelated extension");
        CHECK(line_count(r.data) == line_count(kPreprocessedPack),
              "gpu4 preprocessed pack preserves line count");
        meow_shader_rewrite_free(&r);
    }

    /* 24. Review2 P2-1/P2-3: ARB-aware *Lod-only gating and trigger/skip
     * classification exposed through MeowShaderRewrite for guard one-shot
     * diagnostics. */
    {
        /* All 11 pre-existing *Lod names: ARB enabled -> declined, no EXT. */
        for (size_t i = 0;
             i < sizeof(kArbLodTextureNames) / sizeof(kArbLodTextureNames[0]); i++) {
            char src[512];
            char label[128];
            int n = snprintf(src, sizeof(src),
                             "#version 120\n"
                             "#extension GL_ARB_shader_texture_lod : enable\n"
                             "uniform sampler2D s;\n"
                             "void main() { gl_FragColor = %s(s); }\n",
                             kArbLodTextureNames[i]);
            int l = snprintf(label, sizeof(label),
                             "gpu4 ARB-enabled Lod-only %s declined",
                             kArbLodTextureNames[i]);
            if (n <= 0 || (size_t)n >= sizeof(src) ||
                l <= 0 || (size_t)l >= sizeof(label)) {
                CHECK(0, "ARB Lod fixture fits");
                continue;
            }
            check_gpu4_skip_meta(label, src, MEOW_GPU4_SKIP_ARB_LOD,
                                 MEOW_GPU4_TRIGGER_LOD_ONLY,
                                 kArbLodTextureNames[i]);
        }

        check_gpu4_skip_meta("gpu4 ARB-required Lod-only declined",
            "#version 120\n"
            "#extension  GL_ARB_shader_texture_lod  :  require\n"
            "void main() { gl_FragColor = textureCubeLod(s, vec3(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_ARB_LOD, MEOW_GPU4_TRIGGER_LOD_ONLY, "textureCubeLod");

        /* ARB absent/disabled still injects for Lod-only. */
        check_gpu4_trigger_meta("gpu4 ARB-absent Lod-only injects EXT",
            "#version 120\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");
        check_gpu4_trigger_meta("gpu4 ARB-disabled Lod-only injects EXT",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : disable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");
        check_gpu4_trigger_meta("gpu4 ARB-warn Lod-only injects EXT",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : warn\n"
            "void main() { gl_FragColor = texture2DProjLod(s, vec3(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DProjLod");
        check_gpu4_trigger_meta("gpu4 unrelated ARB ext does not gate Lod",
            "#version 120\n"
            "#extension GL_ARB_texture_rectangle : enable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");
        check_gpu4_trigger_meta("gpu4 commented ARB extension does not gate Lod",
            "#version 120\n"
            "// #extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");

        /* Last ARB directive wins, same as GL_EXT_gpu_shader4 state. */
        check_gpu4_trigger_meta("gpu4 ARB enable then disable injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "#extension GL_ARB_shader_texture_lod : disable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");
        check_gpu4_skip_meta("gpu4 ARB disable then enable declines",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : disable\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_ARB_LOD, MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");

        /* Flat or non-Lod triggers still inject regardless of ARB. */
        check_gpu4_trigger_meta("gpu4 flat-only classification",
            "#version 120\n"
            "flat varying vec4 color;\n"
            "void main() {}\n",
            MEOW_GPU4_TRIGGER_FLAT, "");
        check_gpu4_trigger_meta("gpu4 ARB-enabled flat + Lod injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "flat varying vec4 color;\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_FLAT, "texture2DLod");
        check_gpu4_trigger_meta("gpu4 flat + builtin classification is flat",
            "#version 120\n"
            "flat varying vec4 color;\n"
            "void main() { gl_FragColor = texelFetch2D(s, ivec2(0), 0); }\n",
            MEOW_GPU4_TRIGGER_FLAT, "texelFetch2D");
        check_gpu4_trigger_meta("gpu4 ARB-enabled texelFetch2D injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texelFetch2D(s, ivec2(0), 0); }\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texelFetch2D");
        check_gpu4_trigger_meta("gpu4 ARB-enabled texture2DArray injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DArray(s, vec3(0.0)); }\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texture2DArray");

        /* Names that contain Lod but are not in the ARB-overlap set stay
         * EXT-only (array Lod/LodOffset, unsuffixed Grad). */
        check_gpu4_trigger_meta("gpu4 ARB-enabled texture2DArrayLod injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DArrayLod(s, vec3(0.0), 0.0); }\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texture2DArrayLod");
        check_gpu4_trigger_meta("gpu4 ARB-enabled texture2DLodOffset injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DLodOffset(s, vec2(0.0), 0.0, ivec2(0)); }\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texture2DLodOffset");
        check_gpu4_trigger_meta("gpu4 ARB-enabled unsuffixed Grad injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DGrad(s, vec2(0.0), vec2(0.0), vec2(0.0)); }\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texture2DGrad");

        /* Mixed triggers: classification is BUILTIN; first_builtin is the
         * earliest effective call in source order. */
        check_gpu4_trigger_meta("gpu4 ARB-enabled non-Lod then Lod injects",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() {\n"
            "    vec4 a = texelFetch2D(s, ivec2(0), 0);\n"
            "    vec4 b = texture2DLod(s, vec2(0.0), 0.0);\n"
            "    gl_FragColor = a + b;\n"
            "}\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texelFetch2D");
        check_gpu4_trigger_meta("gpu4 ARB-enabled Lod then non-Lod first call",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() {\n"
            "    vec4 b = texture2DLod(s, vec2(0.0), 0.0);\n"
            "    vec4 a = texelFetch2D(s, ivec2(0), 0);\n"
            "    gl_FragColor = a + b;\n"
            "}\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texture2DLod");

        /* Version 110 is handled the same as 120. */
        check_gpu4_trigger_meta("gpu4 version 110 new builtin injects",
            "#version 110\n"
            "uniform sampler2DArray sa;\n"
            "void main() { gl_FragColor = texture2DArray(sa, vec3(0.0)); }\n",
            MEOW_GPU4_TRIGGER_BUILTIN, "texture2DArray");
        check_gpu4_skip_meta("gpu4 version 110 ARB Lod-only declined",
            "#version 110\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_ARB_LOD, MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");

        /* Existing GL_EXT_gpu_shader4 directives and non-legacy versions do not
         * produce skip diagnostics. */
        check_gpu4_skip_meta("gpu4 existing enable + ARB Lod untouched",
            "#version 120\n"
            "#extension GL_EXT_gpu_shader4 : enable\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_NONE, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 existing disable + ARB Lod untouched",
            "#version 120\n"
            "#extension GL_EXT_gpu_shader4 : disable\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_NONE, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 130 raw define produces no skip diagnostic",
            "#version 130\n"
            "#define X 1\n"
            "void main() { gl_FragColor = texture2D(s, vec2(0.0)); }\n",
            MEOW_GPU4_SKIP_NONE, MEOW_GPU4_TRIGGER_NONE, "");

        /* Raw/other pp skip takes priority over ARB Lod classification; a raw
         * legacy source reports OTHER_PP even with no gpu4 trigger. */
        check_gpu4_skip_meta("gpu4 raw preprocessor reason over ARB Lod",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "#define USE_LOD 1\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 #line + ARB Lod skip reason is raw pp",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "#line 5\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 raw #define without gpu4 trigger reports raw skip",
            "#version 120\n"
            "#define FOO 1\n"
            "void main() { gl_FragColor = texture2D(s, vec2(0.0)); }\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");
        check_gpu4_skip_meta("gpu4 raw #define flat reports raw skip",
            "#version 120\n"
            "#define X flat\n"
            "flat varying vec4 c;\n",
            MEOW_GPU4_SKIP_OTHER_PP, MEOW_GPU4_TRIGGER_NONE, "");

        /* Preprocessed ARB-enabled Lod-only source (comment slot) is declined. */
        check_gpu4_skip_meta("gpu4 preprocessed ARB Lod-only declined",
            "#version 120\n"
            "// Generated by glsl-transformer\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "uniform sampler2D s;\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_ARB_LOD, MEOW_GPU4_TRIGGER_LOD_ONLY, "texture2DLod");

        /* User polyfill only: no trigger, so no skip diagnostic. */
        check_gpu4_skip_meta("gpu4 ARB-enabled Lod polyfill has no trigger",
            "#version 120\n"
            "#extension GL_ARB_shader_texture_lod : enable\n"
            "vec4 texture2DLod(sampler2D s, vec2 p, float lod) { return vec4(0.0); }\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n",
            MEOW_GPU4_SKIP_NONE, MEOW_GPU4_TRIGGER_NONE, "");
    }

    if (g_failures != 0) {
        fprintf(stderr, "%d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("PASS: %d checks (Iris centerDepth + Spheremap decode + "
           "GL_EXT_gpu_shader4 full texture surface rewrites)\n",
           g_checks);
    return 0;
}
