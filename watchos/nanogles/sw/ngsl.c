/* ngsl.c — GLSL ES 1.00 compiler + VM for NanoGLES. See ngsl.h for the contract.
 *
 * Structure: comment stripping -> line preprocessor with macro expansion ->
 * token array -> single-pass recursive-descent parser that type-checks and
 * emits register code directly (no AST). User functions get static frames
 * (GLSL ES forbids recursion) and are called with CALL/RET.
 */
#include "ngsl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ util */

typedef struct sbuf { char *p; int n, cap; } sbuf;
static void sb_putn(sbuf *b, const char *s, int n) {
    if (b->n + n + 1 > b->cap) {
        int nc = b->cap ? b->cap * 2 : 256;
        while (nc < b->n + n + 1) nc *= 2;
        char *np = (char *)realloc(b->p, (size_t)nc);
        if (!np) return;
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->n, s, (size_t)n);
    b->n += n;
    b->p[b->n] = 0;
}
static void sb_puts(sbuf *b, const char *s) { sb_putn(b, s, (int)strlen(s)); }
static void sb_puti(sbuf *b, int v) {
    char t[16]; int i = 15; t[i] = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    do { t[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) t[--i] = '-';
    sb_puts(b, t + i);
}
static int is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }
static void scopy(char *d, const char *s, int cap) {
    int i = 0;
    for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = 0;
}

/* --------------------------------------------------------------- tokens */

enum { TK_EOF, TK_ID, TK_INT, TK_FLOAT, TK_P };
typedef struct tok { int k; int line; float fv; int iv; char s[64]; } tok;

typedef struct tokv { tok *v; int n, cap; } tokv;
static int tv_push(tokv *t, const tok *x) {
    if (t->n == t->cap) {
        int nc = t->cap ? t->cap * 2 : 256;
        tok *np = (tok *)realloc(t->v, sizeof(tok) * (size_t)nc);
        if (!np) return 0;
        t->v = np; t->cap = nc;
    }
    t->v[t->n++] = *x;
    return 1;
}

typedef struct macro {
    char name[64];
    int fnlike, nparams;
    char params[8][64];
    tok *body; int nbody;
    int active;
} macro;

typedef struct pp {
    sbuf *log;
    int errors;
    int stage;
    macro *m; int nm, capm;
    tokv out;
    int line;
} pp;

static void pp_err(pp *p, int line, const char *msg, const char *arg) {
    sb_puts(p->log, "ERROR: 0:"); sb_puti(p->log, line); sb_puts(p->log, ": ");
    sb_puts(p->log, msg);
    if (arg) { sb_puts(p->log, " '"); sb_puts(p->log, arg); sb_puts(p->log, "'"); }
    sb_puts(p->log, "\n");
    p->errors++;
}
static void pp_warn(pp *p, int line, const char *msg, const char *arg) {
    sb_puts(p->log, "WARNING: 0:"); sb_puti(p->log, line); sb_puts(p->log, ": ");
    sb_puts(p->log, msg);
    if (arg) { sb_puts(p->log, " '"); sb_puts(p->log, arg); sb_puts(p->log, "'"); }
    sb_puts(p->log, "\n");
}

/* Lex one line (no comments, no directives) into raw tokens. */
static int lex_line(pp *p, const char *s, int len, int line, tokv *out) {
    int i = 0;
    while (i < len) {
        int c = (unsigned char)s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { i++; continue; }
        tok t; memset(&t, 0, sizeof t); t.line = line;
        if (is_alpha(c)) {
            int j = i; while (j < len && (is_alpha((unsigned char)s[j]) || is_digit((unsigned char)s[j]))) j++;
            if (j - i >= 63) { pp_err(p, line, "identifier too long", NULL); return 0; }
            t.k = TK_ID; memcpy(t.s, s + i, (size_t)(j - i)); t.s[j - i] = 0;
            i = j;
        } else if (is_digit(c) || (c == '.' && i + 1 < len && is_digit((unsigned char)s[i + 1]))) {
            int j = i, isf = 0;
            if (c == '0' && j + 1 < len && (s[j + 1] == 'x' || s[j + 1] == 'X')) {
                j += 2; long v = 0;
                while (j < len) {
                    int d = (unsigned char)s[j];
                    int x = is_digit(d) ? d - '0' : (d >= 'a' && d <= 'f') ? d - 'a' + 10 : (d >= 'A' && d <= 'F') ? d - 'A' + 10 : -1;
                    if (x < 0) break;
                    v = v * 16 + x; j++;
                }
                t.k = TK_INT; t.iv = (int)v; t.fv = (float)v;
            } else {
                while (j < len && is_digit((unsigned char)s[j])) j++;
                if (j < len && s[j] == '.') { isf = 1; j++; while (j < len && is_digit((unsigned char)s[j])) j++; }
                if (j < len && (s[j] == 'e' || s[j] == 'E')) {
                    int k = j + 1;
                    if (k < len && (s[k] == '+' || s[k] == '-')) k++;
                    if (k < len && is_digit((unsigned char)s[k])) { isf = 1; j = k; while (j < len && is_digit((unsigned char)s[j])) j++; }
                }
                char num[64]; int nl = j - i; if (nl > 63) nl = 63;
                memcpy(num, s + i, (size_t)nl); num[nl] = 0;
                if (isf) { t.k = TK_FLOAT; t.fv = strtof(num, NULL); }
                else {
                    long v = 0;
                    if (num[0] == '0' && nl > 1) { for (int q = 1; q < nl; q++) v = v * 8 + (num[q] - '0'); }
                    else for (int q = 0; q < nl; q++) v = v * 10 + (num[q] - '0');
                    t.k = TK_INT; t.iv = (int)v; t.fv = (float)v;
                }
                if (j < len && (s[j] == 'f' || s[j] == 'F')) { pp_err(p, line, "float suffix not allowed in GLSL ES 1.00", NULL); return 0; }
            }
            i = j;
        } else {
            static const char *ops[] = { "<<=", ">>=", "++", "--", "<=", ">=", "==", "!=", "&&", "||", "^^",
                                         "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", NULL };
            int matched = 0;
            for (int q = 0; ops[q]; q++) {
                int ol = (int)strlen(ops[q]);
                if (i + ol <= len && memcmp(s + i, ops[q], (size_t)ol) == 0) {
                    t.k = TK_P; memcpy(t.s, ops[q], (size_t)ol); t.s[ol] = 0; i += ol; matched = 1; break;
                }
            }
            if (!matched) {
                if (!strchr("+-*/%<>=!&|^~?:;,.()[]{}#", c)) { char b[2] = { (char)c, 0 }; pp_err(p, line, "invalid character", b); return 0; }
                t.k = TK_P; t.s[0] = (char)c; t.s[1] = 0; i++;
            }
        }
        if (!tv_push(out, &t)) return 0;
    }
    return 1;
}

static macro *pp_find(pp *p, const char *n) {
    for (int i = 0; i < p->nm; i++) if (strcmp(p->m[i].name, n) == 0) return &p->m[i];
    return NULL;
}

static void pp_expand(pp *p, const tok *in, int n, tokv *out, int depth);

static void pp_expand_one(pp *p, const tok *in, int n, int *pi, tokv *out, int depth) {
    const tok *t = &in[*pi];
    macro *m = (t->k == TK_ID) ? pp_find(p, t->s) : NULL;
    if (t->k == TK_ID && strcmp(t->s, "__LINE__") == 0) {
        tok x = *t; x.k = TK_INT; x.iv = t->line; x.fv = (float)t->line; tv_push(out, &x); (*pi)++; return;
    }
    if (!m || m->active || depth > 32) { tv_push(out, t); (*pi)++; return; }
    if (!m->fnlike) {
        m->active = 1;
        tokv tmp = { 0 };
        for (int q = 0; q < m->nbody; q++) { tok x = m->body[q]; x.line = t->line; tv_push(&tmp, &x); }
        pp_expand(p, tmp.v, tmp.n, out, depth + 1);
        free(tmp.v);
        m->active = 0;
        (*pi)++;
        return;
    }
    /* function-like: needs '(' next */
    int j = *pi + 1;
    if (j >= n || in[j].k != TK_P || strcmp(in[j].s, "(") != 0) { tv_push(out, t); (*pi)++; return; }
    j++;
    int astart[9], aend[9], na = 0, dep = 0; astart[0] = j;
    while (j < n) {
        if (in[j].k == TK_P && strcmp(in[j].s, "(") == 0) dep++;
        else if (in[j].k == TK_P && strcmp(in[j].s, ")") == 0) { if (dep == 0) break; dep--; }
        else if (in[j].k == TK_P && strcmp(in[j].s, ",") == 0 && dep == 0) {
            if (na >= 8) { pp_err(p, t->line, "too many macro arguments", m->name); *pi = n; return; }
            aend[na] = j; na++; astart[na] = j + 1;
        }
        j++;
    }
    if (j >= n) { pp_err(p, t->line, "unterminated macro call", m->name); *pi = n; return; }
    aend[na] = j;
    if (!(na == 0 && astart[0] == j && m->nparams == 0)) na++;
    if (na != m->nparams) { pp_err(p, t->line, "wrong number of macro arguments", m->name); *pi = j + 1; return; }
    tokv tmp = { 0 };
    for (int q = 0; q < m->nbody; q++) {
        const tok *b = &m->body[q];
        int pi2 = -1;
        if (b->k == TK_ID) for (int r = 0; r < m->nparams; r++) if (strcmp(b->s, m->params[r]) == 0) pi2 = r;
        if (pi2 >= 0) {
            tokv argx = { 0 };
            pp_expand(p, in + astart[pi2], aend[pi2] - astart[pi2], &argx, depth + 1);
            for (int r = 0; r < argx.n; r++) tv_push(&tmp, &argx.v[r]);
            free(argx.v);
        } else { tok x = *b; x.line = t->line; tv_push(&tmp, &x); }
    }
    m->active = 1;
    pp_expand(p, tmp.v, tmp.n, out, depth + 1);
    m->active = 0;
    free(tmp.v);
    *pi = j + 1;
}

static void pp_expand(pp *p, const tok *in, int n, tokv *out, int depth) {
    int i = 0;
    while (i < n) pp_expand_one(p, in, n, &i, out, depth);
}

/* #if expression evaluator over expanded tokens */
typedef struct ppe { const tok *t; int n, i; int err; } ppe;
static long ppe_expr(ppe *e, int prec);
static int ppe_is(ppe *e, const char *s) { return e->i < e->n && e->t[e->i].k == TK_P && strcmp(e->t[e->i].s, s) == 0; }
static long ppe_unary(ppe *e) {
    if (e->i >= e->n) { e->err = 1; return 0; }
    const tok *t = &e->t[e->i];
    if (ppe_is(e, "(")) { e->i++; long v = ppe_expr(e, 0); if (!ppe_is(e, ")")) e->err = 1; else e->i++; return v; }
    if (ppe_is(e, "!")) { e->i++; return !ppe_unary(e); }
    if (ppe_is(e, "-")) { e->i++; return -ppe_unary(e); }
    if (ppe_is(e, "+")) { e->i++; return ppe_unary(e); }
    if (ppe_is(e, "~")) { e->i++; return ~ppe_unary(e); }
    if (t->k == TK_INT) { e->i++; return t->iv; }
    if (t->k == TK_ID) { e->i++; return 0; }
    e->err = 1; return 0;
}
static int ppe_binprec(const char *s) {
    static const struct { const char *s; int p; } T[] = { { "||", 1 }, { "&&", 2 }, { "|", 3 }, { "^", 4 }, { "&", 5 },
        { "==", 6 }, { "!=", 6 }, { "<", 7 }, { ">", 7 }, { "<=", 7 }, { ">=", 7 }, { "<<", 8 }, { ">>", 8 },
        { "+", 9 }, { "-", 9 }, { "*", 10 }, { "/", 10 }, { "%", 10 }, { NULL, 0 } };
    for (int i = 0; T[i].s; i++) if (strcmp(T[i].s, s) == 0) return T[i].p;
    return -1;
}
static long ppe_expr(ppe *e, int prec) {
    long l = ppe_unary(e);
    while (e->i < e->n && e->t[e->i].k == TK_P) {
        int bp = ppe_binprec(e->t[e->i].s);
        if (bp < 0 || bp <= prec) break;
        char op[4]; scopy(op, e->t[e->i].s, 4); e->i++;
        long r = ppe_expr(e, bp);
        if (!strcmp(op, "||")) l = l || r; else if (!strcmp(op, "&&")) l = l && r;
        else if (!strcmp(op, "|")) l |= r; else if (!strcmp(op, "^")) l ^= r; else if (!strcmp(op, "&")) l &= r;
        else if (!strcmp(op, "==")) l = l == r; else if (!strcmp(op, "!=")) l = l != r;
        else if (!strcmp(op, "<")) l = l < r; else if (!strcmp(op, ">")) l = l > r;
        else if (!strcmp(op, "<=")) l = l <= r; else if (!strcmp(op, ">=")) l = l >= r;
        else if (!strcmp(op, "<<")) l <<= r; else if (!strcmp(op, ">>")) l >>= r;
        else if (!strcmp(op, "+")) l += r; else if (!strcmp(op, "-")) l -= r; else if (!strcmp(op, "*")) l *= r;
        else if (!strcmp(op, "/")) { if (!r) { e->err = 1; return 0; } l /= r; }
        else if (!strcmp(op, "%")) { if (!r) { e->err = 1; return 0; } l %= r; }
    }
    return l;
}

static void pp_define(pp *p, const tok *t, int n, int line) {
    if (n < 1 || t[0].k != TK_ID) { pp_err(p, line, "bad #define", NULL); return; }
    if (!strncmp(t[0].s, "GL_", 3) || strstr(t[0].s, "__")) { pp_err(p, line, "reserved macro name", t[0].s); return; }
    macro *m = pp_find(p, t[0].s);
    if (!m) {
        if (p->nm == p->capm) {
            int nc = p->capm ? p->capm * 2 : 16;
            macro *nm = (macro *)realloc(p->m, sizeof(macro) * (size_t)nc);
            if (!nm) return;
            p->m = nm; p->capm = nc;
        }
        m = &p->m[p->nm++];
    } else free(m->body);
    memset(m, 0, sizeof *m);
    scopy(m->name, t[0].s, 64);
    int i = 1;
    /* function-like only if '(' immediately follows: approximated by the raw lexer
     * losing whitespace; GLSL sources in practice write NAME(args) for those. */
    if (i < n && t[i].k == TK_P && !strcmp(t[i].s, "(") && t[i].line == -1) { /* unreachable marker */ }
    if (i < n && t[i].k == TK_P && !strcmp(t[i].s, "(") && t[i].iv == 1) {
        m->fnlike = 1; i++;
        while (i < n && !(t[i].k == TK_P && !strcmp(t[i].s, ")"))) {
            if (t[i].k == TK_ID && m->nparams < 8) scopy(m->params[m->nparams++], t[i].s, 64);
            i++;
        }
        i++;
    }
    m->nbody = n - i;
    if (m->nbody > 0) {
        m->body = (tok *)malloc(sizeof(tok) * (size_t)m->nbody);
        if (m->body) memcpy(m->body, t + i, sizeof(tok) * (size_t)m->nbody);
    }
}

static void pp_builtin_macros(pp *p) {
    static const char *defs[] = { "GL_ES 1", "__VERSION__ 100", NULL };
    for (int i = 0; defs[i]; i++) {
        tokv tv = { 0 };
        lex_line(p, defs[i], (int)strlen(defs[i]), 0, &tv);
        /* bypass the reserved-name check for built-ins */
        if (p->nm == p->capm) {
            int nc = p->capm ? p->capm * 2 : 16;
            macro *nm = (macro *)realloc(p->m, sizeof(macro) * (size_t)nc);
            if (!nm) { free(tv.v); return; }
            p->m = nm; p->capm = nc;
        }
        macro *m = &p->m[p->nm++]; memset(m, 0, sizeof *m);
        scopy(m->name, tv.v[0].s, 64);
        m->nbody = tv.n - 1;
        m->body = (tok *)malloc(sizeof(tok) * (size_t)m->nbody);
        if (m->body) memcpy(m->body, tv.v + 1, sizeof(tok) * (size_t)m->nbody);
        free(tv.v);
    }
    if (p->stage == NGSL_FRAGMENT) {
        macro *m = NULL;
        if (p->nm == p->capm) {
            int nc = p->capm * 2;
            macro *nm = (macro *)realloc(p->m, sizeof(macro) * (size_t)nc);
            if (!nm) return;
            p->m = nm; p->capm = nc;
        }
        m = &p->m[p->nm++]; memset(m, 0, sizeof *m);
        scopy(m->name, "GL_FRAGMENT_PRECISION_HIGH", 64);
        m->nbody = 1; m->body = (tok *)calloc(1, sizeof(tok));
        if (m->body) { m->body[0].k = TK_INT; m->body[0].iv = 1; m->body[0].fv = 1; }
    }
}

/* Whole-source preprocess into p->out. */
static void preprocess(pp *p, const char *src) {
    /* 1. strip comments, join continuation lines, keep newlines */
    int L = (int)strlen(src);
    char *s = (char *)malloc((size_t)L + 2);
    if (!s) { p->errors++; return; }
    int o = 0;
    for (int i = 0; i < L; i++) {
        if (src[i] == '/' && i + 1 < L && src[i + 1] == '/') { while (i < L && src[i] != '\n') i++; if (i < L) s[o++] = '\n'; continue; }
        if (src[i] == '/' && i + 1 < L && src[i + 1] == '*') {
            i += 2; s[o++] = ' ';
            while (i + 1 < L && !(src[i] == '*' && src[i + 1] == '/')) { if (src[i] == '\n') s[o++] = '\n'; i++; }
            i++;
            continue;
        }
        if (src[i] == '\\' && i + 1 < L && src[i + 1] == '\n') { i++; continue; }
        s[o++] = src[i];
    }
    s[o] = 0;
    pp_builtin_macros(p);
    int cond_stack[64], cond_taken[64], depth = 0;  /* cond_stack: current branch active */
    int line = 1;
    int i = 0;
    int seen_directive = 0, seen_tokens = 0;   /* #version / #extension placement rules */
    while (i <= o) {
        int j = i; while (j < o && s[j] != '\n') j++;
        const char *ln = s + i; int len = j - i;
        int active = 1;
        for (int q = 0; q < depth; q++) if (!cond_stack[q]) active = 0;
        int k = 0; while (k < len && (ln[k] == ' ' || ln[k] == '\t' || ln[k] == '\r')) k++;
        if (k < len && ln[k] == '#') {
            tokv dt = { 0 };
            /* mark '(' directly after the macro name (no whitespace) for fn-like defines */
            lex_line(p, ln + k + 1, len - k - 1, line, &dt);
            if (dt.n >= 3 && dt.v[0].k == TK_ID && !strcmp(dt.v[0].s, "define")) {
                const char *nm = strstr(ln + k, dt.v[1].s);
                if (nm) { const char *after = nm + strlen(dt.v[1].s); if (*after == '(') dt.v[2].iv = 1; }
            }
            const char *d = dt.n > 0 && dt.v[0].k == TK_ID ? dt.v[0].s : "";
            if (dt.n == 0) { /* null directive */ }
            else if (!strcmp(d, "ifdef") || !strcmp(d, "ifndef")) {
                if (depth >= 63) { pp_err(p, line, "#if nesting too deep", NULL); }
                else {
                    int def = dt.n > 1 && pp_find(p, dt.v[1].s) != NULL;
                    int v = !strcmp(d, "ifdef") ? def : !def;
                    cond_stack[depth] = v; cond_taken[depth] = v; depth++;
                }
            } else if (!strcmp(d, "if") || !strcmp(d, "elif")) {
                long v = 0;
                if (active || !strcmp(d, "elif")) {
                    /* resolve defined() before expansion */
                    tokv r = { 0 };
                    for (int q = 1; q < dt.n; q++) {
                        if (dt.v[q].k == TK_ID && !strcmp(dt.v[q].s, "defined")) {
                            int paren = q + 1 < dt.n && dt.v[q + 1].k == TK_P && !strcmp(dt.v[q + 1].s, "(");
                            int ni = q + 1 + paren;
                            tok x = dt.v[q]; x.k = TK_INT;
                            x.iv = ni < dt.n && pp_find(p, dt.v[ni].s) != NULL;
                            tv_push(&r, &x);
                            q = ni + paren;
                            continue;
                        }
                        tv_push(&r, &dt.v[q]);
                    }
                    tokv ex = { 0 };
                    pp_expand(p, r.v, r.n, &ex, 0);
                    ppe e = { ex.v, ex.n, 0, 0 };
                    v = ppe_expr(&e, 0);
                    if (e.err || e.i != e.n) { if (active) pp_err(p, line, "bad #if expression", NULL); v = 0; }
                    free(r.v); free(ex.v);
                }
                if (!strcmp(d, "if")) {
                    if (depth >= 63) pp_err(p, line, "#if nesting too deep", NULL);
                    else { cond_stack[depth] = v != 0; cond_taken[depth] = v != 0; depth++; }
                } else {
                    if (depth == 0) pp_err(p, line, "#elif without #if", NULL);
                    else if (cond_taken[depth - 1]) cond_stack[depth - 1] = 0;
                    else { cond_stack[depth - 1] = v != 0; cond_taken[depth - 1] = v != 0; }
                }
            } else if (!strcmp(d, "else")) {
                if (depth == 0) pp_err(p, line, "#else without #if", NULL);
                else { cond_stack[depth - 1] = !cond_taken[depth - 1]; cond_taken[depth - 1] = 1; }
            } else if (!strcmp(d, "endif")) {
                if (depth == 0) pp_err(p, line, "#endif without #if", NULL); else depth--;
            } else if (!active) {
                /* skipped */
            } else if (!strcmp(d, "define")) pp_define(p, dt.v + 1, dt.n - 1, line);
            else if (!strcmp(d, "undef")) {
                macro *m = dt.n > 1 ? pp_find(p, dt.v[1].s) : NULL;
                if (m) { free(m->body); *m = p->m[--p->nm]; }
            } else if (!strcmp(d, "error")) pp_err(p, line, "#error", NULL);
            else if (!strcmp(d, "pragma") || !strcmp(d, "line")) { /* accepted, ignored */ }
            else if (!strcmp(d, "version")) {
                if (seen_directive || seen_tokens) pp_err(p, line, "#version must occur before any other statement in the program", NULL);
                else if (dt.n < 2 || dt.v[1].iv != 100) pp_err(p, line, "unsupported #version", NULL);
            } else if (!strcmp(d, "extension")) {
                if (seen_tokens) pp_err(p, line, "#extension must always be before any non-preprocessor tokens", NULL);
                const char *ext = dt.n > 1 ? dt.v[1].s : "";
                const char *beh = dt.n > 3 ? dt.v[3].s : "";
                /* Only GL_EXT_separate_shader_objects' layout(location) qualifier is
                 * implemented. "require" of anything else fails; enable/warn only warn. */
                if (!strcmp(ext, "GL_EXT_separate_shader_objects")) { /* supported subset */ }
                else if (!strcmp(beh, "require")) pp_err(p, line, "extension not supported", ext);
                else pp_warn(p, line, "extension not supported", ext);
            } else pp_err(p, line, "unknown directive", d);
            if (dt.n) seen_directive = 1;
            free(dt.v);
        } else if (active && len > 0) {
            tokv raw = { 0 };
            if (lex_line(p, ln, len, line, &raw)) pp_expand(p, raw.v, raw.n, &p->out, 0);
            if (raw.n) seen_tokens = 1;
            free(raw.v);
        }
        line++;
        i = j + 1;
    }
    if (depth) pp_err(p, line, "unterminated #if", NULL);
    tok e; memset(&e, 0, sizeof e); e.k = TK_EOF; e.line = line; tv_push(&p->out, &e);
    free(s);
}

/* ---------------------------------------------------------------- types */

enum { B_VOID, B_FLOAT, B_INT, B_BOOL, B_S2D, B_SCUBE };
typedef struct ty { uint8_t b, r, c; uint16_t arr; } ty;   /* r = vector size / matrix rows, c = matrix cols */

static ty mkty(int b, int r, int c) { ty t; t.b = (uint8_t)b; t.r = (uint8_t)r; t.c = (uint8_t)c; t.arr = 0; return t; }
static int esz(ty t) { return t.b == B_VOID ? 0 : t.r * t.c; }
static int tsz(ty t) { return esz(t) * (t.arr ? t.arr : 1); }
static int is_scalar(ty t) { return !t.arr && t.r == 1 && t.c == 1 && t.b != B_VOID; }
static int is_vec(ty t) { return !t.arr && t.c == 1 && t.r > 1; }
static int is_mat(ty t) { return !t.arr && t.c > 1; }
static int ty_eq(ty a, ty b) { return a.b == b.b && a.r == b.r && a.c == b.c && a.arr == b.arr; }
static int is_sampler(ty t) { return t.b == B_S2D || t.b == B_SCUBE; }

static uint32_t gltype_of(ty t) {
    if (t.b == B_S2D) return 0x8B5E; if (t.b == B_SCUBE) return 0x8B60;
    if (t.c == 2) return 0x8B5A; if (t.c == 3) return 0x8B5B; if (t.c == 4) return 0x8B5C;
    if (t.b == B_FLOAT) { static const uint32_t f[] = { 0, 0x1406, 0x8B50, 0x8B51, 0x8B52 }; return f[t.r]; }
    if (t.b == B_INT) { static const uint32_t f[] = { 0, 0x1404, 0x8B53, 0x8B54, 0x8B55 }; return f[t.r]; }
    if (t.b == B_BOOL) { static const uint32_t f[] = { 0, 0x8B56, 0x8B57, 0x8B58, 0x8B59 }; return f[t.r]; }
    return 0;
}
int ngsl_gltype_size(uint32_t g) {
    switch (g) {
    case 0x1406: case 0x1404: case 0x8B56: case 0x8B5E: case 0x8B60: return 1;
    case 0x8B50: case 0x8B53: case 0x8B57: return 2;
    case 0x8B51: case 0x8B54: case 0x8B58: return 3;
    case 0x8B52: case 0x8B55: case 0x8B59: case 0x8B5A: return 4;
    case 0x8B5B: return 9;
    case 0x8B5C: return 16;
    }
    return 0;
}

static int type_keyword(const char *s, ty *t) {
    static const struct { const char *n; int b, r, c; } T[] = {
        { "void", B_VOID, 0, 0 }, { "float", B_FLOAT, 1, 1 }, { "int", B_INT, 1, 1 }, { "bool", B_BOOL, 1, 1 },
        { "vec2", B_FLOAT, 2, 1 }, { "vec3", B_FLOAT, 3, 1 }, { "vec4", B_FLOAT, 4, 1 },
        { "ivec2", B_INT, 2, 1 }, { "ivec3", B_INT, 3, 1 }, { "ivec4", B_INT, 4, 1 },
        { "bvec2", B_BOOL, 2, 1 }, { "bvec3", B_BOOL, 3, 1 }, { "bvec4", B_BOOL, 4, 1 },
        { "mat2", B_FLOAT, 2, 2 }, { "mat3", B_FLOAT, 3, 3 }, { "mat4", B_FLOAT, 4, 4 },
        { "sampler2D", B_S2D, 1, 1 }, { "samplerCube", B_SCUBE, 1, 1 }, { NULL, 0, 0, 0 } };
    for (int i = 0; T[i].n; i++) if (!strcmp(T[i].n, s)) { *t = mkty(T[i].b, T[i].r, T[i].c); return 1; }
    return 0;
}

/* ----------------------------------------------------------------- ops */

enum {
    OP_END, OP_MOV, OP_SWZ, OP_JMP, OP_JZ, OP_JNZ, OP_CALL, OP_RET, OP_DISCARD,
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_DIVI, OP_MIN, OP_MAX, OP_POW, OP_ATAN2, OP_STEP, OP_MOD,
    OP_LT, OP_LE, OP_GT, OP_GE, OP_EQ, OP_NE, OP_AND, OP_OR, OP_XOR,
    OP_NEG, OP_NOT, OP_ABS, OP_SIGN, OP_FLOOR, OP_CEIL, OP_FRACT, OP_SQRT, OP_ISQRT, OP_EXP, OP_LOG,
    OP_EXP2, OP_LOG2, OP_SIN, OP_COS, OP_TAN, OP_ASIN, OP_ACOS, OP_ATAN, OP_RAD, OP_DEG, OP_TOINT, OP_TOBOOL,
    OP_CLAMP, OP_MIX, OP_SSTEP,
    OP_DOT, OP_LEN, OP_DIST, OP_NORM, OP_CROSS, OP_REFLECT, OP_REFRACT, OP_FACEFWD,
    OP_ALLEQ, OP_ANY, OP_ALL,
    OP_MATVEC, OP_VECMAT, OP_MATMAT,
    OP_LDX, OP_STX,
    OP_TEX2D, OP_TEXCUBE
};

/* ------------------------------------------------------------- compiler */

typedef struct val {
    ty t;
    int k;               /* K_REG, K_MAP, K_DYN */
    int off;
    uint16_t comp[4];
    int base, idx, len;  /* K_DYN: element = base + clamp(R[idx])*esz(t) */
    int lv, ro;          /* is an lvalue / is read-only */
    int isc;             /* compile-time constant: cv valid */
    float cv[16];
    int sym;             /* symbol index for 'used' tracking, -1 */
} val;
enum { K_REG, K_MAP, K_DYN };

enum { ST_LOCAL, ST_GLOBAL, ST_UNIFORM, ST_ATTR, ST_VARY, ST_CONST, ST_BUILTIN };
typedef struct sym {
    char name[64];
    ty t;
    int off;
    int storage;
    int ro;
    int isc; float cv[16];
    int scope;
    int iface;   /* index into the shader's interface list, -1 */
} sym;

typedef struct fnc {
    char name[64];
    ty ret;
    int np;
    ty pt[8];
    int pq[8];    /* 0 in, 1 out, 2 inout */
    int poff[8];
    int retoff;
    int entry;    /* -1 until defined */
    int *patch; int npatch, cappatch;
} fnc;

typedef struct cc {
    pp P;
    sbuf log;
    tok *t; int nt, i;
    int errors;
    int stage;
    ngsl_shader *sh;
    ngsl_ins *code; int ncode, capcode;
    ngsl_ins *gcode; int ngcode, capgcode;   /* global initializer code */
    int in_global_init;
    float *regs; int nregs_cap;  /* constant template */
    int rp, rmax, floor;
    sym *syms; int nsyms, capsyms;
    int scope;
    fnc *fns; int nfns, capfns;
    fnc *curfn;
    int curfn_ret_patch[64], ncurfn_ret_patch;
    int loop_break[32][64], nloop_break[32], loop_cont[32][64], nloop_cont[32], loopdepth;
    int const_base;
    float kv[1024]; int nk;
    int pending_loc;
} cc;

static void err(cc *c, const char *msg, const char *arg) {
    int line = c->i < c->nt ? c->t[c->i].line : 0;
    sb_puts(&c->log, "ERROR: 0:"); sb_puti(&c->log, line); sb_puts(&c->log, ": ");
    sb_puts(&c->log, msg);
    if (arg) { sb_puts(&c->log, " '"); sb_puts(&c->log, arg); sb_puts(&c->log, "'"); }
    sb_puts(&c->log, "\n");
    c->errors++;
}

/* ---- emission */
static ngsl_ins *emit_raw(cc *c) {
    ngsl_ins **code = c->in_global_init ? &c->gcode : &c->code;
    int *n = c->in_global_init ? &c->ngcode : &c->ncode;
    int *cap = c->in_global_init ? &c->capgcode : &c->capcode;
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 256;
        ngsl_ins *np = (ngsl_ins *)realloc(*code, sizeof(ngsl_ins) * (size_t)nc);
        if (!np) { c->errors++; static ngsl_ins dummy; return &dummy; }
        *code = np; *cap = nc;
    }
    ngsl_ins *I = &(*code)[(*n)++];
    memset(I, 0, sizeof *I);
    return I;
}
static int here(cc *c) { return c->in_global_init ? c->ngcode : c->ncode; }
static ngsl_ins *at(cc *c, int pc) { return c->in_global_init ? &c->gcode[pc] : &c->code[pc]; }
static void emit(cc *c, int op, int n, int fa, int d, int a, int b, int cc_) {
    ngsl_ins *I = emit_raw(c);
    I->op = (uint8_t)op; I->n = (uint8_t)n; I->fa = (uint8_t)fa;
    I->d = (uint16_t)d; I->a = (uint16_t)a; I->b = (uint16_t)b; I->c = (uint16_t)cc_;
}

static int ralloc(cc *c, int n) {
    int r = c->rp;
    c->rp += n;
    if (c->rp > c->rmax) c->rmax = c->rp;
    if (c->rp > 60000) { err(c, "register file overflow", NULL); c->rp = 0; }
    if (c->rmax > c->nregs_cap) {
        int nc = c->nregs_cap ? c->nregs_cap : 1024;
        while (nc < c->rmax) nc *= 2;
        float *np = (float *)realloc(c->regs, sizeof(float) * (size_t)nc);
        if (!np) { c->errors++; return r; }
        memset(np + c->nregs_cap, 0, sizeof(float) * (size_t)(nc - c->nregs_cap));
        c->regs = np; c->nregs_cap = nc;
    }
    return r;
}

static val vreg(ty t, int off) { val v; memset(&v, 0, sizeof v); v.t = t; v.k = K_REG; v.off = off; v.sym = -1; return v; }

/* Constants live in a dedicated, deduplicated region [0, nk) of the register
 * file, sized by a pre-scan of the token stream, so no temporary can ever reuse
 * (and overwrite) a constant register. Only scalar constants exist. */
static val vconst(cc *c, ty t, const float *vals) {
    int r = -1;
    if (tsz(t) == 1)
        for (int i = 0; i < c->nk; i++) if (memcmp(&c->kv[i], vals, sizeof(float)) == 0) { r = i; break; }
    if (r < 0) { err(c, "internal: constant not in the constant table", NULL); return vreg(t, 0); }
    val v = vreg(t, r);
    v.isc = 1;
    v.cv[0] = vals[0];
    return v;
}
static val cfloat(cc *c, float f) { return vconst(c, mkty(B_FLOAT, 1, 1), &f); }

static val to_reg(cc *c, val v) {
    if (v.k == K_REG) return v;
    int n = esz(v.t);
    int r = ralloc(c, n);
    if (v.k == K_MAP) {
        int sel = 0, contiguous = 1;
        for (int i = 0; i < n; i++) if (v.comp[i] != v.comp[0] + i) contiguous = 0;
        if (contiguous) emit(c, OP_MOV, n, 1, r, v.comp[0], 0, 0);
        else {
            int lo = v.comp[0];
            for (int i = 0; i < n; i++) if (v.comp[i] < lo) lo = v.comp[i];
            int ok = 1;
            for (int i = 0; i < n; i++) { int d = v.comp[i] - lo; if (d > 15) ok = 0; sel |= (d & 15) << (4 * i); }
            if (ok) emit(c, OP_SWZ, n, 0, r, lo, 0, sel);
            else for (int i = 0; i < n; i++) emit(c, OP_MOV, 1, 1, r + i, v.comp[i], 0, 0);
        }
    } else {
        emit(c, OP_LDX, n, 0, r, v.base, v.idx, v.len);
    }
    val o = vreg(v.t, r);
    o.isc = v.isc; memcpy(o.cv, v.cv, sizeof o.cv);
    return o;
}

static void store(cc *c, val dst, val src) {
    int n = tsz(dst.t);
    if (dst.k == K_REG) {
        if (src.k == K_REG) { if (src.off != dst.off) emit(c, OP_MOV, n, 1, dst.off, src.off, 0, 0); return; }
        src = to_reg(c, src);
        emit(c, OP_MOV, n, 1, dst.off, src.off, 0, 0);
    } else if (dst.k == K_MAP) {
        src = to_reg(c, src);
        for (int i = 0; i < n; i++) emit(c, OP_MOV, 1, 1, dst.comp[i], src.off + i, 0, 0);
    } else {
        src = to_reg(c, src);
        emit(c, OP_STX, n, 0, src.off, dst.base, dst.idx, dst.len);
    }
}

/* ---- tokens */
static tok *cur(cc *c) { return &c->t[c->i]; }
static int isp(cc *c, const char *s) { return cur(c)->k == TK_P && !strcmp(cur(c)->s, s); }
static int isid(cc *c, const char *s) { return cur(c)->k == TK_ID && !strcmp(cur(c)->s, s); }
static int accept(cc *c, const char *s) { if (isp(c, s)) { c->i++; return 1; } return 0; }
static int expect(cc *c, const char *s) {
    if (accept(c, s)) return 1;
    err(c, "syntax error: expected", s);
    return 0;
}

/* ---- symbols */
static int sym_find(cc *c, const char *n) {
    for (int i = c->nsyms - 1; i >= 0; i--) if (!strcmp(c->syms[i].name, n)) return i;
    return -1;
}
static int sym_add(cc *c, const char *n, ty t, int off, int storage) {
    for (int i = c->nsyms - 1; i >= 0 && c->syms[i].scope == c->scope; i--)
        if (!strcmp(c->syms[i].name, n)) { err(c, "redefinition", n); break; }
    if (c->nsyms == c->capsyms) {
        int nc = c->capsyms ? c->capsyms * 2 : 64;
        sym *np = (sym *)realloc(c->syms, sizeof(sym) * (size_t)nc);
        if (!np) { c->errors++; return 0; }
        c->syms = np; c->capsyms = nc;
    }
    sym *s = &c->syms[c->nsyms];
    memset(s, 0, sizeof *s);
    scopy(s->name, n, 64);
    s->t = t; s->off = off; s->storage = storage; s->scope = c->scope; s->iface = -1;
    s->ro = storage == ST_UNIFORM || storage == ST_ATTR || storage == ST_CONST ||
            (storage == ST_VARY && c->stage == NGSL_FRAGMENT);
    return c->nsyms++;
}
static void scope_push(cc *c) { c->scope++; }
static void scope_pop(cc *c) {
    while (c->nsyms > 0 && c->syms[c->nsyms - 1].scope == c->scope) c->nsyms--;
    c->scope--;
}

static fnc *fn_find(cc *c, const char *n, const ty *pt, int np) {
    for (int i = 0; i < c->nfns; i++) {
        fnc *f = &c->fns[i];
        if (strcmp(f->name, n) || f->np != np) continue;
        int ok = 1;
        for (int k = 0; k < np; k++) if (!ty_eq(f->pt[k], pt[k])) ok = 0;
        if (ok) return f;
    }
    return NULL;
}
static int fn_name_exists(cc *c, const char *n) {
    for (int i = 0; i < c->nfns; i++) if (!strcmp(c->fns[i].name, n)) return 1;
    return 0;
}

/* ---- expression parsing */
static val expr(cc *c);
static val assign_expr(cc *c);
static val cond_expr(cc *c);

static val bad(void) { val v; memset(&v, 0, sizeof v); v.t = mkty(B_FLOAT, 1, 1); v.sym = -1; return v; }

static void mark_used(cc *c, int si) {
    if (si < 0) return;
    sym *s = &c->syms[si];
    if (s->iface < 0) return;
    if (s->storage == ST_UNIFORM) c->sh->uniforms[s->iface].used = 1;
    else if (s->storage == ST_ATTR) c->sh->attribs[s->iface].used = 1;
    else if (s->storage == ST_VARY) c->sh->varyings[s->iface].used = 1;
}

/* Elementwise op with broadcasting. Result type given. */
static val elementwise(cc *c, int op, ty rt, val *args, int nargs) {
    int n = tsz(rt);
    int regs[3] = { 0, 0, 0 }, mask = 0;
    for (int i = 0; i < nargs; i++) {
        val a = to_reg(c, args[i]);
        regs[i] = a.off;
        if (tsz(a.t) == n && n > 1) mask |= 1 << i;
        else if (tsz(a.t) != 1 && tsz(a.t) != n) { err(c, "operand size mismatch", NULL); return bad(); }
    }
    if (n == 1) mask = 7;
    int r = ralloc(c, n);
    emit(c, op, n, mask, r, regs[0], regs[1], regs[2]);
    val v = vreg(rt, r);
    /* fold constants for scalar int/float arithmetic so array sizes and const
     * expressions work */
    int allc = 1;
    for (int i = 0; i < nargs; i++) if (!args[i].isc) allc = 0;
    if (allc && n <= 16) {
        v.isc = 1;
        for (int k = 0; k < n; k++) {
            float x = args[0].cv[(mask & 1) ? k : 0], y = nargs > 1 ? args[1].cv[(mask & 2) ? k : 0] : 0;
            float z;
            switch (op) {
            case OP_ADD: z = x + y; break; case OP_SUB: z = x - y; break; case OP_MUL: z = x * y; break;
            case OP_DIV: z = y != 0 ? x / y : 0; break; case OP_DIVI: z = y != 0 ? (float)(int)(x / y) : 0; break;
            case OP_NEG: z = -x; break;
            default: v.isc = 0; z = 0;
            }
            v.cv[k] = z;
        }
    }
    return v;
}

static int base_ok_arith(ty t) { return t.b == B_FLOAT || t.b == B_INT; }

static val binary_arith(cc *c, int op, val a, val b) {
    if (a.t.arr || b.t.arr || !base_ok_arith(a.t) || !base_ok_arith(b.t)) { err(c, "wrong operand types for arithmetic", NULL); return bad(); }
    if (a.t.b != b.t.b) { err(c, "wrong operand types: no implicit conversion between int and float", NULL); return bad(); }
    if (op == OP_MUL && (is_mat(a.t) || is_mat(b.t)) && !is_scalar(a.t) && !is_scalar(b.t)) {
        val ra = to_reg(c, a), rb = to_reg(c, b);
        if (is_mat(a.t) && is_vec(b.t)) {
            if (a.t.c != b.t.r) { err(c, "matrix * vector size mismatch", NULL); return bad(); }
            int r = ralloc(c, a.t.r);
            emit(c, OP_MATVEC, a.t.r, a.t.c, r, ra.off, rb.off, 0);
            return vreg(mkty(B_FLOAT, a.t.r, 1), r);
        }
        if (is_vec(a.t) && is_mat(b.t)) {
            if (a.t.r != b.t.r) { err(c, "vector * matrix size mismatch", NULL); return bad(); }
            int r = ralloc(c, b.t.c);
            emit(c, OP_VECMAT, b.t.c, b.t.r, r, ra.off, rb.off, 0);
            return vreg(mkty(B_FLOAT, b.t.c, 1), r);
        }
        if (is_mat(a.t) && is_mat(b.t)) {
            if (a.t.c != b.t.r) { err(c, "matrix * matrix size mismatch", NULL); return bad(); }
            int r = ralloc(c, a.t.r * b.t.c);
            ngsl_ins *I;
            emit(c, OP_MATMAT, a.t.r, a.t.c, r, ra.off, rb.off, 0);
            I = at(c, here(c) - 1); I->fb = (uint8_t)b.t.c;
            return vreg(mkty(B_FLOAT, a.t.r, b.t.c), r);
        }
    }
    ty rt;
    if (is_scalar(a.t)) rt = b.t;
    else if (is_scalar(b.t)) rt = a.t;
    else if (ty_eq(a.t, b.t)) rt = a.t;
    else { err(c, "wrong operand types: size mismatch", NULL); return bad(); }
    if (op == OP_DIV && rt.b == B_INT) op = OP_DIVI;
    val args[2] = { a, b };
    return elementwise(c, op, rt, args, 2);
}

/* swizzle */
static val swizzle(cc *c, val v, const char *s) {
    if (!(is_vec(v.t) || is_scalar(v.t)) || v.t.b == B_S2D || v.t.b == B_SCUBE) { err(c, "illegal field selection", s); return bad(); }
    int n = (int)strlen(s);
    if (n < 1 || n > 4) { err(c, "illegal swizzle", s); return bad(); }
    int idx[4], set = -1;
    static const char *sets[3] = { "xyzw", "rgba", "stpq" };
    for (int i = 0; i < n; i++) {
        int found = -1;
        for (int q = 0; q < 3; q++) { const char *p = strchr(sets[q], s[i]); if (p && *p) { if (set < 0) set = q; if (set == q) found = (int)(p - sets[q]); } }
        if (found < 0 || found >= v.t.r) { err(c, "illegal vector field selection", s); return bad(); }
        idx[i] = found;
    }
    int repeats = 0;
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (idx[i] == idx[j]) repeats = 1;
    if (v.k == K_DYN) v = to_reg(c, v);
    val o; memset(&o, 0, sizeof o);
    o.t = mkty(v.t.b, n, 1); o.k = K_MAP; o.sym = v.sym;
    for (int i = 0; i < n; i++) o.comp[i] = (uint16_t)(v.k == K_REG ? v.off + idx[i] : v.comp[idx[i]]);
    o.lv = v.lv && !repeats; o.ro = v.ro;
    if (v.isc) { o.isc = 1; for (int i = 0; i < n; i++) o.cv[i] = v.cv[idx[i]]; }
    if (n == 1) { /* scalar: make K_REG pointing at the component */
        val r = vreg(o.t, o.comp[0]); r.lv = o.lv; r.ro = o.ro; r.isc = o.isc; r.cv[0] = o.cv[0]; r.sym = o.sym; return r;
    }
    return o;
}

static val index_val(cc *c, val v, val ix) {
    if (ix.t.b != B_INT || !is_scalar(ix.t)) { err(c, "index must be an integer scalar", NULL); return bad(); }
    ty et; int len;
    if (v.t.arr) { et = v.t; et.arr = 0; len = v.t.arr; }
    else if (is_mat(v.t)) { et = mkty(B_FLOAT, v.t.r, 1); len = v.t.c; }
    else if (is_vec(v.t)) { et = mkty(v.t.b, 1, 1); len = v.t.r; }
    else { err(c, "subscripted value is not an array, vector or matrix", NULL); return bad(); }
    int es = esz(et);
    if (ix.isc) {
        int k = (int)ix.cv[0];
        if (k < 0 || k >= len) { err(c, "index out of range", NULL); return bad(); }
        if (v.k == K_REG) {
            val o = vreg(et, v.off + k * es); o.lv = v.lv; o.ro = v.ro; o.sym = v.sym;
            if (v.isc) { o.isc = 1; for (int q = 0; q < es && k * es + q < 16; q++) o.cv[q] = v.cv[k * es + q]; }
            return o;
        }
        if (v.k == K_MAP) { val o = vreg(et, v.comp[k]); o.lv = v.lv; o.ro = v.ro; o.sym = v.sym; return o; }
        v = to_reg(c, v);
        val o = vreg(et, v.off + k * es); o.ro = 1; return o;
    }
    if (v.k != K_REG) v = to_reg(c, v);
    val ir = to_reg(c, ix);
    val o; memset(&o, 0, sizeof o);
    o.t = et; o.k = K_DYN; o.base = v.off; o.idx = ir.off; o.len = len; o.lv = v.lv; o.ro = v.ro; o.sym = v.sym;
    return o;
}

/* constructors */
static val construct(cc *c, ty t, val *args, int na) {
    if (na < 1) { err(c, "constructor needs arguments", NULL); return bad(); }
    int n = tsz(t);
    int r = ralloc(c, n);
    val out = vreg(t, r);
    int allc = 1;
    for (int i = 0; i < na; i++) if (!args[i].isc) allc = 0;
    float cvals[16]; int cn = 0;
    #define CONVERT(src, dst) do { \
        if (t.b == B_INT && (args_b) == B_FLOAT) emit(c, OP_TOINT, 1, 7, (dst), (src), 0, 0); \
        else if (t.b == B_BOOL && (args_b) != B_BOOL) emit(c, OP_TOBOOL, 1, 7, (dst), (src), 0, 0); \
        else emit(c, OP_MOV, 1, 1, (dst), (src), 0, 0); } while (0)
    if (na == 1 && is_scalar(args[0].t) && (is_vec(t) || is_mat(t) || is_scalar(t))) {
        val a = to_reg(c, args[0]); int args_b = a.t.b;
        if (is_mat(t)) {
            val z = cfloat(c, 0);
            emit(c, OP_MOV, n, 0, r, z.off, 0, 0);
            for (int k = 0; k < t.c && k < t.r; k++) emit(c, OP_MOV, 1, 1, r + k * t.r + k, a.off, 0, 0);
            if (allc) for (int q = 0; q < n; q++) cvals[q] = (q % (t.r + 1) == 0) ? args[0].cv[0] : 0;
        } else {
            for (int k = 0; k < n; k++) CONVERT(a.off, r + k);
            if (allc) for (int q = 0; q < n; q++) cvals[q] = args[0].cv[0];
        }
        cn = n;
    } else if (na == 1 && is_mat(t) && is_mat(args[0].t)) {
        val a = to_reg(c, args[0]);
        val z = cfloat(c, 0), o = cfloat(c, 1);
        for (int col = 0; col < t.c; col++)
            for (int row = 0; row < t.r; row++) {
                int dst = r + col * t.r + row;
                if (col < a.t.c && row < a.t.r) emit(c, OP_MOV, 1, 1, dst, a.off + col * a.t.r + row, 0, 0);
                else emit(c, OP_MOV, 1, 1, dst, (col == row ? o : z).off, 0, 0);
            }
        allc = 0;
    } else {
        int k = 0;
        for (int i = 0; i < na; i++) {
            if (args[i].t.arr || is_sampler(args[i].t)) { err(c, "bad constructor argument", NULL); return bad(); }
            if (is_mat(args[i].t) && is_mat(t)) { err(c, "matrix constructed from matrix plus other args", NULL); return bad(); }
            if (k >= n) { err(c, "too many arguments to constructor", NULL); return bad(); }
            val a = to_reg(c, args[i]); int args_b = a.t.b;
            int an = tsz(a.t);
            for (int q = 0; q < an && k < n; q++, k++) {
                CONVERT(a.off + q, r + k);
                if (allc) cvals[k] = args[i].cv[q];
            }
        }
        if (k < n) { err(c, "not enough data provided for construction", NULL); return bad(); }
        cn = n;
    }
    #undef CONVERT
    if (allc && cn == n && n <= 16) {
        out.isc = 1;
        for (int q = 0; q < n; q++) {
            float x = cvals[q];
            if (t.b == B_INT) x = (float)(int)x; else if (t.b == B_BOOL) x = x != 0;
            out.cv[q] = x;
        }
    }
    return out;
}

/* builtins */
typedef struct bdesc { const char *name; int kind; int op; int nargs; } bdesc;
enum { BK_GEN, BK_DOT, BK_LEN, BK_DIST, BK_NORM, BK_CROSS, BK_REFLECT, BK_REFRACT, BK_FACEFWD,
       BK_MCOMP, BK_VCMP, BK_ANYALL, BK_NOT, BK_TEX2D, BK_TEX2DPROJ, BK_TEXCUBE, BK_DERIV };
static const bdesc BUILTINS[] = {
    { "radians", BK_GEN, OP_RAD, 1 }, { "degrees", BK_GEN, OP_DEG, 1 }, { "sin", BK_GEN, OP_SIN, 1 },
    { "cos", BK_GEN, OP_COS, 1 }, { "tan", BK_GEN, OP_TAN, 1 }, { "asin", BK_GEN, OP_ASIN, 1 },
    { "acos", BK_GEN, OP_ACOS, 1 }, { "atan", BK_GEN, OP_ATAN, 1 }, { "atan", BK_GEN, OP_ATAN2, 2 },
    { "pow", BK_GEN, OP_POW, 2 }, { "exp", BK_GEN, OP_EXP, 1 }, { "log", BK_GEN, OP_LOG, 1 },
    { "exp2", BK_GEN, OP_EXP2, 1 }, { "log2", BK_GEN, OP_LOG2, 1 }, { "sqrt", BK_GEN, OP_SQRT, 1 },
    { "inversesqrt", BK_GEN, OP_ISQRT, 1 }, { "abs", BK_GEN, OP_ABS, 1 }, { "sign", BK_GEN, OP_SIGN, 1 },
    { "floor", BK_GEN, OP_FLOOR, 1 }, { "ceil", BK_GEN, OP_CEIL, 1 }, { "fract", BK_GEN, OP_FRACT, 1 },
    { "mod", BK_GEN, OP_MOD, 2 }, { "min", BK_GEN, OP_MIN, 2 }, { "max", BK_GEN, OP_MAX, 2 },
    { "clamp", BK_GEN, OP_CLAMP, 3 }, { "mix", BK_GEN, OP_MIX, 3 }, { "step", BK_GEN, OP_STEP, 2 },
    { "smoothstep", BK_GEN, OP_SSTEP, 3 },
    { "length", BK_LEN, 0, 1 }, { "distance", BK_DIST, 0, 2 }, { "dot", BK_DOT, 0, 2 },
    { "cross", BK_CROSS, 0, 2 }, { "normalize", BK_NORM, 0, 1 }, { "faceforward", BK_FACEFWD, 0, 3 },
    { "reflect", BK_REFLECT, 0, 2 }, { "refract", BK_REFRACT, 0, 3 }, { "matrixCompMult", BK_MCOMP, 0, 2 },
    { "lessThan", BK_VCMP, OP_LT, 2 }, { "lessThanEqual", BK_VCMP, OP_LE, 2 },
    { "greaterThan", BK_VCMP, OP_GT, 2 }, { "greaterThanEqual", BK_VCMP, OP_GE, 2 },
    { "equal", BK_VCMP, OP_EQ, 2 }, { "notEqual", BK_VCMP, OP_NE, 2 },
    { "any", BK_ANYALL, OP_ANY, 1 }, { "all", BK_ANYALL, OP_ALL, 1 }, { "not", BK_NOT, 0, 1 },
    { "texture2D", BK_TEX2D, 0, -1 }, { "texture2DProj", BK_TEX2DPROJ, 0, -1 },
    { "texture2DLod", BK_TEX2D, 1, 3 }, { "texture2DProjLod", BK_TEX2DPROJ, 1, 3 },
    { "textureCube", BK_TEXCUBE, 0, -1 }, { "textureCubeLod", BK_TEXCUBE, 1, 3 },
    { "dFdx", BK_DERIV, 0, 1 }, { "dFdy", BK_DERIV, 0, 1 }, { "fwidth", BK_DERIV, 0, 1 },
    { NULL, 0, 0, 0 } };

static int is_builtin_name(const char *n) {
    for (int i = 0; BUILTINS[i].name; i++) if (!strcmp(BUILTINS[i].name, n)) return 1;
    return 0;
}

static val call_builtin(cc *c, const char *name, val *a, int na) {
    const bdesc *d = NULL;
    for (int i = 0; BUILTINS[i].name; i++)
        if (!strcmp(BUILTINS[i].name, name) && (BUILTINS[i].nargs == na || BUILTINS[i].nargs < 0)) { d = &BUILTINS[i]; break; }
    if (!d) { err(c, "no matching overloaded function found", name); return bad(); }
    ty F = mkty(B_FLOAT, 1, 1);
    switch (d->kind) {
    case BK_GEN: {
        ty rt = F;
        for (int i = 0; i < na; i++) {
            if (a[i].t.b != B_FLOAT || a[i].t.arr || is_mat(a[i].t)) { err(c, "no matching overloaded function found", name); return bad(); }
            if (!is_scalar(a[i].t)) {
                if (!is_scalar(rt) && !ty_eq(rt, a[i].t)) { err(c, "no matching overloaded function found", name); return bad(); }
                rt = a[i].t;
            }
        }
        /* first argument of step/smoothstep may be scalar edge; others must match
         * the genType or be a scalar where the spec allows (min/max/clamp/mix/mod) */
        return elementwise(c, d->op, rt, a, na);
    }
    case BK_DOT: case BK_DIST: case BK_LEN: case BK_NORM: {
        for (int i = 0; i < na; i++) if (a[i].t.b != B_FLOAT || is_mat(a[i].t) || a[i].t.arr) { err(c, "no matching overloaded function found", name); return bad(); }
        if (na == 2 && !ty_eq(a[0].t, a[1].t)) { err(c, "no matching overloaded function found", name); return bad(); }
        val x = to_reg(c, a[0]), y = na > 1 ? to_reg(c, a[1]) : x;
        int n = tsz(x.t);
        if (d->kind == BK_NORM) { int r = ralloc(c, n); emit(c, OP_NORM, n, 0, r, x.off, 0, 0); return vreg(x.t, r); }
        int r = ralloc(c, 1);
        emit(c, d->kind == BK_DOT ? OP_DOT : d->kind == BK_LEN ? OP_LEN : OP_DIST, n, 0, r, x.off, y.off, 0);
        return vreg(F, r);
    }
    case BK_CROSS: {
        ty v3 = mkty(B_FLOAT, 3, 1);
        if (!ty_eq(a[0].t, v3) || !ty_eq(a[1].t, v3)) { err(c, "no matching overloaded function found", name); return bad(); }
        val x = to_reg(c, a[0]), y = to_reg(c, a[1]);
        int r = ralloc(c, 3); emit(c, OP_CROSS, 3, 0, r, x.off, y.off, 0); return vreg(v3, r);
    }
    case BK_REFLECT: case BK_FACEFWD: case BK_REFRACT: {
        for (int i = 0; i < na; i++) if (a[i].t.b != B_FLOAT || is_mat(a[i].t)) { err(c, "no matching overloaded function found", name); return bad(); }
        if (!ty_eq(a[0].t, a[1].t) || (d->kind == BK_FACEFWD && !ty_eq(a[0].t, a[2].t)) ||
            (d->kind == BK_REFRACT && !is_scalar(a[2].t))) { err(c, "no matching overloaded function found", name); return bad(); }
        val x = to_reg(c, a[0]), y = to_reg(c, a[1]), z = na > 2 ? to_reg(c, a[2]) : x;
        int n = tsz(x.t), r = ralloc(c, n);
        emit(c, d->kind == BK_REFLECT ? OP_REFLECT : d->kind == BK_REFRACT ? OP_REFRACT : OP_FACEFWD, n, 0, r, x.off, y.off, z.off);
        return vreg(x.t, r);
    }
    case BK_MCOMP: {
        if (!is_mat(a[0].t) || !ty_eq(a[0].t, a[1].t)) { err(c, "no matching overloaded function found", name); return bad(); }
        return elementwise(c, OP_MUL, a[0].t, a, 2);
    }
    case BK_VCMP: {
        if (!is_vec(a[0].t) || !ty_eq(a[0].t, a[1].t)) { err(c, "no matching overloaded function found", name); return bad(); }
        if (a[0].t.b == B_BOOL && d->op != OP_EQ && d->op != OP_NE) { err(c, "no matching overloaded function found", name); return bad(); }
        return elementwise(c, d->op, mkty(B_BOOL, a[0].t.r, 1), a, 2);
    }
    case BK_ANYALL: case BK_NOT: {
        if (!is_vec(a[0].t) || a[0].t.b != B_BOOL) { err(c, "no matching overloaded function found", name); return bad(); }
        if (d->kind == BK_NOT) return elementwise(c, OP_NOT, a[0].t, a, 1);
        val x = to_reg(c, a[0]); int r = ralloc(c, 1);
        emit(c, d->op, a[0].t.r, 0, r, x.off, 0, 0);
        return vreg(mkty(B_BOOL, 1, 1), r);
    }
    case BK_TEX2D: case BK_TEX2DPROJ: case BK_TEXCUBE: {
        int cube = d->kind == BK_TEXCUBE;
        if (na < 2 || na > 3) { err(c, "no matching overloaded function found", name); return bad(); }
        if (a[0].t.b != (cube ? B_SCUBE : B_S2D) || a[0].t.arr) { err(c, "no matching overloaded function found", name); return bad(); }
        int need = cube ? 3 : 2;
        if (d->kind == BK_TEX2DPROJ) { if (!(is_vec(a[1].t) && (a[1].t.r == 3 || a[1].t.r == 4))) { err(c, "no matching overloaded function found", name); return bad(); } }
        else if (!(a[1].t.b == B_FLOAT && is_vec(a[1].t) && a[1].t.r == need)) { err(c, "no matching overloaded function found", name); return bad(); }
        if (na == 3 && !(a[2].t.b == B_FLOAT && is_scalar(a[2].t))) { err(c, "no matching overloaded function found", name); return bad(); }
        int is_lod = d->op == 1;
        if (!is_lod && na == 3 && c->stage == NGSL_VERTEX) { err(c, "bias parameter not allowed in vertex shader", name); return bad(); }
        if (is_lod && c->stage == NGSL_FRAGMENT) { err(c, "Lod functions are vertex-shader only in GLSL ES 1.00", name); return bad(); }
        val s = to_reg(c, a[0]), uv = to_reg(c, a[1]);
        int coord = uv.off;
        if (d->kind == BK_TEX2DPROJ) {
            /* coord.xy / coord.(z|w) */
            int q = uv.off + (a[1].t.r == 3 ? 2 : 3);
            int r2 = ralloc(c, 2);
            emit(c, OP_DIV, 2, 1, r2, uv.off, q, 0);
            coord = r2;
        }
        int r = ralloc(c, 4);
        int extra = na == 3 ? to_reg(c, a[2]).off : 0xffff;
        /* fa: 0 none, 1 bias, 2 explicit lod */
        emit(c, cube ? OP_TEXCUBE : OP_TEX2D, 4, na == 3 ? (is_lod ? 2 : 1) : 0, r, s.off, coord, extra);
        return vreg(mkty(B_FLOAT, 4, 1), r);
    }
    case BK_DERIV:
        err(c, "not implemented by NanoGLES (no derivative support)", name);
        return bad();
    }
    return bad();
}

static void parse_call_args(cc *c, val *args, int *na) {
    *na = 0;
    if (accept(c, ")")) return;
    if (isid(c, "void") && c->t[c->i + 1].k == TK_P && !strcmp(c->t[c->i + 1].s, ")")) { c->i += 2; return; }
    do {
        if (*na >= 16) { err(c, "too many arguments", NULL); return; }
        args[(*na)++] = assign_expr(c);
    } while (accept(c, ","));
    expect(c, ")");
}

static val call_user(cc *c, const char *name, val *args, int na) {
    ty pt[16];
    for (int i = 0; i < na; i++) pt[i] = args[i].t;
    fnc *f = fn_find(c, name, pt, na);
    if (!f) { err(c, "no matching overloaded function found", name); return bad(); }
    for (int i = 0; i < na; i++) {
        if (f->pq[i] != 1) store(c, vreg(f->pt[i], f->poff[i]), args[i]);
        if (f->pq[i] != 0 && (!args[i].lv || args[i].ro)) { err(c, "out/inout argument is not an l-value", name); return bad(); }
    }
    int pc = here(c);
    emit(c, OP_CALL, 0, 0, 0, 0, 0, f->entry >= 0 ? f->entry : 0);
    if (f->entry < 0) {
        if (c->in_global_init) { err(c, "function called in a global initializer before definition", name); return bad(); }
        if (f->npatch == f->cappatch) {
            int nc = f->cappatch ? f->cappatch * 2 : 8;
            int *np = (int *)realloc(f->patch, sizeof(int) * (size_t)nc);
            if (!np) { c->errors++; return bad(); }
            f->patch = np; f->cappatch = nc;
        }
        f->patch[f->npatch++] = pc;
    }
    for (int i = 0; i < na; i++) if (f->pq[i] != 0) store(c, args[i], vreg(f->pt[i], f->poff[i]));
    if (f->ret.b == B_VOID) { val v = bad(); v.t = mkty(B_VOID, 0, 0); return v; }
    int r = ralloc(c, tsz(f->ret));
    emit(c, OP_MOV, tsz(f->ret), 1, r, f->retoff, 0, 0);
    return vreg(f->ret, r);
}

static val primary(cc *c) {
    tok *t = cur(c);
    if (t->k == TK_INT) { c->i++; float f = (float)t->iv; return vconst(c, mkty(B_INT, 1, 1), &f); }
    if (t->k == TK_FLOAT) { c->i++; return cfloat(c, t->fv); }
    if (accept(c, "(")) { val v = expr(c); expect(c, ")"); return v; }
    if (t->k == TK_ID) {
        if (!strcmp(t->s, "true") || !strcmp(t->s, "false")) {
            c->i++; float f = t->s[0] == 't'; return vconst(c, mkty(B_BOOL, 1, 1), &f);
        }
        ty ct;
        if (type_keyword(t->s, &ct)) {
            c->i++;
            if (ct.b == B_VOID || is_sampler(ct)) { err(c, "cannot construct this type", t->s); return bad(); }
            if (isp(c, "[")) { err(c, "array constructors are not allowed in GLSL ES 1.00", NULL); return bad(); }
            expect(c, "(");
            val args[16]; int na;
            parse_call_args(c, args, &na);
            return construct(c, ct, args, na);
        }
        char name[64]; scopy(name, t->s, 64);
        c->i++;
        if (isp(c, "(")) {
            c->i++;
            val args[16]; int na;
            parse_call_args(c, args, &na);
            if (fn_name_exists(c, name)) return call_user(c, name, args, na);
            if (is_builtin_name(name)) return call_builtin(c, name, args, na);
            err(c, "no matching overloaded function found", name);
            return bad();
        }
        int si = sym_find(c, name);
        if (si < 0) { err(c, "undeclared identifier", name); return bad(); }
        sym *s = &c->syms[si];
        mark_used(c, si);
        val v = vreg(s->t, s->off);
        v.lv = 1; v.ro = s->ro; v.sym = si;
        if (s->isc) { v.isc = 1; memcpy(v.cv, s->cv, sizeof v.cv); }
        return v;
    }
    err(c, "syntax error", t->s[0] ? t->s : "<eof>");
    c->i++;
    return bad();
}

static val postfix(cc *c) {
    val v = primary(c);
    for (;;) {
        if (accept(c, "[")) {
            val ix = expr(c);
            expect(c, "]");
            v = index_val(c, v, ix);
        } else if (accept(c, ".")) {
            if (cur(c)->k != TK_ID) { err(c, "expected field name", NULL); return bad(); }
            char f[64]; scopy(f, cur(c)->s, 64); c->i++;
            if (!strcmp(f, "length") && isp(c, "(")) { err(c, "length() method is not GLSL ES 1.00", NULL); return bad(); }
            v = swizzle(c, v, f);
        } else if (isp(c, "++") || isp(c, "--")) {
            int inc = isp(c, "++"); c->i++;
            if (!v.lv || v.ro || !base_ok_arith(v.t) || v.t.arr) { err(c, "l-value required for ++/--", NULL); return bad(); }
            val old = to_reg(c, v);
            int r = ralloc(c, tsz(v.t));
            emit(c, OP_MOV, tsz(v.t), 1, r, old.off, 0, 0);
            float one = 1; val o = vconst(c, mkty(v.t.b, 1, 1), &one);
            val nv = binary_arith(c, inc ? OP_ADD : OP_SUB, old, o);
            store(c, v, nv);
            v = vreg(v.t, r);
        } else break;
    }
    return v;
}

static val unary(cc *c) {
    if (accept(c, "+")) return unary(c);
    if (accept(c, "-")) {
        val v = unary(c);
        if (!base_ok_arith(v.t) || v.t.arr) { err(c, "wrong operand type for unary -", NULL); return bad(); }
        return elementwise(c, OP_NEG, v.t, &v, 1);
    }
    if (accept(c, "!")) {
        val v = unary(c);
        if (!(v.t.b == B_BOOL && is_scalar(v.t))) { err(c, "wrong operand type for !", NULL); return bad(); }
        return elementwise(c, OP_NOT, v.t, &v, 1);
    }
    if (accept(c, "~")) { err(c, "reserved operator", "~"); return bad(); }
    if (isp(c, "++") || isp(c, "--")) {
        int inc = isp(c, "++"); c->i++;
        val v = unary(c);
        if (!v.lv || v.ro || !base_ok_arith(v.t) || v.t.arr) { err(c, "l-value required for ++/--", NULL); return bad(); }
        float one = 1; val o = vconst(c, mkty(v.t.b, 1, 1), &one);
        val nv = binary_arith(c, inc ? OP_ADD : OP_SUB, v, o);
        store(c, v, nv);
        return nv;
    }
    return postfix(c);
}

static int binprec(cc *c, int *op) {
    tok *t = cur(c);
    if (t->k != TK_P) return -1;
    static const struct { const char *s; int p, op; } T[] = {
        { "||", 1, OP_OR }, { "^^", 2, OP_XOR }, { "&&", 3, OP_AND }, { "==", 4, OP_EQ }, { "!=", 4, OP_NE },
        { "<", 5, OP_LT }, { ">", 5, OP_GT }, { "<=", 5, OP_LE }, { ">=", 5, OP_GE },
        { "+", 6, OP_ADD }, { "-", 6, OP_SUB }, { "*", 7, OP_MUL }, { "/", 7, OP_DIV },
        { "%", 7, -2 }, { "<<", 6, -2 }, { ">>", 6, -2 }, { "&", 3, -2 }, { "|", 1, -2 }, { "^", 2, -2 }, { NULL, 0, 0 } };
    for (int i = 0; T[i].s; i++) if (!strcmp(T[i].s, t->s)) { *op = T[i].op; return T[i].p; }
    return -1;
}

static val binexpr(cc *c, int minprec) {
    val l = unary(c);
    for (;;) {
        int op; int p = binprec(c, &op);
        if (p < 0 || p <= minprec) return l;
        char opname[4]; scopy(opname, cur(c)->s, 4);
        c->i++;
        if (op == -2) { err(c, "reserved operator", opname); return bad(); }
        if (op == OP_AND || op == OP_OR) {
            if (!(l.t.b == B_BOOL && is_scalar(l.t))) { err(c, "boolean expression expected", opname); return bad(); }
            int r = ralloc(c, 1);
            store(c, vreg(l.t, r), l);
            int j = here(c);
            emit(c, op == OP_AND ? OP_JZ : OP_JNZ, 0, 0, 0, r, 0, 0);
            val rr = binexpr(c, p);
            if (!(rr.t.b == B_BOOL && is_scalar(rr.t))) { err(c, "boolean expression expected", opname); return bad(); }
            store(c, vreg(l.t, r), rr);
            at(c, j)->c = (uint16_t)here(c);
            l = vreg(mkty(B_BOOL, 1, 1), r);
            continue;
        }
        val r = binexpr(c, p);
        if (op == OP_XOR) {
            if (!(l.t.b == B_BOOL && is_scalar(l.t) && ty_eq(l.t, r.t))) { err(c, "boolean expression expected", "^^"); return bad(); }
            val a[2] = { l, r }; l = elementwise(c, OP_NE, l.t, a, 2); continue;
        }
        if (op == OP_EQ || op == OP_NE) {
            if (!ty_eq(l.t, r.t) || l.t.arr || is_sampler(l.t)) { err(c, "wrong operand types for comparison", opname); return bad(); }
            val a = to_reg(c, l), b = to_reg(c, r);
            int rg = ralloc(c, 1);
            emit(c, OP_ALLEQ, tsz(l.t), 0, rg, a.off, b.off, 0);
            if (op == OP_NE) emit(c, OP_NOT, 1, 7, rg, rg, 0, 0);
            l = vreg(mkty(B_BOOL, 1, 1), rg);
            continue;
        }
        if (op == OP_LT || op == OP_GT || op == OP_LE || op == OP_GE) {
            if (!is_scalar(l.t) || !ty_eq(l.t, r.t) || !base_ok_arith(l.t)) { err(c, "wrong operand types for relational", opname); return bad(); }
            val a[2] = { l, r };
            l = elementwise(c, op, mkty(B_BOOL, 1, 1), a, 2);
            continue;
        }
        l = binary_arith(c, op, l, r);
    }
}

static val cond_expr(cc *c) {
    val cnd = binexpr(c, 0);
    if (!accept(c, "?")) return cnd;
    if (!(cnd.t.b == B_BOOL && is_scalar(cnd.t))) { err(c, "boolean expression expected", "?"); return bad(); }
    val cr = to_reg(c, cnd);
    int jz = here(c);
    emit(c, OP_JZ, 0, 0, 0, cr.off, 0, 0);
    int save = c->rp;
    val a = assign_expr(c);
    a = to_reg(c, a);
    int r = ralloc(c, tsz(a.t));
    emit(c, OP_MOV, tsz(a.t), 1, r, a.off, 0, 0);
    int jmp = here(c);
    emit(c, OP_JMP, 0, 0, 0, 0, 0, 0);
    expect(c, ":");
    at(c, jz)->c = (uint16_t)here(c);
    (void)save;
    val b = assign_expr(c);
    if (!ty_eq(a.t, b.t)) { err(c, "?: operands have different types", NULL); return bad(); }
    store(c, vreg(a.t, r), b);
    at(c, jmp)->c = (uint16_t)here(c);
    return vreg(a.t, r);
}

static val assign_expr(cc *c) {
    int start = c->i;
    val l = cond_expr(c);
    static const struct { const char *s; int op; } A[] = { { "=", -1 }, { "+=", OP_ADD }, { "-=", OP_SUB },
        { "*=", OP_MUL }, { "/=", OP_DIV }, { NULL, 0 } };
    for (int i = 0; A[i].s; i++) {
        if (isp(c, A[i].s)) {
            c->i++;
            (void)start;
            if (!l.lv || l.ro) { err(c, "l-value required (cannot assign to read-only variable)", A[i].s); return bad(); }
            if (l.t.arr) { err(c, "array assignment is not allowed", NULL); return bad(); }
            val r = assign_expr(c);
            if (A[i].op >= 0) {
                val nv = binary_arith(c, A[i].op, l, r);
                if (!ty_eq(nv.t, l.t)) { err(c, "assignment type mismatch", A[i].s); return bad(); }
                r = nv;
            } else if (!ty_eq(r.t, l.t)) { err(c, "cannot convert from rvalue type to lvalue type", NULL); return bad(); }
            store(c, l, r);
            if (l.sym >= 0) c->syms[l.sym].isc = 0;
            return l;
        }
    }
    if (isp(c, "%=") || isp(c, "<<=") || isp(c, ">>=") || isp(c, "&=") || isp(c, "|=") || isp(c, "^=")) {
        err(c, "reserved operator", cur(c)->s); return bad();
    }
    return l;
}

static val expr(cc *c) {
    val v = assign_expr(c);
    while (accept(c, ",")) v = assign_expr(c);
    return v;
}

/* ---- declarations & statements */

static int parse_type(cc *c, ty *t) {
    /* precision qualifiers are accepted and ignored (binary32 everywhere) */
    while (isid(c, "highp") || isid(c, "mediump") || isid(c, "lowp")) c->i++;
    if (cur(c)->k == TK_ID && type_keyword(cur(c)->s, t)) { c->i++; return 1; }
    if (isid(c, "struct")) { err(c, "struct is not implemented by NanoGLES", NULL); return 0; }
    return 0;
}

static int const_int(cc *c, val v, int *out) {
    if (!v.isc || !is_scalar(v.t) || v.t.b != B_INT) return 0;
    *out = (int)v.cv[0];
    return 1;
}

static void add_iface(cc *c, int si) {
    sym *s = &c->syms[si];
    ngsl_var *list; int *n;
    if (s->storage == ST_UNIFORM) { list = c->sh->uniforms; n = &c->sh->nuniforms; }
    else if (s->storage == ST_ATTR) { list = c->sh->attribs; n = &c->sh->nattribs; }
    else if (s->storage == ST_VARY) { list = c->sh->varyings; n = &c->sh->nvaryings; }
    else return;
    if (*n >= NGSL_MAX_IFACE) { err(c, "too many interface variables", s->name); return; }
    ngsl_var *v = &list[*n];
    memset(v, 0, sizeof *v);
    scopy(v->name, s->name, 64);
    v->gltype = gltype_of(s->t);
    v->count = s->t.arr ? s->t.arr : 1;
    v->off = s->off;
    v->esize = esz(s->t);
    v->loc = c->pending_loc;
    s->iface = (*n)++;
}

static void declare_vars(cc *c, ty base, int storage, int is_const) {
    do {
        if (cur(c)->k != TK_ID) { err(c, "expected identifier", NULL); return; }
        char name[64]; scopy(name, cur(c)->s, 64);
        if (!strncmp(name, "gl_", 3)) { err(c, "identifiers starting with gl_ are reserved", name); }
        c->i++;
        ty t = base;
        if (accept(c, "[")) {
            int n = 0;
            val sz = cond_expr(c);
            if (!const_int(c, sz, &n) || n <= 0) err(c, "array size must be a positive constant integer", name);
            expect(c, "]");
            t.arr = (uint16_t)(n > 0 ? n : 1);
        }
        if (storage == ST_ATTR && (t.b == B_INT || t.b == B_BOOL || t.arr || is_sampler(t))) err(c, "attribute must be float vector/matrix", name);
        if (storage == ST_VARY && (t.b != B_FLOAT)) err(c, "varying must be float typed", name);
        int off = ralloc(c, tsz(t));
        c->floor = c->rp;  /* variables are permanent for their scope */
        int si = sym_add(c, name, t, off, storage);
        if (accept(c, "=")) {
            if (storage == ST_UNIFORM || storage == ST_ATTR || storage == ST_VARY) { err(c, "cannot initialize this type of qualifier", name); }
            if (t.arr) { err(c, "array initializers are not allowed in GLSL ES 1.00", name); }
            int was_global = c->scope == 0;
            if (was_global) c->in_global_init = 1;
            val v = assign_expr(c);
            if (!ty_eq(v.t, t)) err(c, "initializer type mismatch", name);
            else {
                store(c, vreg(t, off), v);
                if (is_const) {
                    if (!v.isc) err(c, "const initializer must be a constant expression", name);
                    else { c->syms[si].isc = 1; memcpy(c->syms[si].cv, v.cv, sizeof v.cv); }
                }
            }
            if (was_global) c->in_global_init = 0;
            c->rp = c->floor;
        } else if (is_const) err(c, "const variable requires an initializer", name);
        add_iface(c, si);
    } while (accept(c, ","));
    expect(c, ";");
}

static void statement(cc *c);

static void compound(cc *c) {
    scope_push(c);
    int save_floor = c->floor, save_rp = c->rp;
    while (!isp(c, "}") && cur(c)->k != TK_EOF && c->errors < 20) statement(c);
    expect(c, "}");
    scope_pop(c);
    c->floor = save_floor; c->rp = save_rp;
}

static int is_type_start(cc *c) {
    ty t;
    if (isid(c, "highp") || isid(c, "mediump") || isid(c, "lowp") || isid(c, "const") || isid(c, "struct")) return 1;
    return cur(c)->k == TK_ID && type_keyword(cur(c)->s, &t) && !(c->t[c->i + 1].k == TK_P && !strcmp(c->t[c->i + 1].s, "("));
}

static val bool_cond(cc *c) {
    val v = expr(c);
    if (!(v.t.b == B_BOOL && is_scalar(v.t))) err(c, "boolean expression expected", NULL);
    return to_reg(c, v);
}

static void statement(cc *c) {
    c->rp = c->floor;
    if (accept(c, ";")) return;
    if (accept(c, "{")) { compound(c); return; }
    if (isid(c, "precision")) {
        c->i++;
        while (cur(c)->k == TK_ID && !isp(c, ";")) c->i++;
        expect(c, ";");
        return;
    }
    if (isid(c, "if")) {
        c->i++; expect(c, "(");
        val cnd = bool_cond(c); expect(c, ")");
        int jz = here(c); emit(c, OP_JZ, 0, 0, 0, cnd.off, 0, 0);
        scope_push(c); statement(c); scope_pop(c);
        if (isid(c, "else")) {
            c->i++;
            int jmp = here(c); emit(c, OP_JMP, 0, 0, 0, 0, 0, 0);
            at(c, jz)->c = (uint16_t)here(c);
            scope_push(c); statement(c); scope_pop(c);
            at(c, jmp)->c = (uint16_t)here(c);
        } else at(c, jz)->c = (uint16_t)here(c);
        return;
    }
    if (isid(c, "for") || isid(c, "while") || isid(c, "do")) {
        int kind = isid(c, "for") ? 0 : isid(c, "while") ? 1 : 2;
        c->i++;
        if (c->loopdepth >= 31) { err(c, "loops nested too deeply", NULL); return; }
        int L = c->loopdepth++;
        c->nloop_break[L] = c->nloop_cont[L] = 0;
        scope_push(c);
        int save_floor = c->floor;
        int top, cont_target;
        if (kind == 2) {
            top = here(c);
            statement(c);
            if (!isid(c, "while")) err(c, "expected while", NULL); else c->i++;
            expect(c, "(");
            cont_target = here(c);
            val cnd = bool_cond(c); expect(c, ")"); expect(c, ";");
            emit(c, OP_JNZ, 0, 0, 0, cnd.off, 0, top);
        } else if (kind == 1) {
            expect(c, "(");
            top = here(c); cont_target = top;
            val cnd = bool_cond(c); expect(c, ")");
            int jz = here(c); emit(c, OP_JZ, 0, 0, 0, cnd.off, 0, 0);
            c->nloop_break[L] = 0;
            c->loop_break[L][c->nloop_break[L]++] = jz;
            statement(c);
            emit(c, OP_JMP, 0, 0, 0, 0, 0, top);
        } else {
            expect(c, "(");
            if (is_type_start(c)) {
                ty t; int isc = 0;
                if (accept(c, "const")) isc = 1; else if (isid(c, "const")) { c->i++; isc = 1; }
                if (!parse_type(c, &t)) { err(c, "bad for-init type", NULL); }
                declare_vars(c, t, isc ? ST_CONST : ST_LOCAL, isc);
            } else if (!accept(c, ";")) { expr(c); expect(c, ";"); }
            c->rp = c->floor;
            top = here(c);
            int jz = -1;
            if (!isp(c, ";")) { val cnd = bool_cond(c); jz = here(c); emit(c, OP_JZ, 0, 0, 0, cnd.off, 0, 0); }
            expect(c, ";");
            c->rp = c->floor;
            int jbody = here(c); emit(c, OP_JMP, 0, 0, 0, 0, 0, 0);
            cont_target = here(c);
            if (!isp(c, ")")) expr(c);
            expect(c, ")");
            emit(c, OP_JMP, 0, 0, 0, 0, 0, top);
            at(c, jbody)->c = (uint16_t)here(c);
            if (jz >= 0) c->loop_break[L][c->nloop_break[L]++] = jz;
            c->rp = c->floor;
            statement(c);
            emit(c, OP_JMP, 0, 0, 0, 0, 0, cont_target);
        }
        int end = here(c);
        for (int q = 0; q < c->nloop_break[L]; q++) at(c, c->loop_break[L][q])->c = (uint16_t)end;
        for (int q = 0; q < c->nloop_cont[L]; q++) at(c, c->loop_cont[L][q])->c = (uint16_t)cont_target;
        scope_pop(c);
        c->floor = save_floor;
        c->loopdepth--;
        return;
    }
    if (isid(c, "break") || isid(c, "continue")) {
        int brk = isid(c, "break"); c->i++; expect(c, ";");
        if (c->loopdepth == 0) { err(c, brk ? "break outside loop" : "continue outside loop", NULL); return; }
        int L = c->loopdepth - 1;
        if ((brk ? c->nloop_break[L] : c->nloop_cont[L]) >= 63) { err(c, "too many break/continue", NULL); return; }
        int j = here(c); emit(c, OP_JMP, 0, 0, 0, 0, 0, 0);
        if (brk) c->loop_break[L][c->nloop_break[L]++] = j; else c->loop_cont[L][c->nloop_cont[L]++] = j;
        return;
    }
    if (isid(c, "discard")) {
        c->i++; expect(c, ";");
        if (c->stage != NGSL_FRAGMENT) err(c, "discard is fragment-shader only", NULL);
        emit(c, OP_DISCARD, 0, 0, 0, 0, 0, 0);
        c->sh->uses_discard = 1;
        return;
    }
    if (isid(c, "return")) {
        c->i++;
        if (!c->curfn) { err(c, "return outside function", NULL); return; }
        if (!isp(c, ";")) {
            val v = expr(c);
            if (!ty_eq(v.t, c->curfn->ret)) err(c, "function return is not matching type", NULL);
            else store(c, vreg(v.t, c->curfn->retoff), v);
        } else if (c->curfn->ret.b != B_VOID) err(c, "non-void function must return a value", NULL);
        expect(c, ";");
        if (c->ncurfn_ret_patch < 64) {
            c->curfn_ret_patch[c->ncurfn_ret_patch++] = here(c);
            emit(c, OP_JMP, 0, 0, 0, 0, 0, 0);
        } else err(c, "too many return statements", NULL);
        return;
    }
    if (is_type_start(c)) {
        int isc = 0;
        if (isid(c, "const")) { c->i++; isc = 1; }
        ty t;
        if (!parse_type(c, &t)) { err(c, "expected type", NULL); c->i++; return; }
        declare_vars(c, t, isc ? ST_CONST : ST_LOCAL, isc);
        return;
    }
    expr(c);
    expect(c, ";");
}

static void function_def(cc *c, ty ret, const char *name) {
    /* after '(' */
    fnc tmp; memset(&tmp, 0, sizeof tmp);
    scopy(tmp.name, name, 64);
    tmp.ret = ret; tmp.entry = -1;
    char pname[8][64]; int has_name[8];
    if (isid(c, "void") && c->t[c->i + 1].k == TK_P && !strcmp(c->t[c->i + 1].s, ")")) c->i++;
    if (!isp(c, ")")) {
        do {
            if (tmp.np >= 8) { err(c, "too many parameters", name); return; }
            int q = 0;
            if (isid(c, "const")) c->i++;
            if (isid(c, "in")) { c->i++; q = 0; } else if (isid(c, "out")) { c->i++; q = 1; } else if (isid(c, "inout")) { c->i++; q = 2; }
            ty pt;
            if (!parse_type(c, &pt)) { err(c, "expected parameter type", NULL); return; }
            has_name[tmp.np] = 0;
            if (cur(c)->k == TK_ID) { scopy(pname[tmp.np], cur(c)->s, 64); has_name[tmp.np] = 1; c->i++; }
            if (accept(c, "[")) {
                val sz = cond_expr(c); int n = 0;
                if (!const_int(c, sz, &n) || n <= 0) err(c, "array size must be a positive constant integer", NULL);
                expect(c, "]"); pt.arr = (uint16_t)(n > 0 ? n : 1);
            }
            if (q != 0 && is_sampler(pt)) err(c, "samplers cannot be out parameters", NULL);
            tmp.pt[tmp.np] = pt; tmp.pq[tmp.np] = q; tmp.np++;
        } while (accept(c, ","));
    }
    expect(c, ")");
    fnc *f = fn_find(c, name, tmp.pt, tmp.np);
    if (!f) {
        if (c->nfns == c->capfns) {
            int nc = c->capfns ? c->capfns * 2 : 16;
            fnc *np = (fnc *)realloc(c->fns, sizeof(fnc) * (size_t)nc);
            if (!np) { c->errors++; return; }
            c->fns = np; c->capfns = nc;
        }
        f = &c->fns[c->nfns++];
        *f = tmp;
        /* static frame for params and return value */
        for (int i = 0; i < f->np; i++) f->poff[i] = ralloc(c, tsz(f->pt[i]));
        if (ret.b != B_VOID) f->retoff = ralloc(c, tsz(ret));
        c->floor = c->rp;
    } else {
        if (!ty_eq(f->ret, ret)) err(c, "function redeclared with a different return type", name);
        for (int i = 0; i < f->np; i++) if (f->pq[i] != tmp.pq[i]) err(c, "parameter qualifiers differ from declaration", name);
    }
    if (accept(c, ";")) return;  /* prototype */
    if (f->entry >= 0) { err(c, "function already has a body", name); }
    if (!expect(c, "{")) return;
    if (!strcmp(name, "main") && (f->np || ret.b != B_VOID)) err(c, "main must be void main()", NULL);
    f->entry = here(c);
    for (int q = 0; q < f->npatch; q++) c->code[f->patch[q]].c = (uint16_t)f->entry;
    f->npatch = 0;
    fnc *f_saved = f;
    c->curfn = f;
    c->ncurfn_ret_patch = 0;
    scope_push(c);
    for (int i = 0; i < f->np; i++) {
        if (has_name[i]) { int si = sym_add(c, pname[i], f->pt[i], f->poff[i], ST_LOCAL); c->syms[si].ro = 0; }
    }
    int save_floor = c->floor;
    while (!isp(c, "}") && cur(c)->k != TK_EOF && c->errors < 20) statement(c);
    expect(c, "}");
    scope_pop(c);
    c->floor = save_floor;
    /* the frame stays reserved forever: functions use static frames */
    c->floor = c->rmax; c->rp = c->rmax;
    int epi = here(c);
    for (int q = 0; q < c->ncurfn_ret_patch; q++) c->code[c->curfn_ret_patch[q]].c = (uint16_t)epi;
    emit(c, strcmp(name, "main") ? OP_RET : OP_END, 0, 0, 0, 0, 0, 0);
    (void)f_saved;
    c->curfn = NULL;
}

static void translation_unit(cc *c) {
    while (cur(c)->k != TK_EOF && c->errors < 20) {
        c->rp = c->floor;
        if (accept(c, ";")) continue;
        if (isid(c, "precision")) {
            c->i++;
            if (!(isid(c, "highp") || isid(c, "mediump") || isid(c, "lowp"))) err(c, "bad precision statement", NULL); else c->i++;
            ty t; if (cur(c)->k != TK_ID || !type_keyword(cur(c)->s, &t)) err(c, "bad precision statement", NULL); else c->i++;
            expect(c, ";");
            continue;
        }
        int storage = ST_GLOBAL, isc = 0;
        c->pending_loc = -1;
        if (isid(c, "layout")) {
            c->i++; expect(c, "(");
            if (!isid(c, "location")) err(c, "only layout(location = N) is supported", NULL); else c->i++;
            expect(c, "=");
            if (cur(c)->k != TK_INT) err(c, "layout location must be an integer literal", NULL); else { c->pending_loc = cur(c)->iv; c->i++; }
            expect(c, ")");
        }
        if (isid(c, "invariant")) {
            c->i++;
            if (!(isid(c, "varying"))) { /* "invariant gl_Position;" */
                while (!isp(c, ";") && cur(c)->k != TK_EOF) c->i++;
                expect(c, ";"); continue;
            }
        }
        if (isid(c, "attribute")) { c->i++; storage = ST_ATTR; if (c->stage != NGSL_VERTEX) err(c, "attribute is vertex-shader only", NULL); }
        else if (isid(c, "uniform")) { c->i++; storage = ST_UNIFORM; }
        else if (isid(c, "varying")) { c->i++; storage = ST_VARY; }
        else if (isid(c, "const")) { c->i++; storage = ST_CONST; isc = 1; }
        ty t;
        if (!parse_type(c, &t)) { err(c, "syntax error", cur(c)->s[0] ? cur(c)->s : "<eof>"); c->i++; continue; }
        if (storage == ST_GLOBAL && cur(c)->k == TK_ID && c->t[c->i + 1].k == TK_P && !strcmp(c->t[c->i + 1].s, "(")) {
            char name[64]; scopy(name, cur(c)->s, 64);
            c->i += 2;
            if (type_keyword(name, &t)) { err(c, "illegal function name", name); }
            function_def(c, t, name);
            continue;
        }
        if (is_sampler(t) && storage != ST_UNIFORM) err(c, "samplers must be uniforms", NULL);
        declare_vars(c, t, storage, isc);
    }
}

static void builtin_var(cc *c, const char *n, ty t, int *off_out, int ro) {
    int off = ralloc(c, tsz(t));
    int si = sym_add(c, n, t, off, ST_BUILTIN);
    c->syms[si].ro = ro;
    *off_out = off;
}

ngsl_shader *ngsl_compile(int stage, const char *src) {
    ngsl_shader *sh = (ngsl_shader *)calloc(1, sizeof *sh);
    if (!sh) return NULL;
    sh->stage = stage;
    sh->pos_off = sh->psize_off = sh->fragcolor_off = sh->fragdata_off = -1;
    sh->fragcoord_off = sh->frontfacing_off = sh->pointcoord_off = -1;
    cc *c = (cc *)calloc(1, sizeof *c);
    if (!c) { sh->log = (char *)calloc(1, 32); if (sh->log) strcpy(sh->log, "ERROR: out of memory\n"); return sh; }
    c->sh = sh; c->stage = stage;
    c->P.log = &c->log; c->P.stage = stage;
    sb_puts(&c->log, "");
    if (!src) { err(c, "no source", NULL); }
    else preprocess(&c->P, src);
    c->errors += c->P.errors;
    if (!c->errors) {
        c->t = c->P.out.v; c->nt = c->P.out.n;
        {
            static const float fixed[] = { 0, 1, 16, 128, 8, 64 };
            for (int q = 0; q < (int)(sizeof fixed / sizeof fixed[0]); q++) c->kv[c->nk++] = fixed[q];
            for (int q = 0; q < c->nt && c->nk < 1024; q++) {
                if (c->t[q].k != TK_INT && c->t[q].k != TK_FLOAT) continue;
                float f = c->t[q].k == TK_INT ? (float)c->t[q].iv : c->t[q].fv;
                int dup = 0;
                for (int r = 0; r < c->nk; r++) if (memcmp(&c->kv[r], &f, sizeof f) == 0) { dup = 1; break; }
                if (!dup) c->kv[c->nk++] = f;
            }
            if (c->nk >= 1024) err(c, "too many distinct constants", NULL);
            ralloc(c, c->nk);
            for (int q = 0; q < c->nk; q++) c->regs[q] = c->kv[q];
            c->floor = c->rp;
        }
        emit(c, OP_JMP, 0, 0, 0, 0, 0, 0);  /* -> global init, then main */
        ty F = mkty(B_FLOAT, 1, 1), V4 = mkty(B_FLOAT, 4, 1), V2 = mkty(B_FLOAT, 2, 1);
        if (stage == NGSL_VERTEX) {
            builtin_var(c, "gl_Position", V4, &sh->pos_off, 0);
            builtin_var(c, "gl_PointSize", F, &sh->psize_off, 0);
        } else {
            builtin_var(c, "gl_FragColor", V4, &sh->fragcolor_off, 0);
            ty fd = V4; fd.arr = 1;
            builtin_var(c, "gl_FragData", fd, &sh->fragdata_off, 0);
            builtin_var(c, "gl_FragCoord", V4, &sh->fragcoord_off, 1);
            builtin_var(c, "gl_FrontFacing", mkty(B_BOOL, 1, 1), &sh->frontfacing_off, 1);
            builtin_var(c, "gl_PointCoord", V2, &sh->pointcoord_off, 1);
        }
        /* built-in constants */
        static const struct { const char *n; float v; } K[] = {
            { "gl_MaxVertexAttribs", 16 }, { "gl_MaxVertexUniformVectors", 128 }, { "gl_MaxVaryingVectors", 8 },
            { "gl_MaxVertexTextureImageUnits", 8 }, { "gl_MaxCombinedTextureImageUnits", 8 },
            { "gl_MaxTextureImageUnits", 8 }, { "gl_MaxFragmentUniformVectors", 64 }, { "gl_MaxDrawBuffers", 1 }, { NULL, 0 } };
        for (int q = 0; K[q].n; q++) {
            val v = vconst(c, mkty(B_INT, 1, 1), &K[q].v);
            int si = sym_add(c, K[q].n, v.t, v.off, ST_CONST);
            c->syms[si].isc = 1; c->syms[si].cv[0] = K[q].v; c->syms[si].ro = 1;
        }
        c->floor = c->rp;
        translation_unit(c);
        fnc *m = NULL;
        for (int i = 0; i < c->nfns; i++) if (!strcmp(c->fns[i].name, "main") && c->fns[i].np == 0) m = &c->fns[i];
        if (!c->errors && (!m || m->entry < 0)) err(c, "missing main()", NULL);
        for (int i = 0; i < c->nfns && !c->errors; i++)
            if (c->fns[i].npatch) err(c, "function called but never defined", c->fns[i].name);
        if (!c->errors) {
            /* append global init + JMP main; patch instruction 0 */
            int base = c->ncode;
            for (int i = 0; i < c->ngcode; i++) {
                ngsl_ins I = c->gcode[i];
                if (I.op == OP_JMP || I.op == OP_JZ || I.op == OP_JNZ) I.c = (uint16_t)(I.c + base);
                ngsl_ins *d = emit_raw(c); *d = I;
            }
            emit(c, OP_JMP, 0, 0, 0, 0, 0, m->entry);
            c->code[0].c = (uint16_t)base;
            if (c->ncode > 65000) err(c, "shader too long", NULL);
        }
        if (stage == NGSL_FRAGMENT) {
            /* gl_FragData[0] and gl_FragColor alias the same output in practice;
             * record which one the code writes by scanning for stores later is
             * overkill: the GL layer reads fragdata when fragcolor is untouched. */
            sh->writes_fragdata = 0;
            for (int i = 0; i < c->ncode; i++) {
                const ngsl_ins *I = &c->code[i];
                if ((I->op == OP_MOV && I->d >= sh->fragdata_off && I->d < sh->fragdata_off + 4) ||
                    (I->op == OP_STX && I->a == sh->fragdata_off)) sh->writes_fragdata = 1;
            }
        }
    }
    if (!c->errors) {
        sh->ok = 1;
        sh->code = c->code; sh->ncode = c->ncode; c->code = NULL;
        sh->nregs = c->rmax + 1;
        sh->init = (float *)calloc((size_t)sh->nregs, sizeof(float));
        if (sh->init && c->regs) memcpy(sh->init, c->regs, sizeof(float) * (size_t)(c->rmax < c->nregs_cap ? c->rmax : c->nregs_cap));
        if (!sh->init) { sh->ok = 0; sb_puts(&c->log, "ERROR: out of memory\n"); }
    }
    sh->log = c->log.p ? c->log.p : (char *)calloc(1, 1);
    for (int i = 0; i < c->P.nm; i++) free(c->P.m[i].body);
    free(c->P.m); free(c->P.out.v);
    free(c->code); free(c->gcode); free(c->regs); free(c->syms);
    for (int i = 0; i < c->nfns; i++) free(c->fns[i].patch);
    free(c->fns);
    free(c);
    return sh;
}

void ngsl_free(ngsl_shader *s) {
    if (!s) return;
    free(s->log); free(s->code); free(s->init); free(s);
}

/* ------------------------------------------------------------------- VM */

static float ssign(float x) { return x > 0 ? 1.f : x < 0 ? -1.f : 0.f; }

int ngsl_exec(const ngsl_shader *s, float *R, const ngsl_env *env) {
    const ngsl_ins *code = s->code;
    int n_code = s->ncode;
    int pc = 0, sp = 0, stack[64];
    long budget = 4000000;   /* runaway-loop guard: a fault, not a silent result */
    for (;;) {
        if ((unsigned)pc >= (unsigned)n_code || --budget < 0) return -1;
        const ngsl_ins *I = &code[pc++];
        float *d = R + I->d;
        const float *a = R + I->a, *b = R + I->b, *cc_ = R + I->c;
        int n = I->n, fa = I->fa;
        int sa = fa & 1, sb = (fa >> 1) & 1, sc = (fa >> 2) & 1;
        int i;
        switch (I->op) {
        case OP_END: return 0;
        case OP_DISCARD: return 1;
        case OP_MOV:
            if (sa) { if (d != a) memmove(d, a, sizeof(float) * (size_t)n); }
            else for (i = 0; i < n; i++) d[i] = a[0];
            break;
        case OP_SWZ: { float t[4]; for (i = 0; i < n; i++) t[i] = a[(I->c >> (4 * i)) & 15]; for (i = 0; i < n; i++) d[i] = t[i]; break; }
        case OP_JMP: pc = I->c; break;
        case OP_JZ: if (a[0] == 0.f) pc = I->c; break;
        case OP_JNZ: if (a[0] != 0.f) pc = I->c; break;
        case OP_CALL: if (sp >= 64) return -1; stack[sp++] = pc; pc = I->c; break;
        case OP_RET: if (sp <= 0) return -1; pc = stack[--sp]; break;
#define BIN(OPC, EXPR) case OPC: for (i = 0; i < n; i++) { float x = a[i * sa], y = b[i * sb]; d[i] = (EXPR); } break;
        BIN(OP_ADD, x + y) BIN(OP_SUB, x - y) BIN(OP_MUL, x * y) BIN(OP_DIV, x / y)
        BIN(OP_DIVI, y != 0.f ? (float)(int)(x / y) : 0.f)
        BIN(OP_MIN, y < x ? y : x) BIN(OP_MAX, x < y ? y : x) BIN(OP_POW, powf(x, y)) BIN(OP_ATAN2, atan2f(x, y))
        BIN(OP_STEP, y < x ? 0.f : 1.f) BIN(OP_MOD, x - y * floorf(x / y))
        BIN(OP_LT, x < y) BIN(OP_LE, x <= y) BIN(OP_GT, x > y) BIN(OP_GE, x >= y) BIN(OP_EQ, x == y) BIN(OP_NE, x != y)
        BIN(OP_AND, (x != 0.f) && (y != 0.f)) BIN(OP_OR, (x != 0.f) || (y != 0.f)) BIN(OP_XOR, (x != 0.f) != (y != 0.f))
#undef BIN
#define UN(OPC, EXPR) case OPC: for (i = 0; i < n; i++) { float x = a[i * sa]; d[i] = (EXPR); } break;
        UN(OP_NEG, -x) UN(OP_NOT, x == 0.f) UN(OP_ABS, fabsf(x)) UN(OP_SIGN, ssign(x)) UN(OP_FLOOR, floorf(x))
        UN(OP_CEIL, ceilf(x)) UN(OP_FRACT, x - floorf(x)) UN(OP_SQRT, sqrtf(x)) UN(OP_ISQRT, 1.f / sqrtf(x))
        UN(OP_EXP, expf(x)) UN(OP_LOG, logf(x)) UN(OP_EXP2, exp2f(x)) UN(OP_LOG2, log2f(x)) UN(OP_SIN, sinf(x))
        UN(OP_COS, cosf(x)) UN(OP_TAN, tanf(x)) UN(OP_ASIN, asinf(x)) UN(OP_ACOS, acosf(x)) UN(OP_ATAN, atanf(x))
        UN(OP_RAD, x * 0.017453292519943295f) UN(OP_DEG, x * 57.29577951308232f) UN(OP_TOINT, (float)(int)x)
        UN(OP_TOBOOL, x != 0.f)
#undef UN
        case OP_CLAMP: for (i = 0; i < n; i++) { float x = a[i * sa], lo = b[i * sb], hi = cc_[i * sc]; d[i] = x < lo ? lo : x > hi ? hi : x; } break;
        case OP_MIX: for (i = 0; i < n; i++) { float x = a[i * sa], y = b[i * sb], t = cc_[i * sc]; d[i] = x * (1.f - t) + y * t; } break;
        case OP_SSTEP: for (i = 0; i < n; i++) {
                float e0 = a[i * sa], e1 = b[i * sb], x = cc_[i * sc];
                float t = (x - e0) / (e1 - e0); t = t < 0 ? 0 : t > 1 ? 1 : t; d[i] = t * t * (3.f - 2.f * t);
            } break;
        case OP_DOT: { float s2 = 0; for (i = 0; i < n; i++) s2 += a[i] * b[i]; d[0] = s2; break; }
        case OP_LEN: { float s2 = 0; for (i = 0; i < n; i++) s2 += a[i] * a[i]; d[0] = sqrtf(s2); break; }
        case OP_DIST: { float s2 = 0; for (i = 0; i < n; i++) { float t = a[i] - b[i]; s2 += t * t; } d[0] = sqrtf(s2); break; }
        case OP_NORM: { float s2 = 0; for (i = 0; i < n; i++) s2 += a[i] * a[i]; float k = 1.f / sqrtf(s2); for (i = 0; i < n; i++) d[i] = a[i] * k; break; }
        case OP_CROSS: { float t0 = a[1] * b[2] - b[1] * a[2], t1 = a[2] * b[0] - b[2] * a[0], t2 = a[0] * b[1] - b[0] * a[1]; d[0] = t0; d[1] = t1; d[2] = t2; break; }
        case OP_REFLECT: { float k = 0; for (i = 0; i < n; i++) k += b[i] * a[i]; float t[4]; for (i = 0; i < n; i++) t[i] = a[i] - 2.f * k * b[i]; for (i = 0; i < n; i++) d[i] = t[i]; break; }
        case OP_REFRACT: {
            float eta = cc_[0], nd = 0; for (i = 0; i < n; i++) nd += b[i] * a[i];
            float k = 1.f - eta * eta * (1.f - nd * nd); float t[4];
            if (k < 0) for (i = 0; i < n; i++) t[i] = 0;
            else for (i = 0; i < n; i++) t[i] = eta * a[i] - (eta * nd + sqrtf(k)) * b[i];
            for (i = 0; i < n; i++) d[i] = t[i];
            break;
        }
        case OP_FACEFWD: { float k = 0; for (i = 0; i < n; i++) k += cc_[i] * b[i]; float t[4]; for (i = 0; i < n; i++) t[i] = k < 0 ? a[i] : -a[i]; for (i = 0; i < n; i++) d[i] = t[i]; break; }
        case OP_ALLEQ: { int e = 1; for (i = 0; i < n; i++) if (a[i] != b[i]) e = 0; d[0] = (float)e; break; }
        case OP_ANY: { int e = 0; for (i = 0; i < n; i++) if (a[i] != 0.f) e = 1; d[0] = (float)e; break; }
        case OP_ALL: { int e = 1; for (i = 0; i < n; i++) if (a[i] == 0.f) e = 0; d[0] = (float)e; break; }
        case OP_MATVEC: {   /* d[rows] = M(cols=fa, rows=n) * v */
            float t[4];
            for (int r = 0; r < n; r++) { float s2 = 0; for (int k = 0; k < fa; k++) s2 += a[k * n + r] * b[k]; t[r] = s2; }
            for (int r = 0; r < n; r++) d[r] = t[r];
            break;
        }
        case OP_VECMAT: {   /* d[cols=n] = v(rows=fa) * M */
            float t[4];
            for (int col = 0; col < n; col++) { float s2 = 0; for (int r = 0; r < fa; r++) s2 += a[r] * b[col * fa + r]; t[col] = s2; }
            for (int col = 0; col < n; col++) d[col] = t[col];
            break;
        }
        case OP_MATMAT: {   /* A rows=n, k=fa ; B k x cols=fb */
            float t[16]; int rows = n, kk = fa, cols = I->fb;
            for (int col = 0; col < cols; col++)
                for (int r = 0; r < rows; r++) { float s2 = 0; for (int k = 0; k < kk; k++) s2 += a[k * rows + r] * b[col * kk + k]; t[col * rows + r] = s2; }
            for (i = 0; i < rows * cols; i++) d[i] = t[i];
            break;
        }
        case OP_LDX: {   /* d[n] = base(a)[clamp(int(R[b]))*n] ; len = c */
            int k = (int)b[0]; if (k < 0) k = 0; if (k >= (int)I->c) k = (int)I->c - 1;
            const float *src = a + k * n; for (i = 0; i < n; i++) d[i] = src[i];
            break;
        }
        case OP_STX: {   /* base(a)[k*n..] = R[d] */
            int k = (int)b[0]; if (k < 0 || k >= (int)I->c) break;   /* out-of-range write is dropped (spec: undefined) */
            float *dst = R + I->a + k * n; for (i = 0; i < n; i++) dst[i] = d[i];
            break;
        }
        case OP_TEX2D: case OP_TEXCUBE: {
            float out[4] = { 0, 0, 0, 1 };
            float bias = NAN, lod = -1.f;
            if (fa == 1) bias = cc_[0]; else if (fa == 2) lod = cc_[0];
            if (env && env->sample) env->sample(env->user, (int)a[0], I->op == OP_TEXCUBE, b, bias, lod, out);
            d[0] = out[0]; d[1] = out[1]; d[2] = out[2]; d[3] = out[3];
            break;
        }
        default: return -1;
        }
    }
}
