/*

    Bem Shared Compiler Headers:
        lexer.c     source text > tokens
        parser.c    tokens > syntax tree
        cli.h       command-line engine
        out.c       final compilation
        read.c      source file inclusions
    
*/
#ifndef BEM_H
#define BEM_H

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CALL_DEPTH  128
#define MAX_ITERATIONS  100000000LL
#define MAX_REGIONS     256
#define MAX_PASSES      8

static inline void *xmalloc(size_t n) {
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

static inline void *xrealloc(void *p, size_t n) {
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

static inline char *xstrndup(const char *s, size_t n) {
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

extern const SymEntry SYMS[];
extern const size_t NSYMS;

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

bool lex_all(Lexer *l);
const char *token_kind_name(TokKind kind);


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
    S_BLOCK, S_CONST, S_VAR, S_FN, S_ASSIGN, S_IF, S_REPEAT,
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
    struct Fn *next;
} Fn;

typedef struct {
    Stmt **v;
    size_t n, cap;
} StmtList;

typedef struct {
    Token *t;
    size_t n;
    size_t at;
    const char *path;
    Fn *fns;
    jmp_buf jb;
} Parser;

void parse_program(Parser *p, StmtList *prog);
void ast_arena_free(void);


typedef struct {
    unsigned char *data;
    size_t n;
    size_t cap;
    size_t pos;
    bool little;
    unsigned bit_acc;
    int bit_cnt;
} Output;

void out_ensure(Output *o, size_t need);
void out_byte(Output *o, unsigned b);
void out_write(Output *o, const unsigned char *data, size_t n);
void out_repeat(Output *o, unsigned char byte, size_t n);
void out_flush_bits(Output *o);
void out_bits(Output *o, uint64_t v, int nbits);
void out_align_bits(Output *o, size_t unit);
void out_move_to(Output *o, size_t target);
uint64_t out_mask(int width);
void out_fixed(Output *o, uint64_t v, int width);

bool out_save(const Output *o, const char *path);
char *out_default_path(const char *source);


unsigned char *read_source_file(const char *path, size_t *out_n);
unsigned char *read_file_bytes(const char *path, const char *source_path, size_t *out_n);

#endif
