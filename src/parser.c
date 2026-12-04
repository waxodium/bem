#include "bem.h"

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

static Token *tok_at(Parser *p, size_t off) {
    size_t i = p->at + off;
    if (i >= p->n) i = p->n - 1;
    return &p->t[i];
}

static Token *cur(Parser *p) {
    return tok_at(p, 0);
}

static void perr_at(Parser *p, Token *t, enum ErrorCode code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    parse_verror(p->path, t->line, t->col, code, fmt, ap);
    va_end(ap);
    longjmp(p->jb, 1);
}

static bool sym_at(Parser *p, size_t off, int s) {
    Token *t = tok_at(p, off);
    return t->kind == TK_SYM && t->sym == s;
}

static Keyword tok_kw(Parser *p, size_t off) {
    Token *t = tok_at(p, off);
    if (t->kind != TK_IDENT) return KW_NONE;
    return keyword_lookup(t->text);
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

    if (t->kind == TK_EOF)
        perr_at(p, t, ERR_PARSE_UNEXPECTED_EOF, ERR_MSG_PARSE_UNEXPECTED_EOF, what);
    if (t->kind == TK_IDENT)
        perr_at(p, t, ERR_PARSE_EXPECTED_TOKEN, ERR_MSG_PARSE_EXPECTED_TOKEN, what, t->text);
    perr_at(p, t, ERR_PARSE_EXPECTED, ERR_MSG_PARSE_EXPECTED, what);
}

static bool eat_kw(Parser *p, Keyword k) {
    if (tok_kw(p, 0) != k) return false;
    p->at++;
    return true;
}

static Token *expect_ident(Parser *p) {
    Token *t = cur(p);
    if (t->kind != TK_IDENT) {
        if (t->kind == TK_EOF)
            perr_at(p, t, ERR_PARSE_EOF_IDENT, ERR_MSG_PARSE_EOF_IDENT);
        perr_at(p, t, ERR_PARSE_EXPECTED_IDENT, ERR_MSG_PARSE_EXPECTED_IDENT);
    }

    p->at++;
    return t;
}

static bool is_type_start(Parser *p) {
    Keyword k = tok_kw(p, 0);
    return k == KW_INT || k == KW_UINT || k == KW_BOOL ||
           k == KW_BYTE || k == KW_BYTES;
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

void ast_arena_free(void) {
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
    switch (keyword_lookup(t->text)) {
        case KW_INT:   ty.kind = TY_INT; break;
        case KW_UINT:  ty.kind = TY_UINT; break;
        case KW_BOOL:  ty.kind = TY_BOOL; break;
        case KW_BYTE:  ty.kind = TY_BYTE; break;
        case KW_BYTES: ty.kind = TY_BYTES; break;
        default: perr_at(p, t, ERR_PARSE_UNKNOWN_TYPE, ERR_MSG_PARSE_UNKNOWN_TYPE, t->text);
    }
    if ((ty.kind == TY_INT || ty.kind == TY_UINT) && sym_at(p, 0, SYM_LT)) {
        p->at++;
        Token *w = cur(p);
        if (w->kind != TK_INT)
            perr_at(p, w, ERR_PARSE_EXPECTED_WIDTH, ERR_MSG_PARSE_EXPECTED_WIDTH);
        p->at++;
        if (w->ival < 1 || w->ival > 64)
            perr_at(p, w, ERR_PARSE_WIDTH_RANGE, ERR_MSG_PARSE_WIDTH_RANGE);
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
        Keyword kw = keyword_lookup(t->text);
        if (kw == KW_TRUE || kw == KW_FALSE) {
            p->at++;
            Expr *e = new_expr(E_BOOL, t);
            e->ival = 0;
            if (kw == KW_TRUE) {
                e->ival = 1;
            }

            return e;
        }

        if (kw == KW_READ && sym_at(p, 1, SYM_LT)) {
            p->at += 2;
            Expr *e = new_expr(E_READ_BYTES, t);
            e->a = parse_shift(p);
            expect_sym(p, SYM_GT);
            return e;
        }

        if (kw == KW_READBITS && sym_at(p, 1, SYM_LT)) {
            p->at += 2;
            Expr *e = new_expr(E_READ_BITS, t);
            e->a = parse_shift(p);
            expect_sym(p, SYM_GT);
            return e;
        }

        if (sym_at(p, 1, SYM_LPAREN)) {
            if (kw == KW_INCLUDE) {
                p->at += 2;
                Expr *e = new_expr(E_INCLUDE, t);
                e->a = parse_expr(p);
                expect_sym(p, SYM_RPAREN);
                return e;
            }

            if (kw == KW_OFFSET || kw == KW_SIZE) {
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

    if (t->kind == TK_EOF)
        perr_at(p, t, ERR_PARSE_UNEXPECTED_EOF_EXPR, ERR_MSG_PARSE_UNEXPECTED_EOF_EXPR);
    if (t->kind == TK_SYM)
        perr_at(p, t, ERR_PARSE_UNEXPECTED_SYMBOL, ERR_MSG_PARSE_UNEXPECTED_SYMBOL);
    perr_at(p, t, ERR_PARSE_UNEXPECTED_TOKEN, ERR_MSG_PARSE_UNEXPECTED_TOKEN);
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
        perr_at(p, op, ERR_PARSE_EXPECTED_ASSIGN, ERR_MSG_PARSE_EXPECTED_ASSIGN);
    p->at++;
    s->op = op->sym;
    s->e1 = parse_expr(p);
    if (semicolon) expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_fn_decl(Parser *p) {
    Token *t = cur(p);
    p->at++;
    Fn *fn = xmalloc(sizeof *fn);
    memset(fn, 0, sizeof *fn);
    fn->name = expect_ident(p)->text;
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
    Stmt *s = new_stmt(S_FN, t);
    s->name = fn->name;
    s->params = fn->params;
    s->nparams = fn->nparams;
    s->body = fn->body->body;
    s->nbody = fn->body->nbody;
    fn->next = p->fns;
    p->fns = fn;
    return s;
}

static Stmt *parse_write(Parser *p) {
    Token *t = cur(p);
    p->at++;
    Stmt *s = new_stmt(S_WRITE, t);
    s->op = WR_BYTE;
    expect_sym(p, SYM_LPAREN);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_RPAREN);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_write_width(Parser *p, int mode) {
    Token *t = cur(p);
    p->at += 2;
    Stmt *s = new_stmt(S_WRITE, t);
    s->op = mode;
    s->e2 = parse_shift(p);
    expect_sym(p, SYM_GT);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_align_width(Parser *p) {
    Token *t = cur(p);
    p->at += 2;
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
        Keyword kw = keyword_lookup(t->text);
        if (kw == KW_CONST) return parse_const(p);
        if (kw == KW_FN) return parse_fn_decl(p);
        if (kw == KW_IF) {
            p->at++;
            Stmt *s = new_stmt(S_IF, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            if (eat_kw(p, KW_ELSE)) {
                if (tok_kw(p, 0) == KW_IF) {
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

        if (kw == KW_REPEAT) {
            p->at++;
            Stmt *s = new_stmt(S_REPEAT, t);
            s->e1 = parse_expr(p);
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (kw == KW_WHILE) {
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

        if (kw == KW_FOR) {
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

        if (kw == KW_REGION) {
            p->at++;
            Stmt *s = new_stmt(S_REGION, t);
            s->name = expect_ident(p)->text;
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (kw == KW_ENDIAN) {
            p->at++;
            Stmt *s = new_stmt(S_ENDIAN, t);
            if (eat_kw(p, KW_LITTLE)) s->op = 1;
            else if (eat_kw(p, KW_BIG)) s->op = 0;
            else perr_at(p, cur(p), ERR_PARSE_EXPECTED_ENDIAN, ERR_MSG_PARSE_EXPECTED_ENDIAN);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (kw == KW_OUTPUT && tok_at(p, 1)->kind == TK_STRING) {
            if (p->root) {
                if (p->saw_output)
                    perr_at(p, t, ERR_PARSE_OUTPUT_DUP, ERR_MSG_PARSE_OUTPUT_DUP);
                if (p->nested || p->started)
                    perr_at(p, t, ERR_PARSE_OUTPUT_POSITION, ERR_MSG_PARSE_OUTPUT_POSITION);
                p->saw_output = true;
            }

            p->at++;
            Stmt *s = new_stmt(S_OUTPUT, t);
            Token *path = cur(p);
            p->at++;
            if (memchr(path->data, '\0', path->ndata))
                perr_at(p, path, ERR_PARSE_NUL_PATH, ERR_MSG_PARSE_NUL_PATH);
            s->name = xstrndup((const char *)path->data, path->ndata);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (kw == KW_INCLUDE && tok_at(p, 1)->kind == TK_STRING) {
            p->at++;
            Stmt *s = new_stmt(S_INCLUDE, t);
            s->op = p->nested ? 0 : 1;
            Token *path = cur(p);
            p->at++;
            if (path->ndata == 0 || memchr(path->data, '\0', path->ndata))
                perr_at(p, path, ERR_PARSE_INCLUDE_PATH, ERR_MSG_PARSE_INCLUDE_PATH);
            char *name = xstrndup((const char *)path->data, path->ndata);
            s->name = read_resolve_path(name, p->path);
            free(name);
            eat_sym(p, SYM_SEMI);
            return s;
        }

        if (kw == KW_WRITE && sym_at(p, 1, SYM_LPAREN))     return parse_write(p);
        if (kw == KW_WRITE && sym_at(p, 1, SYM_LT))         return parse_write_width(p, WR_WIDTH);
        if (kw == KW_WRITEBITS && sym_at(p, 1, SYM_LT))     return parse_write_width(p, WR_BITS);
        if (kw == KW_FILL && sym_at(p, 1, SYM_LPAREN)) {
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

        if (kw == KW_PAD && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_PAD);
        if (kw == KW_SEEK && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_SEEK);
        if (kw == KW_SKIP && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_SKIP);
        if (kw == KW_ALIGN && sym_at(p, 1, SYM_LPAREN))
            return parse_simple_position(p, S_ALIGN);
        if (kw == KW_ALIGNTO && sym_at(p, 1, SYM_LT))
            return parse_align_width(p);
        if (kw == KW_RETURN) {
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
    bool outer_nested = p->nested;
    p->nested = true;
    StmtList list;
    memset(&list, 0, sizeof list);
    while (!sym_at(p, 0, SYM_RBRACE)) {
        if (cur(p)->kind == TK_EOF)
            perr_at(p, cur(p), ERR_PARSE_MISSING_CLOSE, ERR_MSG_PARSE_MISSING_CLOSE);
        stmt_push(&list, parse_statement(p));
    }

    p->nested = outer_nested;
    expect_sym(p, SYM_RBRACE);
    Stmt *s = new_stmt(S_BLOCK, t);
    s->body = list.v;
    s->nbody = list.n;
    return s;
}

void parse_program(Parser *p, StmtList *prog) {
    while (cur(p)->kind != TK_EOF) {
        p->started = prog->n != 0;
        stmt_push(prog, parse_statement(p));
    }
}
