/* ng_glsl.c — lexer, structural parser and shape classifier for a GLSL ES 1.00 subset.
 *
 * Honesty about what this is: it really tokenises, really checks structure and
 * really resolves identifiers and types for the statements it accepts, and it
 * refuses everything else with a position-bearing message. It does NOT generate
 * code and it does NOT evaluate arbitrary GLSL. Classification of a recognised
 * program shape is done over the checked token stream with balanced grouping and
 * resolved identifiers — stronger than a substring match, weaker than a full AST
 * hash. docs/API-COVERAGE.md states that limit.
 */
#include "ng_glsl.h"

#include <stdio.h>
#include <string.h>

/* ---- lexer ------------------------------------------------------------- */

typedef enum {
    T_EOF = 0, T_IDENT, T_FLOAT, T_INT, T_PUNCT,
    T_PRECISION, T_ATTRIBUTE, T_UNIFORM, T_VARYING,
    T_VOID, T_FLOAT_K, T_INT_K, T_BOOL_K, T_VEC2, T_VEC3, T_VEC4, T_MAT4, T_SAMPLER2D,
    T_MEDIUMP, T_HIGHP, T_LOWP, T_IF, T_ELSE, T_DISCARD, T_RETURN, T_TRUE, T_FALSE,
    T_CONST
} tok_kind;

typedef struct {
    tok_kind kind;
    char text[32];
    size_t pos;
    int line;
} tok;

#define MAX_TOKS 4096

typedef struct {
    tok t[MAX_TOKS];
    int n;
    int line;
    const char *src;
    size_t len;
    size_t i;
    char *log;
    size_t log_cap;
    int failed;
} lexer;

static void seterr(lexer *lx, size_t pos, const char *msg) {
    if (lx->failed) return;
    lx->failed = 1;
    if (!lx->log || !lx->log_cap) return;
    int line = 1;
    for (size_t k = 0; k < pos && k < lx->len; k++) if (lx->src[k] == '\n') line++;
    snprintf(lx->log, lx->log_cap, "ERROR: 0:%d: %s", line, msg);
}

static int is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }

static tok_kind keyword(const char *s) {
    struct { const char *w; tok_kind k; } map[] = {
        {"precision", T_PRECISION}, {"attribute", T_ATTRIBUTE}, {"uniform", T_UNIFORM},
        {"varying", T_VARYING}, {"void", T_VOID}, {"float", T_FLOAT_K}, {"int", T_INT_K},
        {"bool", T_BOOL_K}, {"vec2", T_VEC2}, {"vec3", T_VEC3}, {"vec4", T_VEC4},
        {"mat4", T_MAT4}, {"sampler2D", T_SAMPLER2D}, {"mediump", T_MEDIUMP},
        {"highp", T_HIGHP}, {"lowp", T_LOWP}, {"if", T_IF}, {"else", T_ELSE},
        {"discard", T_DISCARD}, {"return", T_RETURN}, {"true", T_TRUE}, {"false", T_FALSE},
        {"const", T_CONST},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcmp(s, map[i].w)) return map[i].k;
    return T_IDENT;
}

static void lex(lexer *lx) {
    while (!lx->failed && lx->i < lx->len) {
        char c = lx->src[lx->i];
        /* A NUL inside the declared length is end-of-source, not a character.
         * (strchr(..., 0) would otherwise match the terminator and emit a phantom
         * token, which is exactly how this bug showed up.) */
        if (c == 0) break;
        if (c == '\n') { lx->line++; lx->i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { lx->i++; continue; }
        if (c == '/' && lx->i + 1 < lx->len && lx->src[lx->i + 1] == '/') {
            while (lx->i < lx->len && lx->src[lx->i] != '\n') lx->i++;
            continue;
        }
        if (c == '/' && lx->i + 1 < lx->len && lx->src[lx->i + 1] == '*') {
            lx->i += 2;
            int closed = 0;
            while (lx->i + 1 < lx->len) {
                if (lx->src[lx->i] == '*' && lx->src[lx->i + 1] == '/') { lx->i += 2; closed = 1; break; }
                if (lx->src[lx->i] == '\n') lx->line++;
                lx->i++;
            }
            if (!closed) { seterr(lx, lx->i, "unterminated block comment"); return; }
            continue;
        }
        if (lx->n >= MAX_TOKS) { seterr(lx, lx->i, "shader exceeds the token limit"); return; }

        tok t;
        memset(&t, 0, sizeof t);
        t.pos = lx->i;
        t.line = lx->line;

        if (is_alpha(c)) {
            size_t s = lx->i;
            while (lx->i < lx->len && (is_alpha(lx->src[lx->i]) || is_digit(lx->src[lx->i]))) lx->i++;
            size_t n = lx->i - s;
            if (n > sizeof t.text - 1) { seterr(lx, s, "identifier too long"); return; }
            memcpy(t.text, lx->src + s, n);
            t.text[n] = 0;
            t.kind = keyword(t.text);
            lx->t[lx->n++] = t;
            continue;
        }
        if (is_digit(c) || (c == '.' && lx->i + 1 < lx->len && is_digit(lx->src[lx->i + 1]))) {
            size_t s = lx->i;
            int isfloat = 0;
            while (lx->i < lx->len && (is_digit(lx->src[lx->i]) || lx->src[lx->i] == '.')) {
                if (lx->src[lx->i] == '.') isfloat = 1;
                lx->i++;
            }
            size_t n = lx->i - s;
            if (n > sizeof t.text - 1) { seterr(lx, s, "number too long"); return; }
            memcpy(t.text, lx->src + s, n);
            t.text[n] = 0;
            t.kind = isfloat ? T_FLOAT : T_INT;
            lx->t[lx->n++] = t;
            continue;
        }
        /* punctuation: single char is enough for the accepted subset */
        if (c != 0 && strchr("{}()[];,=.+-*/<>!?:", c)) {
            t.kind = T_PUNCT;
            t.text[0] = c;
            t.text[1] = 0;
            lx->i++;
            lx->t[lx->n++] = t;
            continue;
        }
        char msg[64];
        snprintf(msg, sizeof msg, "unexpected character '%c'", c);
        seterr(lx, lx->i, msg);
        return;
    }
    if (!lx->failed) {
        tok t;
        memset(&t, 0, sizeof t);
        t.kind = T_EOF;
        t.pos = lx->len;
        t.line = lx->line;
        lx->t[lx->n++] = t;
    }
}

/* ---- parser ------------------------------------------------------------ */

typedef struct {
    lexer lx;
    int i;
    /* symbol table: globals + locals of main */
    struct { char name[32]; ng_glsl_type type; int qualifier; } sym[64];
    int nsym;
    char *log;
    size_t log_cap;
    int failed;
} parser;

static tok *cur(parser *p) { return &p->lx.t[p->i]; }
static int at(parser *p, tok_kind k) { return cur(p)->kind == k; }
static int punct(parser *p, char c) {
    return cur(p)->kind == T_PUNCT && cur(p)->text[0] == c && cur(p)->text[1] == 0;
}
static void perr(parser *p, const char *msg) {
    if (p->failed) return;
    p->failed = 1;
    if (p->log && p->log_cap)
        snprintf(p->log, p->log_cap, "ERROR: 0:%d: %s", cur(p)->line, msg);
}
static int accept(parser *p, tok_kind k) { if (at(p, k)) { p->i++; return 1; } return 0; }
static int accept_p(parser *p, char c) { if (punct(p, c)) { p->i++; return 1; } return 0; }

static ng_glsl_type type_of_tok(tok_kind k) {
    switch (k) {
        case T_FLOAT_K: return NG_TYPE_FLOAT;
        case T_INT_K: return NG_TYPE_INT;
        case T_BOOL_K: return NG_TYPE_BOOL;
        case T_VEC2: return NG_TYPE_VEC2;
        case T_VEC3: return NG_TYPE_VEC3;
        case T_VEC4: return NG_TYPE_VEC4;
        case T_MAT4: return NG_TYPE_MAT4;
        case T_SAMPLER2D: return NG_TYPE_SAMPLER2D;
        case T_VOID: return NG_TYPE_VOID;
        default: return NG_TYPE_NONE;
    }
}

static int find_sym(parser *p, const char *name) {
    for (int i = 0; i < p->nsym; i++) if (!strcmp(p->sym[i].name, name)) return i;
    return -1;
}

static int declare(parser *p, const char *name, ng_glsl_type t, int qual) {
    if (p->nsym >= (int)(sizeof p->sym / sizeof p->sym[0])) { perr(p, "too many declarations"); return 0; }
    if (find_sym(p, name) >= 0) { perr(p, "redeclaration of an identifier"); return 0; }
    snprintf(p->sym[p->nsym].name, sizeof p->sym[p->nsym].name, "%s", name);
    p->sym[p->nsym].type = t;
    p->sym[p->nsym].qualifier = qual;
    p->nsym++;
    return 1;
}

static int is_builtin_fn(const char *name) {
    static const char *b[] = {"vec2", "vec3", "vec4", "float", "int", "bool", "mat2", "mat3",
                              "mat4", "texture2D", "normalize", "mix", "clamp", "abs", "min",
                              "max", "sin", "cos", "tan", "pow", "exp", "log", "sqrt", "length",
                              "dot", "cross", "step", "smoothstep", "fract", "floor", "ceil",
                              "mod", "sign", "radians", "degrees"};
    for (size_t i = 0; i < sizeof b / sizeof b[0]; i++)
        if (!strcmp(name, b[i])) return 1;
    return 0;
}

/* Skips one expression up to `;` or `)`, checking identifier resolution and
 * balanced brackets. Returns NG_OK or sets an error. */
static ng_status skip_expr(parser *p, int stop_paren) {
    int depth = 0;
    while (!at(p, T_EOF)) {
        if (depth == 0 && (punct(p, ';') || (stop_paren && punct(p, ')')))) return NG_OK;
        if (punct(p, '(') || punct(p, '[')) depth++;
        else if (punct(p, ')') || punct(p, ']')) { if (--depth < 0) { perr(p, "unbalanced ')'"); return NG_BAD_ARGUMENT; } }
        else if (at(p, T_IDENT)) {
            if (find_sym(p, cur(p)->text) < 0) {
                /* Not a variable. It may only be a *called* builtin; anything
                 * else is a genuine undeclared-identifier error. */
                int called = (p->i + 1 < p->lx.n && p->lx.t[p->i + 1].kind == T_PUNCT &&
                              p->lx.t[p->i + 1].text[0] == '(' && p->lx.t[p->i + 1].text[1] == 0);
                if (!(called && is_builtin_fn(cur(p)->text))) {
                    perr(p, "use of an undeclared identifier");
                    return NG_BAD_ARGUMENT;
                }
            }
        } else if (punct(p, '{') || punct(p, '}')) {
            perr(p, "unexpected brace inside an expression");
            return NG_BAD_ARGUMENT;
        }
        p->i++;
    }
    perr(p, "unexpected end of shader");
    return NG_BAD_ARGUMENT;
}

/* Parses "type name (, name)* ;" for a declaration whose type token is current. */
static ng_status parse_decl(parser *p, int qualifier) {
    tok *tt = cur(p);
    ng_glsl_type t = type_of_tok(tt->kind);
    if (t == NG_TYPE_NONE) { perr(p, "expected a type"); return NG_BAD_ARGUMENT; }
    p->i++;
    for (;;) {
        if (!at(p, T_IDENT)) { perr(p, "expected an identifier after the type"); return NG_BAD_ARGUMENT; }
        char name[32];
        snprintf(name, sizeof name, "%s", cur(p)->text);
        p->i++;
        if (accept_p(p, '[') && !accept_p(p, ']')) { perr(p, "expected ']'"); return NG_BAD_ARGUMENT; }
        if (!declare(p, name, t, qualifier)) return NG_BAD_ARGUMENT;
        if (accept_p(p, '=')) {
            if (skip_expr(p, 0) != NG_OK) return NG_BAD_ARGUMENT;
        }
        if (accept_p(p, ',')) continue;
        if (accept_p(p, ';')) return NG_OK;
        perr(p, "expected ',' or ';' after a declaration");
        return NG_BAD_ARGUMENT;
    }
}

static ng_status parse_statement(parser *p, int depth);

static ng_status parse_block(parser *p) {
    if (!accept_p(p, '{')) { perr(p, "expected '{'"); return NG_BAD_ARGUMENT; }
    while (!at(p, T_EOF) && !punct(p, '}')) {
        if (parse_statement(p, 1) != NG_OK) return NG_BAD_ARGUMENT;
    }
    if (!accept_p(p, '}')) { perr(p, "expected '}'"); return NG_BAD_ARGUMENT; }
    return NG_OK;
}

static ng_status parse_statement(parser *p, int depth) {
    if (depth > 32) { perr(p, "control flow nesting too deep"); return NG_BAD_ARGUMENT; }

    if (at(p, T_PRECISION)) {
        p->i++;
        /* "precision <qualifier> <type> ;" - the type is required by the grammar. */
        if (!accept(p, T_MEDIUMP) && !accept(p, T_HIGHP) && !accept(p, T_LOWP)) {
            perr(p, "expected a precision qualifier");
            return NG_BAD_ARGUMENT;
        }
        if (type_of_tok(cur(p)->kind) == NG_TYPE_NONE || cur(p)->kind == T_VOID) {
            perr(p, "expected a type in the precision statement");
            return NG_BAD_ARGUMENT;
        }
        p->i++;
        if (!accept_p(p, ';')) { perr(p, "expected ';' after a precision statement"); return NG_BAD_ARGUMENT; }
        return NG_OK;
    }
    if (at(p, T_CONST)) { p->i++; return parse_decl(p, 0); }
    if (type_of_tok(cur(p)->kind) != NG_TYPE_NONE && cur(p)->kind != T_VOID) return parse_decl(p, 0);

    if (accept(p, T_IF)) {
        if (!accept_p(p, '(')) { perr(p, "expected '(' after if"); return NG_BAD_ARGUMENT; }
        if (skip_expr(p, 1) != NG_OK) return NG_BAD_ARGUMENT;
        if (!accept_p(p, ')')) { perr(p, "expected ')' after the if condition"); return NG_BAD_ARGUMENT; }
        if (parse_statement(p, depth + 1) != NG_OK) return NG_BAD_ARGUMENT;
        if (accept(p, T_ELSE)) return parse_statement(p, depth + 1);
        return NG_OK;
    }
    if (accept(p, T_DISCARD)) {
        if (!accept_p(p, ';')) { perr(p, "expected ';' after discard"); return NG_BAD_ARGUMENT; }
        return NG_OK;
    }
    if (accept(p, T_RETURN)) {
        if (accept_p(p, ';')) return NG_OK;
        if (skip_expr(p, 0) != NG_OK) return NG_BAD_ARGUMENT;
        if (!accept_p(p, ';')) { perr(p, "expected ';' after return"); return NG_BAD_ARGUMENT; }
        return NG_OK;
    }
    if (punct(p, '{')) return parse_block(p);

    /* Expression statement, or a name that is a function call like texture2D(...). */
    if (at(p, T_IDENT) && find_sym(p, cur(p)->text) < 0) {
        /* Could be a function name: allow iff immediately followed by '(' and the
         * name is a known builtin; otherwise it is a real error. */
        if (!is_builtin_fn(cur(p)->text)) { perr(p, "use of an undeclared identifier"); return NG_BAD_ARGUMENT; }
    }
    if (skip_expr(p, 0) != NG_OK) return NG_BAD_ARGUMENT;
    if (!accept_p(p, ';')) { perr(p, "expected ';' after an expression statement"); return NG_BAD_ARGUMENT; }
    return NG_OK;
}

/* ---- classification ---------------------------------------------------- */

/* Matches the checked token range of main() against a known shape. The ranges are
 * exact token sequences; grouping was already balanced by skip_expr and every
 * identifier was resolved, so this is not a substring search. */
static int tokens_equal(lexer *lx, int from, int to, const char *const *want, int nwant) {
    if (to - from != nwant) return 0;
    for (int k = 0; k < nwant; k++)
        if (strcmp(lx->t[from + k].text, want[k])) return 0;
    return 1;
}

static int find_main_body(parser *p, int *body_start) {
    for (int k = 0; k < p->lx.n; k++) {
        if (p->lx.t[k].kind == T_IDENT && !strcmp(p->lx.t[k].text, "main")) {
            int j = k + 1;
            while (j < p->lx.n && !(p->lx.t[j].kind == T_PUNCT && p->lx.t[j].text[0] == '{')) j++;
            if (j < p->lx.n) { *body_start = j; return 1; }
        }
    }
    return 0;
}

/* Locates a statement of the form  <lhs> = <rhs tokens> ;  and returns its rhs
 * token range. Only used for the recognised shapes. */
static int find_assign(lexer *lx, int from, int to, const char *lhs, int *rfrom, int *rto) {
    for (int k = from; k < to; k++) {
        if (lx->t[k].kind != T_IDENT || strcmp(lx->t[k].text, lhs)) continue;
        int j = k + 1;
        if (!(j < to && lx->t[j].kind == T_PUNCT && lx->t[j].text[0] == '=')) continue;
        j++;
        int s = j;
        while (j < to && !(lx->t[j].kind == T_PUNCT && lx->t[j].text[0] == ';')) j++;
        if (j >= to) return 0;
        *rfrom = s; *rto = j;
        return 1;
    }
    return 0;
}

static int range_contains(lexer *lx, int from, int to, const char *text) {
    for (int k = from; k < to; k++)
        if (!strcmp(lx->t[k].text, text)) return 1;
    return 0;
}

/* ---- public API -------------------------------------------------------- */

const char *ng_glsl_type_name(ng_glsl_type t) {
    switch (t) {
        case NG_TYPE_VOID: return "void";
        case NG_TYPE_FLOAT: return "float";
        case NG_TYPE_INT: return "int";
        case NG_TYPE_BOOL: return "bool";
        case NG_TYPE_VEC2: return "vec2";
        case NG_TYPE_VEC3: return "vec3";
        case NG_TYPE_VEC4: return "vec4";
        case NG_TYPE_MAT4: return "mat4";
        case NG_TYPE_SAMPLER2D: return "sampler2D";
        default: return "(none)";
    }
}

static ng_status parse_shader(const char *src, size_t len, parser *p, char *log, size_t log_cap) {
    memset(p, 0, sizeof *p);
    p->log = log;
    p->log_cap = log_cap;
    if (log && log_cap) log[0] = 0;
    if (!src) { if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: null shader source"); return NG_BAD_ARGUMENT; }

    p->lx.src = src;
    p->lx.len = len;
    p->lx.line = 1;
    p->lx.log = log;
    p->lx.log_cap = log_cap;
    lex(&p->lx);
    if (p->lx.failed) { p->failed = 1; return NG_BAD_ARGUMENT; }

    /* GLSL ES 1.00 built-in variables the accepted shapes assign to. */
    declare(p, "gl_Position", NG_TYPE_VEC4, 0);
    declare(p, "gl_FragColor", NG_TYPE_VEC4, 0);
    declare(p, "gl_PointSize", NG_TYPE_FLOAT, 0);
    declare(p, "gl_FragCoord", NG_TYPE_VEC4, 0);

    int saw_main = 0;
    while (!at(p, T_EOF) && !p->failed) {
        /* precision statement at global scope */
        if (at(p, T_PRECISION)) {
            if (parse_statement(p, 0) != NG_OK) break;
            continue;
        }
        int qual = 0;
        if (accept(p, T_ATTRIBUTE)) qual = 1;
        else if (accept(p, T_UNIFORM)) qual = 2;
        else if (accept(p, T_VARYING)) qual = 3;
        else if (at(p, T_CONST)) { p->i++; qual = 0; }

        if (at(p, T_MEDIUMP) || at(p, T_HIGHP) || at(p, T_LOWP)) {
            /* a precision qualifier may precede a declaration */
            p->i++;
        }
        ng_glsl_type ret = type_of_tok(cur(p)->kind);
        if (ret == NG_TYPE_NONE) { perr(p, "expected a declaration or a function definition"); break; }

        /* function definition?  type name ( ... ) { */
        if (cur(p)->kind == T_VOID || (p->i + 1 < p->lx.n && p->lx.t[p->i + 1].kind == T_IDENT &&
                                       p->i + 2 < p->lx.n && p->lx.t[p->i + 2].kind == T_PUNCT &&
                                       p->lx.t[p->i + 2].text[0] == '(')) {
            p->i++;                        /* type */
            if (!at(p, T_IDENT)) { perr(p, "expected a function name"); break; }
            char fname[32];
            snprintf(fname, sizeof fname, "%s", cur(p)->text);
            p->i++;
            if (!accept_p(p, '(')) { perr(p, "expected '(' after the function name"); break; }
            /* parameter list: [qualifier] type name [, ...] */
            if (!punct(p, ')')) {
                for (;;) {
                    int pqual = 0;
                    if (accept(p, T_ATTRIBUTE)) pqual = 1;
                    else if (accept(p, T_UNIFORM)) pqual = 2;
                    else if (accept(p, T_VARYING)) pqual = 3;
                    if (at(p, T_MEDIUMP) || at(p, T_HIGHP) || at(p, T_LOWP)) p->i++;
                    ng_glsl_type pt = type_of_tok(cur(p)->kind);
                    if (pt == NG_TYPE_NONE) { perr(p, "expected a parameter type"); break; }
                    p->i++;
                    if (!at(p, T_IDENT)) { perr(p, "expected a parameter name"); break; }
                    if (!declare(p, cur(p)->text, pt, pqual)) break;
                    p->i++;
                    if (accept_p(p, ',')) continue;
                    break;
                }
                if (p->failed) break;
            }
            if (!accept_p(p, ')')) { perr(p, "expected ')' after the parameter list"); break; }
            if (punct(p, ';')) { p->i++; continue; }   /* prototype */
            if (!strcmp(fname, "main")) saw_main = 1;
            if (p->failed) break;
            if (parse_block(p) != NG_OK) break;
            continue;
        }
        if (parse_decl(p, qual) != NG_OK) break;
    }
    if (p->failed) return NG_BAD_ARGUMENT;
    if (!saw_main) {
        if (p->log && p->log_cap) snprintf(p->log, p->log_cap, "ERROR: 0:0: no main() function");
        return NG_BAD_ARGUMENT;
    }
    return NG_OK;
}

ng_status ng_glsl_check(const char *src, size_t len, char *log, size_t log_cap) {
    static parser p;      /* static: it is ~100 KB and this runs on one thread */
    return parse_shader(src, len, &p, log, log_cap);
}

ng_status ng_glsl_analyse(const char *vs_src, size_t vs_len, const char *fs_src, size_t fs_len,
                          ng_glsl_program *out, char *log, size_t log_cap) {
    if (!out) return NG_BAD_ARGUMENT;
    memset(out, 0, sizeof *out);
    static parser pv, pf;

    if (parse_shader(vs_src, vs_len, &pv, log, log_cap) != NG_OK) return NG_BAD_ARGUMENT;
    /* record the vertex interface */
    for (int i = 0; i < pv.nsym && out->ndecl < 32; i++) {
        if (pv.sym[i].qualifier == 0) continue;
        out->decl[out->ndecl].type = pv.sym[i].type;
        out->decl[out->ndecl].qualifier = pv.sym[i].qualifier;
        snprintf(out->decl[out->ndecl].name, sizeof out->decl[0].name, "%s", pv.sym[i].name);
        out->ndecl++;
        if (!strcmp(pv.sym[i].name, "a_position")) out->has_position_attr = 1;
        if (!strcmp(pv.sym[i].name, "v_uv")) out->has_varying_uv = 1;
    }
    if (parse_shader(fs_src, fs_len, &pf, log, log_cap) != NG_OK) return NG_BAD_ARGUMENT;
    for (int i = 0; i < pf.nsym && out->ndecl < 32; i++) {
        if (pf.sym[i].qualifier == 0) continue;
        out->decl[out->ndecl].type = pf.sym[i].type;
        out->decl[out->ndecl].qualifier = pf.sym[i].qualifier;
        snprintf(out->decl[out->ndecl].name, sizeof out->decl[0].name, "%s", pf.sym[i].name);
        out->ndecl++;
        if (!strcmp(pf.sym[i].name, "u_color")) out->has_color_uniform = 1;
        if (!strcmp(pf.sym[i].name, "u_tint")) out->has_tint_uniform = 1;
        if (!strcmp(pf.sym[i].name, "u_tex")) out->has_sampler_uniform = 1;
        if (!strcmp(pf.sym[i].name, "v_uv")) out->has_varying_uv = 1;
    }

    /* Classify by the exact fragment assignment shape. */
    int vfs = 0, vfe = 0, ffs = 0, ffe = 0;
    if (!find_main_body(&pv, &vfs)) { if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: vertex main body not found"); return NG_BAD_ARGUMENT; }
    if (!find_main_body(&pf, &ffs)) { if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: fragment main body not found"); return NG_BAD_ARGUMENT; }
    vfe = pv.lx.n; ffe = pf.lx.n;

    int rs = 0, re = 0;
    if (!find_assign(&pf.lx, ffs, ffe, "gl_FragColor", &rs, &re)) {
        if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: fragment main does not assign gl_FragColor");
        return NG_BAD_ARGUMENT;
    }
    static const char *solid[] = {"u_color"};
    static const char *texpat[] = {"texture2D", "(", "u_tex", ",", "v_uv", ")", "*", "u_tint"};
    if (tokens_equal(&pf.lx, rs, re, solid, 1)) {
        out->shape = NG_SHAPE_SOLID_COLOR;
    } else if (tokens_equal(&pf.lx, rs, re, texpat, 8)) {
        out->shape = NG_SHAPE_TEX_TIMES_TINT;
    } else {
        out->shape = NG_SHAPE_UNKNOWN;
        if (log && log_cap)
            snprintf(log, log_cap, "ERROR: 0:0: fragment shape not supported by this backend (recognised: solid uniform colour, texture*tint)");
        return NG_UNSUPPORTED;
    }

    /* The recognised shapes need the matching vertex side. */
    int ps = 0, pe = 0;
    if (!find_assign(&pv.lx, vfs, vfe, "gl_Position", &ps, &pe)) {
        if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: vertex main does not assign gl_Position");
        return NG_BAD_ARGUMENT;
    }
    if (!range_contains(&pv.lx, ps, pe, "a_position")) {
        if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: gl_Position does not use a_position");
        return NG_UNSUPPORTED;
    }
    if (out->shape == NG_SHAPE_TEX_TIMES_TINT) {
        if (!out->has_varying_uv || !out->has_sampler_uniform || !out->has_tint_uniform) {
            if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: texture shape requires v_uv, u_tex and u_tint");
            return NG_UNSUPPORTED;
        }
        int vs2 = 0, ve2 = 0;
        if (!find_assign(&pv.lx, vfs, vfe, "v_uv", &vs2, &ve2) || !range_contains(&pv.lx, vs2, ve2, "a_uv")) {
            if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: v_uv must be assigned from a_uv");
            return NG_UNSUPPORTED;
        }
    } else {
        if (!out->has_color_uniform) {
            if (log && log_cap) snprintf(log, log_cap, "ERROR: 0:0: solid shape requires a u_color uniform");
            return NG_UNSUPPORTED;
        }
    }
    if (log && log_cap) log[0] = 0;
    return NG_OK;
}
