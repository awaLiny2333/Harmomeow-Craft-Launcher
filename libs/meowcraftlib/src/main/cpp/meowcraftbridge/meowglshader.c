/*
 * meowglshader.c - runtime GLSL compatibility rewrites for Maleoon BiSheng.
 *
 * Only two source shapes are touched; everything else is passed through and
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
 * Comments are replaced by spaces in a same-length matching copy so offsets
 * still address the original source (comments are preserved in the output).
 * Matching is lexical, not a full GLSL parser: unusual formatting, macros, or
 * a function that returns a non-vec3 type are deliberately left unchanged.
 */
#include "meowglshader.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define MEOW_SCALAR_MAX 4096u
#define MEOW_NAN_MAX (512u * 1024u)
#define MEOW_DOT_LOOKBACK 96u
#define MEOW_N_XY_LOOKAHEAD 160u

static const char kDeclOld[] = "out float outputColor;";
static const char kDeclNew[] = "out vec4 outputColor;";
static const char kAssignOld[] = "outputColor = mix(oldDepth, currentDepth, decay2);";
static const char kAssignNew[] =
    "outputColor = vec4(mix(oldDepth, currentDepth, decay2), 0.0, 0.0, 1.0);";
static const char kNanGuard[] = " if (f > 4.0) return vec3(0.0);";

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
            while (i < len && src[i] != '\n') {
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

int meow_shader_rewrite(const char *source, size_t len,
                        int fix_scalar, int fix_nan,
                        MeowShaderRewrite *out) {
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (out == NULL || source == NULL || len == 0) {
        return 0;
    }
    if (fix_scalar && len < MEOW_SCALAR_MAX) {
        if (rewrite_scalar(source, len, out)) {
            return 1;
        }
    }
    if (fix_nan && len >= 64 && len < MEOW_NAN_MAX) {
        if (rewrite_nan(source, len, out)) {
            return 1;
        }
    }
    return 0;
}

void meow_shader_rewrite_free(MeowShaderRewrite *out) {
    if (out == NULL) {
        return;
    }
    free(out->data);
    memset(out, 0, sizeof(*out));
}
