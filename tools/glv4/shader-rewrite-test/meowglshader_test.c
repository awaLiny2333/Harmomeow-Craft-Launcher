/*
 * Host regression for meowglshader.c (pure C; no device, GL, or OHOS headers).
 *
 * Covers the two Maleoon BiSheng workarounds and the safety boundaries:
 *   - Iris 1.4.5 centerDepth scalar out float -> out vec4
 *   - Spheremap decode f>4 guard only in vec3-returning functions
 *   - comments stripped for matching but preserved in output
 *   - all matching vec3 functions rewritten; non-vec3 / inner-block skipped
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

static MeowShaderRewrite run(const char *src, int fix_scalar, int fix_nan) {
    MeowShaderRewrite out;
    memset(&out, 0, sizeof(out));
    int rc = meow_shader_rewrite(src, strlen(src), fix_scalar, fix_nan, &out);
    if (rc != (out.data != NULL)) {
        fprintf(stderr, "FAIL: return/data mismatch\n");
        g_failures++;
    }
    if (out.data != NULL) {
        CHECK(out.len == strlen(out.data), "out.len excludes NUL");
    } else {
        CHECK(out.len == 0 && out.scalar_promoted == 0 && out.nan_guards == 0,
              "unchanged result is zeroed");
    }
    return out;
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

    if (g_failures != 0) {
        fprintf(stderr, "%d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("PASS: %d checks (Iris centerDepth + Spheremap decode rewrites)\n", g_checks);
    return 0;
}
