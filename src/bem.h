#ifndef BEM_H
#define BEM_H

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "error.h"

#define BVERSION "v0.1 binder"
#define MAX_CALL_DEPTH 128
#define MAX_ITERATIONS 100000000LL
#define MAX_REGIONS 256
#define MAX_PASSES 8

static inline _Noreturn void xalloc_fail(void) {
  error_exit(ERR_INTERNAL_CONSISTENCY, ERR_MSG_OUT_OF_MEMORY);
}

static inline size_t xchecked_add(size_t a, size_t b) {
  if (b > SIZE_MAX - a) {
    xalloc_fail();
  }

  return a + b;
}

static inline size_t xchecked_mul(size_t a, size_t b) {
  if (a != 0 && b > SIZE_MAX / a) {
    xalloc_fail();
  }

  return a * b;
}

static inline void *xmalloc(size_t n) {
  if (n == 0) {
    n = 1;
  }

  void *p = malloc(n);
  if (!p) {
    xalloc_fail();
  }

  return p;
}

static inline void *xrealloc(void *p, size_t n) {
  if (n == 0) {
    n = 1;
  }

  void *q = realloc(p, n);
  if (!q) {
    xalloc_fail();
  }

  return q;
}

static inline void *xmalloc_array(size_t count, size_t size) {
  return xmalloc(xchecked_mul(count, size));
}

static inline void *xrealloc_array(void *p, size_t count, size_t size) {
  return xrealloc(p, xchecked_mul(count, size));
}

static inline size_t xgrow_cap(size_t cap, size_t initial) {
  if (cap == 0) {
    return initial;
  }

  if (cap > SIZE_MAX / 2) {
    xalloc_fail();
  }

  return cap * 2;
}

static inline char *xstrndup(const char *s, size_t n) {
  char *p = xmalloc(xchecked_add(n, 1));
  memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

enum {
  SYM_NONE = 0,
  SYM_LPAREN,
  SYM_RPAREN,
  SYM_LBRACE,
  SYM_RBRACE,
  SYM_LBRACKET,
  SYM_RBRACKET,
  SYM_COMMA,
  SYM_SEMI,
  SYM_COLON,
  SYM_DOT,
  SYM_PLUS,
  SYM_MINUS,
  SYM_STAR,
  SYM_SLASH,
  SYM_PERCENT,
  SYM_AMP,
  SYM_PIPE,
  SYM_CARET,
  SYM_TILDE,
  SYM_SHL,
  SYM_SHR,
  SYM_BANG,
  SYM_AMPAMP,
  SYM_PIPEPIPE,
  SYM_ASSIGN,
  SYM_EQ,
  SYM_NE,
  SYM_LT,
  SYM_GT,
  SYM_LE,
  SYM_GE,
  SYM_PLUS_EQ,
  SYM_MINUS_EQ,
  SYM_STAR_EQ,
  SYM_SLASH_EQ,
  SYM_PERCENT_EQ,
  SYM_AMP_EQ,
  SYM_PIPE_EQ,
  SYM_CARET_EQ,
  SYM_SHL_EQ,
  SYM_SHR_EQ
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
  bool is_unsigned;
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

void lex_all(Lexer *l);
const char *token_kind_name(TokKind kind);

typedef enum {
  KW_NONE = 0,
  KW_INT,
  KW_UINT,
  KW_BOOL,
  KW_BYTE,
  KW_BYTES,
  KW_TRUE,
  KW_FALSE,
  KW_READ,
  KW_READBITS,
  KW_INCLUDE,
  KW_OFFSET,
  KW_SIZE,
  KW_CONST,
  KW_FN,
  KW_IF,
  KW_ELSE,
  KW_REPEAT,
  KW_WHILE,
  KW_FOR,
  KW_REGION,
  KW_ENDIAN,
  KW_LITTLE,
  KW_BIG,
  KW_OUTPUT,
  KW_WRITE,
  KW_WRITEBITS,
  KW_FILL,
  KW_PAD,
  KW_SEEK,
  KW_SKIP,
  KW_ALIGN,
  KW_ALIGNTO,
  KW_RETURN,
  KW_IMPORT,
  KW_EXPORT,
  KW_AS,
  KW_FROM
} Keyword;

typedef struct {
  const char *text;
  Keyword kw;
} KwEntry;

extern const KwEntry KWS[];
extern const size_t NKWS;

Keyword keyword_lookup(const char *text);

typedef struct {
  unsigned char *p;
  size_t n;
} Bytes;

typedef enum { V_INT, V_BOOL, V_BYTES } VKind;
typedef struct {
  VKind kind;
  int64_t i;
  Bytes b;
  bool is_unsigned;
  int bits;
} Value;

typedef enum { TY_NONE, TY_INT, TY_UINT, TY_BOOL, TY_BYTE, TY_BYTES } TypeKind;
typedef struct {
  TypeKind kind;
  int bits;
} Type;

typedef enum {
  E_INT,
  E_BOOL,
  E_STRING,
  E_BYTES,
  E_IDENT,
  E_UNARY,
  E_BINARY,
  E_CALL,
  E_INDEX,
  E_SLICE,
  E_INCLUDE,
  E_META,
  E_READ_BYTES,
  E_READ_BITS
} ExprKind;

typedef struct Expr Expr;
struct Expr {
  ExprKind kind;
  int line, col;
  int64_t ival;
  bool is_unsigned;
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
  S_BLOCK,
  S_CONST,
  S_VAR,
  S_FN,
  S_ASSIGN,
  S_IF,
  S_REPEAT,
  S_FOR,
  S_WHILE,
  S_WRITE,
  S_FILL,
  S_PAD,
  S_SEEK,
  S_SKIP,
  S_ALIGN,
  S_ALIGNTO,
  S_OUTPUT,
  S_INCLUDE,
  S_ENDIAN,
  S_REGION,
  S_EXPR,
  S_RETURN,
  S_IMPORT,
  S_NAMESPACE
} StmtKind;

typedef struct {
  const char *module_name;
  const char *local_name;
  Type type;
  bool is_fn;
} ImportBinding;

enum { WR_BYTE, WR_BITS, WR_WIDTH };
typedef struct Stmt Stmt;
struct Stmt {
  StmtKind kind;
  int line, col;
  const char *name;
  Type type;
  int op;
  bool exported;
  Expr *e1, *e2, *e3;
  Stmt **body;
  size_t nbody;
  Stmt *els;
  Stmt *init_stmt;
  Stmt *step_stmt;
  Param *params;
  size_t nparams;
  const char *module_prefix;
  const char *alias;
  ImportBinding *imports;
  size_t nimports;
  Stmt **module_prog;
  size_t nmodule;
};

typedef struct Fn {
  const char *name;
  const char *ns;
  bool exported;
  Param *params;
  size_t nparams;
  Stmt *body;
  struct Fn *next;
} Fn;

typedef struct Decl {
  const char *name;
  struct Decl *next;
} Decl;

typedef struct {
  Stmt **v;
  size_t n, cap;
} StmtList;

typedef struct Dep Dep;
struct Dep {
  char *path;
  StmtList prog;
  Fn *fns;
  bool inert;
  bool required;
  bool visiting;
  bool fns_registered;
  bool owns_prog;
  Dep *next;
};

typedef struct {
  Token *t;
  size_t n;
  size_t at;
  const char *path;
  Fn *fns;
  Decl *decls;
  const char *ns;
  bool root;
  bool nested;
  bool started;
  bool saw_output;
} Parser;

void parse_program(Parser *p, StmtList *prog);
void ast_arena_free(void);

typedef struct ExplicitModule ExplicitModule;
struct ExplicitModule {
  char *identity;
  char *path;
  ExplicitModule *next;
};

bool explicit_modules_active(void);
void explicit_modules_begin(char *const *paths, size_t npaths);
void explicit_modules_end(void);
const char *explicit_module_path(const char *identity);
ExplicitModule *explicit_module_head(void);
char *module_identity(const char *path);

void include_push(Interp *interp, char *path);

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
void out_seek_bits(Output *o, size_t target);
void out_align_bits(Output *o, size_t unit);
void out_move_to(Output *o, size_t target);
uint64_t out_mask(int width);
void out_fixed(Output *o, uint64_t v, int width);

bool out_save(const Output *o, const char *path);
char *out_default_path(const char *source);

void dep_graph_load(const char *root_path, StmtList *root_prog);
Dep *dep_find(const char *path);
void dep_graph_free(void);

unsigned char *read_source_file(const char *path, size_t *out_n);

void canon_path(char *out, size_t cap, const char *path);
unsigned char *read_path_bytes(const char *path, size_t *out_n);
unsigned char *read_path_bytes_quiet(const char *path, size_t *out_n);
char *read_resolve_path(const char *path, const char *source_path);
unsigned char *read_file_bytes(const char *path, const char *source_path,
                               size_t *out_n);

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

typedef struct Interp {
  Output out;
  Scope *scope;
  Fn *fns;
  Region prev[MAX_REGIONS];
  size_t nprev;
  Region cur[MAX_REGIONS];
  size_t ncur;
  const unsigned char *in;
  size_t in_n, in_pos;
  size_t in_bit;
  bool has_input;
  const char *source_path;
  const char *ns;
  char *output_path;
  char **inc_paths;
  size_t ninc, capinc;
  int depth;
  int64_t steps;
  bool returning;
  Value ret;
  int pass;
} Interp;

typedef void (*StmtEmitFn)(Interp *interp, Stmt *stmt);

typedef struct {
  StmtKind kind;
  StmtEmitFn emit;
} StmtEmitter;

void stmt_emit_define(StmtKind kind, StmtEmitFn emit);
bool stmt_emit_run(Interp *interp, Stmt *stmt);

Value vint(int64_t i);
Value vbool(bool b);
Value vbytes(unsigned char *p, size_t n);
ErrorStatus lex_error(const char *path, int line, int col, enum ErrorCode code,
                      const char *fmt, ...);
_Noreturn void parse_error(const char *path, int line, int col,
                           enum ErrorCode code, const char *fmt, ...);
_Noreturn void codegen_error(Interp *interp, int line, int col,
                             enum ErrorCode code, const char *fmt, ...);
_Noreturn void runtime_error(Interp *interp, int line, int col,
                             enum ErrorCode code, const char *fmt, ...);
_Noreturn void io_error(const char *path, enum ErrorCode code, const char *fmt,
                        ...);

Binding *lookup(Interp *interp, const char *name);
Region *find_prev_region(Interp *interp, const char *name);
int64_t as_int(Interp *interp, Value v, int line, int col, const char *what);
void need_input(Interp *interp, int line, int col);
int64_t read_fixed(Interp *interp, int width, int line, int col);
int64_t read_bits(Interp *interp, int nbits, int line, int col);
void exec_stmt(Interp *interp, Stmt *stmt);
Value eval(Interp *interp, Expr *e);

typedef struct {
  const char *name;
  Type type;
  bool has_initial;
  Value initial;
} BuiltinParam;

typedef struct Builtin Builtin;
typedef Value (*BuiltinFn)(Interp *interp, Expr *e);
struct Builtin {
  const char *name;
  const BuiltinParam *params;
  size_t nparams;
  Value result;
  const char *arity_error;
  BuiltinFn fn;
};

void builtin_define(const Builtin *b);
const Builtin *builtin_find(const char *name);
size_t builtin_count(void);
const Builtin *builtin_at(size_t i);
void builtin_free(void);

Value builtin_call(Interp *interp, Expr *e, bool *handled);
Value builtin_meta(Interp *interp, Expr *e);
Value builtin_include(Interp *interp, Expr *e);
Value builtin_read_bytes(Interp *interp, Expr *e);
Value builtin_read_bits(Interp *interp, Expr *e);

#endif
