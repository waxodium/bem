#ifndef BEM_CLI_H
#define BEM_CLI_H

#include "bem.h"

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
    v.i = b ? 1 : 0;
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
            unsigned char *buf = read_file_bytes(path, c->source_path, &n);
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
            unsigned char *buf = read_file_bytes(path, c->source_path, &n);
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

static void dump_tokens(const Lexer *lx) {
    for (size_t i = 0; i < lx->n; i++) {
        const Token *t = &lx->toks[i];
        fprintf(stderr, "%4d:%-3d %-7s ", t->line, t->col, token_kind_name(t->kind));
        if (t->kind == TK_IDENT) {
            fprintf(stderr, "%s", t->text);
        } else if (t->kind == TK_INT) {
            fprintf(stderr, "%lld", (long long)t->ival);
        } else if (t->kind == TK_STRING || t->kind == TK_BYTES) {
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

static int bem_cli(int argc, char **argv) {
    Options opt;
    if (!parse_options(argc, argv, &opt)) return 2;

    size_t got = 0;
    char *src = (char *)read_source_file(opt.source, &got);
    if (!src) return 1;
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

    if (opt.dump_tokens) dump_tokens(&lx);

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

    parse_program(&p, &prog);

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
            derived = out_default_path(opt.source);
            out_path = derived;
        }

        if (!out_save(&c.out, out_path)) rc = 1;
        free(derived);
    }

    free(src);
    free(c.out.data);
    free(c.output_path);
    ast_arena_free();
    return rc;
}

#endif /* BEM_CLI_H */
