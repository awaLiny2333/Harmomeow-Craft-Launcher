/*
 * meowglslopt 宿主回归：只编译生产代码 meowglslopt.c，不依赖 GL/OHOS/设备。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglslopt.h"

static int checks = 0, failures = 0;
#define CHECK(cond, label) do { checks++; if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", label, __FILE__, __LINE__); failures++; } } while (0)

static int contains(const char *hay, const char *needle) {
    return hay != NULL && strstr(hay, needle) != NULL;
}
static size_t count_occ(const char *hay, const char *needle) {
    size_t n = 0, nl = strlen(needle);
    if (hay == NULL || nl == 0) return 0;
    while ((hay = strstr(hay, needle)) != NULL) { n++; hay += nl; }
    return n;
}
static MeowGlslOpt run_src(const char *src) {
    MeowGlslOpt out;
    memset(&out, 0, sizeof(out));
    int rc = meow_glsl_opt_zero_weight(src, strlen(src), &out);
    if (rc != (out.data != NULL)) { fprintf(stderr, "FAIL: rc/data mismatch\n"); failures++; }
    if (out.data != NULL) {
        CHECK(out.len == strlen(out.data), "out.len excludes NUL");
        CHECK(out.guards > 0u, "rewritten output reports guards");
    } else {
        CHECK(out.len == 0 && out.guards == 0u, "unchanged output is zeroed");
    }
    return out;
}
static void expect_unchanged(const char *label, const char *src) {
    MeowGlslOpt r = run_src(src);
    CHECK(r.data == NULL, label);
    meow_glsl_opt_free(&r);
}

int main(void) {
    {
        /* 正例：任意函数名/变量名；S 先 *=、后置 0，权重为乘积。 */
        static const char kGeneric[] =
            "#version 120\n"
            "vec3 blendWithGuard(vec3 accum, vec3 a, vec3 b) {\n"
            "    float blendFactor = 1.0;\n"
            "    if (a.x > 0.5) blendFactor *= mix(0.0, 1.0, a.y);\n"
            "    if (b.x < 0.1) blendFactor = 0.0;\n"
            "    vec3 expensive = computeExpensive(a, b);\n"
            "    accum.rgb = mix(accum.rgb, expensive, min(a.z, 1.0) * blendFactor);\n"
            "    return accum;\n"
            "}\n";
        MeowGlslOpt r = run_src(kGeneric);
        CHECK(r.data != NULL && r.guards == 1u, "generic product weight with *= then zero rewrites once");
        CHECK(count_occ(r.data, "if (blendFactor == 0.0) return accum;") == 1,
              "guard uses detected local factor and parameter names");
        const char *g = r.data != NULL ? strstr(r.data, "if (blendFactor == 0.0) return accum;") : NULL;
        const char *heavy = r.data != NULL ? strstr(r.data, "computeExpensive") : NULL;
        CHECK(g != NULL && heavy != NULL && g < heavy, "guard inserted before expensive computation");
        CHECK(contains(r.data, "blendFactor *= mix(0.0, 1.0, a.y);") &&
              contains(r.data, "blendFactor = 0.0;"), "original computations preserved");
        CHECK(r.len > strlen(kGeneric), "rewritten source grew by guard");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：无 swizzle 的 P = mix(P,...)，权重 f；最后一次写入在带花括号的 if 内。 */
        static const char kBrace[] =
            "vec4 shade(vec4 color, float k) {\n"
            "    float f = 1.0;\n"
            "    if (k > 0.0) f = 0.0;\n"
            "    if (k > 1.0) {\n"
            "        f *= 0.5f;\n"
            "    }\n"
            "    vec4 lit = heavy(k);\n"
            "    color = mix(color, lit, f);\n"
            "    return color;\n"
            "}\n";
        MeowGlslOpt r = run_src(kBrace);
        CHECK(r.data != NULL && r.guards == 1u, "no-swizzle mix with braced final write rewrites");
        const char *g = r.data != NULL ? strstr(r.data, "if (f == 0.0) return color;") : NULL;
        const char *wr = r.data != NULL ? strstr(r.data, "f *= 0.5f;") : NULL;
        const char *close = wr != NULL ? strchr(wr, '}') : NULL;
        const char *heavy = r.data != NULL ? strstr(r.data, "vec4 lit") : NULL;
        CHECK(g != NULL && close != NULL && heavy != NULL && close < g && g < heavy,
              "guard placed after full braced if statement, not inside its branch");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：vec2、全括号权重 (fac)，声明即赋零。 */
        static const char kVec2[] =
            "vec2 quietCopy(vec2 q, float t) {\n"
            "    float gate = 0.0;\n"
            "    vec2 hi = expensive(t);\n"
            "    q = mix(q, hi, (gate));\n"
            "    return q;\n"
            "}\n";
        MeowGlslOpt r = run_src(kVec2);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (gate == 0.0) return q;"),
              "vec2 whole-parenthesized weight factor rewrites");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：两个独立函数同源均命中；注释里的假零和假花括号不干扰。 */
        static const char kTwo[] =
            "vec3 one(vec3 c, vec3 a, float k) {\n"
            "    float s = 1.0;\n"
            "    // s = 0.0; { 假花括号\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 x = heavy(a);\n"
            "    c.rgb = mix(c.rgb, x, s * 1.0);\n"
            "    return c;\n"
            "}\n"
            "vec3 two(vec3 c, vec3 a, float k) {\n"
            "    float r = 1.0;\n"
            "    if (k > 0.0) r = 0.0;\n"
            "    vec3 y = heavy2(a);\n"
            "    c.rgb = mix(c.rgb, y, r);\n"
            "    return c;\n"
            "}\n";
        MeowGlslOpt r = run_src(kTwo);
        CHECK(r.data != NULL && r.guards == 2u, "two independent zero-weight functions rewritten in one source");
        CHECK(contains(r.data, "if (s == 0.0) return c;") && contains(r.data, "if (r == 0.0) return c;"),
              "both guards emitted for second function even though first already had zero assignment");
        meow_glsl_opt_free(&r);
    }
    {
        /* 反例：权重不是乘法因子。 */
        expect_unchanged("additive weight not treated as zero factor",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r + 0.25); return clr; }\n");
        expect_unchanged("divisor weight not treated as zero factor",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, 1.0 / r); return clr; }\n");
    }
    {
        /* 反例：参数 P 在最终 mix 前已被写/读，不能早退返回原参数。 */
        expect_unchanged("parameter modified before final mix",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; clr.g = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("parameter read before final mix",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; float q = clr.x; vec3 e = heavy(q); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("out parameter rejected",
            "vec3 f(out vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("non-vector return rejected",
            "float f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r); return r; }\n");
        expect_unchanged("mix first argument differs from assigned swizzle",
            "vec3 f(vec3 clr, vec3 other, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(other.rgb, e, r); return clr; }\n");
        expect_unchanged("swizzle mismatch rejected",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.gba, e, r); return clr; }\n");
        expect_unchanged("statement between final mix and return",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); clr.g += 0.0; return clr; }\n");
    }
    {
        /* 反例：S 可能被非直接写法修改/读取，或从未有零字面量赋值。 */
        expect_unchanged("factor read in condition rejected conservatively",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (r > 0.5) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("factor passed to call as possible out/inout rejected",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; r = step(r, 0.5); vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("factor without any zero literal assignment skipped",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r *= mix(0.0, 1.0, k); vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("zero assignment only in comment does not count",
            "vec3 f(vec3 clr, float k) { float r = 1.0; /* r = 0.0; */ if (k > 0.0) r *= 0.5; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("duplicate factor occurrence after write rejected conservatively",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r * r); return clr; }\n");
    }
    if (failures != 0) { fprintf(stderr, "%d/%d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks (generic zero-weight mix early-out)\n", checks);
    return 0;
}
