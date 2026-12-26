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

/* 只把注释抹成等长空格，偏移仍对应原源码。 */
static char *opt_strip_comments(const char *src, size_t len) {
    char *out = (char *)malloc(len + 1);
    if (out == NULL) return NULL;
    size_t i = 0;
    while (i < len) {
        if (src[i] == '/' && i + 1 < len && src[i + 1] == '/') {
            out[i++] = ' '; out[i++] = ' ';
            while (i < len) {
                if (src[i] == '\\' && i + 1 < len && src[i + 1] == '\n') {
                    out[i] = ' '; out[i + 1] = '\n'; i += 2; continue;
                }
                if (src[i] == '\n' || src[i] == '\r') break;
                out[i++] = ' ';
            }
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
            while (i < len && code[i] != '\n') i++;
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

/* 验证函数头：返回类型为向量且与值参数 P 同型；P 是简单标识符参数。 */
static int opt_header_accepts_param(const char *code, const GlslTok *toks, int n,
                                    int open, const GlslTok *ptok) {
    if (open < 3 || !tk(code, toks, open - 1, n, ")")) return 0;
    int depth = 0, po = -1;
    for (int k = open - 1; k >= 0; --k) {
        if (tk(code, toks, k, n, ")")) depth++;
        else if (tk(code, toks, k, n, "(")) {
            depth--;
            if (depth == 0) { po = k; break; }
        }
    }
    if (po < 2) return 0;
    int ret_idx = po - 2; /* 形如 `vec3 name(`；限定符在 vec3 前不影响 */
    if (toks[ret_idx].kind != TOK_IDENT || toks[po - 1].kind != TOK_IDENT) return 0;
    if (!(tok_word(code, &toks[ret_idx], "vec2") || tok_word(code, &toks[ret_idx], "vec3") ||
          tok_word(code, &toks[ret_idx], "vec4"))) return 0;
    for (int k = po + 1; k < open - 1; ++k) {
        if (toks[k].kind == TOK_IDENT && tok_same(code, &toks[k], ptok)) {
            if (k == po + 1 || toks[k - 1].kind != TOK_IDENT || !tok_same(code, &toks[k - 1], &toks[ret_idx]))
                continue;
            /* 只接受普通 in/无限定参数：同一参数段内不能出现 out/inout。 */
            for (int q = k - 2; q > po; --q) {
                if (tk(code, toks, q, n, ",")) break;
                if (tk(code, toks, q, n, "out") || tk(code, toks, q, n, "inout")) return 0;
            }
            if (k + 1 < open - 1 && !tk(code, toks, k + 1, n, ",") && !tk(code, toks, k + 1, n, ")"))
                return 0;
            return 1;
        }
    }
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

/* 对单个已确认的最终 mix 候选分析可零标量因子并登记插入。返回新登记数量。
 * 对 S 的要求：函数体内除最终权重处的一次读取外，其余出现必须都是可识别的直接写入
 * （=、复合赋值、++/--）；这样最后一条写入所在顶层语句结束后，S 的值稳定且可安全检查。
 * 期间允许任意的 *=、+= 等读写；零早退只取决于 guard 时刻的最终值，不依赖此前推导。 */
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
    const GlslTok *p_tok = &toks[cand_i];
    if (!opt_header_accepts_param(code, toks, nt, open, p_tok)) return 0;
    char pname[OPT_MAX_NAME + 1];
    if (!copy_tok_name(code, p_tok, pname, sizeof(pname))) return 0;
    /* P 在函数体内只能出现：最终赋值目标、mix 首参、return 值。 */
    int eq_idx = cand_i + 1;
    if (tk(code, toks, eq_idx, nt, ".")) eq_idx += 2;
    int first_arg_idx = eq_idx + 3; /* '=' 'mix' '(' P */
    if (first_arg_idx >= close || ret_p_idx >= close || ret_p_idx <= cand_i) return 0;
    if (!tok_word(code, &toks[first_arg_idx], pname) || !tok_word(code, &toks[ret_p_idx], pname)) return 0;
    int p_count = 0;
    for (int k = open + 1; k < close; ++k) {
        if (toks[k].kind == TOK_IDENT && tok_word(code, &toks[k], pname)) p_count++;
    }
    if (p_count != 3) return 0;

    int wstart = comma2 + 1;
    int wend = mix_close;
    while (wend - wstart >= 3 && tk(code, toks, wstart, nt, "(")) {
        int m = opt_match_close(code, toks, nt, wstart, "(", ")");
        if (m != wend - 1) break;
        wstart++; wend--;
    }
    int fac_start = wstart;
    depth = 0;
    for (int k = wstart; k <= wend; ++k) {
        if (k < wend) {
            if (tk(code, toks, k, nt, "(")) depth++;
            else if (tk(code, toks, k, nt, ")")) depth--;
        }
        if (k == wend || (depth == 0 && tk(code, toks, k, nt, "*"))) {
            int stok = -1;
            if (opt_factor_single_ident(code, toks, nt, fac_start, k, &stok)) {
                char sname[OPT_MAX_NAME + 1];
                if (copy_tok_name(code, &toks[stok], sname, sizeof(sname))) {
                    int last_write = -1, zero_seen = 0, bad = 0, writes = 0;
                    for (int q = open + 1; q < close; ++q) {
                        if (toks[q].kind != TOK_IDENT || !tok_word(code, &toks[q], sname)) continue;
                        if (q == stok) continue;
                        int is_plain = tk(code, toks, q + 1, nt, "=");
                        int is_compound = tk(code, toks, q + 1, nt, "*=") ||
                                          tk(code, toks, q + 1, nt, "/=") ||
                                          tk(code, toks, q + 1, nt, "+=") ||
                                          tk(code, toks, q + 1, nt, "-=") ||
                                          tk(code, toks, q + 1, nt, "%=");
                        int is_post = tk(code, toks, q + 1, nt, "++") || tk(code, toks, q + 1, nt, "--");
                        int is_pre = tk(code, toks, q - 1, nt, "++") || tk(code, toks, q - 1, nt, "--");
                        if (!(is_plain || is_compound || is_post || is_pre)) { bad = 1; break; }
                        if (q >= cand_i) { bad = 1; break; }
                        writes++;
                        if (q > last_write) last_write = q;
                        if (is_plain && q + 3 < close && toks[q + 2].kind == TOK_NUMBER &&
                            tok_is_zero_number(code, &toks[q + 2]) &&
                            (tk(code, toks, q + 3, nt, ";") || tk(code, toks, q + 3, nt, ",") ||
                             tk(code, toks, q + 3, nt, ")")))
                            zero_seen = 1;
                    }
                    if (!bad && zero_seen && writes > 0 && last_write >= 0) {
                        int st = open + 1, ins_idx = -1;
                        while (st < close) {
                            int en = opt_skip_stmt(code, toks, nt, st);
                            if (en <= st || en > close) { ins_idx = -1; break; }
                            if (last_write >= st && last_write < en) { ins_idx = en; break; }
                            st = en;
                        }
                        if (ins_idx >= 0 && ins_idx < cand_i) {
                            char guard[192];
                            int gl = snprintf(guard, sizeof(guard), "if (%s == 0.0) return %s;\n\t", sname, pname);
                            if (gl > 0 && (size_t)gl < sizeof(guard)) {
                                int before = *nedit;
                                if (opt_add_edit(edits, nedit, toks[ins_idx].off, guard, (size_t)gl) &&
                                    *nedit > before) added++;
                            }
                        }
                    }
                }
            }
            fac_start = k + 1;
        }
    }
    return added;
}

int meow_glsl_opt_zero_weight(const char *source, size_t len, MeowGlslOpt *out) {
    if (out != NULL) memset(out, 0, sizeof(*out));
    if (out == NULL || source == NULL || len < 32 || len > OPT_MAX_SOURCE) return 0;
    char *code = opt_strip_comments(source, len);
    if (code == NULL) return 0;
    GlslTok *toks = (GlslTok *)malloc((len + 1) * sizeof(GlslTok));
    if (toks == NULL) { free(code); return 0; }
    int nt = opt_tokenize(code, len, toks);
    OptEdit edits[OPT_MAX_EDITS];
    memset(edits, 0, sizeof(edits));
    int nedit = 0;
    int candidates = 0, guards = 0;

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
        candidates++;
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
        if (total > (size_t)-1 - edits[i].len) { opt_free_edits(edits, nedit); free(toks); free(code); return 0; }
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
    (void)candidates;
    opt_free_edits(edits, nedit);
    free(toks); free(code);
    return 1;
}

void meow_glsl_opt_free(MeowGlslOpt *out) {
    if (out == NULL) return;
    free(out->data);
    memset(out, 0, sizeof(*out));
}
