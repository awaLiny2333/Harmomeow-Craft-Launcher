/*
 * meowglshader.c - runtime GLSL compatibility rewrites for Maleoon BiSheng.
 *
 * Three source shapes are touched; everything else is passed through and
 * allocation failures leave the original source untouched:
 *
 * 1. Iris 1.4.5 centerDepth.fsh (MC 1.16.5 + GLv4):
 *    `out float outputColor;` + assignment -> `out vec4` + vec4(...) assignment.
 *    The target is GL_R32F, so .gba is discarded by GL. The exact source shape
 *    is matched (declaration, `uniform sampler2D altDepth;`, assignment), and
 *    comments are ignored for matching.
 *
 * 2. Chocapic13-family Spheremap decode (1.17+ hand-black workaround):
 *    `float f = dot(fenc, fenc); float g = sqrt( ... ); ... n.xy ...`
 *    inside a **vec3-returning** function -> insert
 *    `if (f > 4.0) return vec3(0.0);` after the dot assignment. Valid normals
 *    have f in [0, 4]; the f=8 sentinel from gnormal=(0,0,0) returns zero instead
 *    of producing sqrt(-1)=NaN. All matching vec3 functions are rewritten.
 *
 * 3. Legacy GLSL `#version 110/120` sources using `GL_EXT_gpu_shader4` features
 *    without enabling the extension — either `flat`/`noperspective` on
 *    `varying` (BSL v10.1.10 gbuffers_basic on 1.16.5 + Iris 1.4.5) or
 *    unqualified calls to `GL_EXT_gpu_shader4`-exclusive texture built-ins such
 *    as `texelFetch2D`/`textureSize2D`/`texture2DGrad` (Bliss v2.1.2
 *    deferred1.fsh, Continuum 2):
 *    inject `#extension GL_EXT_gpu_shader4 : enable` after the `#version` line.
 *    That is the Compatibility-profile extension that adds the GLSL 1.30
 *    interpolation qualifiers and texture built-ins to GLSL 1.10/1.20 while
 *    keeping `__VERSION__` and all legacy built-ins unchanged. Only sources
 *    with that exact legacy shape are touched; >=130, ES, `flat out/in`,
 *    unexpanded preprocessor directives, `flat` used as an identifier,
 *    `flat`+`centroid` (forbidden by the extension), and shaders that define
 *    their own user function with the built-in's name are passed through
 *    unchanged. When the line after `#version` is blank or a `//` comment, that
 *    line is replaced by the extension line (preserving the comment and line
 *    numbers); otherwise a line is inserted.
 *
 * The header injection is independent of shapes 1/2 and is applied after them
 * when both match; all requested matches are reported in the result.
 *
 * Comments are replaced by spaces in a same-length matching copy so offsets
 * still address the original source (comments are preserved in the output).
 * Matching is lexical, not a full GLSL parser: unusual formatting, macros, or
 * a function that returns a non-vec3 type, or a non-understood preprocessor
 * state, are deliberately left unchanged.
 */
#include "meowglshader.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MEOW_SCALAR_MAX 4096u
#define MEOW_NAN_MAX (512u * 1024u)
#define MEOW_DOT_LOOKBACK 96u
#define MEOW_N_XY_LOOKAHEAD 160u
#define MEOW_GPU4_MAX (1024u * 1024u)

static const char kDeclOld[] = "out float outputColor;";
static const char kDeclNew[] = "out vec4 outputColor;";
static const char kAssignOld[] = "outputColor = mix(oldDepth, currentDepth, decay2);";
static const char kAssignNew[] =
    "outputColor = vec4(mix(oldDepth, currentDepth, decay2), 0.0, 0.0, 1.0);";
static const char kNanGuard[] = " if (f > 4.0) return vec3(0.0);";
static const char kGpu4ExtLine[] = "#extension GL_EXT_gpu_shader4 : enable";

static int is_glsl_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static int is_glsl_ident(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

/* Return a same-length copy of src with comments replaced by spaces (newlines
 * kept) so lexical matching sees code only. Returns NULL on allocation failure
 * or impossible length. Strings are not tokenized: shader sources are already
 * preprocessed GLSL and have no string literals in the compiled form. */
static char *copy_without_comments(const char *src, size_t len) {
    if (len == (size_t)-1) {
        return NULL;
    }
    char *out = (char *)malloc(len + 1);
    if (out == NULL) {
        return NULL;
    }
    size_t i = 0;
    while (i < len) {
        if (src[i] == '/' && i + 1 < len && src[i + 1] == '/') {
            out[i] = ' ';
            out[i + 1] = ' ';
            i += 2;
            /* GLSL splices a backslash-newline before comment removal, so a
             * `// ... \` comment continues on the next physical line. Keep the
             * newline characters (line numbers stay stable), mark the continued
             * line as comment too, and only stop at an unspliced newline. */
            while (i < len) {
                if (src[i] == '\\' && i + 1 < len && src[i + 1] == '\n') {
                    out[i] = ' ';
                    out[i + 1] = '\n';
                    i += 2;
                    continue;
                }
                if (src[i] == '\\' && i + 2 < len &&
                    src[i + 1] == '\r' && src[i + 2] == '\n') {
                    out[i] = ' ';
                    out[i + 1] = '\r';
                    out[i + 2] = '\n';
                    i += 3;
                    continue;
                }
                if (src[i] == '\n' || src[i] == '\r') {
                    break;
                }
                out[i] = ' ';
                i++;
            }
        } else if (src[i] == '/' && i + 1 < len && src[i + 1] == '*') {
            out[i] = ' ';
            out[i + 1] = ' ';
            i += 2;
            while (i < len) {
                if (src[i] == '*' && i + 1 < len && src[i + 1] == '/') {
                    out[i] = ' ';
                    out[i + 1] = ' ';
                    i += 2;
                    break;
                }
                out[i] = (src[i] == '\n' || src[i] == '\r') ? src[i] : ' ';
                i++;
            }
        } else {
            out[i] = src[i];
            i++;
        }
    }
    out[len] = '\0';
    return out;
}

/* Whitespace-separated token sequence; identifier tokens need boundaries so
 * `f` does not match `fenc`. Comments must already be spaces in p. */
static const char *match_glsl_tokens(const char *p, const char *const *toks, int ntoks) {
    for (int i = 0; i < ntoks; i++) {
        while (is_glsl_space(*p)) {
            p++;
        }
        const char *t = toks[i];
        size_t tl = strlen(t);
        if (strncmp(p, t, tl) != 0) {
            return NULL;
        }
        if (is_glsl_ident(t[0]) && is_glsl_ident(p[tl])) {
            return NULL;
        }
        p += tl;
    }
    return p;
}

/* True when the nearest enclosing function body returns vec3.
 *
 * We find the nearest unmatched '{' before pos. A match inside an inner block
 * resolves to that block's header, which does not look like `vec3 name(...)`,
 * so it is conservatively skipped. Before the body brace we expect `)` of the
 * parameter list, the function name, and then exactly the token `vec3`. */
static int function_returns_vec3(const char *src, const char *pos) {
    const char *p = pos;
    int depth = 0;
    while (p > src) {
        p--;
        if (*p == '}') {
            depth++;
        } else if (*p == '{') {
            if (depth == 0) {
                break;
            }
            depth--;
        }
    }
    if (p <= src || *p != '{') {
        return 0;
    }

    /* Skip whitespace before the body brace; expect ')' then match '(' backwards. */
    while (p > src && is_glsl_space(p[-1])) {
        p--;
    }
    if (p <= src || p[-1] != ')') {
        return 0;
    }
    p--;
    int paren_depth = 0;
    while (p > src) {
        p--;
        if (*p == ')') {
            paren_depth++;
        } else if (*p == '(') {
            if (paren_depth == 0) {
                break;
            }
            paren_depth--;
        }
    }
    if (p <= src || *p != '(') {
        return 0;
    }

    /* Function name immediately before '(' (allow whitespace). */
    const char *name_end = p;
    while (name_end > src && is_glsl_space(name_end[-1])) {
        name_end--;
    }
    const char *name_start = name_end;
    while (name_start > src && is_glsl_ident(name_start[-1])) {
        name_start--;
    }
    if (name_start == name_end) {
        return 0;
    }

    /* Return type immediately before the function name must be exactly vec3. */
    const char *type_end = name_start;
    while (type_end > src && is_glsl_space(type_end[-1])) {
        type_end--;
    }
    const char *type_start = type_end;
    while (type_start > src && is_glsl_ident(type_start[-1])) {
        type_start--;
    }
    return (size_t)(type_end - type_start) == 4 &&
           memcmp(type_start, "vec3", 4) == 0;
}

static size_t count_substr(const char *s, const char *needle) {
    size_t n = 0;
    size_t nl = strlen(needle);
    if (nl == 0) {
        return 0;
    }
    while ((s = strstr(s, needle)) != NULL) {
        n++;
        s += nl;
    }
    return n;
}

/* Find a whole `n.xy` identifier (not `position.xy` / `n.xyz`) within
 * [from, limit); returns NULL when absent. */
static const char *find_n_xy(const char *from, const char *limit) {
    if (from == NULL || limit == NULL) {
        return NULL;
    }
    const char *p = from;
    while (p != NULL && p < limit) {
        p = strstr(p, "n.xy");
        if (p == NULL || p >= limit) {
            return NULL;
        }
        if ((p == from || !is_glsl_ident(p[-1])) &&
            (p + 4 >= limit || !is_glsl_ident(p[4]))) {
            return p;
        }
        p += 1;
    }
    return NULL;
}

typedef struct {
    size_t offset;
    size_t old_len;
    const char *replacement;
    size_t new_len;
} ShaderReplacement;

/* Apply sorted, non-overlapping replacements to the original source. */
static int build_replacements(const char *src, size_t len,
                              const ShaderReplacement *reps, size_t n,
                              MeowShaderRewrite *out) {
    size_t total = 0;
    size_t last = 0;
    for (size_t i = 0; i < n; i++) {
        if (reps[i].offset < last || reps[i].offset > len ||
            reps[i].old_len > len - reps[i].offset) {
            return 0;
        }
        size_t gap = reps[i].offset - last;
        if (total > (size_t)-1 - gap ||
            total + gap > (size_t)-1 - reps[i].new_len) {
            return 0;
        }
        total += gap + reps[i].new_len;
        last = reps[i].offset + reps[i].old_len;
    }
    size_t tail = len - last;
    if (total > (size_t)-1 - tail) {
        return 0;
    }
    total += tail;
    if (total > (size_t)INT_MAX) {
        return 0;
    }

    char *buf = (char *)malloc(total + 1);
    if (buf == NULL) {
        return 0;
    }
    size_t in = 0;
    size_t to = 0;
    for (size_t i = 0; i < n; i++) {
        size_t gap = reps[i].offset - in;
        memcpy(buf + to, src + in, gap);
        to += gap;
        memcpy(buf + to, reps[i].replacement, reps[i].new_len);
        to += reps[i].new_len;
        in = reps[i].offset + reps[i].old_len;
    }
    memcpy(buf + to, src + in, len - in);
    to += len - in;
    buf[to] = '\0';
    out->data = buf;
    out->len = to;
    return 1;
}

static int rewrite_scalar(const char *src, size_t len, MeowShaderRewrite *out) {
    char *clean = copy_without_comments(src, len);
    if (clean == NULL) {
        return 0;
    }
    const char *decl = strstr(clean, kDeclOld);
    const char *alt = strstr(clean, "uniform sampler2D altDepth;");
    const char *assign = strstr(clean, kAssignOld);
    int ok = 0;
    if (decl != NULL && alt != NULL && assign != NULL &&
        decl < assign &&
        count_substr(clean, kDeclOld) == 1 &&
        count_substr(clean, kAssignOld) == 1) {
        ShaderReplacement reps[2] = {
            {(size_t)(decl - clean), sizeof(kDeclOld) - 1, kDeclNew, sizeof(kDeclNew) - 1},
            {(size_t)(assign - clean), sizeof(kAssignOld) - 1, kAssignNew, sizeof(kAssignNew) - 1},
        };
        if (build_replacements(src, len, reps, 2, out)) {
            out->scalar_promoted = 1;
            ok = 1;
        }
    }
    free(clean);
    return ok;
}

static int append_position(size_t **positions, size_t *count, size_t *cap, size_t pos) {
    if (*count > 0 && (*positions)[*count - 1] == pos) {
        return 1; /* same insertion point found twice */
    }
    if (*count == *cap) {
        size_t next = (*cap == 0) ? 8 : (*cap * 2);
        if (next < *cap || next > (size_t)-1 / sizeof(size_t)) {
            return 0;
        }
        size_t *grown = (size_t *)realloc(*positions, next * sizeof(size_t));
        if (grown == NULL) {
            return 0;
        }
        *positions = grown;
        *cap = next;
    }
    (*positions)[*count] = pos;
    (*count)++;
    return 1;
}

static int rewrite_nan(const char *src, size_t len, MeowShaderRewrite *out) {
    char *clean = copy_without_comments(src, len);
    if (clean == NULL) {
        return 0;
    }
    static const char *const kDotToks[] = {
        "float", "f", "=", "dot", "(", "fenc", ",", "fenc", ")", ";"
    };
    static const char *const kSqrtToks[] = {
        "float", "g", "=", "sqrt", "("
    };
    const char *base = clean;
    const char *scan = base;
    size_t *positions = NULL;
    size_t count = 0;
    size_t cap = 0;
    int ok = 0;

    while ((scan = strstr(scan, "fenc")) != NULL) {
        const char *win = ((size_t)(scan - base) > MEOW_DOT_LOOKBACK)
            ? scan - MEOW_DOT_LOOKBACK : base;
        const char *fl = strstr(win, "float");
        const char *after_match = NULL;
        while (fl != NULL && fl < scan) {
            if (fl == base || !is_glsl_ident(fl[-1])) {
                const char *after_dot = match_glsl_tokens(fl, kDotToks, 10);
                if (after_dot != NULL &&
                    after_dot > scan &&
                    match_glsl_tokens(after_dot, kSqrtToks, 5) != NULL) {
                    const char *close = strchr(after_dot, '}');
                    const char *limit = after_dot + MEOW_N_XY_LOOKAHEAD;
                    if (close != NULL && close < limit) {
                        limit = close;
                    }
                    const char *nxy = find_n_xy(after_dot, limit);
                    if (nxy != NULL &&
                        function_returns_vec3(clean, fl)) {
                        size_t off = (size_t)(after_dot - base);
                        if (!append_position(&positions, &count, &cap, off)) {
                            goto done;
                        }
                        after_match = after_dot;
                        break;
                    }
                }
            }
            fl = strstr(fl + 5, "float");
        }
        if (after_match != NULL && after_match > scan) {
            scan = after_match;
        } else {
            scan += 4;
        }
    }

    if (count > 0 && count <= (size_t)INT_MAX) {
        ShaderReplacement *reps =
            (ShaderReplacement *)calloc(count, sizeof(ShaderReplacement));
        if (reps != NULL) {
            for (size_t i = 0; i < count; i++) {
                reps[i].offset = positions[i];
                reps[i].old_len = 0;
                reps[i].replacement = kNanGuard;
                reps[i].new_len = sizeof(kNanGuard) - 1;
            }
            if (build_replacements(src, len, reps, count, out)) {
                out->nan_guards = (int)count;
                ok = 1;
            }
            free(reps);
        }
    }

done:
    free(positions);
    free(clean);
    return ok;
}

/* ------------------------------------------------------------------------- *
 * GL_EXT_gpu_shader4 header injection for legacy #version 110/120 sources.
 *
 * The source handed to the guard is what Iris 1.4.5 actually compiles: it has
 * already been preprocessed, so only #version/#extension/#pragma directives
 * remain. We deliberately decline anything we do not fully understand.
 * ------------------------------------------------------------------------- */

static size_t gpu4_line_end(const char *s, size_t len, size_t pos) {
    while (pos < len && s[pos] != '\n' && s[pos] != '\r') {
        pos++;
    }
    return pos;
}

static size_t gpu4_next_line(const char *s, size_t len, size_t line_end) {
    if (line_end >= len) {
        return len;
    }
    if (s[line_end] == '\r' && line_end + 1 < len && s[line_end + 1] == '\n') {
        return line_end + 2;
    }
    return line_end + 1;
}

/* Accept only `#version 110/120` as the first non-comment token, with no
 * profile suffix or trailing junk. `code` has comments replaced by spaces. */
static int gpu4_parse_version(const char *code, size_t len, size_t *vstart) {
    size_t i = 0;
    while (i < len && is_glsl_space(code[i])) {
        i++;
    }
    if (i + 8 > len || strncmp(code + i, "#version", 8) != 0) {
        return 0;
    }
    if (i + 8 < len && is_glsl_ident(code[i + 8])) {
        return 0;
    }
    size_t end = gpu4_line_end(code, len, i);
    size_t p = i + 8;
    while (p < end && (code[p] == ' ' || code[p] == '\t')) {
        p++;
    }
    if (p >= end || code[p] < '0' || code[p] > '9') {
        return 0;
    }
    int ver = 0;
    while (p < end && code[p] >= '0' && code[p] <= '9') {
        if (ver > 10000) {
            return 0;
        }
        ver = ver * 10 + (code[p] - '0');
        p++;
    }
    while (p < end && (code[p] == ' ' || code[p] == '\t')) {
        p++;
    }
    if (p != end || (ver != 110 && ver != 120)) {
        return 0;
    }
    *vstart = i;
    return 1;
}

/* Scan preprocessor lines. Returns 0 when GL_EXT_gpu_shader4 is absent,
 * 1 when it is enabled/required, -1 when disabled/other; *has_other_pp is set
 * for any directive other than #version/#extension/#pragma. */
static int gpu4_extension_state(const char *code, size_t len, int *has_other_pp) {
    int state = 0;
    *has_other_pp = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t end = gpu4_line_end(code, len, pos);
        size_t p = pos;
        while (p < end && (code[p] == ' ' || code[p] == '\t')) {
            p++;
        }
        if (p < end && code[p] == '#') {
            p++;
            while (p < end && (code[p] == ' ' || code[p] == '\t')) {
                p++;
            }
            size_t wstart = p;
            while (p < end && is_glsl_ident(code[p])) {
                p++;
            }
            size_t wlen = p - wstart;
            int is_version = (wlen == 7 && strncmp(code + wstart, "version", 7) == 0);
            int is_extension = (wlen == 9 && strncmp(code + wstart, "extension", 9) == 0);
            int is_pragma = (wlen == 6 && strncmp(code + wstart, "pragma", 6) == 0);
            if (!is_version && !is_extension && !is_pragma) {
                *has_other_pp = 1;
            }
            if (is_extension) {
                while (p < end && (code[p] == ' ' || code[p] == '\t')) {
                    p++;
                }
                size_t nstart = p;
                while (p < end && is_glsl_ident(code[p])) {
                    p++;
                }
                size_t nlen = p - nstart;
                if (nlen == 18 &&
                    strncmp(code + nstart, "GL_EXT_gpu_shader4", 18) == 0) {
                    while (p < end && (code[p] == ' ' || code[p] == '\t')) {
                        p++;
                    }
                    if (p < end && code[p] == ':') {
                        p++;
                        while (p < end && (code[p] == ' ' || code[p] == '\t')) {
                            p++;
                        }
                        int enabled = (p + 6 <= end &&
                                       strncmp(code + p, "enable", 6) == 0 &&
                                       (p + 6 == end || !is_glsl_ident(code[p + 6])));
                        int required = (p + 7 <= end &&
                                        strncmp(code + p, "require", 7) == 0 &&
                                        (p + 7 == end || !is_glsl_ident(code[p + 7])));
                        state = (enabled || required) ? 1 : -1;
                    } else {
                        state = -1;
                    }
                }
            }
        }
        if (end >= len) {
            break;
        }
        pos = gpu4_next_line(code, len, end);
    }
    return state;
}

/* Return 1 if the qualifier prefix immediately before `pos` contains
 * `centroid`; walk backwards over known qualifier words only. */
static int gpu4_prefix_has_centroid(const char *code, size_t pos) {
    size_t p = pos;
    for (;;) {
        while (p > 0 && is_glsl_space(code[p - 1])) {
            p--;
        }
        if (p == 0) {
            return 0;
        }
        size_t end = p;
        while (p > 0 && is_glsl_ident(code[p - 1])) {
            p--;
        }
        if (p == end) {
            return 0;
        }
        size_t n = end - p;
        if (n == 8 && memcmp(code + p, "centroid", 8) == 0) {
            return 1;
        }
        if ((n == 4 && memcmp(code + p, "flat", 4) == 0) ||
            (n == 13 && memcmp(code + p, "noperspective", 13) == 0) ||
            (n == 9 && memcmp(code + p, "invariant", 9) == 0)) {
            continue;
        }
        return 0;
    }
}

/* After a flat/noperspective token, scan the rest of the qualifier list.
 * Returns 1 only when the declaration reaches `varying`; flags centroid and
 * any unexpected token. Tracks both interpolation qualifiers so illegal
 * combinations (`flat noperspective`, duplicate interpolation qualifiers) are
 * rejected; `noperspective centroid` remains legal. */
static int gpu4_forward_qualifiers(const char *code, size_t len, size_t pos,
                                   int first_is_flat, int *saw_centroid,
                                   int *saw_flat, int *saw_noper,
                                   int *saw_varying) {
    size_t p = pos;
    *saw_centroid = 0;
    *saw_flat = first_is_flat;
    *saw_noper = first_is_flat ? 0 : 1;
    *saw_varying = 0;
    for (;;) {
        while (p < len && is_glsl_space(code[p])) {
            p++;
        }
        if (p >= len || !is_glsl_ident(code[p])) {
            return 0;
        }
        size_t q = p;
        while (q < len && is_glsl_ident(code[q])) {
            q++;
        }
        size_t n = q - p;
        if (n == 7 && memcmp(code + p, "varying", 7) == 0) {
            *saw_varying = 1;
            return 1;
        }
        if (n == 8 && memcmp(code + p, "centroid", 8) == 0) {
            *saw_centroid = 1;
        } else if (n == 9 && memcmp(code + p, "invariant", 9) == 0) {
            /* allowed alongside either interpolation qualifier */
        } else if (n == 4 && memcmp(code + p, "flat", 4) == 0) {
            if (*saw_flat) {
                return 0;
            }
            *saw_flat = 1;
            if (*saw_noper) {
                return 0;
            }
        } else if (n == 13 && memcmp(code + p, "noperspective", 13) == 0) {
            if (*saw_noper) {
                return 0;
            }
            *saw_noper = 1;
            if (*saw_flat) {
                return 0;
            }
        } else {
            return 0;
        }
        p = q;
    }
}

/* True when the physical line containing `pos` is a preprocessor directive
 * (`#pragma`, `#version`, `#extension`, ...). Comments are already spaces. */
static int gpu4_line_is_directive(const char *code, size_t len, size_t pos) {
    size_t ls = pos;
    while (ls > 0 && code[ls - 1] != '\n' && code[ls - 1] != '\r') {
        ls--;
    }
    size_t p = ls;
    while (p < len && (code[p] == ' ' || code[p] == '\t')) {
        p++;
    }
    return p < len && code[p] == '#';
}

/* Built-in texture functions introduced exclusively by GL_EXT_gpu_shader4
 * (absent from GLSL 1.10/1.20 core and distinct from ARB_shader_texture_lod's
 * texture*Lod). Count must stay <= 64 to fit the uint64_t bitmasks below. */
static const char *const kGpu4Builtins[] = {
    "texelFetch1D",
    "texelFetch2D",
    "texelFetch3D",
    "texelFetch1DArray",
    "texelFetch2DArray",
    "texelFetchBuffer",
    "texelFetch2DRect",
    "texelFetch1DOffset",
    "texelFetch2DOffset",
    "texelFetch3DOffset",
    "texelFetch1DArrayOffset",
    "texelFetch2DArrayOffset",
    "texelFetch2DRectOffset",
    "textureSize1D",
    "textureSize2D",
    "textureSize3D",
    "textureSizeCube",
    "textureSize1DArray",
    "textureSize2DArray",
    "textureSizeBuffer",
    "textureSize2DRect",
    "texture1DGrad",
    "texture1DProjGrad",
    "texture2DGrad",
    "texture2DProjGrad",
    "texture3DGrad",
    "texture3DProjGrad",
    "textureCubeGrad",
    "shadow1DGrad",
    "shadow1DProjGrad",
    "shadow2DGrad",
    "shadow2DProjGrad",
};

static int gpu4_builtin_index(const char *tok, size_t n) {
    /* Fast reject on prefix before scanning the 32-entry table. */
    if (n < 12 || (tok[0] != 't' && tok[0] != 's')) {
        return -1;
    }
    const size_t count = sizeof(kGpu4Builtins) / sizeof(kGpu4Builtins[0]);
    for (size_t i = 0; i < count; i++) {
        if (strlen(kGpu4Builtins[i]) == n &&
            memcmp(tok, kGpu4Builtins[i], n) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int gpu4_next_is_lparen(const char *code, size_t len, size_t pos) {
    while (pos < len && is_glsl_space(code[pos])) {
        pos++;
    }
    return pos < len && code[pos] == '(';
}

/* Classify the token immediately before a `<builtin>(` occurrence:
 *   -1 = member access (`.builtin(`), ignore
 *    1 = preceded by a non-control-flow identifier (e.g. `vec4 texelFetch2D(`),
 *        meaning the shader declares/defines its own function of that name
 *    0 = free call site (punctuation, start of file, or `return`/`else`/`do`)
 */
static int gpu4_prev_token_class(const char *code, size_t pos) {
    size_t k = pos;
    while (k > 0 && is_glsl_space(code[k - 1])) {
        k--;
    }
    if (k == 0) {
        return 0;
    }
    if (code[k - 1] == '.') {
        return -1;
    }
    if (!is_glsl_ident(code[k - 1])) {
        return 0;
    }
    size_t p = k;
    while (p > 0 && is_glsl_ident(code[p - 1])) {
        p--;
    }
    size_t n = k - p;
    if ((n == 6 && memcmp(code + p, "return", 6) == 0) ||
        (n == 4 && memcmp(code + p, "else", 4) == 0) ||
        (n == 2 && memcmp(code + p, "do", 2) == 0)) {
        return 0;
    }
    return 1;
}

/* Returns 1 when the source needs GL_EXT_gpu_shader4 — either because at least
 * one `flat`/`noperspective` token is a legal interpolation qualifier on a
 * `varying` declaration, or because it makes an unqualified call to a
 * GL_EXT_gpu_shader4-exclusive texture built-in that is not locally declared or
 * defined by the shader itself. Rejects immediately whenever `flat` or
 * `noperspective` is used as an identifier, member, `flat out/in`, or in an
 * illegal qualifier combination (`flat` with `centroid`, `flat` with
 * `noperspective`, or duplicates). `noperspective centroid` is accepted.
 * Preprocessor directive lines (e.g. `#pragma`) are skipped: their words are not
 * GLSL declarations or calls. */
static int gpu4_scan_qualifiers(const char *code, size_t len) {
    int needed = 0;
    uint64_t called_builtins = 0;
    uint64_t defined_builtins = 0;
    size_t i = 0;
    while (i < len) {
        if (gpu4_line_is_directive(code, len, i)) {
            i = gpu4_next_line(code, len, gpu4_line_end(code, len, i));
            continue;
        }
        if (!is_glsl_ident(code[i]) || (i > 0 && is_glsl_ident(code[i - 1]))) {
            i++;
            continue;
        }
        size_t j = i;
        while (j < len && is_glsl_ident(code[j])) {
            j++;
        }
        size_t n = j - i;
        int is_flat = (n == 4 && strncmp(code + i, "flat", 4) == 0);
        int is_noper = (n == 13 && strncmp(code + i, "noperspective", 13) == 0);
        if (is_flat || is_noper) {
            size_t k = i;
            while (k > 0 && is_glsl_space(code[k - 1])) {
                k--;
            }
            if (k > 0 && code[k - 1] == '.') {
                return 0;
            }
            int saw_centroid = 0;
            int saw_flat = 0;
            int saw_noper = 0;
            int saw_varying = 0;
            if (!gpu4_forward_qualifiers(code, len, j, is_flat, &saw_centroid,
                                         &saw_flat, &saw_noper, &saw_varying)) {
                return 0;
            }
            if (!saw_varying || (saw_flat && saw_noper) ||
                (saw_flat && (saw_centroid || gpu4_prefix_has_centroid(code, i)))) {
                return 0;
            }
            needed = 1;
        } else {
            int bidx = gpu4_builtin_index(code + i, n);
            if (bidx >= 0 && gpu4_next_is_lparen(code, len, j)) {
                int cls = gpu4_prev_token_class(code, i);
                if (cls == 0) {
                    called_builtins |= (UINT64_C(1) << bidx);
                } else if (cls == 1) {
                    defined_builtins |= (UINT64_C(1) << bidx);
                }
            }
        }
        i = j;
    }
    return needed || ((called_builtins & ~defined_builtins) != 0);
}

/* Inject `#extension GL_EXT_gpu_shader4 : enable` after #version for legacy
 * flat/noperspective varying or GL_EXT_gpu_shader4 built-in shapes. Modes:
 *   1 = replaced a `//` comment line (line numbers and comment preserved)
 *   2 = replaced a blank line (line numbers preserved)
 *   3 = inserted a new line after #version
 */
static int rewrite_gpu4(const char *src, size_t len, MeowShaderRewrite *out) {
    if (src == NULL || out == NULL || len == 0 || len > MEOW_GPU4_MAX) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    char *code = copy_without_comments(src, len);
    if (code == NULL) {
        return 0;
    }
    size_t vstart = 0;
    int ok = 0;
    if (!gpu4_parse_version(code, len, &vstart)) {
        goto done;
    }
    int has_other_pp = 0;
    int state = gpu4_extension_state(code, len, &has_other_pp);
    if (has_other_pp || state != 0) {
        goto done;
    }
    if (!gpu4_scan_qualifiers(code, len)) {
        goto done;
    }

    size_t vline_end = gpu4_line_end(src, len, vstart);
    size_t next = gpu4_next_line(src, len, vline_end);
    size_t eol_len = 1;
    if (vline_end < len) {
        size_t nx = gpu4_next_line(src, len, vline_end);
        if (nx - vline_end == 2) {
            eol_len = 2;
        }
    }
    const char *eol = (eol_len == 2) ? "\r\n" : "\n";
    const size_t extlen = sizeof(kGpu4ExtLine) - 1;
    const size_t cap = len + extlen + 16;
    char *buf = (char *)malloc(cap);
    if (buf == NULL) {
        goto done;
    }

    int mode = 3;
    size_t rep_start = 0;
    size_t rep_end = 0;
    size_t rep_next = 0;
    size_t comment_start = 0;
    if (next < len) {
        size_t l_end = gpu4_line_end(src, len, next);
        size_t l_next = gpu4_next_line(src, len, l_end);
        size_t p = next;
        while (p < l_end && (src[p] == ' ' || src[p] == '\t')) {
            p++;
        }
        if (p == l_end) {
            mode = 2;
            rep_start = next;
            rep_end = l_end;
            rep_next = l_next;
        } else if (p + 1 < l_end && src[p] == '/' && src[p + 1] == '/') {
            mode = 1;
            rep_start = next;
            rep_end = l_end;
            rep_next = l_next;
            comment_start = p;
        }
    }

    size_t to = 0;
    if (mode == 1) {
        memcpy(buf + to, src, rep_start);
        to += rep_start;
        memcpy(buf + to, kGpu4ExtLine, extlen);
        to += extlen;
        buf[to++] = ' ';
        memcpy(buf + to, src + comment_start, rep_end - comment_start);
        to += rep_end - comment_start;
        memcpy(buf + to, src + rep_end, rep_next - rep_end);
        to += rep_next - rep_end;
        memcpy(buf + to, src + rep_next, len - rep_next);
        to += len - rep_next;
    } else if (mode == 2) {
        memcpy(buf + to, src, rep_start);
        to += rep_start;
        memcpy(buf + to, kGpu4ExtLine, extlen);
        to += extlen;
        memcpy(buf + to, src + rep_end, rep_next - rep_end);
        to += rep_next - rep_end;
        memcpy(buf + to, src + rep_next, len - rep_next);
        to += len - rep_next;
    } else if (next >= len) {
        memcpy(buf + to, src, len);
        to += len;
        memcpy(buf + to, eol, eol_len);
        to += eol_len;
        memcpy(buf + to, kGpu4ExtLine, extlen);
        to += extlen;
        memcpy(buf + to, eol, eol_len);
        to += eol_len;
    } else {
        memcpy(buf + to, src, next);
        to += next;
        memcpy(buf + to, kGpu4ExtLine, extlen);
        to += extlen;
        memcpy(buf + to, eol, eol_len);
        to += eol_len;
        memcpy(buf + to, src + next, len - next);
        to += len - next;
    }
    if (to >= cap) {
        free(buf);
        goto done;
    }
    buf[to] = '\0';
    out->data = buf;
    out->len = to;
    out->gpu4_ext = 1;
    out->gpu4_mode = mode;
    ok = 1;

done:
    free(code);
    if (!ok && out->data != NULL) {
        free(out->data);
        memset(out, 0, sizeof(*out));
    }
    return ok;
}

int meow_shader_rewrite(const char *source, size_t len,
                        int fix_scalar, int fix_nan, int fix_gpu4,
                        MeowShaderRewrite *out) {
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (out == NULL || source == NULL || len == 0) {
        return 0;
    }
    MeowShaderRewrite body;
    memset(&body, 0, sizeof(body));
    int have_body = 0;
    if (fix_scalar && len < MEOW_SCALAR_MAX) {
        have_body = rewrite_scalar(source, len, &body);
    }
    if (!have_body && fix_nan && len >= 64 && len < MEOW_NAN_MAX) {
        have_body = rewrite_nan(source, len, &body);
    }

    const char *cur = have_body ? body.data : source;
    size_t cur_len = have_body ? body.len : len;
    MeowShaderRewrite ext;
    memset(&ext, 0, sizeof(ext));
    int have_ext = 0;
    if (fix_gpu4 && cur_len <= MEOW_GPU4_MAX) {
        have_ext = rewrite_gpu4(cur, cur_len, &ext);
    }
    if (!have_body && !have_ext) {
        return 0;
    }
    if (have_ext) {
        *out = ext;
        if (have_body) {
            out->scalar_promoted = body.scalar_promoted;
            out->nan_guards = body.nan_guards;
            free(body.data);
        }
        return 1;
    }
    *out = body;
    return 1;
}

void meow_shader_rewrite_free(MeowShaderRewrite *out) {
    if (out == NULL) {
        return;
    }
    free(out->data);
    memset(out, 0, sizeof(*out));
}
