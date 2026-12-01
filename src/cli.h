#ifndef BEM_CLI_H
#define BEM_CLI_H

#include "bem.h"

Value vint(int64_t i) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_INT;
    v.i = i;
    return v;
}

Value vbool(bool b) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_BOOL;
    v.i = b ? 1 : 0;
    return v;
}

Value vbytes(unsigned char *p, size_t n) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_BYTES;
    v.b.p = p;
    v.b.n = n;
    return v;
}

void rt_error(Interp *interp, int line, int col, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "bem: %s:%d:%d: error: ", interp->source_path, line, col);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    longjmp(interp->jb, 1);
}

Binding *lookup(Interp *interp, const char *name) {
    for (Scope *s = interp->scope; s; s = s->parent)
        for (Binding *b = s->vars; b; b = b->next)
            if (!strcmp(b->name, name)) return b;
    return NULL;
}

Region *find_prev_region(Interp *interp, const char *name) {
    for (size_t i = 0; i < interp->nprev; i++)
        if (!strcmp(interp->prev[i].name, name)) return &interp->prev[i];
    return NULL;
}

static Region *find_cur_region(Interp *interp, const char *name) {
    for (size_t i = 0; i < interp->ncur; i++)
        if (!strcmp(interp->cur[i].name, name)) return &interp->cur[i];
    return NULL;
}

int64_t as_int(Interp *interp, Value v, int line, int col, const char *what) {
    if (v.kind == V_BYTES)
        rt_error(interp, line, col, "%s requires an integer, got bytes", what);
    return v.i;
}

static void require_int(Interp *interp, Value v, int line, int col, const char *what) {
    if (v.kind == V_BYTES)
        rt_error(interp, line, col, "%s requires an integer, got bytes", what);
}

static Value coerce(Interp *interp, Value v, Type ty, int line, int col) {
    switch (ty.kind) {
        case TY_BYTES:
            if (v.kind != V_BYTES)
                rt_error(interp, line, col, "expected a bytes value");
            return v;
        case TY_BOOL:
            require_int(interp, v, line, col, "bool");
            return vbool(v.i != 0);
        case TY_BYTE: {
            require_int(interp, v, line, col, "byte");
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
            require_int(interp, v, line, col, "integer");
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

static void exec_stmt(Interp *interp, Stmt *s);
static Value eval_binary(Interp *interp, Expr *e) {
    int line = e->line, col = e->col;
    if (e->op == SYM_AMPAMP || e->op == SYM_PIPEPIPE) {
        Value l = eval(interp, e->a);
        require_int(interp, l, line, col, "logical operator");
        bool truth = l.i != 0;
        if (e->op == SYM_AMPAMP && !truth) return vbool(false);
        if (e->op == SYM_PIPEPIPE && truth) return vbool(true);
        Value r = eval(interp, e->b);
        require_int(interp, r, line, col, "logical operator");
        return vbool(r.i != 0);
    }

    Value l = eval(interp, e->a);
    Value r = eval(interp, e->b);
    int64_t a = as_int(interp, l, line, col, "operator");
    int64_t b = as_int(interp, r, line, col, "operator");
    switch (e->op) {
        case SYM_PLUS:    return vint((int64_t)((uint64_t)a + (uint64_t)b));
        case SYM_MINUS:   return vint((int64_t)((uint64_t)a - (uint64_t)b));
        case SYM_STAR:    return vint((int64_t)((uint64_t)a * (uint64_t)b));
        case SYM_SLASH:
            if (b == 0) rt_error(interp, line, col, "division by zero");
            if (a == INT64_MIN && b == -1) rt_error(interp, line, col, "integer overflow");
            return vint(a / b);
        case SYM_PERCENT:
            if (b == 0) rt_error(interp, line, col, "modulo by zero");
            if (a == INT64_MIN && b == -1) return vint(0);
            return vint(a % b);
        case SYM_AMP:     return vint(a & b);
        case SYM_PIPE:    return vint(a | b);
        case SYM_CARET:   return vint(a ^ b);
        case SYM_SHL:
            if (b < 0 || b > 63) rt_error(interp, line, col, "shift count out of range");
            return vint((int64_t)((uint64_t)a << (unsigned)b));
        case SYM_SHR:
            if (b < 0 || b > 63) rt_error(interp, line, col, "shift count out of range");
            return vint((int64_t)((uint64_t)a >> (unsigned)b));
        case SYM_EQ:      return vbool(a == b);
        case SYM_NE:      return vbool(a != b);
        case SYM_LT:      return vbool(a < b);
        case SYM_GT:      return vbool(a > b);
        case SYM_LE:      return vbool(a <= b);
        case SYM_GE:      return vbool(a >= b);
        default:
            rt_error(interp, line, col, "internal error: unknown binary operator");
            return vint(0);
    }
}

static Value eval_unary(Interp *interp, Expr *e) {
    Value v = eval(interp, e->a);
    int64_t x = as_int(interp, v, e->line, e->col, "unary operator");
    switch (e->op) {
        case SYM_BANG:  return vbool(x == 0);
        case SYM_TILDE: return vint(~x);
        case SYM_PLUS:  return vint(x);
        case SYM_MINUS: return vint((int64_t)(0ULL - (uint64_t)x));
        default:
            rt_error(interp, e->line, e->col, "internal error: unknown unary operator");
            return vint(0);
    }
}

void need_input(Interp *interp, int line, int col) {
    if (!interp->has_input)
        rt_error(interp, line, col, "read operation without an input resource (use include(...) first)");
}

int64_t read_fixed(Interp *interp, int width, int line, int col) {
    need_input(interp, line, col);
    if (interp->in_bit != 0) {
        interp->in_bit = 0;
        interp->in_pos++;
    }

    if (interp->in_pos + (size_t)width > interp->in_n)
        rt_error(interp, line, col, "read past end of input resource (%zu bytes left)",
                 interp->in_n - interp->in_pos);
    uint64_t v = 0;
    if (interp->out.little) {
        for (int i = 0; i < width; i++)
            v |= (uint64_t)interp->in[interp->in_pos + (size_t)i] << (8 * i);
    } else {
        for (int i = 0; i < width; i++)
            v = (v << 8) | (uint64_t)interp->in[interp->in_pos + (size_t)i];
    }

    interp->in_pos += (size_t)width;
    return (int64_t)v;
}

int64_t read_bits(Interp *interp, int nbits, int line, int col) {
    need_input(interp, line, col);
    size_t bit_pos = interp->in_pos * 8 + interp->in_bit;
    if (bit_pos + (size_t)nbits > interp->in_n * 8)
        rt_error(interp, line, col, "read past end of input resource (%zu bits left)",
                 interp->in_n * 8 - bit_pos);
    uint64_t v = 0;
    for (int i = 0; i < nbits; i++) {
        unsigned byte = interp->in[interp->in_pos];
        unsigned bit = (byte >> (7 - (unsigned)interp->in_bit)) & 1u;
        v = (v << 1) | bit;
        if (++interp->in_bit == 8) {
            interp->in_bit = 0;
            interp->in_pos++;
        }
    }

    return (int64_t)v;
}

static Value call_function(Interp *interp, Expr *e, Fn *fn) {
    if (e->nargs != fn->nparams)
        rt_error(interp, e->line, e->col, "function '%s' expects %zu argument(s), got %zu",
                 fn->name, fn->nparams, e->nargs);
    if (interp->depth >= MAX_CALL_DEPTH)
        rt_error(interp, e->line, e->col, "call depth limit exceeded (recursion?)");
    size_t arg_count = fn->nparams;
    if (arg_count == 0) {
        arg_count = 1;
    }

    Binding *args = xmalloc(arg_count * sizeof(*args));
    for (size_t i = 0; i < fn->nparams; i++) {
        Value v = eval(interp, e->args[i]);
        args[i].name = fn->params[i].name;
        args[i].type = fn->params[i].type;
        args[i].v = coerce(interp, v, fn->params[i].type, e->args[i]->line, e->args[i]->col);
        args[i].is_const = false;
        if (i + 1 < fn->nparams) {
            args[i].next = &args[i + 1];
        } else {
            args[i].next = NULL;
        }
    }

    Scope sc;
    sc.parent = interp->scope;
    if (fn->nparams > 0) {
        sc.vars = args;
    } else {
        sc.vars = NULL;
    }

    interp->scope = &sc;
    interp->depth++;
    bool outer_returning = interp->returning;
    Value outer_ret = interp->ret;
    interp->returning = false;
    interp->ret = vint(0);
    for (size_t i = 0; i < fn->body->nbody; i++) {
        exec_stmt(interp, fn->body->body[i]);
        if (interp->returning) break;
    }

    Value result = vint(0);
    if (interp->returning) {
        result = interp->ret;
    }

    interp->returning = outer_returning;
    interp->ret = outer_ret;
    interp->depth--;
    interp->scope = sc.parent;
    return result;
}

Value eval(Interp *interp, Expr *e) {
    switch (e->kind) {
        case E_INT:    return vint(e->ival);
        case E_BOOL:   return vbool(e->ival != 0);
        case E_STRING:
        case E_BYTES:  return vbytes(e->data, e->ndata);
        case E_IDENT: {
            Binding *b = lookup(interp, e->name);
            if (!b) rt_error(interp, e->line, e->col, "undefined variable '%s'", e->name);
            return b->v;
        }

        case E_UNARY:  return eval_unary(interp, e);
        case E_BINARY: return eval_binary(interp, e);
        case E_META:   return builtin_meta(interp, e);
        case E_READ_BYTES: return builtin_read_bytes(interp, e);
        case E_READ_BITS:  return builtin_read_bits(interp, e);

        case E_INCLUDE: return builtin_include(interp, e);

        case E_INDEX: {
            Value base = eval(interp, e->a);
            Value idx = eval(interp, e->b);
            if (base.kind != V_BYTES)
                rt_error(interp, e->line, e->col, "indexing requires a bytes value");
            int64_t i = as_int(interp, idx, e->line, e->col, "index");
            if (i < 0 || (uint64_t)i >= (uint64_t)base.b.n)
                rt_error(interp, e->line, e->col, "index %lld out of range (0..%zu)",
                         (long long)i, base.b.n);
            return vint((int64_t)base.b.p[i]);
        }

        case E_SLICE: {
            Value base = eval(interp, e->a);
            Value lo = eval(interp, e->b);
            Value hi = eval(interp, e->c);
            if (base.kind != V_BYTES)
                rt_error(interp, e->line, e->col, "slicing requires a bytes value");
            int64_t a = as_int(interp, lo, e->line, e->col, "slice start");
            int64_t b = as_int(interp, hi, e->line, e->col, "slice end");
            if (a < 0 || b < a || (uint64_t)b > (uint64_t)base.b.n)
                rt_error(interp, e->line, e->col, "slice [%lld:%lld] out of range (0..%zu)",
                         (long long)a, (long long)b, base.b.n);
            unsigned char *buf = xmalloc((size_t)(b - a) + 1);
            memcpy(buf, base.b.p + a, (size_t)(b - a));
            return vbytes(buf, (size_t)(b - a));
        }

        case E_CALL: {
            bool handled = false;
            Value v = builtin_call(interp, e, &handled);
            if (handled) return v;
            Fn *fn = interp->fns;
            while (fn && strcmp(fn->name, e->name)) fn = fn->next;
            if (!fn) rt_error(interp, e->line, e->col, "undefined function '%s'", e->name);
            return call_function(interp, e, fn);
        }

        default:
            rt_error(interp, e->line, e->col, "internal error: unknown expression");
            return vint(0);
    }
}

static void exec_if(Interp *interp, Stmt *s) {
    Value cond = eval(interp, s->e1);
    require_int(interp, cond, s->e1->line, s->e1->col, "if condition");
    Scope sc;
    sc.parent = interp->scope;
    sc.vars = NULL;
    interp->scope = &sc;
    if (cond.i != 0) {
        for (size_t i = 0; i < s->nbody && !interp->returning; i++) exec_stmt(interp, s->body[i]);
    } else if (s->els) {
        exec_stmt(interp, s->els);
    }

    interp->scope = sc.parent;
}

static void exec_loop_body(Interp *interp, Stmt *s) {
    if (++interp->steps > MAX_ITERATIONS)
        rt_error(interp, s->line, s->col,
                 "loop iteration limit (%lld) exceeded - infinite compile-time loop?",
                 (long long)MAX_ITERATIONS);
    Scope sc;
    sc.parent = interp->scope;
    sc.vars = NULL;
    interp->scope = &sc;
    for (size_t i = 0; i < s->nbody && !interp->returning; i++) exec_stmt(interp, s->body[i]);
    interp->scope = sc.parent;
}

static void decl_bind(Interp *interp, const char *name, Value v, Type ty,
                      bool is_const, int line, int col) {
    Binding *b = xmalloc(sizeof *b);
    b->name = name;
    b->v = coerce(interp, v, ty, line, col);
    b->type = ty;
    b->is_const = is_const;
    b->next = interp->scope->vars;
    interp->scope->vars = b;
}

static Value apply_assign(Interp *interp, Stmt *s, Binding *b, Value rhs) {
    if (s->op == SYM_ASSIGN) {
        if (b->type.kind == TY_BYTES) {
            if (rhs.kind != V_BYTES)
                rt_error(interp, s->line, s->col, "cannot assign an integer to bytes");
            return rhs;
        }

        return coerce(interp, rhs, b->type, s->line, s->col);
    }

    int64_t x = as_int(interp, b->v, s->line, s->col, "assignment");
    int64_t y = as_int(interp, rhs, s->line, s->col, "assignment");
    int64_t r;
    switch (s->op) {
        case SYM_PLUS_EQ:    r = (int64_t)((uint64_t)x + (uint64_t)y); break;
        case SYM_MINUS_EQ:   r = (int64_t)((uint64_t)x - (uint64_t)y); break;
        case SYM_STAR_EQ:    r = (int64_t)((uint64_t)x * (uint64_t)y); break;
        case SYM_SLASH_EQ:
            if (y == 0) rt_error(interp, s->line, s->col, "division by zero");
            if (x == INT64_MIN && y == -1) rt_error(interp, s->line, s->col, "integer overflow");
            r = x / y;
            break;
        case SYM_PERCENT_EQ:
            if (y == 0) rt_error(interp, s->line, s->col, "modulo by zero");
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
            if (y < 0 || y > 63) rt_error(interp, s->line, s->col, "shift count out of range");
            r = (int64_t)((uint64_t)x << (unsigned)y);
            break;
        case SYM_SHR_EQ:
            if (y < 0 || y > 63) rt_error(interp, s->line, s->col, "shift count out of range");
            r = (int64_t)((uint64_t)x >> (unsigned)y);
            break;
        default:
            rt_error(interp, s->line, s->col, "internal error: unknown assignment operator");
            r = 0;
    }

    return coerce(interp, vint(r), b->type, s->line, s->col);
}

static void exec_stmt(Interp *interp, Stmt *s) {
    switch (s->kind) {
        case S_BLOCK: {
            Scope sc;
            sc.parent = interp->scope;
            sc.vars = NULL;
            interp->scope = &sc;
            for (size_t i = 0; i < s->nbody && !interp->returning; i++)
                exec_stmt(interp, s->body[i]);
            interp->scope = sc.parent;
            break;
        }

        case S_CONST:
        case S_VAR: {
            Value v = vint(0);
            if (s->e1 != NULL) {
                v = eval(interp, s->e1);
            }

            decl_bind(interp, s->name, v, s->type, s->kind == S_CONST, s->line, s->col);
            break;
        }

        case S_FN:
            break;
        case S_ASSIGN: {
            Binding *b = lookup(interp, s->name);
            if (!b) rt_error(interp, s->line, s->col, "undefined variable '%s'", s->name);
            if (b->is_const)
                rt_error(interp, s->line, s->col, "cannot assign to constant '%s'", s->name);
            Value rhs = eval(interp, s->e1);
            b->v = apply_assign(interp, s, b, rhs);
            break;
        }

        case S_IF:
            exec_if(interp, s);
            break;
        case S_REPEAT: {
            Value nv = eval(interp, s->e1);
            int64_t n = as_int(interp, nv, s->e1->line, s->e1->col, "repeat count");
            if (n < 0) rt_error(interp, s->e1->line, s->e1->col, "negative repeat count");
            for (int64_t i = 0; i < n && !interp->returning; i++) exec_loop_body(interp, s);
            break;
        }

        case S_WHILE: {
            for (;;) {
                if (interp->returning) break;
                Value cond = eval(interp, s->e1);
                require_int(interp, cond, s->e1->line, s->e1->col, "while condition");
                if (cond.i == 0) break;
                exec_loop_body(interp, s);
            }

            break;
        }

        case S_FOR: {
            Scope sc;
            sc.parent = interp->scope;
            sc.vars = NULL;
            interp->scope = &sc;
            if (s->init_stmt) exec_stmt(interp, s->init_stmt);
            for (;;) {
                if (interp->returning) break;
                if (s->e1) {
                    Value cond = eval(interp, s->e1);
                    require_int(interp, cond, s->e1->line, s->e1->col, "for condition");
                    if (cond.i == 0) break;
                }

                exec_loop_body(interp, s);
                if (interp->returning) break;
                if (s->step_stmt) exec_stmt(interp, s->step_stmt);
            }

            interp->scope = sc.parent;
            break;
        }

        case S_WRITE:
        case S_FILL:
        case S_PAD:
        case S_SEEK:
        case S_SKIP:
        case S_ALIGN:
        case S_ALIGNTO:
        case S_EMBED:
            if (!stmt_emit_run(interp, s))
                rt_error(interp, s->line, s->col, "internal error: unknown statement");
            break;

        case S_OUTPUT: {
            free(interp->output_path);
            interp->output_path = xstrndup(s->name, strlen(s->name));
            break;
        }

        case S_ENDIAN:
            out_flush_bits(&interp->out);
            interp->out.little = (s->op == 1);
            break;
        case S_REGION: {
            if (find_cur_region(interp, s->name))
                rt_error(interp, s->line, s->col, "region '%s' declared twice", s->name);
            if (interp->ncur >= MAX_REGIONS)
                rt_error(interp, s->line, s->col, "too many regions (max %d)", MAX_REGIONS);
            out_flush_bits(&interp->out);
            int64_t start = (int64_t)interp->out.pos;
            Scope sc;
            sc.parent = interp->scope;
            sc.vars = NULL;
            interp->scope = &sc;
            for (size_t i = 0; i < s->nbody && !interp->returning; i++)
                exec_stmt(interp, s->body[i]);
            interp->scope = sc.parent;
            out_flush_bits(&interp->out);
            interp->cur[interp->ncur].name = s->name;
            interp->cur[interp->ncur].off = start;
            interp->cur[interp->ncur].size = (int64_t)interp->out.pos - start;
            interp->ncur++;
            break;
        }

        case S_EXPR: {
            Value v = eval(interp, s->e1);
            if (v.kind == V_BYTES)
                rt_error(interp, s->line, s->col,
                         "expression statement produces bytes; use writebytes/embed/write");
            break;
        }

        case S_RETURN: {
            if (s->e1 != NULL) {
                interp->ret = eval(interp, s->e1);
            } else {
                interp->ret = vint(0);
            }

            interp->returning = true;
            break;
        }

        default:
            rt_error(interp, s->line, s->col, "internal error: unknown statement");
    }
}

static void exec_program(Interp *interp, Stmt **v, size_t n) {
    Scope root;
    root.parent = NULL;
    root.vars = NULL;
    interp->scope = &root;
    for (size_t i = 0; i < n && !interp->returning; i++) exec_stmt(interp, v[i]);
    interp->scope = NULL;
}

static bool same_regions(Interp *interp) {
    if (interp->ncur != interp->nprev) return false;
    for (size_t i = 0; i < interp->ncur; i++) {
        if (strcmp(interp->cur[i].name, interp->prev[i].name)) return false;
        if (interp->cur[i].off != interp->prev[i].off) return false;
        if (interp->cur[i].size != interp->prev[i].size) return false;
    }

    return true;
}

static void usage(FILE *f) {
    fprintf(f,
        "Usage: bem [options] <source.bem>\n"
        "\n"
        "Options:\n"
        "  -o, --output FILE   Write the binary to FILE (overrides 'output')\n"
        "  -interp, --check         Parse and evaluate, but do not write output\n"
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

    Interp interp;
    memset(&interp, 0, sizeof interp);
    interp.fns = p.fns;
    interp.source_path = opt.source;
    interp.out.little = true;
    interp.ret = vint(0);
    if (setjmp(interp.jb)) {
        free(src);
        ast_arena_free();
        return 1;
    }

    for (int pass = 0; pass < MAX_PASSES; pass++) {
        interp.pass = pass;
        interp.out.n = 0;
        interp.out.pos = 0;
        interp.out.bit_acc = 0;
        interp.out.bit_cnt = 0;
        interp.out.little = true;
        interp.ncur = 0;
        interp.steps = 0;
        interp.returning = false;
        interp.ret = vint(0);
        interp.depth = 0;
        interp.has_input = false;
        interp.in_pos = 0;
        interp.in_bit = 0;
        exec_program(&interp, prog.v, prog.n);
        out_flush_bits(&interp.out);
        if (pass > 0 && same_regions(&interp)) break;
        interp.nprev = interp.ncur;
        memcpy(interp.prev, interp.cur, interp.ncur * sizeof(interp.prev[0]));
        if (pass == MAX_PASSES - 1)
            fprintf(stderr, "bem: warning: region layout did not converge after %d passes\n",
                    MAX_PASSES);
    }

    int rc = 0;
    if (!opt.check) {
        const char *out_path = opt.out_path;
        char *derived = NULL;
        if (!out_path && interp.output_path) out_path = interp.output_path;
        if (!out_path) {
            derived = out_default_path(opt.source);
            out_path = derived;
        }

        if (!out_save(&interp.out, out_path)) rc = 1;
        free(derived);
    }

    free(src);
    free(interp.out.data);
    free(interp.output_path);
    ast_arena_free();
    return rc;
}

#endif /* BEM_CLI_H */
