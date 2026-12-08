#include "bem.h"

static void stmt_push(StmtList *l, Stmt *s) {
    if (l->n == l->cap) {
        l->cap = xgrow_cap(l->cap, 8);
        l->v = xrealloc_array(l->v, l->cap, sizeof(*l->v));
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

static void advance(Parser *p) {
    p->at = p->at + 1;
}

static void advance_by(Parser *p, size_t n) {
    p->at = p->at + n;
}

static void perr_at(Parser *p, Token *t, enum ErrorCode code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    parse_verror(p->path, t->line, t->col, code, fmt, ap);
    va_end(ap);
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
    advance(p);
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
    advance(p);
    return true;
}

static Token *expect_ident(Parser *p) {
    Token *t = cur(p);
    if (t->kind != TK_IDENT) {
        if (t->kind == TK_EOF)
            perr_at(p, t, ERR_PARSE_EOF_IDENT, ERR_MSG_PARSE_EOF_IDENT);
        perr_at(p, t, ERR_PARSE_EXPECTED_IDENT, ERR_MSG_PARSE_EXPECTED_IDENT);
    }

    advance(p);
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
    if (size > SIZE_MAX - (alignment - 1)) {
        xalloc_fail();
    }

    size = (size + alignment - 1) & ~(alignment - 1);

    ArenaBlock *block = ast_arena;
    if (!block || size > block->capacity - block->used) {
        size_t capacity = 16384;
        if (size > capacity) capacity = size;
        block = xmalloc(xchecked_add(sizeof(*block), capacity));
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

static const char *ast_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = ast_alloc(n);
    memcpy(d, s, n);
    return d;
}

static const char *join_name(const char *a, const char *b) {
    size_t alen = strlen(a);
    size_t blen = strlen(b);
    char *out = ast_alloc(alen + blen + 2);
    memcpy(out, a, alen);
    out[alen] = '.';
    memcpy(out + alen + 1, b, blen + 1);
    return out;
}

static const char *qualify(const char *prefix, const char *name) {
    if (!prefix || prefix[0] == '\0') return name;
    return join_name(prefix, name);
}

static bool is_declared(Parser *p, const char *name) {
    for (Decl *d = p->decls; d; d = d->next)
        if (!strcmp(d->name, name)) return true;
    return false;
}

static Decl *find_declared(Parser *p, const char *name) {
    for (Decl *d = p->decls; d; d = d->next)
        if (!strcmp(d->name, name)) return d;
    return NULL;
}

static void mark_declared_imported(Parser *p, const char *name) {
    Decl *d = find_declared(p, name);
    if (d) d->imported = true;
}

static void add_declared(Parser *p, const char *name) {
    if (is_declared(p, name)) return;
    Decl *d = ast_alloc(sizeof *d);
    d->name = name;
    d->next = p->decls;
    p->decls = d;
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
        advance(p);
        Token *w = cur(p);
        if (w->kind != TK_INT)
            perr_at(p, w, ERR_PARSE_EXPECTED_WIDTH, ERR_MSG_PARSE_EXPECTED_WIDTH);
        advance(p);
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
        advance(p);
        Expr *e = new_expr(E_INT, t);
        e->ival = t->ival;
        e->is_unsigned = t->is_unsigned;
        return e;
    }

    if (t->kind == TK_STRING) {
        advance(p);
        Expr *e = new_expr(E_STRING, t);
        e->data = t->data;
        e->ndata = t->ndata;
        return e;
    }

    if (t->kind == TK_BYTES) {
        advance(p);
        Expr *e = new_expr(E_BYTES, t);
        e->data = t->data;
        e->ndata = t->ndata;
        return e;
    }

    if (t->kind == TK_IDENT) {
        Keyword kw = keyword_lookup(t->text);
        if (kw == KW_TRUE || kw == KW_FALSE) {
            advance(p);
            Expr *e = new_expr(E_BOOL, t);
            e->ival = 0;
            if (kw == KW_TRUE) {
                e->ival = 1;
            }

            return e;
        }

        if (kw == KW_READ && sym_at(p, 1, SYM_LT)) {
            advance_by(p, 2);
            Expr *e = new_expr(E_READ_BYTES, t);
            e->a = parse_shift(p);
            expect_sym(p, SYM_GT);
            return e;
        }

        if (kw == KW_READBITS && sym_at(p, 1, SYM_LT)) {
            advance_by(p, 2);
            Expr *e = new_expr(E_READ_BITS, t);
            e->a = parse_shift(p);
            expect_sym(p, SYM_GT);
            return e;
        }

        if (kw == KW_INCLUDE && sym_at(p, 1, SYM_LPAREN)) {
            advance_by(p, 2);
            Expr *e = new_expr(E_INCLUDE, t);
            e->a = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            return e;
        }

        if ((kw == KW_OFFSET || kw == KW_SIZE) && sym_at(p, 1, SYM_LPAREN)) {
            advance_by(p, 2);
            Expr *e = new_expr(E_META, t);
            e->name = t->text;
            if (!sym_at(p, 0, SYM_RPAREN)) e->a = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            return e;
        }

        const char *qname = t->text;
        size_t off = 1;
        while (sym_at(p, off, SYM_DOT) && tok_at(p, off + 1)->kind == TK_IDENT) {
            qname = join_name(qname, tok_at(p, off + 1)->text);
            off += 2;
        }

        if (sym_at(p, off, SYM_LPAREN)) {
            advance_by(p, off + 1);
            Expr *e = new_expr(E_CALL, t);
            e->name = qname;
            if (!sym_at(p, 0, SYM_RPAREN)) {
                size_t cap = 4;
                e->args = xmalloc_array(cap, sizeof(*e->args));
                for (;;) {
                    if (e->nargs == cap) {
                        cap = xgrow_cap(cap, 4);
                        e->args = xrealloc_array(e->args, cap, sizeof(*e->args));
                    }

                    e->args[e->nargs++] = parse_expr(p);
                    if (!eat_sym(p, SYM_COMMA)) break;
                }
            }

            expect_sym(p, SYM_RPAREN);
            return e;
        }

        advance_by(p, off);
        Expr *e = new_expr(E_IDENT, t);
        e->name = qname;
        return e;
    }

    if (sym_at(p, 0, SYM_LPAREN)) {
        advance(p);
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
        advance(p);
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
        advance(p);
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
        advance(p);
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
        advance(p);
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
        advance(p);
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
        advance(p);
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
        advance(p);
        e = make_binary(e, op, parse_cmp(p));
    }

    return e;
}

static Expr *parse_bitand(Parser *p) {
    Expr *e = parse_eq(p);
    while (sym_at(p, 0, SYM_AMP)) {
        advance(p);
        e = make_binary(e, SYM_AMP, parse_eq(p));
    }

    return e;
}

static Expr *parse_bitxor(Parser *p) {
    Expr *e = parse_bitand(p);
    while (sym_at(p, 0, SYM_CARET)) {
        advance(p);
        e = make_binary(e, SYM_CARET, parse_bitand(p));
    }

    return e;
}

static Expr *parse_bitor(Parser *p) {
    Expr *e = parse_bitxor(p);
    while (sym_at(p, 0, SYM_PIPE)) {
        advance(p);
        e = make_binary(e, SYM_PIPE, parse_bitxor(p));
    }

    return e;
}

static Expr *parse_logand(Parser *p) {
    Expr *e = parse_bitor(p);
    while (sym_at(p, 0, SYM_AMPAMP)) {
        advance(p);
        e = make_binary(e, SYM_AMPAMP, parse_bitor(p));
    }

    return e;
}

static Expr *parse_expr(Parser *p) {
    Expr *e = parse_logand(p);
    while (sym_at(p, 0, SYM_PIPEPIPE)) {
        advance(p);
        e = make_binary(e, SYM_PIPEPIPE, parse_logand(p));
    }

    return e;
}

static Stmt *parse_statement(Parser *p);
static Stmt *parse_block(Parser *p);

static Stmt *parse_body(Parser *p) {
    if (sym_at(p, 0, SYM_LBRACE)) return parse_block(p);
    Token *t = cur(p);
    Stmt *inner = parse_statement(p);
    Stmt *wrap = new_stmt(S_BLOCK, t);
    wrap->body = xmalloc(sizeof(*wrap->body));
    wrap->body[0] = inner;
    wrap->nbody = 1;
    return wrap;
}

static Stmt *parse_const(Parser *p) {
    Token *t = cur(p);
    advance(p);
    Stmt *s = new_stmt(S_CONST, t);
    const char *raw = expect_ident(p)->text;
    s->name = p->nested ? raw : qualify(p->ns, raw);
    if (!p->nested) {
        Decl *existing = find_declared(p, s->name);
        if (existing && existing->imported)
            perr_at(p, t, ERR_PARSE_IMPORT_DUP, "identifier '%s' has already been declared", s->name);
        add_declared(p, s->name);
    }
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
    const char *raw = expect_ident(p)->text;
    s->name = p->nested ? raw : qualify(p->ns, raw);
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
    Token *t = cur(p);
    const char *qname = expect_ident(p)->text;
    while (sym_at(p, 0, SYM_DOT) && tok_at(p, 1)->kind == TK_IDENT) {
        advance(p);
        qname = join_name(qname, expect_ident(p)->text);
    }

    Stmt *s = new_stmt(S_ASSIGN, t);
    s->name = qname;
    Token *op = cur(p);
    if (op->kind != TK_SYM || !is_assign_op(op->sym))
        perr_at(p, op, ERR_PARSE_EXPECTED_ASSIGN, ERR_MSG_PARSE_EXPECTED_ASSIGN);
    advance(p);
    s->op = op->sym;
    s->e1 = parse_expr(p);
    if (semicolon) expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_fn_decl(Parser *p) {
    Token *t = cur(p);
    advance(p);
    Fn *fn = xmalloc(sizeof *fn);
    memset(fn, 0, sizeof *fn);
    fn->name = qualify(p->ns, expect_ident(p)->text);
    fn->ns = p->ns;
    if (!p->nested) {
        Decl *existing = find_declared(p, fn->name);
        if (existing && existing->imported)
            perr_at(p, t, ERR_PARSE_IMPORT_DUP, "identifier '%s' has already been declared", fn->name);
        add_declared(p, fn->name);
    }
    expect_sym(p, SYM_LPAREN);
    size_t cap = 0;
    if (!sym_at(p, 0, SYM_RPAREN)) {
        for (;;) {
            if (fn->nparams == cap) {
                cap = xgrow_cap(cap, 4);
                fn->params = xrealloc_array(fn->params, cap, sizeof(*fn->params));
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
    advance(p);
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
    advance_by(p, 2);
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
    advance_by(p, 2);
    Stmt *s = new_stmt(S_ALIGNTO, t);
    s->e1 = parse_shift(p);
    expect_sym(p, SYM_GT);
    expect_sym(p, SYM_SEMI);
    return s;
}

static Stmt *parse_simple_position(Parser *p, StmtKind k) {
    Token *t = cur(p);
    advance(p);
    Stmt *s = new_stmt(k, t);
    expect_sym(p, SYM_LPAREN);
    s->e1 = parse_expr(p);
    expect_sym(p, SYM_RPAREN);
    expect_sym(p, SYM_SEMI);
    return s;
}

static bool path_ends_bem(const char *path) {
    size_t n = strlen(path);
    if (n < 4) return false;
    const char *ext = path + n - 4;
    return ext[0] == '.' &&
           (ext[1] == 'b' || ext[1] == 'B') &&
           (ext[2] == 'e' || ext[2] == 'E') &&
           (ext[3] == 'm' || ext[3] == 'M');
}

static void canon_path(char *out, size_t cap, const char *path) {
    size_t len = strlen(path);
    size_t on = 0;
    size_t i = 0;
    if (len > 0 && (path[0] == '/' || path[0] == '\\')) {
        out[on++] = '/';
        i = 1;
    } else if (len >= 2 && path[1] == ':' &&
               ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))) {
        out[on++] = path[0];
        out[on++] = ':';
        i = 2;
        if (i < len && (path[i] == '/' || path[i] == '\\')) {
            out[on++] = '/';
            i++;
        }
    }
    size_t floor = on;
    while (i < len && on + 2 < cap) {
        size_t start = i;
        while (i < len && path[i] != '/' && path[i] != '\\') i++;
        size_t clen = i - start;
        if (i < len) i++;
        if (clen == 0 || (clen == 1 && path[start] == '.')) continue;
        if (clen == 2 && path[start] == '.' && path[start + 1] == '.' && on > floor) {
            size_t q = on;
            while (q > floor && out[q - 1] != '/') q--;
            if (q > floor && out[q - 1] == '/') q--;
            on = q;
            continue;
        }
        if (on > 0 && out[on - 1] != '/' && out[on - 1] != ':') out[on++] = '/';
        size_t k = 0;
        while (k < clen && on + 1 < cap) out[on++] = path[start + k++];
    }
    if (on == 0) out[on++] = '.';
    if (on >= cap) on = cap - 1;
    out[on] = '\0';
}

static char import_stack[32][1024];
static size_t import_depth;

static bool import_seen(const char *canon) {
    for (size_t i = 0; i < import_depth; i++)
        if (!strcmp(import_stack[i], canon)) return true;
    return false;
}

static void import_push(const char *canon) {
    if (import_depth >= 32) return;
    size_t n = strlen(canon);
    if (n >= 1024) n = 1023;
    memcpy(import_stack[import_depth], canon, n);
    import_stack[import_depth][n] = '\0';
    import_depth++;
}

static void import_pop(void) {
    if (import_depth > 0) import_depth--;
}

static const char *export_member(const char *qualified, const char *prefix) {
    size_t pl = strlen(prefix);
    if (!strncmp(qualified, prefix, pl) && qualified[pl] == '.')
        return qualified + pl + 1;
    return qualified;
}

static Stmt *parse_export(Parser *p) {
    advance(p);
    if (tok_kw(p, 0) == KW_FN) {
        Stmt *s = parse_fn_decl(p);
        if (p->fns) p->fns->exported = true;
        s->exported = true;
        return s;
    }

    if (tok_kw(p, 0) == KW_CONST) {
        Stmt *s = parse_const(p);
        s->exported = true;
        return s;
    }

    perr_at(p, cur(p), ERR_PARSE_EXPORT_TARGET, ERR_MSG_PARSE_EXPORT_TARGET);
    return NULL;
}

static Stmt *parse_namespace(Parser *p) {
    Token *t = cur(p);
    advance(p);
    const char *full = qualify(p->ns, expect_ident(p)->text);
    if (!p->nested) {
        if (is_declared(p, full))
            perr_at(p, t, ERR_PARSE_IMPORT_DUP, "identifier '%s' has already been declared", full);
        add_declared(p, full);
    }
    expect_sym(p, SYM_LBRACE);
    const char *outer = p->ns;
    p->ns = full;
    StmtList list;
    memset(&list, 0, sizeof list);
    while (!sym_at(p, 0, SYM_RBRACE)) {
        if (cur(p)->kind == TK_EOF)
            perr_at(p, cur(p), ERR_PARSE_MISSING_CLOSE, ERR_MSG_PARSE_MISSING_CLOSE);
        stmt_push(&list, parse_statement(p));
    }

    p->ns = outer;
    expect_sym(p, SYM_RBRACE);
    Stmt *s = new_stmt(S_NAMESPACE, t);
    s->name = full;
    s->body = list.v;
    s->nbody = list.n;
    return s;
}

static Stmt *find_exported_const_stmt(Stmt **body, size_t nbody, const char *prefix,
                                      const char *name) {
    for (size_t i = 0; i < nbody; i++) {
        Stmt *st = body[i];
        if (!st) continue;
        if (st->kind == S_CONST && st->exported && st->name &&
            !strcmp(export_member(st->name, prefix), name))
            return st;
        if (st->kind == S_NAMESPACE && st->body)
            {
                Stmt *found = find_exported_const_stmt(st->body, st->nbody, prefix, name);
                if (found) return found;
            }
        if (st->kind == S_BLOCK && st->body)
            {
                Stmt *found = find_exported_const_stmt(st->body, st->nbody, prefix, name);
                if (found) return found;
            }
    }

    return NULL;
}

static Stmt *parse_import(Parser *p) {
    Token *t = cur(p);
    advance(p);
    Stmt *s = new_stmt(S_IMPORT, t);

    size_t cap = 4, n = 0;
    const char **names = xmalloc_array(cap, sizeof(*names));
    expect_sym(p, SYM_LBRACE);
    if (!sym_at(p, 0, SYM_RBRACE)) {
        for (;;) {
            Token *first = expect_ident(p);
            const char *item = first->text;
            while (sym_at(p, 0, SYM_DOT) && tok_at(p, 1)->kind == TK_IDENT) {
                advance(p);
                Token *nid = expect_ident(p);
                item = join_name(item, nid->text);
            }

            if (n == cap) {
                cap = xgrow_cap(cap, 4);
                names = xrealloc_array(names, cap, sizeof(*names));
            }

            names[n++] = item;
            if (!eat_sym(p, SYM_COMMA)) break;
        }
    }

    expect_sym(p, SYM_RBRACE);

    const char *alias = NULL;
    if (eat_kw(p, KW_AS)) alias = expect_ident(p)->text;

    if (!eat_kw(p, KW_FROM))
        perr_at(p, cur(p), ERR_PARSE_EXPECTED, ERR_MSG_PARSE_EXPECTED, "from");

    Token *path_tok = cur(p);
    if (path_tok->kind != TK_STRING)
        perr_at(p, path_tok, ERR_PARSE_IMPORT_STRING, ERR_MSG_PARSE_IMPORT_STRING);
    advance(p);
    eat_sym(p, SYM_SEMI);

    for (size_t a = 0; a < n; a++)
        for (size_t b = a + 1; b < n; b++)
            if (!strcmp(names[a], names[b]))
                perr_at(p, t, ERR_PARSE_IMPORT_DUP, "duplicate import item '%s'", names[a]);

    bool any_qualified = false;
    bool any_bare = false;
    for (size_t k = 0; k < n; k++) {
        if (strchr(names[k], '.')) any_qualified = true;
        else any_bare = true;
    }
    if (any_qualified && any_bare)
        perr_at(p, t, ERR_PARSE_IMPORT_DUP, "cannot mix qualified and unqualified import items");
    if (any_qualified && !alias)
        perr_at(p, t, ERR_PARSE_IMPORT_DUP, "qualified imports require an alias");

    if (any_qualified) {
        const char *root = NULL;
        size_t rootlen = 0;
        for (size_t k = 0; k < n; k++) {
            if (!strchr(names[k], '.')) continue;
            const char *dot = strchr(names[k], '.');
            if (!root) {
                root = names[k];
                rootlen = (size_t)(dot - names[k]);
            } else if ((size_t)(dot - names[k]) != rootlen ||
                       strncmp(root, names[k], rootlen)) {
                perr_at(p, t, ERR_PARSE_IMPORT_DUP,
                        "all qualified import items must share the same namespace");
            }
        }
    }

    if (alias) {
        if (is_declared(p, alias))
            perr_at(p, t, ERR_PARSE_IMPORT_DUP, "identifier '%s' has already been declared", alias);
    } else {
        for (size_t k = 0; k < n; k++)
            if (is_declared(p, names[k]))
                perr_at(p, t, ERR_PARSE_IMPORT_DUP, "identifier '%s' has already been declared", names[k]);
    }

    const char **locals = n ? xmalloc_array(n, sizeof(*locals)) : NULL;
    for (size_t k = 0; k < n; k++) {
        const char *src = names[k];
        const char *dot = strchr(src, '.');
        const char *raw_local;
        if (dot && alias) {
            raw_local = join_name(alias, dot + 1);
        } else if (alias) {
            raw_local = join_name(alias, src);
        } else {
            raw_local = ast_strdup(src);
        }

        locals[k] = raw_local;
        for (size_t j = 0; j < k; j++)
            if (!strcmp(locals[j], raw_local))
                perr_at(p, t, ERR_PARSE_IMPORT_DUP, "duplicate import item '%s'", src);
        if (is_declared(p, raw_local))
            perr_at(p, t, ERR_PARSE_IMPORT_DUP, "identifier '%s' has already been declared", raw_local);
    }

    bool bad_nul = memchr(path_tok->data, '\0', path_tok->ndata) != NULL;
    char *raw = xstrndup((const char *)path_tok->data, path_tok->ndata);
    char *resolved = read_resolve_path(raw, p->path);
    free(raw);
    if (bad_nul || !path_ends_bem(resolved))
        parse_error(p->path, path_tok->line, path_tok->col, ERR_PARSE_IMPORT_PATH,
                    ERR_MSG_PARSE_IMPORT_PATH, resolved);

    char canon[1024];
    if (import_depth == 0) {
        canon_path(import_stack[0], sizeof import_stack[0], p->path);
        import_depth = 1;
    }

    canon_path(canon, sizeof canon, resolved);
    if (import_seen(canon))
        parse_error(p->path, t->line, t->col, ERR_CODEGEN_IMPORT_CIRCULAR,
                    ERR_MSG_CODEGEN_IMPORT_CIRCULAR, canon);

    size_t nsrc = 0;
    unsigned char *src = NULL;
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(lx.toks);
        free(resolved);
        free(names);
        ERROR_POP(ctx);
        error_raise();
    }

    src = read_path_bytes(resolved, &nsrc);
    lx.src = (const char *)src;
    lx.len = nsrc;
    lx.line = 1;
    lx.col = 1;
    lx.path = resolved;
    lex_all(&lx);

    static unsigned module_seq;
    char prefix_buf[32];
    snprintf(prefix_buf, sizeof prefix_buf, "@%u", ++module_seq);
    const char *prefix = ast_strdup(prefix_buf);

    Parser mp;
    memset(&mp, 0, sizeof mp);
    mp.t = lx.toks;
    mp.n = lx.n;
    mp.path = resolved;
    mp.ns = prefix;
    StmtList mprog;
    memset(&mprog, 0, sizeof mprog);

    import_push(canon);
    parse_program(&mp, &mprog);
    import_pop();
    free(src);
    free(lx.toks);
    ERROR_POP(ctx);

    ImportBinding *bindings = NULL;
    if (n > 0) bindings = ast_alloc(n * sizeof(*bindings));
    size_t nb = 0;
    for (size_t k = 0; k < n; k++) {
        const char *name = names[k];
        Fn *efn = NULL;
        Stmt *econst = NULL;
        for (Fn *fn = mp.fns; fn; fn = fn->next) {
            if (fn->exported && !strcmp(export_member(fn->name, prefix), name)) {
                efn = fn;
                break;
            }
        }

        if (!efn) {
            econst = find_exported_const_stmt(mprog.v, mprog.n, prefix, name);
        }

        if (!efn && !econst)
            parse_error(p->path, path_tok->line, path_tok->col, ERR_PARSE_MODULE_EXPORT,
                        ERR_MSG_PARSE_MODULE_EXPORT, resolved, name);

        ImportBinding *b = &bindings[nb++];
        b->is_fn = efn != NULL;
        const char *raw_local = (locals && locals[k]) ? locals[k]
            : (alias ? join_name(alias, name) : ast_strdup(name));
        const char *local = qualify(p->ns, raw_local);
        if (efn) {
            Fn *af = xmalloc(sizeof *af);
            *af = *efn;
            af->name = local;
            af->next = p->fns;
            p->fns = af;
            b->module_name = efn->name;
            b->local_name = local;
        } else {
            b->module_name = econst->name;
            b->local_name = local;
            b->type = econst->type;
        }
    }

    if (mp.fns) {
        Fn *tail = mp.fns;
        while (tail->next) tail = tail->next;
        tail->next = p->fns;
        p->fns = mp.fns;
    }

    s->name = ast_strdup(resolved);
    s->module_prefix = prefix;
    s->alias = alias;
    s->imports = bindings;
    s->nimports = nb;
    if (mprog.n > 0) {
        Stmt **copy = ast_alloc(mprog.n * sizeof(*copy));
        memcpy(copy, mprog.v, mprog.n * sizeof(*copy));
        free(mprog.v);
        s->module_prog = copy;
        s->nmodule = mprog.n;
    }

    if (alias) {
        add_declared(p, alias);
        for (size_t k = 0; k < n; k++)
            if (locals && locals[k]) {
                add_declared(p, locals[k]);
                mark_declared_imported(p, locals[k]);
            }
    } else {
        for (size_t k = 0; k < n; k++) add_declared(p, names[k]);
    }

    free(resolved);
    free(names);
    return s;
}

static Stmt *parse_statement(Parser *p) {
    Token *t = cur(p);
    if (sym_at(p, 0, SYM_LBRACE)) return parse_block(p);
    if (t->kind == TK_IDENT) {
        Keyword kw = keyword_lookup(t->text);
        if (kw == KW_CONST) return parse_const(p);
        if (kw == KW_FN) return parse_fn_decl(p);
        if (kw == KW_EXPORT) return parse_export(p);
        if (kw == KW_IMPORT) return parse_import(p);
        if (kw == KW_AS) return parse_namespace(p);
        if (kw == KW_IF) {
            advance(p);
            Stmt *s = new_stmt(S_IF, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            Stmt *blk = parse_body(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            if (eat_kw(p, KW_ELSE)) s->els = parse_body(p);

            return s;
        }

        if (kw == KW_REPEAT) {
            advance(p);
            Stmt *s = new_stmt(S_REPEAT, t);
            s->e1 = parse_expr(p);
            Stmt *blk = parse_body(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (kw == KW_WHILE) {
            advance(p);
            Stmt *s = new_stmt(S_WHILE, t);
            expect_sym(p, SYM_LPAREN);
            s->e1 = parse_expr(p);
            expect_sym(p, SYM_RPAREN);
            Stmt *blk = parse_body(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (kw == KW_FOR) {
            advance(p);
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
            Stmt *blk = parse_body(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (kw == KW_REGION) {
            advance(p);
            Stmt *s = new_stmt(S_REGION, t);
            s->name = expect_ident(p)->text;
            Stmt *blk = parse_block(p);
            s->body = blk->body;
            s->nbody = blk->nbody;
            return s;
        }

        if (kw == KW_ENDIAN) {
            advance(p);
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

            advance(p);
            Stmt *s = new_stmt(S_OUTPUT, t);
            Token *path = cur(p);
            advance(p);
            if (memchr(path->data, '\0', path->ndata))
                perr_at(p, path, ERR_PARSE_NUL_PATH, ERR_MSG_PARSE_NUL_PATH);
            s->name = xstrndup((const char *)path->data, path->ndata);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (kw == KW_INCLUDE && tok_at(p, 1)->kind == TK_STRING) {
            advance(p);
            Stmt *s = new_stmt(S_INCLUDE, t);
            s->op = p->nested ? 0 : 1;
            Token *path = cur(p);
            advance(p);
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
            advance(p);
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
            advance(p);
            Stmt *s = new_stmt(S_RETURN, t);
            if (!sym_at(p, 0, SYM_SEMI)) s->e1 = parse_expr(p);
            expect_sym(p, SYM_SEMI);
            return s;
        }

        if (is_type_start(p)) return parse_var_decl(p, true);
        size_t off = 1;
        while (sym_at(p, off, SYM_DOT) && tok_at(p, off + 1)->kind == TK_IDENT) off += 2;
        int next_sym = SYM_NONE;
        if (tok_at(p, off)->kind == TK_SYM) {
            next_sym = tok_at(p, off)->sym;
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
