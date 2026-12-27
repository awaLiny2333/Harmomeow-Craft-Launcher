/*
 * meowglslopt.c - 与光影包无关的 GLSL 冷编译优化。
 * 设计约束见 meowglslopt.h；本文件不依赖 GL/OHOS，可在宿主单测。
 */
#include "meowglslopt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OPT_MAX_SOURCE (256u * 1024u)
#define OPT_MAX_NAME 63u
#define OPT_MAX_EDITS 32
#define OPT_MAX_PARAMS 32

enum { TOK_IDENT = 1, TOK_NUMBER = 2, TOK_OP = 3 };

typedef struct {
    size_t off;
    size_t len;
    unsigned char kind;
} GlslTok;

typedef struct {
    size_t off;
    char *ins;
    size_t len;
} OptEdit;

static int opt_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static int opt_ident_char(char c) {
    return opt_ident_start(c) || (c >= '0' && c <= '9');
}
static int opt_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

/* 只把注释抹成等长空格，偏移仍对应原源码。
 * 反斜杠+换行/CR 的行拼接已在 opt_raw_source_has_line_splice 中于注释剥离前整源拒绝，
 * 所以这里只需按 GLSL 行终止符（LF 或 CR）结束 // 注释。 */
static char *opt_strip_comments(const char *src, size_t len) {
    char *out = (char *)malloc(len + 1);
    if (out == NULL) return NULL;
    size_t i = 0;
    while (i < len) {
        if (src[i] == '/' && i + 1 < len && src[i + 1] == '/') {
            out[i++] = ' '; out[i++] = ' ';
            while (i < len && src[i] != '\n' && src[i] != '\r') out[i++] = ' ';
        } else if (src[i] == '/' && i + 1 < len && src[i + 1] == '*') {
            out[i++] = ' '; out[i++] = ' ';
            while (i < len) {
                if (src[i] == '*' && i + 1 < len && src[i + 1] == '/') {
                    out[i++] = ' '; out[i++] = ' '; break;
                }
                char c = src[i++];
                out[i - 1] = (c == '\n' || c == '\r') ? c : ' ';
            }
        } else {
            out[i] = src[i]; i++;
        }
    }
    out[len] = '\0';
    return out;
}

/* GLSL 在注释处理之前进行 phase-3 行拼接：原始源中任何反斜杠紧跟 LF、CRLF 或裸 CR，
 * 无论位于代码还是注释内，都可能改变注释边界或词法；整源保守拒绝。 */
static int opt_raw_source_has_line_splice(const char *src, size_t len) {
    for (size_t i = 0; i + 1 < len; ++i) {
        if (src[i] == '\\' && (src[i + 1] == '\n' || src[i + 1] == '\r')) return 1;
    }
    return 0;
}

/* 判断位置 pos 之前（直到行首）是否只有空白。 */
static int opt_only_space_before(const char *code, size_t pos) {
    while (pos > 0 && code[pos - 1] != '\n' && code[pos - 1] != '\r') {
        char c = code[pos - 1];
        if (c != ' ' && c != '\t' && c != '\f' && c != '\v') return 0;
        pos--;
    }
    return 1;
}

/* 预处理保守门：除行首 #version/#extension 外，拒绝任何预处理指令与行内 #；
 * 剥离注释后残留的任何反斜杠（未构成行拼接）也拒绝。 */
static int opt_preprocessor_safe(const char *code, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (code[i] == '\\') return 0;
        if (code[i] != '#') continue;
        if (!opt_only_space_before(code, i)) return 0;
        size_t j = i + 1;
        while (j < len && (code[j] == ' ' || code[j] == '\t')) j++;
        size_t ns = j;
        while (j < len && opt_ident_char(code[j])) j++;
        size_t nl = j - ns;
        int allowed = (nl == 7 && memcmp(code + ns, "version", 7) == 0) ||
                      (nl == 9 && memcmp(code + ns, "extension", 9) == 0);
        if (!allowed) return 0;
    }
    return 1;
}

/* 插入 guard 会改变其后源码的行号；源码里直接使用预定义 __LINE__ 会改变语义，整源拒绝。 */
static int opt_source_uses_line_macro(const char *code, size_t len) {
    static const char kMacro[] = "__LINE__";
    const size_t ml = sizeof(kMacro) - 1u;
    if (len < ml) return 0;
    for (size_t i = 0; i + ml <= len; ++i) {
        if (memcmp(code + i, kMacro, ml) != 0) continue;
        int before_ok = (i == 0) || !opt_ident_char(code[i - 1]);
        int after_ok = (i + ml >= len) || !opt_ident_char(code[i + ml]);
        if (before_ok && after_ok) return 1;
    }
    return 0;
}

static int opt_op_two(char a, char b) {
    switch (a) {
    case '=': case '!': case '<': case '>': case '*': case '/': case '%':
    case '+': case '-': case '&': case '|': case '^':
        if (b == '=') return 1;
        break;
    default: break;
    }
    return (a == '&' && b == '&') || (a == '|' && b == '|') ||
           (a == '<' && b == '<') || (a == '>' && b == '>') ||
           (a == '+' && b == '+') || (a == '-' && b == '-');
}

static int opt_tokenize(const char *code, size_t len, GlslTok *toks) {
    size_t i = 0;
    int nt = 0;
    while (i < len) {
        char c = code[i];
        if (opt_space(c)) { i++; continue; }
        if (c == '#') {
            while (i < len && code[i] != '\n' && code[i] != '\r') i++;
            continue;
        }
        size_t start = i;
        unsigned char kind;
        if (opt_ident_start(c)) {
            i++;
            while (i < len && opt_ident_char(code[i])) i++;
            kind = TOK_IDENT;
        } else if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < len && code[i + 1] >= '0' && code[i + 1] <= '9')) {
            i++;
            while (i < len && (opt_ident_char(code[i]) || code[i] == '.')) i++;
            kind = TOK_NUMBER;
        } else {
            if (i + 1 < len && opt_op_two(c, code[i + 1])) i += 2;
            else i++;
            kind = TOK_OP;
        }
        toks[nt].off = start;
        toks[nt].len = i - start;
        toks[nt].kind = kind;
        nt++;
    }
    return nt;
}

static int tk(const char *code, const GlslTok *toks, int idx, int n, const char *s) {
    if (idx < 0 || idx >= n) return 0;
    size_t l = strlen(s);
    return toks[idx].len == l && memcmp(code + toks[idx].off, s, l) == 0;
}
static int tok_word(const char *code, const GlslTok *t, const char *s) {
    size_t l = strlen(s);
    return t->kind == TOK_IDENT && t->len == l && memcmp(code + t->off, s, l) == 0;
}
static int tok_same(const char *code, const GlslTok *a, const GlslTok *b) {
    return a->kind == b->kind && a->len == b->len &&
           memcmp(code + a->off, code + b->off, a->len) == 0;
}
static int copy_tok_name(const char *code, const GlslTok *t, char *buf, size_t cap) {
    if (t->len == 0 || t->len >= cap) return 0;
    memcpy(buf, code + t->off, t->len);
    buf[t->len] = '\0';
    return 1;
}
static int tok_is_zero_number(const char *code, const GlslTok *t) {
    if (t->kind != TOK_NUMBER || t->len == 0) return 0;
    for (size_t i = 0; i < t->len; ++i) {
        char c = code[t->off + i];
        if (c >= '1' && c <= '9') return 0; /* 保守：0e10 也当作非零字面量写法 */
    }
    return 1;
}

static int opt_match_close(const char *code, const GlslTok *toks, int n,
                           int open_idx, const char *open_s, const char *close_s) {
    int depth = 0;
    for (int k = open_idx; k < n; ++k) {
        if (tk(code, toks, k, n, open_s)) depth++;
        else if (tk(code, toks, k, n, close_s)) {
            depth--;
            if (depth == 0) return k;
        }
    }
    return -1;
}

/* 返回从 idx 开始的一条语句之后的 token 下标；不支持 do，遇到即保守失败。 */
static int opt_skip_parens(const char *code, const GlslTok *toks, int n, int idx) {
    if (!tk(code, toks, idx, n, "(")) return -1;
    int depth = 0;
    for (int k = idx; k < n; ++k) {
        if (tk(code, toks, k, n, "(")) depth++;
        else if (tk(code, toks, k, n, ")")) {
            depth--;
            if (depth == 0) return k + 1;
        }
    }
    return -1;
}

static int opt_skip_stmt(const char *code, const GlslTok *toks, int n, int idx) {
    if (idx < 0 || idx >= n) return -1;
    if (tk(code, toks, idx, n, "{")) {
        int end = opt_match_close(code, toks, n, idx, "{", "}");
        return end < 0 ? -1 : end + 1;
    }
    if (tk(code, toks, idx, n, "if")) {
        int p = opt_skip_parens(code, toks, n, idx + 1);
        if (p < 0) return -1;
        p = opt_skip_stmt(code, toks, n, p);
        if (p < 0) return -1;
        if (p < n && tk(code, toks, p, n, "else"))
            return opt_skip_stmt(code, toks, n, p + 1);
        return p;
    }
    if (tk(code, toks, idx, n, "for") || tk(code, toks, idx, n, "while") ||
        tk(code, toks, idx, n, "switch")) {
        int p = opt_skip_parens(code, toks, n, idx + 1);
        if (p < 0) return -1;
        return opt_skip_stmt(code, toks, n, p);
    }
    if (tk(code, toks, idx, n, "do")) return -1;
    int depth = 0;
    for (int k = idx; k < n; ++k) {
        if (tk(code, toks, k, n, "(") || tk(code, toks, k, n, "[")) depth++;
        else if (tk(code, toks, k, n, ")") || tk(code, toks, k, n, "]")) depth--;
        else if (tk(code, toks, k, n, "{") && depth == 0) return -1;
        else if (tk(code, toks, k, n, ";") && depth == 0) return k + 1;
    }
    return -1;
}

static int opt_factor_single_ident(const char *code, const GlslTok *toks, int n,
                                   int start, int end, int *ident_idx) {
    while (end - start >= 3 && tk(code, toks, start, n, "(")) {
        int m = opt_match_close(code, toks, n, start, "(", ")");
        if (m != end - 1) break;
        start++; end--;
    }
    if (end - start == 1 && toks[start].kind == TOK_IDENT) {
        *ident_idx = start;
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * 函数头与声明扫描
 * ------------------------------------------------------------------------- */

typedef struct {
    char name[OPT_MAX_NAME + 1];
    int name_idx;
    int type_idx;
    int is_array;
} OptParam;

typedef struct {
    OptParam params[OPT_MAX_PARAMS];
    int nparams;
    int ret_type_idx;
} OptHeader;

typedef struct {
    const char *code;
    const GlslTok *toks;
    int nt;
    unsigned char *is_decl_name; /* token 是某个声明的变量名 */
    unsigned char *is_fn_local;  /* 该声明位于函数体顶层作用域 */
    int *decl_type;              /* 声明类型 token 下标，-1 表示非声明名 */
} OptWalk;

static int opt_is_qualifier(const char *code, const GlslTok *t) {
    static const char *const kQuals[] = {
        "const", "in", "out", "inout", "uniform", "varying", "attribute",
        "highp", "mediump", "lowp", "centroid", "flat", "smooth", "noperspective",
        "invariant", "precise", "coherent", "volatile", "restrict", "readonly",
        "writeonly", "shared", "buffer", "patch", "sample"
    };
    for (size_t i = 0; i < sizeof(kQuals) / sizeof(kQuals[0]); ++i) {
        if (tok_word(code, t, kQuals[i])) return 1;
    }
    return 0;
}

/* 在 [idx, limit) 内找到简单语句（到顶层分号）之后的位置。 */
static int opt_simple_stmt_end(const char *code, const GlslTok *toks, int nt,
                               int idx, int limit) {
    int paren = 0, brack = 0, brace = 0;
    for (int k = idx; k < limit; ++k) {
        if (tk(code, toks, k, nt, "(")) paren++;
        else if (tk(code, toks, k, nt, ")")) { if (paren > 0) paren--; else return -1; }
        else if (tk(code, toks, k, nt, "[")) brack++;
        else if (tk(code, toks, k, nt, "]")) { if (brack > 0) brack--; else return -1; }
        else if (tk(code, toks, k, nt, "{")) brace++;
        else if (tk(code, toks, k, nt, "}")) {
            if (brace > 0) brace--;
            else return -1;
        }
        if (paren == 0 && brack == 0 && brace == 0 && tk(code, toks, k, nt, ";"))
            return k + 1;
    }
    return -1;
}

/* 尝试把 [start,end) 识别为声明语句并把声明变量名记入 walk。
 * 局部 struct 定义不建模（返回 0），相关候选会被保守拒绝。 */
static int opt_try_decl(OptWalk *w, int start, int end, int fn_scope) {
    const char *code = w->code;
    const GlslTok *toks = w->toks;
    int nt = w->nt;
    while (end > start && tk(code, toks, end - 1, nt, ";")) end--;
    if (start >= end) return 0;
    int k = start;
    while (k < end && opt_is_qualifier(code, &toks[k])) k++;
    if (k >= end) return 0;
    if (tok_word(code, &toks[k], "struct")) return 0;
    if (toks[k].kind != TOK_IDENT) return 0;
    int type_idx = k;
    k++;
    if (k >= end || toks[k].kind != TOK_IDENT) return 0;
    int parsed = 0;
    while (k < end && toks[k].kind == TOK_IDENT) {
        int name_idx = k;
        w->is_decl_name[name_idx] = 1;
        w->decl_type[name_idx] = type_idx;
        if (fn_scope) w->is_fn_local[name_idx] = 1;
        parsed++;
        k++;
        while (k < end && tk(code, toks, k, nt, "[")) {
            int depth = 0, j = k;
            for (; j < end; ++j) {
                if (tk(code, toks, j, nt, "[")) depth++;
                else if (tk(code, toks, j, nt, "]")) {
                    depth--;
                    if (depth == 0) break;
                }
            }
            if (j >= end) return parsed > 0;
            k = j + 1;
        }
        if (k >= end) break;
        if (tk(code, toks, k, nt, ",")) { k++; continue; }
        if (!tk(code, toks, k, nt, "=")) break;
        k++;
        int paren = 0, brack = 0, brace = 0;
        while (k < end) {
            if (tk(code, toks, k, nt, "(")) paren++;
            else if (tk(code, toks, k, nt, ")")) { if (paren > 0) paren--; }
            else if (tk(code, toks, k, nt, "[")) brack++;
            else if (tk(code, toks, k, nt, "]")) { if (brack > 0) brack--; }
            else if (tk(code, toks, k, nt, "{")) brace++;
            else if (tk(code, toks, k, nt, "}")) { if (brace > 0) brace--; }
            if (paren == 0 && brack == 0 && brace == 0 &&
                tk(code, toks, k, nt, ",")) {
                k++;
                break;
            }
            k++;
        }
        if (k >= end) break;
    }
    return parsed > 0;
}

static int opt_walk_stmt(OptWalk *w, int pos, int limit, int fn_scope);

static int opt_walk_block(OptWalk *w, int start, int end, int fn_scope) {
    int pos = start;
    while (pos < end) {
        int next = opt_walk_stmt(w, pos, end, fn_scope);
        if (next <= pos || next > end) return -1;
        pos = next;
    }
    return pos;
}

static int opt_walk_stmt(OptWalk *w, int pos, int limit, int fn_scope) {
    const char *code = w->code;
    const GlslTok *toks = w->toks;
    int nt = w->nt;
    if (pos < 0 || pos >= limit) return -1;
    if (tk(code, toks, pos, nt, "{")) {
        int close = opt_match_close(code, toks, nt, pos, "{", "}");
        if (close < 0 || close >= limit) return -1;
        int end = opt_walk_block(w, pos + 1, close, 0);
        if (end != close) return -1;
        return close + 1;
    }
    if (tk(code, toks, pos, nt, ";")) return pos + 1;
    if (tk(code, toks, pos, nt, "if")) {
        if (!tk(code, toks, pos + 1, nt, "(")) return -1;
        int close = opt_match_close(code, toks, nt, pos + 1, "(", ")");
        if (close < 0 || close + 1 >= limit) return -1;
        int after = opt_walk_stmt(w, close + 1, limit, 0);
        if (after < 0) return -1;
        if (after < limit && tk(code, toks, after, nt, "else"))
            after = opt_walk_stmt(w, after + 1, limit, 0);
        return after;
    }
    if (tk(code, toks, pos, nt, "for")) {
        if (!tk(code, toks, pos + 1, nt, "(")) return -1;
        int close = opt_match_close(code, toks, nt, pos + 1, "(", ")");
        if (close < 0 || close + 1 >= limit) return -1;
        int semi = -1, d = 0;
        for (int k = pos + 2; k < close; ++k) {
            if (tk(code, toks, k, nt, "(")) d++;
            else if (tk(code, toks, k, nt, ")")) { if (d > 0) d--; }
            else if (tk(code, toks, k, nt, ";") && d == 0) { semi = k; break; }
        }
        if (semi < 0) return -1;
        if (semi > pos + 2) (void)opt_try_decl(w, pos + 2, semi, 0);
        return opt_walk_stmt(w, close + 1, limit, 0);
    }
    if (tk(code, toks, pos, nt, "while") || tk(code, toks, pos, nt, "switch")) {
        if (!tk(code, toks, pos + 1, nt, "(")) return -1;
        int close = opt_match_close(code, toks, nt, pos + 1, "(", ")");
        if (close < 0 || close + 1 >= limit) return -1;
        return opt_walk_stmt(w, close + 1, limit, 0);
    }
    if (tk(code, toks, pos, nt, "do")) {
        int body = opt_walk_stmt(w, pos + 1, limit, 0);
        if (body < 0 || body + 1 >= limit) return -1;
        if (!tk(code, toks, body, nt, "while")) return -1;
        if (!tk(code, toks, body + 1, nt, "(")) return -1;
        int close = opt_match_close(code, toks, nt, body + 1, "(", ")");
        if (close < 0 || close + 1 >= limit) return -1;
        if (!tk(code, toks, close + 1, nt, ";")) return -1;
        return close + 2;
    }
    if (tk(code, toks, pos, nt, "case") || tk(code, toks, pos, nt, "default")) {
        int qdepth = 0, pending_ternary = 0;
        for (int k = pos + 1; k < limit; ++k) {
            if (tk(code, toks, k, nt, "(") || tk(code, toks, k, nt, "[")) qdepth++;
            else if (tk(code, toks, k, nt, ")") || tk(code, toks, k, nt, "]")) {
                if (qdepth > 0) qdepth--;
            } else if (qdepth == 0 && tk(code, toks, k, nt, "?")) {
                pending_ternary++;
            } else if (qdepth == 0 && tk(code, toks, k, nt, ":")) {
                if (pending_ternary > 0) pending_ternary--;
                else return k + 1;
            } else if (qdepth == 0 && tk(code, toks, k, nt, ";")) {
                return -1;
            }
        }
        return -1;
    }
    if (tk(code, toks, pos, nt, "return") || tk(code, toks, pos, nt, "break") ||
        tk(code, toks, pos, nt, "continue") || tk(code, toks, pos, nt, "discard")) {
        return opt_simple_stmt_end(code, toks, nt, pos, limit);
    }
    int end = opt_simple_stmt_end(code, toks, nt, pos, limit);
    if (end < 0) return -1;
    (void)opt_try_decl(w, pos, end, fn_scope);
    return end;
}

static int opt_walk_init(OptWalk *w, const char *code, const GlslTok *toks, int nt) {
    memset(w, 0, sizeof(*w));
    if (nt <= 0) return 0;
    w->code = code;
    w->toks = toks;
    w->nt = nt;
    w->is_decl_name = (unsigned char *)calloc((size_t)nt, 1);
    w->is_fn_local = (unsigned char *)calloc((size_t)nt, 1);
    w->decl_type = (int *)malloc((size_t)nt * sizeof(int));
    if (w->is_decl_name == NULL || w->is_fn_local == NULL || w->decl_type == NULL) {
        free(w->is_decl_name); free(w->is_fn_local); free(w->decl_type);
        memset(w, 0, sizeof(*w));
        return 0;
    }
    for (int i = 0; i < nt; ++i) w->decl_type[i] = -1;
    return 1;
}

static void opt_walk_free(OptWalk *w) {
    free(w->is_decl_name);
    free(w->is_fn_local);
    free(w->decl_type);
    memset(w, 0, sizeof(*w));
}

/* 解析函数头：只接受 vec2/3/4 返回、参数均可命名、且不含任何 out/inout。
 * 任一参数为 out/inout 即整体拒绝（保守，不区分子集）。 */
static int opt_parse_header(const char *code, const GlslTok *toks, int nt,
                            int open, OptHeader *h) {
    memset(h, 0, sizeof(*h));
    if (open < 3 || !tk(code, toks, open - 1, nt, ")")) return 0;
    int depth = 0, po = -1;
    for (int k = open - 1; k >= 0; --k) {
        if (tk(code, toks, k, nt, ")")) depth++;
        else if (tk(code, toks, k, nt, "(")) {
            depth--;
            if (depth == 0) { po = k; break; }
        }
    }
    if (po < 2) return 0;
    int ret_idx = po - 2;
    if (toks[po - 1].kind != TOK_IDENT || toks[ret_idx].kind != TOK_IDENT) return 0;
    if (!(tok_word(code, &toks[ret_idx], "vec2") ||
          tok_word(code, &toks[ret_idx], "vec3") ||
          tok_word(code, &toks[ret_idx], "vec4"))) return 0;
    h->ret_type_idx = ret_idx;
    int pstart = po + 1, pend = open - 1;
    if (pstart >= pend) return 0;
    int s = pstart;
    for (int k = pstart; k <= pend; ++k) {
        if (k != pend && !tk(code, toks, k, nt, ",")) continue;
        int e = k;
        if (s >= e) return 0;
        if (h->nparams >= OPT_MAX_PARAMS) return 0;
        OptParam *p = &h->params[h->nparams];
        memset(p, 0, sizeof(*p));
        for (int q = s; q < e; ++q) {
            if (tok_word(code, &toks[q], "out") || tok_word(code, &toks[q], "inout"))
                return 0;
        }
        int first_bracket = -1;
        for (int q = s; q < e; ++q) {
            if (tk(code, toks, q, nt, "[")) { first_bracket = q; break; }
        }
        int name_i = -1;
        if (first_bracket >= 0) {
            for (int q = first_bracket - 1; q >= s; --q) {
                if (toks[q].kind == TOK_IDENT) { name_i = q; break; }
            }
        } else {
            for (int q = e - 1; q >= s; --q) {
                if (toks[q].kind == TOK_IDENT) { name_i = q; break; }
            }
        }
        if (name_i <= s) return 0;
        int type_i = name_i - 1;
        if (toks[type_i].kind != TOK_IDENT) return 0;
        if (!copy_tok_name(code, &toks[name_i], p->name, sizeof(p->name))) return 0;
        p->name_idx = name_i;
        p->type_idx = type_i;
        p->is_array = (first_bracket >= 0);
        h->nparams++;
        s = k + 1;
    }
    return h->nparams > 0;
}

/* 因子溯源：必须是函数体顶层声明的 float 局部变量，或 float 值参数；
 * 不允许任何其它位置的同名声明/遮蔽，也不允许数组。 */
static int opt_factor_local_float(const char *code, const GlslTok *toks, int nt,
                                  const OptWalk *w, const OptHeader *h,
                                  const GlslTok *stok) {
    for (int i = 0; i < h->nparams; ++i) {
        if (!tok_same(code, &toks[h->params[i].name_idx], stok)) continue;
        for (int q = 0; q < nt; ++q) {
            if (w->is_decl_name[q] && tok_same(code, &toks[q], stok)) return 0;
        }
        return tok_word(code, &toks[h->params[i].type_idx], "float");
    }
    int decl_idx = -1, nd = 0;
    for (int q = 0; q < nt; ++q) {
        if (!w->is_decl_name[q]) continue;
        if (!tok_same(code, &toks[q], stok)) continue;
        nd++;
        decl_idx = q;
    }
    if (nd != 1 || decl_idx < 0) return 0;
    if (!w->is_fn_local[decl_idx]) return 0;
    int type_i = w->decl_type[decl_idx];
    if (type_i < 0 || type_i >= nt) return 0;
    if (!tok_word(code, &toks[type_i], "float")) return 0;
    if (tk(code, toks, decl_idx + 1, nt, "[")) return 0;
    return 1;
}

/* 从赋值/自增运算符左侧倒退找到左值基名（支持 .field 与 [index] 链）。 */
static int opt_lvalue_base_back(const char *code, const GlslTok *toks, int nt, int end_idx) {
    int t = end_idx;
    while (t >= 0) {
        if (tk(code, toks, t, nt, "]")) {
            int depth = 0, k = t;
            for (; k >= 0; --k) {
                if (tk(code, toks, k, nt, "]")) depth++;
                else if (tk(code, toks, k, nt, "[")) {
                    depth--;
                    if (depth == 0) break;
                }
            }
            if (k < 0) return -1;
            t = k - 1;
            continue;
        }
        if (toks[t].kind == TOK_IDENT) {
            if (t - 1 >= 0 && tk(code, toks, t - 1, nt, ".")) { t -= 2; continue; }
            return t;
        }
        return -1;
    }
    return -1;
}

/* 写目标是否属于“局部可观察不到”的集合：参数、函数顶层局部变量，
 * 或声明自身的初始化器（该 token 本身是声明名）。
 * 顶层局部只在声明 token 之后才在作用域内：若同名全局写出现在其声明之前，
 * 必须按全局写拒绝（避免 C/GLSL 允许“先用外层名、后声明同名局部”时误判）。 */
static int opt_target_is_local(const char *code, const GlslTok *toks, int nt,
                               const OptWalk *w, const OptHeader *h, int base) {
    if (base < 0 || base >= nt) return 0;
    if (w->is_decl_name[base]) return 1;
    for (int i = 0; i < h->nparams; ++i) {
        if (tok_same(code, &toks[h->params[i].name_idx], &toks[base])) return 1;
    }
    for (int q = 0; q < base; ++q) {
        if (w->is_fn_local[q] && tok_same(code, &toks[q], &toks[base])) return 1;
    }
    return 0;
}

/* 已知会直接产生全局副作用的内置调用（保守拒绝其出现在被跳过区）。 */
static int opt_side_effect_call_name(const char *code, const GlslTok *t) {
    static const char *const kExact[] = {
        "barrier", "imageStore",
        "EmitVertex", "EndPrimitive", "EmitStreamVertex", "EndStreamPrimitive",
        "memoryBarrier", "groupMemoryBarrier"
    };
    static const char *const kPrefix[] = {
        "atomic", "imageAtomic", "memoryBarrier", "groupMemoryBarrier",
        "beginInvocationInterlock", "endInvocationInterlock"
    };
    for (size_t i = 0; i < sizeof(kExact) / sizeof(kExact[0]); ++i) {
        if (tok_word(code, t, kExact[i])) return 1;
    }
    for (size_t i = 0; i < sizeof(kPrefix) / sizeof(kPrefix[0]); ++i) {
        size_t l = strlen(kPrefix[i]);
        if (t->kind == TOK_IDENT && t->len > l &&
            memcmp(code + t->off, kPrefix[i], l) == 0)
            return 1;
    }
    return 0;
}

/* 权重顶层必须是纯乘积：顶层只允许 `*` 作为运算符，因子可以是标识符、数字、
 * 括号表达式、下标、成员访问或函数调用；顶层出现 + - / % ? : 比较/逻辑/位运算/
 * 赋值/自增/逗号等一律拒绝（顶层一元 +/- 也需写进括号因子）。 */
static int opt_weight_is_pure_product(const char *code, const GlslTok *toks, int nt,
                                      int start, int end) {
    if (start >= end) return 0;
    int pd = 0, bd = 0, seen_operand = 0;
    for (int k = start; k < end; ++k) {
        if (tk(code, toks, k, nt, "(")) {
            if (pd == 0 && bd == 0) seen_operand = 1;
            pd++;
            continue;
        }
        if (tk(code, toks, k, nt, ")")) {
            if (pd == 0) return 0;
            pd--;
            continue;
        }
        if (tk(code, toks, k, nt, "[")) {
            if (pd == 0 && bd == 0) seen_operand = 1;
            bd++;
            continue;
        }
        if (tk(code, toks, k, nt, "]")) {
            if (bd == 0) return 0;
            bd--;
            continue;
        }
        if (pd > 0 || bd > 0) continue;
        if (tk(code, toks, k, nt, "*")) {
            if (!seen_operand) return 0;
            seen_operand = 0;
            continue;
        }
        if (toks[k].kind == TOK_IDENT || toks[k].kind == TOK_NUMBER ||
            tk(code, toks, k, nt, ".")) {
            seen_operand = 1;
            continue;
        }
        return 0;
    }
    if (pd != 0 || bd != 0 || !seen_operand) return 0;
    return 1;
}

/* 扫描 [start,end) 中所有赋值/自增/内置副作用调用，若非局部目标则拒绝。
 * 放在最后一个对 S 的写入语句之后、候选 mix 语句（含实参）之间的所有 token
 * 都会因提前 return 被跳过。 */
static int opt_side_effects_ok(const char *code, const GlslTok *toks, int nt,
                               const OptWalk *w, const OptHeader *h,
                               int start, int end) {
    for (int q = start; q < end; ++q) {
        int is_assign = tk(code, toks, q, nt, "=") ||
                        tk(code, toks, q, nt, "+=") ||
                        tk(code, toks, q, nt, "-=") ||
                        tk(code, toks, q, nt, "*=") ||
                        tk(code, toks, q, nt, "/=") ||
                        tk(code, toks, q, nt, "%=") ||
                        tk(code, toks, q, nt, "&=") ||
                        tk(code, toks, q, nt, "|=") ||
                        tk(code, toks, q, nt, "^=");
        int is_inc = tk(code, toks, q, nt, "++") || tk(code, toks, q, nt, "--");
        if (is_assign) {
            int base = opt_lvalue_base_back(code, toks, nt, q - 1);
            if (!opt_target_is_local(code, toks, nt, w, h, base)) return 0;
        } else if (is_inc) {
            int base = -1;
            if (q > start && (toks[q - 1].kind == TOK_IDENT ||
                              tk(code, toks, q - 1, nt, "]"))) {
                base = opt_lvalue_base_back(code, toks, nt, q - 1);
            } else if (q + 1 < end && toks[q + 1].kind == TOK_IDENT) {
                base = q + 1;
            }
            if (!opt_target_is_local(code, toks, nt, w, h, base)) return 0;
        } else if (opt_side_effect_call_name(code, &toks[q]) &&
                   q + 1 < end && tk(code, toks, q + 1, nt, "(")) {
            return 0;
        }
    }
    return 1;
}

static void opt_free_edits(OptEdit *edits, int count);
static int opt_add_edit(OptEdit *edits, int *count, size_t off, const char *guard, size_t glen);

static int opt_handle_factor(const char *code, const GlslTok *toks, int nt,
                             const OptWalk *walk, const OptHeader *hdr,
                             int open, int close, int cand_i, int mix_close,
                             int stok, const char *pname,
                             OptEdit *edits, int *nedit) {
    char sname[OPT_MAX_NAME + 1];
    if (!copy_tok_name(code, &toks[stok], sname, sizeof(sname))) return 0;
    if (!opt_factor_local_float(code, toks, nt, walk, hdr, &toks[stok])) return 0;
    if (tok_same(code, &toks[stok], &toks[cand_i])) return 0;

    int last_write = -1, zero_seen = 0, bad = 0, writes = 0;
    for (int q = open + 1; q < close; ++q) {
        if (toks[q].kind != TOK_IDENT || !tok_word(code, &toks[q], sname)) continue;
        if (q == stok) continue;
        if (q > 0 && tk(code, toks, q - 1, nt, ".")) continue; /* 成员/字段同名 */
        int is_decl = walk->is_decl_name[q];
        int is_plain = tk(code, toks, q + 1, nt, "=");
        int is_compound = tk(code, toks, q + 1, nt, "*=") ||
                          tk(code, toks, q + 1, nt, "/=") ||
                          tk(code, toks, q + 1, nt, "+=") ||
                          tk(code, toks, q + 1, nt, "-=") ||
                          tk(code, toks, q + 1, nt, "%=") ||
                          tk(code, toks, q + 1, nt, "&=") ||
                          tk(code, toks, q + 1, nt, "|=") ||
                          tk(code, toks, q + 1, nt, "^=");
        int is_post = tk(code, toks, q + 1, nt, "++") || tk(code, toks, q + 1, nt, "--");
        int is_pre = tk(code, toks, q - 1, nt, "++") || tk(code, toks, q - 1, nt, "--");
        if (is_decl) {
            if (!is_plain) {
                if (is_compound || is_post || is_pre) { bad = 1; break; }
                continue; /* 只声明未初始化：不是写入 */
            }
        } else if (!(is_plain || is_compound || is_post || is_pre)) {
            bad = 1; break;
        }
        if (q >= cand_i) { bad = 1; break; }
        writes++;
        if (q > last_write) last_write = q;
        if (is_plain && q + 3 < close && toks[q + 2].kind == TOK_NUMBER &&
            tok_is_zero_number(code, &toks[q + 2]) &&
            (tk(code, toks, q + 3, nt, ";") || tk(code, toks, q + 3, nt, ",") ||
             tk(code, toks, q + 3, nt, ")")))
            zero_seen = 1;
    }
    if (bad || !zero_seen || writes == 0 || last_write < 0) return 0;

    int st = open + 1, ins_idx = -1;
    while (st < close) {
        int en = opt_skip_stmt(code, toks, nt, st);
        if (en <= st || en > close) { ins_idx = -1; break; }
        if (last_write >= st && last_write < en) { ins_idx = en; break; }
        st = en;
    }
    if (ins_idx < 0 || ins_idx > cand_i) return 0;

    /* guard 与候选之间不得有提前 return/discard。 */
    for (int q = ins_idx; q < cand_i; ++q) {
        if (tok_word(code, &toks[q], "return") || tok_word(code, &toks[q], "discard"))
            return 0;
    }
    /* 被跳过区（含候选 mix 实参）不得有可观察的直接副作用。 */
    if (!opt_side_effects_ok(code, toks, nt, walk, hdr, ins_idx, mix_close + 2))
        return 0;

    char guard[192];
    int gl = snprintf(guard, sizeof(guard), "if (%s == 0.0) return %s;\n\t", sname, pname);
    if (gl <= 0 || (size_t)gl >= sizeof(guard)) return 0;
    int before = *nedit;
    if (opt_add_edit(edits, nedit, toks[ins_idx].off, guard, (size_t)gl) &&
        *nedit > before)
        return 1;
    return 0;
}

static void opt_free_edits(OptEdit *edits, int count) {
    for (int i = 0; i < count; ++i) free(edits[i].ins);
}

static int opt_add_edit(OptEdit *edits, int *count, size_t off, const char *guard, size_t glen) {
    for (int i = 0; i < *count; ++i) {
        if (edits[i].off == off && edits[i].len == glen && memcmp(edits[i].ins, guard, glen) == 0)
            return 1;
    }
    if (*count >= OPT_MAX_EDITS) return 0;
    char *copy = (char *)malloc(glen + 1);
    if (copy == NULL) return 0;
    memcpy(copy, guard, glen); copy[glen] = '\0';
    edits[*count].off = off;
    edits[*count].ins = copy;
    edits[*count].len = glen;
    (*count)++;
    return 1;
}

/* 对单个已确认的最终 mix 候选分析可零标量因子并登记插入。返回新登记数量。 */
static int opt_analyze_candidate(const char *code, const GlslTok *toks, int nt,
                                 int cand_i, int mix_close,
                                 int comma2, int ret_p_idx,
                                 OptEdit *edits, int *nedit) {
    int added = 0;
    int open = -1, depth = 0;
    for (int k = cand_i - 1; k >= 0; --k) {
        if (tk(code, toks, k, nt, "}")) depth++;
        else if (tk(code, toks, k, nt, "{")) {
            if (depth == 0) { open = k; break; }
            depth--;
        }
    }
    if (open < 0) return 0;
    int close = opt_match_close(code, toks, nt, open, "{", "}");
    if (close < 0) return 0;

    OptHeader hdr;
    if (!opt_parse_header(code, toks, nt, open, &hdr)) return 0;
    int p_idx = -1;
    for (int i = 0; i < hdr.nparams; ++i) {
        if (!tok_same(code, &toks[hdr.params[i].name_idx], &toks[cand_i])) continue;
        if (p_idx >= 0) return 0;
        p_idx = i;
    }
    if (p_idx < 0) return 0;
    if (hdr.params[p_idx].is_array) return 0;
    if (!tok_same(code, &toks[hdr.params[p_idx].type_idx], &toks[hdr.ret_type_idx])) return 0;

    /* P 在函数体内只能出现：最终赋值目标、mix 首参、return 值。 */
    int p_count = 0;
    for (int k = open + 1; k < close; ++k) {
        if (toks[k].kind == TOK_IDENT && tok_same(code, &toks[k], &toks[cand_i])) p_count++;
    }
    if (p_count != 3) return 0;

    int eq_idx = cand_i + 1;
    if (tk(code, toks, eq_idx, nt, ".")) eq_idx += 2;
    int first_arg_idx = eq_idx + 3;
    if (!tk(code, toks, eq_idx, nt, "=")) return 0;
    if (first_arg_idx >= close || ret_p_idx >= close || ret_p_idx <= cand_i) return 0;
    if (!tok_same(code, &toks[first_arg_idx], &toks[cand_i]) ||
        !tok_same(code, &toks[ret_p_idx], &toks[cand_i])) return 0;

    OptWalk walk;
    if (!opt_walk_init(&walk, code, toks, nt)) return 0;
    int scan_ok = opt_walk_block(&walk, open + 1, close, 1) == close;
    if (scan_ok) {
        int wstart = comma2 + 1;
        int wend = mix_close;
        while (wend - wstart >= 3 && tk(code, toks, wstart, nt, "(")) {
            int m = opt_match_close(code, toks, nt, wstart, "(", ")");
            if (m != wend - 1) break;
            wstart++; wend--;
        }
        if (opt_weight_is_pure_product(code, toks, nt, wstart, wend)) {
            int fac_start = wstart;
            int pdepth = 0, bdepth = 0;
            for (int k = wstart; k <= wend; ++k) {
                if (k < wend) {
                    if (tk(code, toks, k, nt, "(")) pdepth++;
                    else if (tk(code, toks, k, nt, ")")) pdepth--;
                    else if (tk(code, toks, k, nt, "[")) bdepth++;
                    else if (tk(code, toks, k, nt, "]")) bdepth--;
                }
                if (k == wend || (pdepth == 0 && bdepth == 0 &&
                                  tk(code, toks, k, nt, "*"))) {
                    int stok = -1;
                    if (opt_factor_single_ident(code, toks, nt, fac_start, k, &stok)) {
                        added += opt_handle_factor(code, toks, nt, &walk, &hdr,
                                                   open, close, cand_i, mix_close,
                                                   stok, hdr.params[p_idx].name,
                                                   edits, nedit);
                    }
                    fac_start = k + 1;
                }
            }
        }
    }
    opt_walk_free(&walk);
    return added;
}

/* 源码中若出现任何非调用形式的 mix（用户函数/原型/变量），或函数声明/定义
 * 名为 mix，则整源保守拒绝，避免把用户重载误当内建 mix。 */
static int opt_source_shadows_mix(const char *code, const GlslTok *toks, int nt) {
    for (int i = 0; i < nt; ++i) {
        if (!tok_word(code, &toks[i], "mix")) continue;
        if (i + 1 >= nt || !tk(code, toks, i + 1, nt, "(")) return 1;
        int close = opt_match_close(code, toks, nt, i + 1, "(", ")");
        if (close < 0) return 1;
        if (i > 0 && toks[i - 1].kind == TOK_IDENT && close + 1 < nt &&
            (tk(code, toks, close + 1, nt, "{") || tk(code, toks, close + 1, nt, ";"))) {
            if (!tok_word(code, &toks[i - 1], "return") &&
                !tok_word(code, &toks[i - 1], "else"))
                return 1;
        }
    }
    return 0;
}

int meow_glsl_opt_zero_weight(const char *source, size_t len, MeowGlslOpt *out) {
    if (out != NULL) memset(out, 0, sizeof(*out));
    if (out == NULL || source == NULL || len < 32 || len > OPT_MAX_SOURCE) return 0;
    if (opt_raw_source_has_line_splice(source, len)) return 0;
    char *code = opt_strip_comments(source, len);
    if (code == NULL) return 0;
    if (!opt_preprocessor_safe(code, len) || opt_source_uses_line_macro(code, len)) {
        free(code);
        return 0;
    }
    GlslTok *toks = (GlslTok *)malloc((len + 1) * sizeof(GlslTok));
    if (toks == NULL) { free(code); return 0; }
    int nt = opt_tokenize(code, len, toks);
    if (nt <= 0 || opt_source_shadows_mix(code, toks, nt)) {
        free(toks); free(code); return 0;
    }
    OptEdit edits[OPT_MAX_EDITS];
    memset(edits, 0, sizeof(edits));
    int nedit = 0, guards = 0;

    for (int i = 0; i < nt; ++i) {
        if (toks[i].kind != TOK_IDENT) continue;
        int eq = -1;
        if (i + 1 < nt && tk(code, toks, i + 1, nt, "=")) {
            eq = i + 1;
        } else if (i + 3 < nt && tk(code, toks, i + 1, nt, ".") &&
                   toks[i + 2].kind == TOK_IDENT && tk(code, toks, i + 3, nt, "=")) {
            eq = i + 3;
        } else continue;
        if (!tk(code, toks, eq + 1, nt, "mix") || !tk(code, toks, eq + 2, nt, "(")) continue;
        int mix_open = eq + 2;
        int a = eq + 3;
        if (a >= nt || toks[a].kind != TOK_IDENT || !tok_same(code, &toks[a], &toks[i])) continue;
        a++;
        if (eq == i + 3) {
            if (a + 1 >= nt || !tk(code, toks, a, nt, ".") || toks[a + 1].kind != TOK_IDENT ||
                !tok_same(code, &toks[a + 1], &toks[i + 2])) continue;
            a += 2;
        }
        if (!tk(code, toks, a, nt, ",")) continue;
        int mix_close = -1, commas[2] = { -1, -1 }, ncomma = 0, bdepth = 0;
        for (int k = mix_open + 1; k < nt; ++k) {
            if (tk(code, toks, k, nt, "(")) bdepth++;
            else if (tk(code, toks, k, nt, ")")) {
                if (bdepth == 0) { mix_close = k; break; }
                bdepth--;
            } else if (tk(code, toks, k, nt, ",") && bdepth == 0) {
                if (ncomma < 2) commas[ncomma] = k;
                ncomma++;
            }
        }
        if (mix_close < 0 || ncomma != 2 || commas[0] != a) continue;
        if (!tk(code, toks, mix_close + 1, nt, ";") ||
            !tk(code, toks, mix_close + 2, nt, "return")) continue;
        int ret_p = mix_close + 3;
        if (ret_p >= nt || toks[ret_p].kind != TOK_IDENT ||
            !tok_same(code, &toks[ret_p], &toks[i]) ||
            !tk(code, toks, ret_p + 1, nt, ";")) continue;
        guards += opt_analyze_candidate(code, toks, nt, i, mix_close,
                                        commas[1], ret_p, edits, &nedit);
    }

    if (guards == 0 || nedit == 0) {
        opt_free_edits(edits, nedit);
        free(toks); free(code);
        return 0;
    }
    for (int i = 1; i < nedit; ++i) {
        OptEdit key = edits[i];
        int j = i - 1;
        while (j >= 0 && edits[j].off > key.off) { edits[j + 1] = edits[j]; j--; }
        edits[j + 1] = key;
    }
    size_t total = len;
    for (int i = 0; i < nedit; ++i) {
        if (total > (size_t)-1 - 1u - edits[i].len) {
            opt_free_edits(edits, nedit); free(toks); free(code); return 0;
        }
        total += edits[i].len;
    }
    char *buf = (char *)malloc(total + 1);
    if (buf == NULL) { opt_free_edits(edits, nedit); free(toks); free(code); return 0; }
    size_t src_pos = 0, out_pos = 0;
    for (int i = 0; i < nedit; ++i) {
        size_t keep = edits[i].off - src_pos;
        memcpy(buf + out_pos, source + src_pos, keep);
        out_pos += keep;
        memcpy(buf + out_pos, edits[i].ins, edits[i].len);
        out_pos += edits[i].len;
        src_pos = edits[i].off;
    }
    memcpy(buf + out_pos, source + src_pos, len - src_pos);
    out_pos += len - src_pos;
    buf[out_pos] = '\0';
    out->data = buf;
    out->len = out_pos;
    out->guards = (unsigned)guards;
    opt_free_edits(edits, nedit);
    free(toks); free(code);
    return 1;
}

void meow_glsl_opt_free(MeowGlslOpt *out) {
    if (out == NULL) return;
    free(out->data);
    memset(out, 0, sizeof(*out));
}
