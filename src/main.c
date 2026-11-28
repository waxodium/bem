#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CALL_DEPTH  128
#define MAX_ITERATIONS  100000000LL
#define MAX_REGIONS     256
#define MAX_PASSES      8

static void *xmalloc(size_t n) {
    if (n == 0) {
        n = 1;
    }

    void *p = malloc(n);
    if (!p) {
        fprintf(stderr, "bem: out of memory\n");
        exit(1);
    }

    return p;
}

static void *xrealloc(void *p, size_t n) {
    if (n == 0) {
        n = 1;
    }

    void *q = realloc(p, n);
    if (!q) {
        fprintf(stderr, "bem: out of memory\n");
        exit(1);
    }

    return q;
}

static char *xstrndup(const char *s, size_t n) {
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

enum {
    SYM_NONE = 0,
    SYM_LPAREN, SYM_RPAREN, SYM_LBRACE, SYM_RBRACE,
    SYM_LBRACKET, SYM_RBRACKET, SYM_COMMA, SYM_SEMI, SYM_COLON,
    SYM_PLUS, SYM_MINUS, SYM_STAR, SYM_SLASH, SYM_PERCENT,
    SYM_AMP, SYM_PIPE, SYM_CARET, SYM_TILDE, SYM_SHL, SYM_SHR,
    SYM_BANG, SYM_AMPAMP, SYM_PIPEPIPE,
    SYM_ASSIGN, SYM_EQ, SYM_NE, SYM_LT, SYM_GT, SYM_LE, SYM_GE,
    SYM_PLUS_EQ, SYM_MINUS_EQ, SYM_STAR_EQ, SYM_SLASH_EQ, SYM_PERCENT_EQ,
    SYM_AMP_EQ, SYM_PIPE_EQ, SYM_CARET_EQ, SYM_SHL_EQ, SYM_SHR_EQ
};

typedef struct {
    const char *text;
    int sym;
    size_t len;
} SymEntry;

#define SYM(text, value) {text, value, sizeof(text) - 1}

static const SymEntry SYMS[] = {
    SYM("<<=", SYM_SHL_EQ), SYM(">>=", SYM_SHR_EQ),
    SYM("==", SYM_EQ), SYM("!=", SYM_NE), SYM("<=", SYM_LE), SYM(">=", SYM_GE),
    SYM("<<", SYM_SHL), SYM(">>", SYM_SHR), SYM("&&", SYM_AMPAMP), SYM("||", SYM_PIPEPIPE),
    SYM("+=", SYM_PLUS_EQ), SYM("-=", SYM_MINUS_EQ), SYM("*=", SYM_STAR_EQ),
    SYM("/=", SYM_SLASH_EQ), SYM("%=", SYM_PERCENT_EQ), SYM("&=", SYM_AMP_EQ),
    SYM("|=", SYM_PIPE_EQ), SYM("^=", SYM_CARET_EQ),
    SYM("(", SYM_LPAREN), SYM(")", SYM_RPAREN), SYM("{", SYM_LBRACE), SYM("}", SYM_RBRACE),
    SYM("[", SYM_LBRACKET), SYM("]", SYM_RBRACKET), SYM(",", SYM_COMMA),
    SYM(";", SYM_SEMI), SYM(":", SYM_COLON),
    SYM("+", SYM_PLUS), SYM("-", SYM_MINUS), SYM("*", SYM_STAR), SYM("/", SYM_SLASH),
    SYM("%", SYM_PERCENT), SYM("&", SYM_AMP), SYM("|", SYM_PIPE), SYM("^", SYM_CARET),
    SYM("~", SYM_TILDE), SYM("<", SYM_LT), SYM(">", SYM_GT), SYM("!", SYM_BANG),
    SYM("=", SYM_ASSIGN)
};

static const size_t NSYMS = sizeof(SYMS) / sizeof(SYMS[0]);
typedef enum { TK_EOF, TK_IDENT, TK_INT, TK_STRING, TK_BYTES, TK_SYM } TokKind;
typedef struct {
    TokKind kind;
    int sym;
    const char *text;
    int64_t ival;
    unsigned char *data;
    size_t ndata;
    int line, col;
} Token;

typedef struct {
    const char *src;
    size_t len, pos;
    int line, col;
    const char *path;
    Token *toks;
    size_t n, cap;
    int errors;
} Lexer;

static void lex_push(Lexer *l, Token t) {
    if (l->n == l->cap) {
        if (l->cap == 0) {
            l->cap = 256;
        } else {
            l->cap *= 2;
        }

        l->toks = xrealloc(l->toks, l->cap * sizeof(*l->toks));
    }

    l->toks[l->n++] = t;
}

static void lex_error(Lexer *l, int line, int col, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "bem: %s:%d:%d: error: ", l->path, line, col);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    l->errors++;
}

static char lex_peek_at(const Lexer *l, size_t off) {
    if (l->pos + off < l->len) {
        return l->src[l->pos + off];
    }

    return '\0';
}

static char lex_peek(const Lexer *l) {
    return lex_peek_at(l, 0);
}

static char lex_take(Lexer *l) {
    char c = l->src[l->pos++];
    if (c == '\n') {
        l->line++;
        l->col = 1;
    } else {
        l->col++;
    }

    return c;
}

static bool id_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool id_cont(char c) {
    return id_start(c) || (c >= '0' && c <= '9');
}

static int digit_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void lex_skip_literal(Lexer *l) {
    while (l->pos < l->len) {
        char c = lex_peek(l);
        if (c == '"' || c == '\n' || c == '\r') break;
        lex_take(l);
    }

    if (lex_peek(l) == '"') lex_take(l);
}

static void lex_literal(Lexer *l, TokKind kind, int line, int col) {
    size_t cap = 16, n = 0;
    unsigned char *buf = xmalloc(cap);
    lex_take(l);
    for (;;) {
        char c = lex_peek(l);
        if (c == '\0') {
            free(buf);
            lex_error(l, line, col, "unterminated literal");
            return;
        }

        if (c == '"') {
            lex_take(l);
            break;
        }

        if (c == '\n' || c == '\r') {
            free(buf);
            lex_error(l, line, col, "newline in literal");
            return;
        }

        if (c == '\\') {
            lex_take(l);
            char e = lex_take(l);
            unsigned char out;
            switch (e) {
                case 'n':  out = '\n'; break;
                case 'r':  out = '\r'; break;
                case 't':  out = '\t'; break;
                case '0':  out = '\0'; break;
                case '\\': out = '\\'; break;
                case '"':  out = '"';  break;
                default:
                    lex_error(l, l->line, l->col, "unknown escape '\\%c'", e);
                    free(buf);
                    lex_skip_literal(l);
                    return;
            }

            if (n == cap) {
                cap *= 2;
                buf = xrealloc(buf, cap);
            }

            buf[n++] = out;
            continue;
        }

        if (n == cap) {
            cap *= 2;
            buf = xrealloc(buf, cap);
        }

        buf[n++] = (unsigned char)lex_take(l);
    }

    Token t;
    memset(&t, 0, sizeof t);
    t.kind = kind;
    t.data = buf;
    t.ndata = n;
    t.line = line;
    t.col = col;
    lex_push(l, t);
}

static void lex_number(Lexer *l, int line, int col) {
    int base = 10;
    if (lex_peek(l) == '0') {
        char d = lex_peek_at(l, 1);
        if (d == 'x' || d == 'X') base = 16;
        else if (d == 'b' || d == 'B') base = 2;
        else if (d == 'o' || d == 'O') base = 8;
        if (base != 10) {
            lex_take(l);
            lex_take(l);
        }
    }

    uint64_t value = 0;
    bool any = false;
    bool overflow = false;
    for (;;) {
        char c = lex_peek(l);
        if (c == '_') {
            lex_take(l);
            continue;
        }

        int d = digit_value(c);
        if (d < 0 || d >= base) break;
        any = true;
        if (value > (UINT64_MAX - (uint64_t)d) / (uint64_t)base) overflow = true;
        else value = value * (uint64_t)base + (uint64_t)d;
        lex_take(l);
    }

    if (!any) {
        lex_error(l, line, col, "invalid integer literal");
        return;
    }

    if (overflow || (base == 10 && value > (uint64_t)INT64_MAX)) {
        lex_error(l, line, col, "integer literal out of range");
        return;
    }

    if (id_cont(lex_peek(l))) {
        lex_error(l, line, col, "invalid suffix on integer literal");
        return;
    }

    Token t;
    memset(&t, 0, sizeof t);
    t.kind = TK_INT;
    t.ival = (int64_t)value;
    t.line = line;
    t.col = col;
    lex_push(l, t);
}

static bool lex_all(Lexer *l) {
    while (l->pos < l->len) {
        char c = lex_peek(l);
        int line = l->line, col = l->col;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            lex_take(l);
            continue;
        }

        if (c == '/' && lex_peek_at(l, 1) == '/') {
            while (l->pos < l->len && lex_peek(l) != '\n') lex_take(l);
            continue;
        }

        if (c == '/' && lex_peek_at(l, 1) == '*') {
            lex_take(l);
            lex_take(l);
            bool closed = false;
            while (l->pos < l->len) {
                if (lex_peek(l) == '*' && lex_peek_at(l, 1) == '/') {
                    lex_take(l);
                    lex_take(l);
                    closed = true;
                    break;
                }

                lex_take(l);
            }

            if (!closed) lex_error(l, line, col, "unterminated block comment");
            continue;
        }

        if (c == 'b' && lex_peek_at(l, 1) == '"') {
            lex_take(l);
            lex_literal(l, TK_BYTES, line, col);
            continue;
        }

        if (c == '"') {
            lex_literal(l, TK_STRING, line, col);
            continue;
        }

        if (id_start(c)) {
            size_t start = l->pos;
            while (l->pos < l->len && id_cont(lex_peek(l))) lex_take(l);
            Token t;
            memset(&t, 0, sizeof t);
            t.kind = TK_IDENT;
            t.text = xstrndup(l->src + start, l->pos - start);
            t.line = line;
            t.col = col;
            lex_push(l, t);
            continue;
        }

        if (c >= '0' && c <= '9') {
            lex_number(l, line, col);
            continue;
        }

        bool matched = false;
        for (size_t i = 0; i < NSYMS; i++) {
            size_t slen = SYMS[i].len;
            if (l->pos + slen <= l->len &&
                memcmp(l->src + l->pos, SYMS[i].text, slen) == 0) {
                for (size_t k = 0; k < slen; k++) lex_take(l);
                Token t;
                memset(&t, 0, sizeof t);
                t.kind = TK_SYM;
                t.sym = SYMS[i].sym;
                t.line = line;
                t.col = col;
                lex_push(l, t);
                matched = true;
                break;
            }
        }

        if (matched) continue;
        lex_error(l, line, col, "unexpected character '%c' (0x%02X)", c,
                  (unsigned)(unsigned char)c);
        lex_take(l);
    }

    Token eof;
    memset(&eof, 0, sizeof eof);
    eof.kind = TK_EOF;
    eof.line = l->line;
    eof.col = l->col;
    lex_push(l, eof);
    return l->errors == 0;
}

typedef struct {
    unsigned char *data;
    size_t n;
    size_t cap;
    size_t pos;
    bool little;
    unsigned bit_acc;
    int bit_cnt;
} Output;

static void out_ensure(Output *o, size_t need) {
    if (need <= o->cap) return;
    size_t nc = o->cap;
    if (nc == 0) {
        nc = 1024;
    }

    while (nc < need) {
        if (nc > SIZE_MAX / 2) {
            fprintf(stderr, "bem: output too large\n");
            exit(1);
        }

        nc *= 2;
    }

    o->data = xrealloc(o->data, nc);
    o->cap = nc;
}

static void out_byte(Output *o, unsigned b) {
    out_ensure(o, o->pos + 1);
    if (o->pos + 1 > o->n) {
        memset(o->data + o->n, 0, o->pos + 1 - o->n);
        o->n = o->pos + 1;
    }

    o->data[o->pos++] = (unsigned char)(b & 0xFFu);
}

static void out_write(Output *o, const unsigned char *data, size_t n) {
    if (n == 0) return;
    if (n > SIZE_MAX - o->pos) {
        fprintf(stderr, "bem: output too large\n");
        exit(1);
    }

    size_t end = o->pos + n;
    out_ensure(o, end);
    if (o->pos > o->n) {
        memset(o->data + o->n, 0, o->pos - o->n);
    }
    memcpy(o->data + o->pos, data, n);
    o->pos = end;
    if (end > o->n) o->n = end;
}

static void out_repeat(Output *o, unsigned char byte, size_t n) {
    if (n == 0) return;
    if (n > SIZE_MAX - o->pos) {
        fprintf(stderr, "bem: output too large\n");
        exit(1);
    }

    size_t end = o->pos + n;
    out_ensure(o, end);
    if (o->pos > o->n) {
        memset(o->data + o->n, 0, o->pos - o->n);
    }
    memset(o->data + o->pos, byte, n);
    o->pos = end;
    if (end > o->n) o->n = end;
}

static void out_flush_bits(Output *o) {
    if (o->bit_cnt == 0) return;
    unsigned b = (o->bit_acc << (8 - o->bit_cnt)) & 0xFFu;
    o->bit_acc = 0;
    o->bit_cnt = 0;
    out_byte(o, b);
}

static void out_bits(Output *o, uint64_t v, int nbits) {
    for (int i = nbits - 1; i >= 0; i--) {
        o->bit_acc = (o->bit_acc << 1) | (unsigned)((v >> i) & 1u);
        if (++o->bit_cnt == 8) {
            unsigned b = o->bit_acc & 0xFFu;
            o->bit_acc = 0;
            o->bit_cnt = 0;
            out_byte(o, b);
        }
    }
}

static void out_move_to(Output *o, size_t target);
static void out_align_bits(Output *o, size_t unit) {
    size_t bitpos = o->pos * 8 + (size_t)o->bit_cnt;
    size_t rem = bitpos % unit;
    if (rem == 0) return;
    size_t target = bitpos + (unit - rem);
    size_t byte = target / 8;
    int bit = (int)(target % 8);
    if (byte == o->pos && bit >= o->bit_cnt) {
        o->bit_acc <<= (unsigned)(bit - o->bit_cnt);
        o->bit_cnt = bit;
    } else {
        out_flush_bits(o);
        out_move_to(o, byte);
        o->bit_cnt = bit;
    }
}

static void out_move_to(Output *o, size_t target) {
    out_flush_bits(o);
    if (target > o->n) {
        out_ensure(o, target);
        memset(o->data + o->n, 0, target - o->n);
        o->n = target;
    }

    o->pos = target;
}

static uint64_t out_mask(int width) {
    if (width >= 8) return UINT64_MAX;
    return (1ULL << (unsigned)(width * 8)) - 1ULL;
}

static void out_fixed(Output *o, uint64_t v, int width) {
    out_flush_bits(o);
    if (o->little) {
        for (int i = 0; i < width; i++) out_byte(o, (unsigned)((v >> (8 * i)) & 0xFFu));
    } else {
        for (int i = width - 1; i >= 0; i--) out_byte(o, (unsigned)((v >> (8 * i)) & 0xFFu));
    }
}

typedef struct {
    unsigned char *p;
    size_t n;
} Bytes;

typedef enum { V_INT, V_BOOL, V_BYTES } VKind;
typedef struct {
    VKind kind;
    int64_t i;
    Bytes b;
} Value;

static Value vint(int64_t i) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_INT;
    v.i = i;
    return v;
}

static Value vbool(bool b) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_BOOL;
    if (b) {
        v.i = 1;
    } else {
        v.i = 0;
    }

    return v;
}

static Value vbytes(unsigned char *p, size_t n) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_BYTES;
    v.b.p = p;
    v.b.n = n;
    return v;
}

typedef enum { TY_NONE, TY_INT, TY_UINT, TY_BOOL, TY_BYTE, TY_BYTES } TypeKind;
typedef struct {
    TypeKind kind;
    int bits;
} Type;

typedef enum {
    E_INT, E_BOOL, E_STRING, E_BYTES, E_IDENT,
    E_UNARY, E_BINARY, E_CALL, E_INDEX, E_SLICE, E_INCLUDE, E_META, E_READ_BITS
} ExprKind;

typedef struct Expr Expr;
struct Expr {
    ExprKind kind;
    int line, col;
    int64_t ival;
    const char *name;
    unsigned char *data;
    size_t ndata;
    int op;
    Expr *a, *b, *c;
    Expr **args;
    size_t nargs;
};

typedef struct {
    char *name;
    Type type;
} Param;

typedef enum {
    S_BLOCK, S_CONST, S_VAR, S_FN, S_MACRO, S_ASSIGN, S_IF, S_REPEAT,
    S_FOR, S_WHILE, S_WRITE, S_FILL, S_PAD, S_SEEK, S_SKIP, S_ALIGN,
    S_ALIGNTO, S_EMBED, S_OUTPUT, S_ENDIAN, S_REGION, S_EXPR, S_RETURN
} StmtKind;

enum { WR_BYTE, WR_BITS, WR_WIDTH };
typedef struct Stmt Stmt;
struct Stmt {
    StmtKind kind;
    int line, col;
    const char *name;
    Type type;
    int op;
    Expr *e1, *e2, *e3;
    Stmt **body;
    size_t nbody;
    Stmt *els;
    Stmt *init_stmt;
    Stmt *step_stmt;
    Param *params;
    size_t nparams;
};

typedef struct Fn {
    const char *name;
    Param *params;
    size_t nparams;
    Stmt *body;
    bool is_macro;
    struct Fn *next;
} Fn;

typedef struct {
    Stmt **v;
    size_t n, cap;
} StmtList;

static void stmt_push(StmtList *l, Stmt *s) {
    if (l->n == l->cap) {
        if (l->cap == 0) {
            l->cap = 8;
        } else {
            l->cap *= 2;
        }

        l->v = xrealloc(l->v, l->cap * sizeof(*l->v));
    }

    l->v[l->n++] = s;
}

typedef struct {
    Token *t;
    size_t n;
    size_t at;
    const char *path;
    Fn *fns;
    jmp_buf jb;
} Parser;

static Token *tok_at(Parser *p, size_t off) {
    size_t i = p->at + off;
    if (i >= p->n) i = p->n - 1;
    return &p->t[i];
}

static Token *cur(Parser *p) {
    return tok_at(p, 0);
}

static void perr_at(Parser *p, Token *t, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "bem: %s:%d:%d: error: ", p->path, t->line, t->col);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    longjmp(p->jb, 1);
}

static bool sym_at(Parser *p, size_t off, int s) {
    Token *t = tok_at(p, off);
    return t->kind == TK_SYM && t->sym == s;
}

static bool ident_at(Parser *p, size_t off, const char *s) {
    Token *t = tok_at(p, off);
    return t->kind == TK_IDENT && strcmp(t->text, s) == 0;
}

static bool eat_sym(Parser *p, int s) {
    if (!sym_at(p, 0, s)) return false;
    p->at++;
    return true;
}

static void expect_sym(Parser *p, int s) {
    if (eat_sym(p, s)) return;
    Token *t = cur(p);
    const char *what = "?";
    for (size_t i = 0; i < NSYMS; i++) {
        if (SYMS[i].sym == s) {
            what = SYMS[i].text;
            break;
        }
    }

    if (t->kind == TK_EOF) perr_at(p, t, "unexpected end of file, expected '%s'", what);
    if (t->kind == TK_IDENT) perr_at(p, t, "expected '%s', found '%s'", what, t->text);
    perr_at(p, t, "expected '%s'", what);
}

static bool eat_ident(Parser *p, const char *s) {
    if (!ident_at(p, 0, s)) return false;
    p->at++;
    return true;
}

static Token *expect_ident(Parser *p) {
    Token *t = cur(p);
    if (t->kind != TK_IDENT) {
        if (t->kind == TK_EOF) perr_at(p, t, "unexpected end of file, expected identifier");
        perr_at(p, t, "expected identifier");
    }

    p->at++;
    return t;
}

static bool is_type_start(Parser *p) {
    Token *t = cur(p);
    if (t->kind != TK_IDENT) return false;
    return !strcmp(t->text, "int") || !strcmp(t->text, "uint") ||
           !strcmp(t->text, "bool") || !strcmp(t->text, "byte") ||
           !strcmp(t->text, "bytes");
}

typedef struct ArenaBlock ArenaBlock;
struct ArenaBlock {
    ArenaBlock *next;
    size_t used;
    size_t capacity;
    unsigned char data[];
};

static ArenaBlock *ast_arena;

static void *ast_alloc(size_t size) {
    const size_t alignment = _Alignof(max_align_t);
    size = (size + alignment - 1) & ~(alignment - 1);

    ArenaBlock *block = ast_arena;
    if (!block || size > block->capacity - block->used) {
        size_t capacity = 16384;
        if (size > capacity) capacity = size;
        block = xmalloc(sizeof(*block) + capacity);
        block->next = ast_arena;
        block->used = 0;
        block->capacity = capacity;
        ast_arena = block;
    }

    void *result = block->data + block->used;
    block->used += size;
    memset(result, 0, size);
    return result;
}

static void ast_arena_free(void) {
    while (ast_arena) {
        ArenaBlock *next = ast_arena->next;
        free(ast_arena);
        ast_arena = next;
    }
}

static Expr *new_expr(ExprKind k, Token *t) {
    Expr *e = ast_alloc(sizeof *e);
    e->kind = k;
    if (t) {
        e->line = t->line;
        e->col = t->col;
    }

    return e;
}

static Stmt *new_stmt(StmtKind k, Token *t) {
    Stmt *s = ast_alloc(sizeof *s);
    s->kind = k;
    if (t) {
        s->line = t->line;
        s->col = t->col;
    }

    return s;
}

static Type parse_type(Parser *p) {
    Token *t = expect_ident(p);
    Type ty;
    ty.kind = TY_NONE;
    ty.bits = 0;
    if (!strcmp(t->text, "int"))        ty.kind = TY_INT;
    else if (!strcmp(t->text, "uint"))  ty.kind = TY_UINT;
    else if (!strcmp(t->text, "bool"))  ty.kind = TY_BOOL;
    else if (!strcmp(t->text, "byte"))  ty.kind = TY_BYTE;
    else if (!strcmp(t->text, "bytes")) ty.kind = TY_BYTES;
    else perr_at(p, t, "unknown type '%s'", t->text);
    if ((ty.kind == TY_INT || ty.kind == TY_UINT) && sym_at(p, 0, SYM_LT)) {
        p->at++;
        Token *w = cur(p);
        if (w->kind != TK_INT) perr_at(p, w, "expected integer width");
        p->at++;
        if (w->ival < 1 || w->ival > 64)
            perr_at(p, w, "integer width must be 1..64");
        ty.bits = (int)w->ival;
        expect_sym(p, SYM_GT);
    }

    return ty;
}

static Expr *parse_expr(Parser *p);
static Expr *parse_shift(Parser *p);
static Expr *parse_primary(Parser *p) {
    Token *t = cur(p);
    if (t->kind == TK_INT) {
        p->at++;
        Expr *e = new_expr(E_INT, t);
        e->ival = t->ival;
        return e;
    }

    if (t->kind == TK_STRING) {
        p->at++;
        Expr *e = new_expr(E_STRING, t);
        e->data = t->data;
        e->ndata = t->ndata;
        return e;
    }

    if (t->kind == TK_BYTES) {
        p->at++;
        Expr *e = new_expr(E_BYTES, t);
        e->data = t->data;
        e->ndata = t->ndata;
        return e;
    }

    if (t->kind == TK_IDENT) {
        if (!strcmp(t->text, "true") || !strcmp(t->text, "false")) {
            p->at++;
            Expr *e = new_expr(E_BOOL, t);
            e->ival = 0;
            if (!strcmp(t->text, "true")) {
                e->ival = 1;
            }

            return e;
        }

        if (!strcmp(t->text, "read") && sym_at(p, 1, SYM_LT)) {
            p->at += 2;
            Expr *e = new_expr(E_READ_BITS, t);
            e->a = parse_shift(p);
            expect_sym(p, SYM_GT);
            return e;
        }

        if (sym_at(p, 1, SYM_LPAREN)) {
            if (!strcmp(t->text, "include")) {
                p->at += 2;
                Expr *e = new_expr(E_INCLUDE, t);
                e->a = parse_expr(p);
                expect_sym(p, SYM_RPAREN);
                return e;
            }

            if (!strcmp(t->text, "offset") || !strcmp(t->text, "size")) {
                p->at += 2;
                Expr *e = new_expr(E_META, t);
                e->name = t->text;
                if (!sym_at(p, 0, SYM_RPAREN)) e->a = parse_expr(p);
                expect_sym(p, SYM_RPAREN);
                return e;
            }

            p->at += 2;
            Expr *e = new_expr(E_CALL, t);
            e->name = t->text;
            if (!sym_at(p, 0, SYM_RPAREN)) {
                size_t cap = 4;
                e->args = xmalloc(cap * sizeof(*e->args));
                for (;;) {
                    if (e->nargs == cap) {
                        cap *= 2;
                        e->args = xrealloc(e->args, cap * sizeof(*e->args));
                    }

                    e->args[e->nargs++] = parse_expr(p);
                    if (!eat_sym(p, SYM_COMMA)) break;
                }
            }

            expect_sym(p, SYM_RPAREN);
            return e;
        }

        p->at++;
        Expr *e = new_expr(E_IDENT, t);
        e->name = t->text;
        return e;
    }

    if (sym_at(p, 0, SYM_LPAREN)) {
        p->at++;
        Expr *e = parse_expr(p);
        expect_sym(p, SYM_RPAREN);
        return e;
    }

    if (t->kind == TK_EOF) perr_at(p, t, "unexpected end of file in expression");
    if (t->kind == TK_SYM)
        perr_at(p, t, "unexpected symbol in expression");
    perr_at(p, t, "unexpected token in expression");
    return NULL;
}

static Expr *parse_postfix(Parser *p) {
    Expr *e = parse_primary(p);
    while (sym_at(p, 0, SYM_LBRACKET)) {
        Token *t = cur(p);
        p->at++;
        Expr *lo = parse_expr(p);
        if (eat_sym(p, SYM_COLON)) {
            Expr *hi = parse_expr(p);
            expect_sym(p, SYM_RBRACKET);
            Expr *s = new_expr(E_SLICE, t);
            s->a = e;
            s->b = lo;
            s->c = hi;
            e = s;
        } else {
            expect_sym(p, SYM_RBRACKET);
            Expr *ix = new_expr(E_INDEX, t);
            ix->a = e;
            ix->b = lo;
            e = ix;
        }
    }

    return e;
}

static Expr *parse_unary(Parser *p) {
    Token *t = cur(p);
    if (t->kind == TK_SYM &&
        (t->sym == SYM_BANG || t->sym == SYM_TILDE ||
         t->sym == SYM_PLUS || t->sym == SYM_MINUS)) {
        p->at++;
        Expr *e = new_expr(E_UNARY, t);
        e->op = t->sym;
        e->a = parse_unary(p);
        return e;
    }

    return parse_postfix(p);
}

typedef Expr *(*ParseFn)(Parser *);
static Expr *make_binary(Expr *a, int op, Expr *b) {
    Expr *e = new_expr(E_BINARY, NULL);
    e->op = op;
    e->a = a;
    e->b = b;
    e->line = a->line;
    e->col = a->col;
    return e;
}

static Expr *parse_mul(Parser *p) {
    Expr *e = parse_unary(p);
    for (;;) {
        int op;
        if (sym_at(p, 0, SYM_STAR)) op = SYM_STAR;
        else if (sym_at(p, 0, SYM_SLASH)) op = SYM_SLASH;
        else if (sym_at(p, 0, SYM_PERCENT)) op = SYM_PERCENT;
        else break;
        p->at++;
        e = make_binary(e, op, parse_unary(p));
    }

    return e;
}

static Expr *parse_add(Parser *p) {
    Expr *e = parse_mul(p);
    for (;;) {
        int op;
        if (sym_at(p, 0, SYM_PLUS)) op = SYM_PLUS;
        else if (sym_at(p, 0, SYM_MINUS)) op = SYM_MINUS;
        else break;
        p->at++;
        e = make_binary(e, op, parse_mul(p));
    }

    return e;
}

static Expr *parse_shift(Parser *p) {
    Expr *e = parse_add(p);
    for (;;) {
        int op;
        if (sym_at(p, 0, SYM_SHL)) op = SYM_SHL;
        else if (sym_at(p, 0, SYM_SHR)) op = SYM_SHR;
        else break;
        p->at++;
        e = make_binary(e, op, parse_add(p));
    }

    return e;
}

static Expr *parse_cmp(Parser *p) {
    Expr *e = parse_shift(p);
    for (;;) {
        int op;
        if (sym_at(p, 0, SYM_LT)) op = SYM_LT;
        else if (sym_at(p, 0, SYM_GT)) op = SYM_GT;
        else if (sym_at(p, 0, SYM_LE)) op = SYM_LE;
        else if (sym_at(p, 0, SYM_GE)) op = SYM_GE;
        else break;
        p->at++;
        e = make_binary(e, op, parse_shift(p));
    }

    return e;
}

static Expr *parse_eq(Parser *p) {
    Expr *e = parse_cmp(p);
    for (;;) {
        int op;
        if (sym_at(p, 0, SYM_EQ)) op = SYM_EQ;
        else if (sym_at(p, 0, SYM_NE)) op = SYM_NE;
        else break;
        p->at++;
        e = make_binary(e, op, parse_cmp(p));
    }

    return e;
}

static Expr *parse_bitand(Parser *p) {
    Expr *e = parse_eq(p);
    while (sym_at(p, 0, SYM_AMP)) {
        p->at++;
        e = make_binary(e, SYM_AMP, parse_eq(p));
    }

    return e;
}

static Expr *parse_bitxor(Parser *p) {
    Expr *e = parse_bitand(p);
    while (sym_at(p, 0, SYM_CARET)) {
        p->at++;
        e = make_binary(e, SYM_CARET, parse_bitand(p));
    }

    return e;
}

static Expr *parse_bitor(Parser *p) {
    Expr *e = parse_bitxor(p);
    while (sym_at(p, 0, SYM_PIPE)) {
        p->at++;
        e = make_binary(e, SYM_PIPE, parse_bitxor(p));
    }

    return e;
}

static Expr *parse_logand(Parser *p) {
    Expr *e = parse_bitor(p);
    while (sym_at(p, 0, SYM_AMPAMP)) {
        p->at++;
        e = make_binary(e, SYM_AMPAMP, parse_bitor(p));
    }

    return e;
}

static Expr *parse_expr(Parser *p) {
    Expr *e = parse_logand(p);
    while (sym_at(p, 0, SYM_PIPEPIPE)) {
        p->at++;
        e = make_binary(e, SYM_PIPEPIPE, parse_logand(p));
    }

    return e;
}

static Stmt *parse_statement(Parser *p);
static Stmt *parse_block(Parser *p);
static Stmt *parse_const(Parser *p) {
    Token *t = cur(p);
    p->at++;
    Stmt *s = new_stmt(S_CONST, t);
    s->name = expect_ident(p)->text;
    if (eat_sym(p, SYM_COLON)) s->type = parse_type(p);
    expect_sym(p, SYM_ASSIGN);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_var_decl(Parser *p, bool semicolon) {
    Token *t = cur(p);
    Stmt *s = new_stmt(S_VAR, t);
    s->type = parse_type(p);
    s->name = expect_ident(p)->text;
    if (eat_sym(p, SYM_ASSIGN)) s->e1 = parse_expr(p);
    if (semicolon) expect_sym(p, SYM_SEMI);
    return s;
}

static bool is_assign_op(int sym) {
    switch (sym) {
        case SYM_ASSIGN: case SYM_PLUS_EQ: case SYM_MINUS_EQ:
        case SYM_STAR_EQ: case SYM_SLASH_EQ: case SYM_PERCENT_EQ:
        case SYM_AMP_EQ: case SYM_PIPE_EQ: case SYM_CARET_EQ:
        case SYM_SHL_EQ: case SYM_SHR_EQ:
            return true;
        default:
            return false;
    }
}

static Stmt *parse_assignment(Parser *p, bool semicolon) {
    Token *t = expect_ident(p);
    Stmt *s = new_stmt(S_ASSIGN, t);
    s->name = t->text;
    Token *op = cur(p);
    if (op->kind != TK_SYM || !is_assign_op(op->sym))
        perr_at(p, op, "expected assignment operator");
    p->at++;
    s->op = op->sym;
    s->e1 = parse_expr(p);
    if (semicolon) expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_fn_decl(Parser *p, bool is_macro) {
    Token *t = cur(p);
    p->at++;
    Fn *fn = xmalloc(sizeof *fn);
    memset(fn, 0, sizeof *fn);
    fn->name = expect_ident(p)->text;
    fn->is_macro = is_macro;
    expect_sym(p, SYM_LPAREN);
    size_t cap = 0;
    if (!sym_at(p, 0, SYM_RPAREN)) {
        for (;;) {
            if (fn->nparams == cap) {
                if (cap == 0) {
                    cap = 4;
                } else {
                    cap *= 2;
                }

                fn->params = xrealloc(fn->params, cap * sizeof(*fn->params));
            }

            Param prm;
            prm.type = parse_type(p);
            prm.name = (char *)expect_ident(p)->text;
            fn->params[fn->nparams++] = prm;
            if (!eat_sym(p, SYM_COMMA)) break;
        }
    }

    expect_sym(p, SYM_RPAREN);
    fn->body = parse_block(p);
    StmtKind kind = S_FN;
    if (is_macro) {
        kind = S_MACRO;
    }

    Stmt *s = new_stmt(kind, t);
    s->name = fn->name;
    s->params = fn->params;
    s->nparams = fn->nparams;
    s->body = fn->body->body;
    s->nbody = fn->body->nbody;
    fn->next = p->fns;
    p->fns = fn;
    return s;
}

static Stmt *parse_write(Parser *p, int mode) {
    Token *t = cur(p);
    p->at++;
    Stmt *s = new_stmt(S_WRITE, t);
    s->op = mode;
    expect_sym(p, SYM_LPAREN);
    s->e1 = parse_expr(p);
    if (mode == WR_BITS) {
        expect_sym(p, SYM_COMMA);
        s->e2 = parse_expr(p);
    }

    expect_sym(p, SYM_RPAREN);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_write_width(Parser *p) {
    Token *t = cur(p);
    p->at += 2; /* 'write' '<' */
    Stmt *s = new_stmt(S_WRITE, t);
    s->op = WR_WIDTH;
    s->e2 = parse_shift(p);
    expect_sym(p, SYM_GT);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_align_width(Parser *p) {
    Token *t = cur(p);
    p->at += 2; /* 'alignto' '<' */
    Stmt *s = new_stmt(S_ALIGNTO, t);
    s->e1 = parse_shift(p);
    expect_sym(p, SYM_GT);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_simple_position(Parser *p, StmtKind k) {
    Token *t = cur(p);
    p->at++;
    Stmt *s = new_stmt(k, t);
    expect_sym(p, SYM_LPAREN);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_RPAREN);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_statement(Parser *p) {
    Token *t = cur(p);
    if (sym_at(p, 0, SYM_LBRACE)) return parse_block(p);
    if (t->kind == TK_IDENT) {
        const char *id = t->text;
        if (!strcmp(id, "const")) return parse_const(p);
        if (!strcmp(id, "fn")) return parse_fn_decl(p, false);
        if (!strcmp(id, "macro")) return parse_fn_decl(p, true);
        if (!strcmp(id, "if")) {
            p->at++;
            Stmt *s = new_stmt(S_IF, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            if (eat_ident(p, "else")) {
                if (ident_at(p, 0, "if")) {
                    s->els = parse_statement(p);
                } else {
                    Stmt *eb = parse_block(p);
                    Stmt *wrap = new_stmt(S_BLOCK, t);
                    wrap->body = eb->body;
                    wrap->nbody = eb->nbody;
                    s->els = wrap;
                }
            }

            return s;
        }

        if (!strcmp(id, "repeat")) {
            p->at++;
            Stmt *s = new_stmt(S_REPEAT, t);
            s->e1 = parse_expr(p);
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (!strcmp(id, "while")) {
            p->at++;
            Stmt *s = new_stmt(S_WHILE, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (!strcmp(id, "for")) {
            p->at++;
            Stmt *s = new_stmt(S_FOR, t);
            expect_sym(p, SYM_LPAREN);
            if (!sym_at(p, 0, SYM_SEMI)) {
                if (is_type_start(p)) s->init_stmt = parse_var_decl(p, false);
                else                  s->init_stmt = parse_assignment(p, false);
            }

            expect_sym(p, SYM_SEMI);
            if (!sym_at(p, 0, SYM_SEMI)) s->e1 = parse_expr(p);
            expect_sym(p, SYM_SEMI);
            if (!sym_at(p, 0, SYM_RPAREN)) s->step_stmt = parse_assignment(p, false);
            expect_sym(p, SYM_RPAREN);
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (!strcmp(id, "region")) {
            p->at++;
            Stmt *s = new_stmt(S_REGION, t);
            s->name = expect_ident(p)->text;
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (!strcmp(id, "endian")) {
            p->at++;
            Stmt *s = new_stmt(S_ENDIAN, t);
            if (eat_ident(p, "little")) s->op = 1;
            else if (eat_ident(p, "big")) s->op = 0;
            else perr_at(p, cur(p), "expected 'little' or 'big' after 'endian'");
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (!strcmp(id, "embed") && sym_at(p, 1, SYM_LPAREN)) {
            p->at++;
            Stmt *s = new_stmt(S_EMBED, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (!strcmp(id, "output") && tok_at(p, 1)->kind == TK_STRING) {
            p->at++;
            Stmt *s = new_stmt(S_OUTPUT, t);
            Token *path = cur(p);
            p->at++;
            if (memchr(path->data, '\0', path->ndata))
                perr_at(p, path, "output path contains a NUL byte");
            s->name = xstrndup((const char *)path->data, path->ndata);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (!strcmp(id, "write") && sym_at(p, 1, SYM_LPAREN))   return parse_write(p, WR_BYTE);
        if (!strcmp(id, "write") && sym_at(p, 1, SYM_LT))       return parse_write_width(p);
        if (!strcmp(id, "writebits") && sym_at(p, 1, SYM_LPAREN)) return parse_write(p, WR_BITS);
        if (!strcmp(id, "fill") && sym_at(p, 1, SYM_LPAREN)) {
            p->at++;
            Stmt *s = new_stmt(S_FILL, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_COMMA);
            s->e2 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (!strcmp(id, "pad") && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_PAD);
        if (!strcmp(id, "seek") && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_SEEK);
        if (!strcmp(id, "skip") && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_SKIP);
        if (!strcmp(id, "align") && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_ALIGN);
        if (!strcmp(id, "alignto") && sym_at(p, 1, SYM_LT))
            return parse_align_width(p);
        if (!strcmp(id, "return")) {
            p->at++;
            Stmt *s = new_stmt(S_RETURN, t);
            if (!sym_at(p, 0, SYM_SEMI)) s->e1 = parse_expr(p);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (is_type_start(p)) return parse_var_decl(p, true);
        int next_sym = SYM_NONE;
        if (tok_at(p, 1)->kind == TK_SYM) {
            next_sym = tok_at(p, 1)->sym;
        }

        if (is_assign_op(next_sym)) {
            return parse_assignment(p, true);
        }
    }

    Stmt *s = new_stmt(S_EXPR, t);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_block(Parser *p) {
    Token *t = cur(p);
    expect_sym(p, SYM_LBRACE);
    StmtList list;
    memset(&list, 0, sizeof list);
    while (!sym_at(p, 0, SYM_RBRACE)) {
        if (cur(p)->kind == TK_EOF)
            perr_at(p, cur(p), "unexpected end of file: missing '}'");
        stmt_push(&list, parse_statement(p));
    }

    expect_sym(p, SYM_RBRACE);
    Stmt *s = new_stmt(S_BLOCK, t);
    s->body = list.v;
    s->nbody = list.n;
    return s;
}

typedef struct Binding {
    const char *name;
    Value v;
    Type type;
    bool is_const;
    struct Binding *next;
} Binding;

typedef struct Scope {
    Binding *vars;
    struct Scope *parent;
} Scope;

typedef struct {
    const char *name;
    int64_t off;
    int64_t size;
} Region;

typedef struct {
    Output out;
    Scope *scope;
    Fn *fns;
    Region prev[MAX_REGIONS];
    size_t nprev;
    Region cur[MAX_REGIONS];
    size_t ncur;
    const unsigned char *in;
    size_t in_n, in_pos;
    bool has_input;
    const char *source_path;
    char *output_path;
    int depth;
    int64_t steps;
    bool returning;
    Value ret;
    int pass;
    jmp_buf jb;
} Ctx;

static void rt_error(Ctx *c, int line, int col, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "bem: %s:%d:%d: error: ", c->source_path, line, col);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    longjmp(c->jb, 1);
}

static Binding *lookup(Ctx *c, const char *name) {
    for (Scope *s = c->scope; s; s = s->parent)
        for (Binding *b = s->vars; b; b = b->next)
            if (!strcmp(b->name, name)) return b;
    return NULL;
}

static Region *find_prev_region(Ctx *c, const char *name) {
    for (size_t i = 0; i < c->nprev; i++)
        if (!strcmp(c->prev[i].name, name)) return &c->prev[i];
    return NULL;
}

static Region *find_cur_region(Ctx *c, const char *name) {
    for (size_t i = 0; i < c->ncur; i++)
        if (!strcmp(c->cur[i].name, name)) return &c->cur[i];
    return NULL;
}

static int64_t as_int(Ctx *c, Value v, int line, int col, const char *what) {
    if (v.kind == V_BYTES)
        rt_error(c, line, col, "%s requires an integer, got bytes", what);
    return v.i;
}

static void require_int(Ctx *c, Value v, int line, int col, const char *what) {
    if (v.kind == V_BYTES)
        rt_error(c, line, col, "%s requires an integer, got bytes", what);
}

static Value coerce(Ctx *c, Value v, Type ty, int line, int col) {
    switch (ty.kind) {
        case TY_BYTES:
            if (v.kind != V_BYTES)
                rt_error(c, line, col, "expected a bytes value");
            return v;
        case TY_BOOL:
            require_int(c, v, line, col, "bool");
            return vbool(v.i != 0);
        case TY_BYTE: {
            require_int(c, v, line, col, "byte");
            int bits = ty.bits;
            if (bits == 0) {
                bits = 8;
            }

            uint64_t mask;
            if (bits >= 64) {
                mask = UINT64_MAX;
            } else {
                mask = (1ULL << (unsigned)bits) - 1ULL;
            }

            return vint((int64_t)((uint64_t)v.i & mask));
        }

        case TY_INT:
        case TY_UINT: {
            require_int(c, v, line, col, "integer");
            int bits = ty.bits;
            if (bits == 0) {
                bits = 64;
            }

            if (bits >= 64) return vint(v.i);
            uint64_t mask = (1ULL << (unsigned)bits) - 1ULL;
            uint64_t u = (uint64_t)v.i & mask;
            if (ty.kind == TY_INT && ((u >> (unsigned)(bits - 1)) & 1ull))
                u |= ~mask;
            return vint((int64_t)u);
        }

        case TY_NONE:
        default:
            return v;
    }
}

static unsigned char *load_file(const char *path, const char *source_path, size_t *out_n) {
    FILE *f = fopen(path, "rb");
    char *alt = NULL;
    if (!f && path[0] != '/') {
        const char *slash = strrchr(source_path, '/');
        if (slash) {
            size_t dlen = (size_t)(slash - source_path) + 1;
            alt = xmalloc(dlen + strlen(path) + 1);
            memcpy(alt, source_path, dlen);
            strcpy(alt + dlen, path);
            f = fopen(alt, "rb");
        }
    }

    if (!f) {
        fprintf(stderr, "bem: cannot open '%s': %s\n", path, strerror(errno));
        free(alt);
        return NULL;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "bem: cannot seek in '%s': %s\n", path, strerror(errno));
        fclose(f);
        free(alt);
        return NULL;
    }

    long sz = ftell(f);
    if (sz < 0) {
        fprintf(stderr, "bem: cannot size '%s': %s\n", path, strerror(errno));
        fclose(f);
        free(alt);
        return NULL;
    }

    rewind(f);
    unsigned char *buf = xmalloc((size_t)sz + 1);
    size_t got = fread(buf, 1, (size_t)sz, f);
    bool bad = ferror(f) != 0;
    fclose(f);
    free(alt);
    if (bad || got != (size_t)sz) {
        fprintf(stderr, "bem: error reading '%s'\n", path);
        free(buf);
        return NULL;
    }

    *out_n = got;
    return buf;
}

static Value eval(Ctx *c, Expr *e);
static void exec_stmt(Ctx *c, Stmt *s);
static Value eval_binary(Ctx *c, Expr *e) {
    int line = e->line, col = e->col;
    if (e->op == SYM_AMPAMP || e->op == SYM_PIPEPIPE) {
        Value l = eval(c, e->a);
        require_int(c, l, line, col, "logical operator");
        bool truth = l.i != 0;
        if (e->op == SYM_AMPAMP && !truth) return vbool(false);
        if (e->op == SYM_PIPEPIPE && truth) return vbool(true);
        Value r = eval(c, e->b);
        require_int(c, r, line, col, "logical operator");
        return vbool(r.i != 0);
    }

    Value l = eval(c, e->a);
    Value r = eval(c, e->b);
    int64_t a = as_int(c, l, line, col, "operator");
    int64_t b = as_int(c, r, line, col, "operator");
    switch (e->op) {
        case SYM_PLUS:    return vint((int64_t)((uint64_t)a + (uint64_t)b));
        case SYM_MINUS:   return vint((int64_t)((uint64_t)a - (uint64_t)b));
        case SYM_STAR:    return vint((int64_t)((uint64_t)a * (uint64_t)b));
        case SYM_SLASH:
            if (b == 0) rt_error(c, line, col, "division by zero");
            if (a == INT64_MIN && b == -1) rt_error(c, line, col, "integer overflow");
            return vint(a / b);
        case SYM_PERCENT:
            if (b == 0) rt_error(c, line, col, "modulo by zero");
            if (a == INT64_MIN && b == -1) return vint(0);
            return vint(a % b);
        case SYM_AMP:     return vint(a & b);
        case SYM_PIPE:    return vint(a | b);
        case SYM_CARET:   return vint(a ^ b);
        case SYM_SHL:
            if (b < 0 || b > 63) rt_error(c, line, col, "shift count out of range");
            return vint((int64_t)((uint64_t)a << (unsigned)b));
        case SYM_SHR:
            if (b < 0 || b > 63) rt_error(c, line, col, "shift count out of range");
            return vint((int64_t)((uint64_t)a >> (unsigned)b));
        case SYM_EQ:      return vbool(a == b);
        case SYM_NE:      return vbool(a != b);
        case SYM_LT:      return vbool(a < b);
        case SYM_GT:      return vbool(a > b);
        case SYM_LE:      return vbool(a <= b);
        case SYM_GE:      return vbool(a >= b);
        default:
            rt_error(c, line, col, "internal error: unknown binary operator");
            return vint(0);
    }
}

static Value eval_unary(Ctx *c, Expr *e) {
    Value v = eval(c, e->a);
    int64_t x = as_int(c, v, e->line, e->col, "unary operator");
    switch (e->op) {
        case SYM_BANG:  return vbool(x == 0);
        case SYM_TILDE: return vint(~x);
        case SYM_PLUS:  return vint(x);
        case SYM_MINUS: return vint((int64_t)(0ULL - (uint64_t)x));
        default:
            rt_error(c, e->line, e->col, "internal error: unknown unary operator");
            return vint(0);
    }
}

static void need_input(Ctx *c, int line, int col) {
    if (!c->has_input)
        rt_error(c, line, col, "read operation without an input resource (use include(...) first)");
}

static int64_t read_fixed(Ctx *c, int width, int line, int col) {
    need_input(c, line, col);
    if (c->in_pos + (size_t)width > c->in_n)
        rt_error(c, line, col, "read past end of input resource (%zu bytes left)",
                 c->in_n - c->in_pos);
    uint64_t v = 0;
    if (c->out.little) {
        for (int i = 0; i < width; i++)
            v |= (uint64_t)c->in[c->in_pos + (size_t)i] << (8 * i);
    } else {
        for (int i = 0; i < width; i++)
            v = (v << 8) | (uint64_t)c->in[c->in_pos + (size_t)i];
    }

    c->in_pos += (size_t)width;
    return (int64_t)v;
}

static Value call_builtin(Ctx *c, Expr *e, bool *handled) {
    const char *n = e->name;
    size_t argc = e->nargs;
    int line = e->line, col = e->col;
    *handled = true;
    if (!strcmp(n, "tell")) {
        if (argc != 0) rt_error(c, line, col, "tell() takes no arguments");
        return vint((int64_t)c->out.pos);
    }

    if (!strcmp(n, "readat")) {
        if (argc != 2) rt_error(c, line, col, "readat(position, count) takes 2 arguments");
        need_input(c, line, col);
        Value pv = eval(c, e->args[0]);
        Value cv = eval(c, e->args[1]);
        int64_t pos = as_int(c, pv, line, col, "readat position");
        int64_t count = as_int(c, cv, line, col, "readat count");
        if (pos < 0 || count < 0)
            rt_error(c, line, col, "readat: negative position or count");
        if ((uint64_t)pos + (uint64_t)count > (uint64_t)c->in_n)
            rt_error(c, line, col, "readat: range %lld+%lld is outside the input (%zu bytes)",
                     (long long)pos, (long long)count, c->in_n);
        unsigned char *buf = xmalloc((size_t)count + 1);
        memcpy(buf, c->in + pos, (size_t)count);
        return vbytes(buf, (size_t)count);
    }

    if (!strcmp(n, "readseek")) {
        if (argc != 1) rt_error(c, line, col, "readseek(position) takes 1 argument");
        need_input(c, line, col);
        Value pv = eval(c, e->args[0]);
        int64_t pos = as_int(c, pv, line, col, "readseek position");
        if (pos < 0 || (uint64_t)pos > (uint64_t)c->in_n)
            rt_error(c, line, col, "readseek: position %lld outside the input (%zu bytes)",
                     (long long)pos, c->in_n);
        c->in_pos = (size_t)pos;
        return vint(pos);
    }

    if (!strcmp(n, "readtell")) {
        if (argc != 0) rt_error(c, line, col, "readtell() takes no arguments");
        need_input(c, line, col);
        return vint((int64_t)c->in_pos);
    }

    *handled = false;
    return vint(0);
}

static Value eval_meta(Ctx *c, Expr *e) {
    bool is_offset = !strcmp(e->name, "offset");
    int line = e->line, col = e->col;
    if (!e->a) {
        if (is_offset) rt_error(c, line, col, "offset() requires a region name");
        return vint((int64_t)c->out.n);
    }

    if (e->a->kind == E_IDENT) {
        const char *rn = e->a->name;
        Region *r = find_prev_region(c, rn);
        if (!r) {
            Binding *b = lookup(c, rn);
            if (b && b->v.kind == V_BYTES) {
                if (is_offset)
                    rt_error(c, line, col, "'%s' is a bytes resource, not a region", rn);
                return vint((int64_t)b->v.b.n);
            }

            if (c->pass == 0) return vint(0);
            rt_error(c, line, col, "unknown region or resource '%s'", rn);
        }

        if (is_offset) {
            return vint(r->off);
        }

        return vint(r->size);
    }

    Value v = eval(c, e->a);
    if (is_offset) rt_error(c, line, col, "offset() requires a region name");
    if (v.kind != V_BYTES) rt_error(c, line, col, "size() requires a bytes value");
    return vint((int64_t)v.b.n);
}

static Value call_function(Ctx *c, Expr *e, Fn *fn) {
    if (e->nargs != fn->nparams)
        rt_error(c, e->line, e->col, "function '%s' expects %zu argument(s), got %zu",
                 fn->name, fn->nparams, e->nargs);
    if (c->depth >= MAX_CALL_DEPTH)
        rt_error(c, e->line, e->col, "call depth limit exceeded (recursion?)");
    if (!fn->is_macro && e->kind == E_CALL &&
        (!strcmp(fn->name, "tell") || !strcmp(fn->name, "size")))
        rt_error(c, e->line, e->col, "cannot redefine built-in '%s'", fn->name);
    size_t arg_count = fn->nparams;
    if (arg_count == 0) {
        arg_count = 1;
    }

    Binding *args = xmalloc(arg_count * sizeof(*args));
    for (size_t i = 0; i < fn->nparams; i++) {
        Value v = eval(c, e->args[i]);
        args[i].name = fn->params[i].name;
        args[i].type = fn->params[i].type;
        args[i].v = coerce(c, v, fn->params[i].type, e->args[i]->line, e->args[i]->col);
        args[i].is_const = false;
        if (i + 1 < fn->nparams) {
            args[i].next = &args[i + 1];
        } else {
            args[i].next = NULL;
        }
    }

    Scope sc;
    sc.parent = c->scope;
    if (fn->nparams > 0) {
        sc.vars = args;
    } else {
        sc.vars = NULL;
    }

    c->scope = &sc;
    c->depth++;
    bool outer_returning = c->returning;
    Value outer_ret = c->ret;
    c->returning = false;
    c->ret = vint(0);
    for (size_t i = 0; i < fn->body->nbody; i++) {
        exec_stmt(c, fn->body->body[i]);
        if (c->returning) break;
    }

    Value result = vint(0);
    if (c->returning) {
        result = c->ret;
    }

    c->returning = outer_returning;
    c->ret = outer_ret;
    c->depth--;
    c->scope = sc.parent;
    return result;
}

static Value eval(Ctx *c, Expr *e) {
    switch (e->kind) {
        case E_INT:    return vint(e->ival);
        case E_BOOL:   return vbool(e->ival != 0);
        case E_STRING:
        case E_BYTES:  return vbytes(e->data, e->ndata);
        case E_IDENT: {
            Binding *b = lookup(c, e->name);
            if (!b) rt_error(c, e->line, e->col, "undefined variable '%s'", e->name);
            return b->v;
        }

        case E_UNARY:  return eval_unary(c, e);
        case E_BINARY: return eval_binary(c, e);
        case E_META:   return eval_meta(c, e);
        case E_READ_BITS: {
            int64_t w = as_int(c, eval(c, e->a), e->line, e->col, "read<> width");
            if (w < 1 || w > 64)
                rt_error(c, e->line, e->col, "read<> width must be 1..64");
            int bytes = (int)((w + 7) / 8);
            uint64_t v = (uint64_t)read_fixed(c, bytes, e->line, e->col);
            if (c->out.little) {
                if (w < 64) v &= (1ULL << (unsigned)w) - 1ULL;
            } else {
                v >>= (unsigned)(bytes * 8 - (int)w);
            }

            return vint((int64_t)v);
        }

        case E_INCLUDE: {
            Value pv = eval(c, e->a);
            if (pv.kind != V_BYTES)
                rt_error(c, e->line, e->col, "include(...) requires a string path");
            char *path = xstrndup((const char *)pv.b.p, pv.b.n);
            if (memchr(pv.b.p, '\0', pv.b.n))
                rt_error(c, e->line, e->col, "include path contains a NUL byte");
            size_t n = 0;
            unsigned char *buf = load_file(path, c->source_path, &n);
            free(path);
            if (!buf) rt_error(c, e->line, e->col, "cannot load included resource");
            c->in = buf;
            c->in_n = n;
            c->in_pos = 0;
            c->has_input = true;
            return vbytes(buf, n);
        }

        case E_INDEX: {
            Value base = eval(c, e->a);
            Value idx = eval(c, e->b);
            if (base.kind != V_BYTES)
                rt_error(c, e->line, e->col, "indexing requires a bytes value");
            int64_t i = as_int(c, idx, e->line, e->col, "index");
            if (i < 0 || (uint64_t)i >= (uint64_t)base.b.n)
                rt_error(c, e->line, e->col, "index %lld out of range (0..%zu)",
                         (long long)i, base.b.n);
            return vint((int64_t)base.b.p[i]);
        }

        case E_SLICE: {
            Value base = eval(c, e->a);
            Value lo = eval(c, e->b);
            Value hi = eval(c, e->c);
            if (base.kind != V_BYTES)
                rt_error(c, e->line, e->col, "slicing requires a bytes value");
            int64_t a = as_int(c, lo, e->line, e->col, "slice start");
            int64_t b = as_int(c, hi, e->line, e->col, "slice end");
            if (a < 0 || b < a || (uint64_t)b > (uint64_t)base.b.n)
                rt_error(c, e->line, e->col, "slice [%lld:%lld] out of range (0..%zu)",
                         (long long)a, (long long)b, base.b.n);
            unsigned char *buf = xmalloc((size_t)(b - a) + 1);
            memcpy(buf, base.b.p + a, (size_t)(b - a));
            return vbytes(buf, (size_t)(b - a));
        }

        case E_CALL: {
            bool handled = false;
            Value v = call_builtin(c, e, &handled);
            if (handled) return v;
            Fn *fn = c->fns;
            while (fn && strcmp(fn->name, e->name)) fn = fn->next;
            if (!fn) rt_error(c, e->line, e->col, "undefined function '%s'", e->name);
            return call_function(c, e, fn);
        }

        default:
            rt_error(c, e->line, e->col, "internal error: unknown expression");
            return vint(0);
    }
}

static void exec_if(Ctx *c, Stmt *s) {
    Value cond = eval(c, s->e1);
    require_int(c, cond, s->e1->line, s->e1->col, "if condition");
    Scope sc;
    sc.parent = c->scope;
    sc.vars = NULL;
    c->scope = &sc;
    if (cond.i != 0) {
        for (size_t i = 0; i < s->nbody && !c->returning; i++) exec_stmt(c, s->body[i]);
    } else if (s->els) {
        exec_stmt(c, s->els);
    }

    c->scope = sc.parent;
}

static void exec_loop_body(Ctx *c, Stmt *s) {
    if (++c->steps > MAX_ITERATIONS)
        rt_error(c, s->line, s->col,
                 "loop iteration limit (%lld) exceeded - infinite compile-time loop?",
                 (long long)MAX_ITERATIONS);
    Scope sc;
    sc.parent = c->scope;
    sc.vars = NULL;
    c->scope = &sc;
    for (size_t i = 0; i < s->nbody && !c->returning; i++) exec_stmt(c, s->body[i]);
    c->scope = sc.parent;
}

static void decl_bind(Ctx *c, const char *name, Value v, Type ty,
                      bool is_const, int line, int col) {
    Binding *b = xmalloc(sizeof *b);
    b->name = name;
    b->v = coerce(c, v, ty, line, col);
    b->type = ty;
    b->is_const = is_const;
    b->next = c->scope->vars;
    c->scope->vars = b;
}

static Value apply_assign(Ctx *c, Stmt *s, Binding *b, Value rhs) {
    if (s->op == SYM_ASSIGN) {
        if (b->type.kind == TY_BYTES) {
            if (rhs.kind != V_BYTES)
                rt_error(c, s->line, s->col, "cannot assign an integer to bytes");
            return rhs;
        }

        return coerce(c, rhs, b->type, s->line, s->col);
    }

    int64_t x = as_int(c, b->v, s->line, s->col, "assignment");
    int64_t y = as_int(c, rhs, s->line, s->col, "assignment");
    int64_t r;
    switch (s->op) {
        case SYM_PLUS_EQ:    r = (int64_t)((uint64_t)x + (uint64_t)y); break;
        case SYM_MINUS_EQ:   r = (int64_t)((uint64_t)x - (uint64_t)y); break;
        case SYM_STAR_EQ:    r = (int64_t)((uint64_t)x * (uint64_t)y); break;
        case SYM_SLASH_EQ:
            if (y == 0) rt_error(c, s->line, s->col, "division by zero");
            if (x == INT64_MIN && y == -1) rt_error(c, s->line, s->col, "integer overflow");
            r = x / y;
            break;
        case SYM_PERCENT_EQ:
            if (y == 0) rt_error(c, s->line, s->col, "modulo by zero");
            if (x == INT64_MIN && y == -1) {
                r = 0;
            } else {
                r = x % y;
            }

            break;
        case SYM_AMP_EQ:     r = x & y; break;
        case SYM_PIPE_EQ:    r = x | y; break;
        case SYM_CARET_EQ:   r = x ^ y; break;
        case SYM_SHL_EQ:
            if (y < 0 || y > 63) rt_error(c, s->line, s->col, "shift count out of range");
            r = (int64_t)((uint64_t)x << (unsigned)y);
            break;
        case SYM_SHR_EQ:
            if (y < 0 || y > 63) rt_error(c, s->line, s->col, "shift count out of range");
            r = (int64_t)((uint64_t)x >> (unsigned)y);
            break;
        default:
            rt_error(c, s->line, s->col, "internal error: unknown assignment operator");
            r = 0;
    }

    return coerce(c, vint(r), b->type, s->line, s->col);
}

static void exec_stmt(Ctx *c, Stmt *s) {
    switch (s->kind) {
        case S_BLOCK: {
            Scope sc;
            sc.parent = c->scope;
            sc.vars = NULL;
            c->scope = &sc;
            for (size_t i = 0; i < s->nbody && !c->returning; i++)
                exec_stmt(c, s->body[i]);
            c->scope = sc.parent;
            break;
        }

        case S_CONST:
        case S_VAR: {
            Value v = vint(0);
            if (s->e1 != NULL) {
                v = eval(c, s->e1);
            }

            decl_bind(c, s->name, v, s->type, s->kind == S_CONST, s->line, s->col);
            break;
        }

        case S_FN:
        case S_MACRO:
            break;
        case S_ASSIGN: {
            Binding *b = lookup(c, s->name);
            if (!b) rt_error(c, s->line, s->col, "undefined variable '%s'", s->name);
            if (b->is_const)
                rt_error(c, s->line, s->col, "cannot assign to constant '%s'", s->name);
            Value rhs = eval(c, s->e1);
            b->v = apply_assign(c, s, b, rhs);
            break;
        }

        case S_IF:
            exec_if(c, s);
            break;
        case S_REPEAT: {
            Value nv = eval(c, s->e1);
            int64_t n = as_int(c, nv, s->e1->line, s->e1->col, "repeat count");
            if (n < 0) rt_error(c, s->e1->line, s->e1->col, "negative repeat count");
            for (int64_t i = 0; i < n && !c->returning; i++) exec_loop_body(c, s);
            break;
        }

        case S_WHILE: {
            for (;;) {
                if (c->returning) break;
                Value cond = eval(c, s->e1);
                require_int(c, cond, s->e1->line, s->e1->col, "while condition");
                if (cond.i == 0) break;
                exec_loop_body(c, s);
            }

            break;
        }

        case S_FOR: {
            Scope sc;
            sc.parent = c->scope;
            sc.vars = NULL;
            c->scope = &sc;
            if (s->init_stmt) exec_stmt(c, s->init_stmt);
            for (;;) {
                if (c->returning) break;
                if (s->e1) {
                    Value cond = eval(c, s->e1);
                    require_int(c, cond, s->e1->line, s->e1->col, "for condition");
                    if (cond.i == 0) break;
                }

                exec_loop_body(c, s);
                if (c->returning) break;
                if (s->step_stmt) exec_stmt(c, s->step_stmt);
            }

            c->scope = sc.parent;
            break;
        }

        case S_WRITE: {
            switch (s->op) {
                case WR_BYTE: {
                    Value v = eval(c, s->e1);
                    out_flush_bits(&c->out);
                    if (v.kind == V_BYTES) {
                        out_write(&c->out, v.b.p, v.b.n);
                        break;
                    }

                    int64_t x = v.i;
                    if (x < 0 || x > 255)
                        rt_error(c, s->line, s->col,
                                 "write() takes one byte or a bytes value, %lld is out of range",
                                 (long long)x);
                    out_byte(&c->out, (unsigned)x);
                    break;
                }

                case WR_BITS: {
                    Value vv = eval(c, s->e1);
                    Value nv = eval(c, s->e2);
                    int64_t value = as_int(c, vv, s->line, s->col, "writebits value");
                    int64_t n = as_int(c, nv, s->line, s->col, "writebits count");
                    if (n < 0 || n > 64)
                        rt_error(c, s->line, s->col, "writebits count must be 0..64");
                    out_bits(&c->out, (uint64_t)value, (int)n);
                    break;
                }

                case WR_WIDTH: {
                    int64_t value = as_int(c, eval(c, s->e1), s->line, s->col, "write<> value");
                    int64_t n = as_int(c, eval(c, s->e2), s->line, s->col, "write<> width");
                    if (n < 0 || n > 64)
                        rt_error(c, s->line, s->col, "write<> width must be 0..64");
                    if (n == 0) break;
                    if (n % 8 == 0)
                        out_fixed(&c->out, (uint64_t)value & out_mask((int)n / 8), (int)n / 8);
                    else
                        out_bits(&c->out, (uint64_t)value, (int)n);
                    break;
                }

                default:
                    rt_error(c, s->line, s->col, "internal error: unknown write mode");
            }

            break;
        }

        case S_FILL: {
            Value cv = eval(c, s->e1);
            Value bv = eval(c, s->e2);
            int64_t count = as_int(c, cv, s->line, s->col, "fill count");
            int64_t byte = as_int(c, bv, s->line, s->col, "fill byte");
            if (count < 0) rt_error(c, s->line, s->col, "negative fill count");
            if ((uint64_t)count > (uint64_t)SIZE_MAX)
                rt_error(c, s->line, s->col, "fill count is too large");
            if (byte < 0 || byte > 255)
                rt_error(c, s->line, s->col, "fill byte must be 0..255");
            out_flush_bits(&c->out);
            out_repeat(&c->out, (unsigned char)byte, (size_t)count);
            break;
        }

        case S_PAD: {
            int64_t target = as_int(c, eval(c, s->e1), s->line, s->col, "pad position");
            out_flush_bits(&c->out);
            if (target < 0) rt_error(c, s->line, s->col, "negative pad position");
            if ((uint64_t)target > (uint64_t)c->out.pos)
                out_move_to(&c->out, (size_t)target);
            break;
        }

        case S_SEEK: {
            int64_t target = as_int(c, eval(c, s->e1), s->line, s->col, "seek position");
            if (target < 0) rt_error(c, s->line, s->col, "negative seek position");
            out_move_to(&c->out, (size_t)target);
            break;
        }

        case S_SKIP: {
            int64_t n = as_int(c, eval(c, s->e1), s->line, s->col, "skip amount");
            if (n < 0) rt_error(c, s->line, s->col, "negative skip amount");
            if ((uint64_t)c->out.pos + (uint64_t)n > (uint64_t)SIZE_MAX)
                rt_error(c, s->line, s->col, "skip would overflow the output position");
            out_move_to(&c->out, c->out.pos + (size_t)n);
            break;
        }

        case S_ALIGNTO: {
            int64_t a = as_int(c, eval(c, s->e1), s->line, s->col, "alignment");
            if (a <= 0) rt_error(c, s->line, s->col, "alignto<> alignment must be positive");
            out_align_bits(&c->out, (size_t)a);
            break;
        }

        case S_ALIGN: {
            int64_t a = as_int(c, eval(c, s->e1), s->line, s->col, "alignment");
            if (a <= 0) rt_error(c, s->line, s->col, "alignment must be positive");
            out_flush_bits(&c->out);
            size_t p = c->out.pos;
            size_t rem = p % (size_t)a;
            if (rem) out_move_to(&c->out, p + ((size_t)a - rem));
            break;
        }

        case S_EMBED: {
            Value pv = eval(c, s->e1);
            if (pv.kind != V_BYTES)
                rt_error(c, s->line, s->col, "embed(...) requires a string path");
            if (memchr(pv.b.p, '\0', pv.b.n))
                rt_error(c, s->line, s->col, "embed path contains a NUL byte");
            char *path = xstrndup((const char *)pv.b.p, pv.b.n);
            size_t n = 0;
            unsigned char *buf = load_file(path, c->source_path, &n);
            free(path);
            if (!buf) rt_error(c, s->line, s->col, "cannot load embedded resource");
            out_flush_bits(&c->out);
            out_write(&c->out, buf, n);
            free(buf);
            break;
        }

        case S_OUTPUT: {
            free(c->output_path);
            c->output_path = xstrndup(s->name, strlen(s->name));
            break;
        }

        case S_ENDIAN:
            out_flush_bits(&c->out);
            c->out.little = (s->op == 1);
            break;
        case S_REGION: {
            if (find_cur_region(c, s->name))
                rt_error(c, s->line, s->col, "region '%s' declared twice", s->name);
            if (c->ncur >= MAX_REGIONS)
                rt_error(c, s->line, s->col, "too many regions (max %d)", MAX_REGIONS);
            out_flush_bits(&c->out);
            int64_t start = (int64_t)c->out.pos;
            Scope sc;
            sc.parent = c->scope;
            sc.vars = NULL;
            c->scope = &sc;
            for (size_t i = 0; i < s->nbody && !c->returning; i++)
                exec_stmt(c, s->body[i]);
            c->scope = sc.parent;
            out_flush_bits(&c->out);
            c->cur[c->ncur].name = s->name;
            c->cur[c->ncur].off = start;
            c->cur[c->ncur].size = (int64_t)c->out.pos - start;
            c->ncur++;
            break;
        }

        case S_EXPR: {
            Value v = eval(c, s->e1);
            if (v.kind == V_BYTES)
                rt_error(c, s->line, s->col,
                         "expression statement produces bytes; use writebytes/embed/write");
            break;
        }

        case S_RETURN: {
            if (s->e1 != NULL) {
                c->ret = eval(c, s->e1);
            } else {
                c->ret = vint(0);
            }

            c->returning = true;
            break;
        }

        default:
            rt_error(c, s->line, s->col, "internal error: unknown statement");
    }
}

static void exec_program(Ctx *c, Stmt **v, size_t n) {
    Scope root;
    root.parent = NULL;
    root.vars = NULL;
    c->scope = &root;
    for (size_t i = 0; i < n && !c->returning; i++) exec_stmt(c, v[i]);
    c->scope = NULL;
}

static bool same_regions(Ctx *c) {
    if (c->ncur != c->nprev) return false;
    for (size_t i = 0; i < c->ncur; i++) {
        if (strcmp(c->cur[i].name, c->prev[i].name)) return false;
        if (c->cur[i].off != c->prev[i].off) return false;
        if (c->cur[i].size != c->prev[i].size) return false;
    }

    return true;
}

static void usage(FILE *f) {
    fprintf(f,
        "Usage: bem [options] <source.bem>\n"
        "\n"
        "Options:\n"
        "  -o, --output FILE   Write the binary to FILE (overrides 'output')\n"
        "  -c, --check         Parse and evaluate, but do not write output\n"
        "  -t, --tokens        Dump lexer tokens\n"
        "  -h, --help          Show this help\n"
        "  -V, --version       Show version\n");
}

typedef struct {
    const char *source;
    const char *out_path;
    bool check;
    bool dump_tokens;
} Options;

static bool parse_options(int argc, char **argv, Options *o) {
    memset(o, 0, sizeof *o);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage(stdout);
            exit(0);
        }

        if (!strcmp(a, "-V") || !strcmp(a, "--version")) {
            printf("bem 0.4.0 (musl static build)\n");
            exit(0);
        }

        if (!strcmp(a, "-c") || !strcmp(a, "--check")) {
            o->check = true;
            continue;
        }

        if (!strcmp(a, "-t") || !strcmp(a, "--tokens")) {
            o->dump_tokens = true;
            continue;
        }

        if (!strcmp(a, "-o") || !strcmp(a, "--output")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "bem: %s requires an argument\n", a);
                return false;
            }

            o->out_path = argv[++i];
            continue;
        }

        if (a[0] == '-' && a[1] != '\0') {
            fprintf(stderr, "bem: unknown option '%s'\n", a);
            return false;
        }

        if (o->source) {
            fprintf(stderr, "bem: only one input file is accepted\n");
            return false;
        }

        o->source = a;
    }

    if (!o->source) {
        fprintf(stderr, "bem: no input file specified (try --help)\n");
        return false;
    }

    return true;
}

int main(int argc, char **argv) {
    Options opt;
    if (!parse_options(argc, argv, &opt)) return 2;
    FILE *f = fopen(opt.source, "rb");
    if (!f) {
        fprintf(stderr, "bem: cannot open '%s': %s\n", opt.source, strerror(errno));
        return 1;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    if (size < 0) {
        fprintf(stderr, "bem: cannot size '%s'\n", opt.source);
        fclose(f);
        return 1;
    }

    char *src = xmalloc((size_t)size + 1);
    size_t got = fread(src, 1, (size_t)size, f);
    bool read_ok = !ferror(f);
    fclose(f);
    if (!read_ok) {
        fprintf(stderr, "bem: error reading '%s'\n", opt.source);
        free(src);
        return 1;
    }

    src[got] = '\0';
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.src = src;
    lx.len = got;
    lx.line = 1;
    lx.col = 1;
    lx.path = opt.source;
    if (!lex_all(&lx)) {
        free(src);
        return 1;
    }

    if (opt.dump_tokens) {
        static const char *kinds[] = {"EOF", "IDENT", "INT", "STRING", "BYTES", "SYM"};
        for (size_t i = 0; i < lx.n; i++) {
            Token *t = &lx.toks[i];
            fprintf(stderr, "%4d:%-3d %-7s ", t->line, t->col, kinds[t->kind]);
            if (t->kind == TK_IDENT) fprintf(stderr, "%s", t->text);
            else if (t->kind == TK_INT) fprintf(stderr, "%lld", (long long)t->ival);
            else if (t->kind == TK_STRING || t->kind == TK_BYTES) {
                fputc('"', stderr);
                for (size_t k = 0; k < t->ndata; k++) {
                    unsigned char ch = t->data[k];
                    if (ch >= 32 && ch < 127) fputc(ch, stderr);
                    else fprintf(stderr, "\\x%02X", ch);
                }

                fputc('"', stderr);
            } else if (t->kind == TK_SYM) {
                for (size_t k = 0; k < NSYMS; k++)
                    if (SYMS[k].sym == t->sym) fprintf(stderr, "%s", SYMS[k].text);
            }

            fputc('\n', stderr);
        }
    }

    Parser p;
    memset(&p, 0, sizeof p);
    p.t = lx.toks;
    p.n = lx.n;
    p.path = opt.source;
    StmtList prog;
    memset(&prog, 0, sizeof prog);
    if (setjmp(p.jb)) {
        free(src);
        ast_arena_free();
        return 1;
    }

    while (cur(&p)->kind != TK_EOF)
        stmt_push(&prog, parse_statement(&p));
    Ctx c;
    memset(&c, 0, sizeof c);
    c.fns = p.fns;
    c.source_path = opt.source;
    c.out.little = true;
    c.ret = vint(0);
    if (setjmp(c.jb)) {
        free(src);
        ast_arena_free();
        return 1;
    }

    for (int pass = 0; pass < MAX_PASSES; pass++) {
        c.pass = pass;
        c.out.n = 0;
        c.out.pos = 0;
        c.out.bit_acc = 0;
        c.out.bit_cnt = 0;
        c.out.little = true;
        c.ncur = 0;
        c.steps = 0;
        c.returning = false;
        c.ret = vint(0);
        c.depth = 0;
        c.has_input = false;
        c.in_pos = 0;
        exec_program(&c, prog.v, prog.n);
        out_flush_bits(&c.out);
        if (pass > 0 && same_regions(&c)) break;
        c.nprev = c.ncur;
        memcpy(c.prev, c.cur, c.ncur * sizeof(c.prev[0]));
        if (pass == MAX_PASSES - 1)
            fprintf(stderr, "bem: warning: region layout did not converge after %d passes\n",
                    MAX_PASSES);
    }

    int rc = 0;
    if (!opt.check) {
        const char *out_path = opt.out_path;
        char *derived = NULL;
        if (!out_path && c.output_path) out_path = c.output_path;
        if (!out_path) {
            size_t n = strlen(opt.source);
            derived = xmalloc(n + 5);
            memcpy(derived, opt.source, n);
            memcpy(derived + n, ".bin", 5);
            out_path = derived;
        }

        FILE *of = fopen(out_path, "wb");
        if (!of) {
            fprintf(stderr, "bem: cannot create '%s': %s\n", out_path, strerror(errno));
            rc = 1;
        } else {
            size_t written = fwrite(c.out.data, 1, c.out.n, of);
            if (written != c.out.n || fclose(of) != 0) {
                fprintf(stderr, "bem: error writing '%s'\n", out_path);
                rc = 1;
            }
        }

        free(derived);
    }

    free(src);
    free(c.out.data);
    free(c.output_path);
    ast_arena_free();
    return rc;
}
