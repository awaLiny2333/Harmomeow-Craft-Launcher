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
            "    // s = 0.0; { fake brace\n"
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
        /* 正例：仅 #version/#extension 预处理器指令允许通过。 */
        static const char kExt[] =
            "#version 120\n"
            "#extension GL_ARB_texture_rectangle : enable\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    p = mix(p, heavy(), s);\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kExt);
        CHECK(r.data != NULL && r.guards == 1u, "#version/#extension directives still allowed");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例（P2-1）：write; p = mix(...); return p; 紧邻无桥接语句。 */
        static const char kAdjacent[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    p = mix(p, heavy(), s);\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kAdjacent);
        CHECK(r.data != NULL && r.guards == 1u, "adjacent write; mix; return rewrites (P2-1)");
        const char *g = r.data != NULL ? strstr(r.data, "if (s == 0.0) return p;") : NULL;
        const char *m = r.data != NULL ? strstr(r.data, "p = mix(p, heavy(), s);") : NULL;
        CHECK(g != NULL && m != NULL && g < m, "adjacent guard inserted immediately before mix statement");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例（P2-1 变体）：相邻的 swizzle 赋值形态。 */
        static const char kAdjacentSwizzle[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    p.rgb = mix(p.rgb, heavy(), s);\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kAdjacentSwizzle);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "adjacent swizzle mix assignment rewrites (P2-1)");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：声明即零且紧邻候选。 */
        static const char kAdjacentDecl[] =
            "vec3 f(vec3 p) {\n"
            "    float s = 0.0;\n"
            "    p = mix(p, heavy(), s);\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kAdjacentDecl);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "zero-initialized local adjacent to mix rewrites");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：float 参数可作因子；被跳过区只写其它值参数/局部。 */
        static const char kParamFactor[] =
            "vec3 f(vec3 p, float s, float k, float t) {\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    t = 2.0;\n"
            "    p = mix(p, heavy(t), s);\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kParamFactor);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "float parameter factor and value-parameter write in skipped region allowed");
        const char *g = r.data != NULL ? strstr(r.data, "if (s == 0.0) return p;") : NULL;
        const char *t = r.data != NULL ? strstr(r.data, "t = 2.0;") : NULL;
        CHECK(g != NULL && t != NULL && g < t, "parameter-factor guard inserted before skipped write");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：局部因子先声明后赋值（无初始化器）也接受。 */
        static const char kUninitLocal[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s;\n"
            "    s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    p = mix(p, heavy(), s);\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kUninitLocal);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "uninitialized local float factor assigned later rewrites");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：纯乘积允许括号/下标/函数调用因子；因子内部运算不按顶层运算符拒绝。 */
        static const char kProductFactors[] =
            "vec3 f(vec3 p, float s, float k, float a, float b, int idx, float arr[2]) {\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    p = mix(p, heavy(), (-0.5) * (a + b) * arr[idx * 0] * (s) * exp2(k));\n"
            "    return p;\n"
            "}\n";
        MeowGlslOpt r = run_src(kProductFactors);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "pure product allows parenthesized, array-element and call factors (P1-1)");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：CRLF 源码整体可正常改写（含相邻形态）。 */
        static const char kCrlf[] =
            "vec3 f(vec3 p, float k) {\r\n"
            "    float s = 1.0;\r\n"
            "    if (k > 0.0) s = 0.0;\r\n"
            "    p = mix(p, heavy(), s);\r\n"
            "    return p;\r\n"
            "}\r\n";
        MeowGlslOpt r = run_src(kCrlf);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "CRLF source rewrites with correct guard");
        meow_glsl_opt_free(&r);
    }
    {
        /* 正例：裸 CR 行尾（无反斜杠续行）仍可正常改写。 */
        static const char kBareCr[] =
            "vec3 f(vec3 p, float k) {\r"
            "    float s = 1.0;\r"
            "    if (k > 0.0) s = 0.0;\r"
            "    p = mix(p, heavy(), s);\r"
            "    return p;\r"
            "}\r";
        MeowGlslOpt r = run_src(kBareCr);
        CHECK(r.data != NULL && r.guards == 1u && contains(r.data, "if (s == 0.0) return p;"),
              "bare-CR source without splice rewrites");
        meow_glsl_opt_free(&r);
    }
    {
        /* 反例：权重不是乘法因子。 */
        expect_unchanged("additive weight not treated as zero factor",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r + 0.25); return clr; }\n");
        expect_unchanged("divisor weight not treated as zero factor",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, 1.0 / r); return clr; }\n");
        expect_unchanged("mixed additive weight s*0.5+0.5 rejected (P1-1)",
            "vec3 f(vec3 p, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(k); p = mix(p, e, s * 0.5 + 0.5); return p; }\n");
        expect_unchanged("mixed variable additive weight s*x+y rejected (P1-1)",
            "vec3 f(vec3 p, float x, float y, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(x); p = mix(p, e, s * x + y); return p; }\n");
        expect_unchanged("mixed variable subtractive weight s*x-y rejected (P1-1)",
            "vec3 f(vec3 p, float x, float y, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(x); p = mix(p, e, s * x - y); return p; }\n");
        expect_unchanged("mixed comparison/ternary weight s*x>0?1:0.25 rejected (P1-1)",
            "vec3 f(vec3 p, float x, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(x); p = mix(p, e, s * x > 0.0 ? 1.0 : 0.25); return p; }\n");
        expect_unchanged("mixed division weight s*0.5/2.0 rejected (P1-1)",
            "vec3 f(vec3 p, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(k); p = mix(p, e, s * 0.5 / 2.0); return p; }\n");
        expect_unchanged("mixed logical/ternary weight s*x>0&&y?1:0.25 rejected (P1-1)",
            "vec3 f(vec3 p, float x, bool y, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(x); p = mix(p, e, s * x > 0.0 && y ? 1.0 : 0.25); return p; }\n");
        expect_unchanged("parenthesized comma weight (s*x, y) rejected (P1-1)",
            "vec3 f(vec3 p, float x, float y, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(x); p = mix(p, e, (s * x, y)); return p; }\n");
        expect_unchanged("top-level unary minus factor s*-0.5 rejected (P1-1)",
            "vec3 f(vec3 p, float k) { float s = 1.0; if (k > 0.0) s = 0.0; vec3 e = heavy(k); p = mix(p, e, s * -0.5); return p; }\n");
    }
    {
        /* 反例：参数 P 在最终 mix 前已被写/读，不能早退返回原参数。 */
        expect_unchanged("parameter modified before final mix",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; clr.g = 0.0; vec3 e = heavy(clr); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("parameter read before final mix",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; float q = clr.x; vec3 e = heavy(q); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("out P parameter rejected",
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
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (r > 0.5) r = 0.0; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("factor passed to call as possible out/inout rejected",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; r = step(r, 0.5); vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("factor without any zero literal assignment skipped",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r *= mix(0.0, 1.0, k); vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("zero assignment only in comment does not count",
            "vec3 f(vec3 clr, float k) { float r = 1.0; /* r = 0.0; */ if (k > 0.0) r *= 0.5; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r); return clr; }\n");
        expect_unchanged("duplicate factor occurrence after write rejected conservatively",
            "vec3 f(vec3 clr, float k) { float r = 1.0; if (k > 0.0) r = 0.0; vec3 e = heavy(k); clr.rgb = mix(clr.rgb, e, r * r); return clr; }\n");
    }
    {
        /* 反例（P1-1）：预处理条件/宏会让候选 return 只在条件分支可见。 */
        static const char kIf0[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "#if 0\n"
            "    return p;\n"
            "#endif\n"
            "    return vec3(0.0);\n"
            "}\n";
        expect_unchanged("#if 0 around return rejected (P1-1)", kIf0);
        static const char kIfdef[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "#ifdef FOO\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "#else\n"
            "    return vec3(0.0);\n"
            "#endif\n"
            "}\n";
        expect_unchanged("#ifdef/#else conditional candidate rejected (P1-1)", kIfdef);
        static const char kMacroReturn[] =
            "#define EARLY return vec3(1.0);\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    if (k > 0.0) EARLY\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("macro-hidden return rejected (P1-1)", kMacroReturn);
        static const char kMacroFactor[] =
            "#define BUMP() g_s = 1.0\n"
            "float g_s;\n"
            "vec3 f(vec3 p) {\n"
            "    g_s = 0.0;\n"
            "    BUMP();\n"
            "    p = mix(p, heavy(), g_s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("macro-hidden factor write rejected (P1-1)", kMacroFactor);
        static const char kMultiMacro[] =
            "vec3 f(vec3 p) {\n"
            "    float s = 1.0;\n"
            "#define DO_ZERO \\\n"
            "    s = 0.0;\n"
            "    if (k > 0.0) DO_ZERO\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("multi-line macro continuation rejected (P1-1)", kMultiMacro);
        static const char kSplice[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = hea\\\n"
            "vy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("backslash line splice in code rejected", kSplice);
        static const char kPragma[] =
            "#version 120\n"
            "#pragma optimize(on)\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("non-version/extension directive rejected", kPragma);
        static const char kLineMacro[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    int line = __LINE__;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e + vec3(float(line)), s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("predefined __LINE__ source rejected (line-shift hazard)", kLineMacro);
    }
    {
        /* 反例（P1-2/P1-3）：guard 与候选之间的提前 return / discard。 */
        static const char kReturnGap[] =
            "vec3 f(vec3 p, float a, float b) {\n"
            "    float s = 1.0;\n"
            "    if (a > 0.0) s = 0.0;\n"
            "    if (b > 0.0) return vec3(1.0);\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("intervening early return of another value rejected (P1-2)", kReturnGap);
        static const char kDiscardGap[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    if (k < 0.1) discard;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("intervening discard rejected (P1-2/P1-3)", kDiscardGap);
    }
    {
        /* 反例（P1-3）：任意 out/inout 参数（不仅 P）。 */
        static const char kOutOther[] =
            "vec3 f(vec3 p, out float o, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    o = heavy(k);\n"
            "    p = mix(p, heavy2(k), s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("any out parameter rejected, not only P (P1-3)", kOutOther);
        static const char kInoutOther[] =
            "vec3 f(vec3 p, inout float o, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("any inout parameter rejected (P1-3)", kInoutOther);
    }
    {
        /* 反例（P1-3）：被跳过区里的直接全局/内建输出写与副作用调用。 */
        static const char kGlobalGap[] =
            "float g_out;\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    g_out = heavy(k);\n"
            "    vec3 e = heavy2(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("direct global write in skipped region rejected (P1-3)", kGlobalGap);
        static const char kGlobalCompound[] =
            "float g_out;\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    g_out += heavy(k);\n"
            "    vec3 e = heavy2(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("compound global write in skipped region rejected (P1-3)", kGlobalCompound);
        static const char kGlFragColor[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    gl_FragColor = vec4(heavy(k));\n"
            "    vec3 e = heavy2(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("gl_FragColor write in skipped region rejected (P1-3)", kGlFragColor);
        static const char kGlFragData[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    gl_FragData[0] = vec4(heavy(k));\n"
            "    vec3 e = heavy2(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("gl_FragData write in skipped region rejected (P1-3)", kGlFragData);
        static const char kCandidateSideEffect[] =
            "vec3 g_out;\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, (g_out = e), s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("global write inside skipped mix argument rejected (P1-3)", kCandidateSideEffect);
        static const char kAtomicGap[] =
            "int g_counter;\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    atomicAdd(g_counter, 1);\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("atomic builtin in skipped region rejected (P1-3)", kAtomicGap);
        static const char kEmitVertex[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    EmitVertex();\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("EmitVertex in skipped region rejected (P1-2)", kEmitVertex);
        static const char kEndPrimitive[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    EndPrimitive();\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("EndPrimitive in skipped region rejected (P1-2)", kEndPrimitive);
        static const char kEmitStreamVertex[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    EmitStreamVertex(0);\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("EmitStreamVertex in skipped region rejected (P1-2)", kEmitStreamVertex);
        static const char kEndStreamPrimitive[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    EndStreamPrimitive(0);\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("EndStreamPrimitive in skipped region rejected (P1-2)", kEndStreamPrimitive);
        static const char kMemoryBarrier[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    memoryBarrier();\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("memoryBarrier in skipped region rejected (P1-2)", kMemoryBarrier);
        static const char kGroupMemoryBarrier[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    groupMemoryBarrier();\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("groupMemoryBarrier in skipped region rejected (P1-2)", kGroupMemoryBarrier);
        static const char kMemoryBarrierShared[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    memoryBarrierShared();\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("suffixed memoryBarrierShared in skipped region rejected (P1-2)", kMemoryBarrierShared);
        static const char kLateShadow[] =
            "float g_out;\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    g_out = heavy(k);\n"
            "    vec3 e = heavy2(k);\n"
            "    float g_out = 0.0;\n"
            "    p = mix(p, e + vec3(g_out), s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("write before later shadowing declaration still rejected as non-local (P1-3)", kLateShadow);
    }
    {
        /* 反例（P1-4/P2-2）：因子必须是函数顶层局部 float 或 float 参数。 */
        static const char kGlobalFactor[] =
            "float g_s = 0.0;\n"
            "void bump() { g_s = 1.0; }\n"
            "vec3 f(vec3 p) {\n"
            "    g_s = 0.0;\n"
            "    bump();\n"
            "    p = mix(p, heavy(), g_s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("mutable global factor rejected (P1-4)", kGlobalFactor);
        static const char kFieldPseudo[] =
            "struct Light { float s; };\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    light.s = 0.0;\n"
            "    if (k > 0.0) s *= 0.5;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("struct field zero write does not count for scalar factor (P2-2)", kFieldPseudo);
        static const char kSwizzlePseudo[] =
            "vec3 f(vec3 p, vec4 q, float k) {\n"
            "    float x = 1.0;\n"
            "    q.x = 0.0;\n"
            "    if (k > 0.0) x *= 0.5;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, x);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("swizzle zero write does not count for scalar factor (P2-2)", kSwizzlePseudo);
        static const char kArrayFieldPseudo[] =
            "struct Light { float s[2]; };\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    light.s[0] = 0.0;\n"
            "    if (k > 0.0) s *= 0.5;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("struct array field element zero write does not count for scalar factor (P2-2)", kArrayFieldPseudo);
        static const char kArrayIndexPseudo[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    float arr[2];\n"
            "    arr[0] = 0.0;\n"
            "    arr[s] = 0.0;\n"
            "    if (k > 0.0) s *= 0.5;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("array-element indexing of factor does not count as write or zero evidence (P2-2)", kArrayIndexPseudo);
        static const char kArrayElementGap[] =
            "float g_arr[2];\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    g_arr[0] = heavy(k);\n"
            "    vec3 e = heavy2(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("global array-element write in skipped region rejected (P1-3/P2-2)", kArrayElementGap);
        static const char kShadow[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float r = 1.0;\n"
            "    { float r = 0.0; }\n"
            "    if (k > 0.0) r *= 0.5;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, r);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("inner-scope shadow declaration rejected (P2-2)", kShadow);
        static const char kIntFactor[] =
            "vec3 f(vec3 p, float k) {\n"
            "    int s = 1;\n"
            "    if (k > 0.0) s = 0;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s * 1.0);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("non-float scalar factor rejected (P2-2)", kIntFactor);
    }
    {
        /* 反例（P2-1）：原始源中任何反斜杠+行尾（含注释内/块注释/裸 CR）整源拒绝。 */
        static const char kCrlfCont[] =
            "vec3 f(vec3 p, float k) {\r\n"
            "    float s = 1.0;\r\n"
            "    // not code \\\r\n"
            "    s = 0.0;\r\n"
            "    vec3 e = heavy(k);\r\n"
            "    p = mix(p, e, s);\r\n"
            "    return p;\r\n"
            "}\r\n";
        expect_unchanged("raw CRLF // continuation rejected before comment strip (P2-1)", kCrlfCont);
        static const char kLfCont[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    // not code \\\n"
            "    s = 0.0;\n"
            "    vec3 e = heavy(k);\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("raw LF // continuation rejected before comment strip (P2-1)", kLfCont);
        static const char kBlockCommentSplice[] =
            "vec3 f(vec3 p, float a, float b) {\n"
            "    float s = 1.0;\n"
            "    if (a > 0.0) s = 0.0;\n"
            "    /* close *\\\n"
            "/  if (b > 0.0) return vec3(1.0);\n"
            "    /* dummy */\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("block-comment phase-3 splice rejected (P2-1)", kBlockCommentSplice);
        static const char kBareCrCont[] =
            "vec3 f(vec3 p, float k) {\r"
            "    float s = 1.0;\r"
            "    if (k > 0.0) s = 0.0;\r"
            "    // not code \\\r"
            "    p = mix(p, heavy(), s);\r"
            "    return p;\r"
            "}\r";
        expect_unchanged("bare-CR // continuation rejected before comment strip (P2-1)", kBareCrCont);
    }
    {
        /* 反例（P3-1）：用户定义/声明 mix，或非调用形式出现 mix，整源拒绝。 */
        static const char kUserMixDef[] =
            "vec3 mix(vec3 a, vec3 b, float t) { return a; }\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("user-defined mix overload rejected (P3-1)", kUserMixDef);
        static const char kUserMixProto[] =
            "vec3 mix(vec3 a, vec3 b, float t);\n"
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n";
        expect_unchanged("user-declared mix prototype rejected (P3-1)", kUserMixProto);
        static const char kUserMixAfter[] =
            "vec3 f(vec3 p, float k) {\n"
            "    float s = 1.0;\n"
            "    if (k > 0.0) s = 0.0;\n"
            "    vec3 e = heavy();\n"
            "    p = mix(p, e, s);\n"
            "    return p;\n"
            "}\n"
            "vec3 mix(vec3 a, vec3 b, float t) { return b; }\n";
        expect_unchanged("user-defined mix later in source rejected (P3-1)", kUserMixAfter);
    }
    {
        /* 结果契约与边界：空参、过短/过长、释放幂等。 */
        MeowGlslOpt out;
        memset(&out, 0, sizeof(out));
        CHECK(meow_glsl_opt_zero_weight(NULL, 100, &out) == 0, "NULL source returns 0");
        CHECK(out.data == NULL && out.len == 0 && out.guards == 0u, "NULL source leaves out zeroed");
        static const char kShort[] = "vec3 f(vec3 p){return p;}";
        CHECK(meow_glsl_opt_zero_weight(kShort, strlen(kShort), &out) == 0, "short source (<32 bytes) skipped");
        CHECK(out.data == NULL && out.len == 0 && out.guards == 0u, "short source leaves out zeroed");
        CHECK(meow_glsl_opt_zero_weight(kShort, strlen(kShort), NULL) == 0, "NULL out tolerated");
        size_t big_len = 256u * 1024u + 1u;
        char *big = (char *)malloc(big_len + 1u);
        CHECK(big != NULL, "alloc oversized source");
        if (big != NULL) {
            memset(big, ' ', big_len);
            big[big_len] = '\0';
            MeowGlslOpt big_out;
            memset(&big_out, 0, sizeof(big_out));
            CHECK(meow_glsl_opt_zero_weight(big, big_len, &big_out) == 0, "source over 256 KiB skipped");
            CHECK(big_out.data == NULL && big_out.len == 0 && big_out.guards == 0u,
                  "oversized source leaves out zeroed");
            free(big);
        }
        meow_glsl_opt_free(NULL);
        MeowGlslOpt free_test;
        memset(&free_test, 0, sizeof(free_test));
        free_test.data = (char *)malloc(4);
        if (free_test.data != NULL) {
            memcpy(free_test.data, "abc", 4);
            free_test.len = 3;
            free_test.guards = 1;
            meow_glsl_opt_free(&free_test);
            CHECK(free_test.data == NULL && free_test.len == 0 && free_test.guards == 0u,
                  "free resets descriptor");
        }
    }
    if (failures != 0) { fprintf(stderr, "%d/%d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks (generic zero-weight mix early-out)\n", checks);
    return 0;
}
