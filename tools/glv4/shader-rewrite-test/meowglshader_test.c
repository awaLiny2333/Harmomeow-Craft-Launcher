/*
 * Host regression for meowglshader.c (pure C; no device, GL, or OHOS headers).
 *
 * Covers the three GLv4 shader-source workarounds and the safety boundaries:
 *   - Iris 1.4.5 centerDepth scalar out float -> out vec4
 *   - Spheremap decode f>4 guard only in vec3-returning functions
 *   - legacy #version 110/120 flat/noperspective varying ->
 *     `#extension GL_EXT_gpu_shader4 : enable`
 *   - comments stripped for matching but preserved in output
 *   - all matching vec3 functions rewritten; non-vec3 / inner-block skipped
 *   - header injection boundaries (versions, ES, directives, identifiers,
 *     flat out/in, centroid, existing extension directives, line numbering)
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
        CHECK(out.len == 0 && out.scalar_promoted == 0 && out.nan_guards == 0 &&
                  out.gpu4_ext == 0 && out.gpu4_mode == 0,
              "unchanged result is zeroed");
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
        check_gpu4_unchanged("gpu4 texture2DLod not EXT_gpu_shader4",
            "#version 120\n"
            "void main() { gl_FragColor = texture2DLod(s, vec2(0.0), 0.0); }\n");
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

    if (g_failures != 0) {
        fprintf(stderr, "%d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("PASS: %d checks (Iris centerDepth + Spheremap decode + GL_EXT_gpu_shader4 rewrites)\n",
           g_checks);
    return 0;
}
