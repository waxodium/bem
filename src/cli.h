#ifndef BEM_CLI_H
#define BEM_CLI_H

#include "bem.h"

#include <dirent.h>
#include <glob.h>
#include <sys/stat.h>

Value vint(int64_t i) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_INT;
    v.i = i;
    v.bits = 64;
    return v;
}

static Value vint_typed(uint64_t u, int bits, bool is_unsigned) {
    if (bits <= 0 || bits > 64) bits = 64;
    uint64_t mask = bits == 64 ? UINT64_MAX : ((1ULL << (unsigned)bits) - 1ULL);
    u &= mask;
    if (!is_unsigned && bits < 64 && ((u >> (unsigned)(bits - 1)) & 1ULL)) {
        u |= ~mask;
    }

    Value v = vint((int64_t)u);
    v.bits = bits;
    v.is_unsigned = is_unsigned;
    return v;
}

Value vbool(bool b) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = V_BOOL;
    v.i = b ? 1 : 0;
    v.bits = 1;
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

static Binding *lookup_exact(Interp *interp, const char *name) {
    for (Scope *s = interp->scope; s; s = s->parent)
        for (Binding *b = s->vars; b; b = b->next)
            if (!strcmp(b->name, name)) return b;
    return NULL;
}

Binding *lookup(Interp *interp, const char *name) {
    Binding *b = lookup_exact(interp, name);
    if (b || !interp->ns) return b;
    size_t nl = strlen(interp->ns), ml = strlen(name);
    char *q = xmalloc(xchecked_add(xchecked_add(nl, ml), 2));
    memcpy(q, interp->ns, nl);
    q[nl] = '.';
    memcpy(q + nl + 1, name, ml + 1);
    b = lookup_exact(interp, q);
    free(q);
    return b;
}

static Fn *find_fn(Interp *interp, const char *name) {
    for (Fn *fn = interp->fns; fn; fn = fn->next)
        if (!strcmp(fn->name, name)) return fn;
    if (!interp->ns) return NULL;
    size_t nl = strlen(interp->ns), ml = strlen(name);
    char *q = xmalloc(xchecked_add(xchecked_add(nl, ml), 2));
    memcpy(q, interp->ns, nl);
    q[nl] = '.';
    memcpy(q + nl + 1, name, ml + 1);
    Fn *found = NULL;
    for (Fn *fn = interp->fns; fn; fn = fn->next) {
        if (!strcmp(fn->name, q)) {
            found = fn;
            break;
        }
    }

    free(q);
    return found;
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
        runtime_error(interp, line, col, ERR_RUNTIME_REQ_INT, ERR_MSG_RUNTIME_REQ_INT, what);
    return v.i;
}

static void require_int(Interp *interp, Value v, int line, int col, const char *what) {
    if (v.kind == V_BYTES)
        runtime_error(interp, line, col, ERR_RUNTIME_REQ_INT, ERR_MSG_RUNTIME_REQ_INT, what);
}

static Value coerce(Interp *interp, Value v, Type ty, int line, int col) {
    switch (ty.kind) {
        case TY_BYTES:
            if (v.kind != V_BYTES)
                runtime_error(interp, line, col, ERR_RUNTIME_REQ_BYTES, ERR_MSG_RUNTIME_REQ_BYTES);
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

            return vint_typed((uint64_t)v.i, bits, true);
        }

        case TY_INT:
        case TY_UINT: {
            require_int(interp, v, line, col, "integer");
            int bits = ty.bits;
            if (bits == 0) {
                bits = 64;
            }

            return vint_typed((uint64_t)v.i, bits, ty.kind == TY_UINT);
        }

        case TY_NONE:
        default:
            return v;
    }
}

void exec_stmt(Interp *interp, Stmt *s);

static bool int_unsigned(Value v) {
    return v.kind == V_INT && v.is_unsigned;
}

static int int_bits(Value v) {
    if (v.kind == V_INT && v.bits > 0) return v.bits;
    return 64;
}

static uint64_t int_bits_mask(int bits) {
    return bits >= 64 ? UINT64_MAX : ((1ULL << (unsigned)bits) - 1ULL);
}

static int64_t int_signed_min(int bits) {
    if (bits >= 64) return INT64_MIN;
    return -(int64_t)(1ULL << (unsigned)(bits - 1));
}

static void int_op_type(Value a, Value b, bool *uns, int *bits) {
    bool au = int_unsigned(a), bu = int_unsigned(b);
    int ab = int_bits(a), bb = int_bits(b);
    *bits = ab > bb ? ab : bb;
    if (au == bu) {
        *uns = au;
    } else {
        *uns = au ? ab >= bb : bb >= ab;
    }
}

static Value eval_int_binop(Interp *interp, int op, Value a, Value b, int line, int col) {
    int64_t x = as_int(interp, a, line, col, "operator");
    int64_t y = as_int(interp, b, line, col, "operator");
    bool uns;
    int bits;
    int_op_type(a, b, &uns, &bits);

    uint64_t mask = int_bits_mask(bits);
    uint64_t ua = uns ? ((uint64_t)x & mask) : (uint64_t)x;
    uint64_t ub = uns ? ((uint64_t)y & mask) : (uint64_t)y;

    switch (op) {
        case SYM_PLUS:  return vint_typed(ua + ub, bits, uns);
        case SYM_MINUS: return vint_typed(ua - ub, bits, uns);
        case SYM_STAR:  return vint_typed(ua * ub, bits, uns);
        case SYM_SLASH:
            if (uns) {
                if (ub == 0)
                    runtime_error(interp, line, col, ERR_RUNTIME_DIVISION_ZERO, ERR_MSG_RUNTIME_DIVISION_ZERO);
                return vint_typed(ua / ub, bits, true);
            }
            if (y == 0)
                runtime_error(interp, line, col, ERR_RUNTIME_DIVISION_ZERO, ERR_MSG_RUNTIME_DIVISION_ZERO);
            if (x == int_signed_min(bits) && y == -1)
                runtime_error(interp, line, col, ERR_RUNTIME_INT_OVERFLOW, ERR_MSG_RUNTIME_INT_OVERFLOW);
            return vint_typed((uint64_t)(x / y), bits, false);
        case SYM_PERCENT:
            if (uns) {
                if (ub == 0)
                    runtime_error(interp, line, col, ERR_RUNTIME_MODULO_ZERO, ERR_MSG_RUNTIME_MODULO_ZERO);
                return vint_typed(ua % ub, bits, true);
            }
            if (y == 0)
                runtime_error(interp, line, col, ERR_RUNTIME_MODULO_ZERO, ERR_MSG_RUNTIME_MODULO_ZERO);
            if (x == int_signed_min(bits) && y == -1) return vint_typed(0, bits, false);
            return vint_typed((uint64_t)(x % y), bits, false);
        case SYM_AMP:   return vint_typed(ua & ub, bits, uns);
        case SYM_PIPE:  return vint_typed(ua | ub, bits, uns);
        case SYM_CARET: return vint_typed(ua ^ ub, bits, uns);
        case SYM_SHL:
            if (y < 0 || y > 63)
                runtime_error(interp, line, col, ERR_RUNTIME_SHIFT_COUNT, ERR_MSG_RUNTIME_SHIFT_COUNT);
            return vint_typed((uint64_t)x << (unsigned)y, int_bits(a), int_unsigned(a));
        case SYM_SHR: {
            if (y < 0 || y > 63)
                runtime_error(interp, line, col, ERR_RUNTIME_SHIFT_COUNT, ERR_MSG_RUNTIME_SHIFT_COUNT);
            bool a_uns = int_unsigned(a);
            int ab = int_bits(a);
            uint64_t ux = a_uns ? ((uint64_t)x & int_bits_mask(ab)) : (uint64_t)x;
            if (a_uns) return vint_typed(ux >> (unsigned)y, ab, true);
            return vint_typed(x >= 0 ? (ux >> (unsigned)y) : ~(~ux >> (unsigned)y), ab, false);
        }
        case SYM_EQ:    return vbool(uns ? ua == ub : x == y);
        case SYM_NE:    return vbool(uns ? ua != ub : x != y);
        case SYM_LT:    return vbool(uns ? ua < ub : x < y);
        case SYM_GT:    return vbool(uns ? ua > ub : x > y);
        case SYM_LE:    return vbool(uns ? ua <= ub : x <= y);
        case SYM_GE:    return vbool(uns ? ua >= ub : x >= y);
        default:
            runtime_error(interp, line, col, ERR_RUNTIME_INTERNAL, ERR_MSG_RUNTIME_INTERNAL, "binary");
            return vint(0);
    }
}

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
    return eval_int_binop(interp, e->op, l, r, line, col);
}

static Value eval_unary(Interp *interp, Expr *e) {
    Value v = eval(interp, e->a);
    int64_t x = as_int(interp, v, e->line, e->col, "unary operator");
    bool uns = int_unsigned(v);
    int bits = int_bits(v);
    switch (e->op) {
        case SYM_BANG:  return vbool(x == 0);
        case SYM_TILDE: return vint_typed(~(uint64_t)x, bits, uns);
        case SYM_PLUS:  return vint_typed((uint64_t)x, bits, uns);
        case SYM_MINUS: return vint_typed(0ULL - (uint64_t)x, bits, uns);
        default:
            runtime_error(interp, e->line, e->col, ERR_RUNTIME_INTERNAL, ERR_MSG_RUNTIME_INTERNAL, "unary");
            return vint(0);
    }
}

void need_input(Interp *interp, int line, int col) {
    if (!interp->has_input)
        runtime_error(interp, line, col, ERR_RUNTIME_NO_INPUT, ERR_MSG_RUNTIME_NO_INPUT);
}

int64_t read_fixed(Interp *interp, int width, int line, int col) {
    need_input(interp, line, col);
    if (interp->in_bit != 0) {
        interp->in_bit = 0;
        interp->in_pos++;
    }

    if (interp->in_pos + (size_t)width > interp->in_n)
        runtime_error(interp, line, col, ERR_RUNTIME_READ_EOF_BYTES, ERR_MSG_RUNTIME_READ_EOF_BYTES,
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
        runtime_error(interp, line, col, ERR_RUNTIME_READ_EOF_BITS, ERR_MSG_RUNTIME_READ_EOF_BITS,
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
        runtime_error(interp, e->line, e->col, ERR_RUNTIME_FUNC_ARGS, ERR_MSG_RUNTIME_FUNC_ARGS,
                      fn->name, fn->nparams, e->nargs);
    if (interp->depth >= MAX_CALL_DEPTH)
        runtime_error(interp, e->line, e->col, ERR_RUNTIME_RECURSION_LIMIT,
                      ERR_MSG_RUNTIME_RECURSION_LIMIT);
    size_t arg_count = fn->nparams;
    if (arg_count == 0) {
        arg_count = 1;
    }

    Binding *args = xmalloc_array(arg_count, sizeof(*args));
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
    const char *outer_ns = interp->ns;
    if (fn->ns) interp->ns = fn->ns;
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
    interp->ns = outer_ns;
    interp->depth--;
    interp->scope = sc.parent;
    return result;
}

Value eval(Interp *interp, Expr *e) {
    switch (e->kind) {
        case E_INT:    return vint_typed((uint64_t)e->ival, 64, e->is_unsigned);
        case E_BOOL:   return vbool(e->ival != 0);
        case E_STRING:
        case E_BYTES:  return vbytes(e->data, e->ndata);
        case E_IDENT: {
            Binding *b = lookup(interp, e->name);
            if (!b)
                runtime_error(interp, e->line, e->col, ERR_RUNTIME_UNDEF_VAR,
                              ERR_MSG_RUNTIME_UNDEF_VAR, e->name);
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
                runtime_error(interp, e->line, e->col, ERR_RUNTIME_INDEX_BYTES, ERR_MSG_RUNTIME_INDEX_BYTES);
            int64_t i = as_int(interp, idx, e->line, e->col, "index");
            if (i < 0 || (uint64_t)i >= (uint64_t)base.b.n)
                runtime_error(interp, e->line, e->col, ERR_RUNTIME_INDEX_OUT_RANGE,
                              ERR_MSG_RUNTIME_INDEX_OUT_RANGE, (long long)i, base.b.n);
            return vint((int64_t)base.b.p[i]);
        }

        case E_SLICE: {
            Value base = eval(interp, e->a);
            Value lo = eval(interp, e->b);
            Value hi = eval(interp, e->c);
            if (base.kind != V_BYTES)
                runtime_error(interp, e->line, e->col, ERR_RUNTIME_SLICE_BYTES, ERR_MSG_RUNTIME_SLICE_BYTES);
            int64_t a = as_int(interp, lo, e->line, e->col, "slice start");
            int64_t b = as_int(interp, hi, e->line, e->col, "slice end");
            if (a < 0 || b < a || (uint64_t)b > (uint64_t)base.b.n)
                runtime_error(interp, e->line, e->col, ERR_RUNTIME_SLICE_OUT_RANGE,
                              ERR_MSG_RUNTIME_SLICE_OUT_RANGE, (long long)a, (long long)b, base.b.n);
            unsigned char *buf = xmalloc(xchecked_add((size_t)(b - a), 1));
            memcpy(buf, base.b.p + a, (size_t)(b - a));
            return vbytes(buf, (size_t)(b - a));
        }

        case E_CALL: {
            bool handled = false;
            Value v = builtin_call(interp, e, &handled);
            if (handled) return v;
            Fn *fn = find_fn(interp, e->name);
            if (!fn)
                runtime_error(interp, e->line, e->col, ERR_RUNTIME_UNDEF_FUNC,
                              ERR_MSG_RUNTIME_UNDEF_FUNC, e->name);
            return call_function(interp, e, fn);
        }

        default:
            runtime_error(interp, e->line, e->col, ERR_RUNTIME_UNKNOWN_EXPR, ERR_MSG_RUNTIME_UNKNOWN_EXPR);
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
        runtime_error(interp, s->line, s->col, ERR_RUNTIME_ITERATION_LIMIT,
                      ERR_MSG_RUNTIME_ITERATION_LIMIT, (long long)MAX_ITERATIONS);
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

static int assign_binary_op(int op) {
    switch (op) {
        case SYM_PLUS_EQ:    return SYM_PLUS;
        case SYM_MINUS_EQ:   return SYM_MINUS;
        case SYM_STAR_EQ:    return SYM_STAR;
        case SYM_SLASH_EQ:   return SYM_SLASH;
        case SYM_PERCENT_EQ: return SYM_PERCENT;
        case SYM_AMP_EQ:     return SYM_AMP;
        case SYM_PIPE_EQ:    return SYM_PIPE;
        case SYM_CARET_EQ:   return SYM_CARET;
        case SYM_SHL_EQ:     return SYM_SHL;
        case SYM_SHR_EQ:     return SYM_SHR;
        default:             return SYM_NONE;
    }
}

static Value apply_assign(Interp *interp, Stmt *s, Binding *b, Value rhs) {
    if (s->op == SYM_ASSIGN) {
        if (b->type.kind == TY_BYTES) {
            if (rhs.kind != V_BYTES)
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_ASSIGN_INT, ERR_MSG_RUNTIME_ASSIGN_INT);
            return rhs;
        }

        return coerce(interp, rhs, b->type, s->line, s->col);
    }

    int op = assign_binary_op(s->op);
    if (op == SYM_NONE)
        runtime_error(interp, s->line, s->col, ERR_RUNTIME_INTERNAL, ERR_MSG_RUNTIME_INTERNAL,
                      "assignment");

    Value r = eval_int_binop(interp, op, b->v, rhs, s->line, s->col);
    return coerce(interp, r, b->type, s->line, s->col);
}

void exec_stmt(Interp *interp, Stmt *s) {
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
            if (!b)
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_UNDEF_VAR,
                              ERR_MSG_RUNTIME_UNDEF_VAR, s->name);
            if (b->is_const)
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_CONST_ASSIGN,
                              ERR_MSG_RUNTIME_CONST_ASSIGN, s->name);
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
            if (n < 0)
                runtime_error(interp, s->e1->line, s->e1->col, ERR_RUNTIME_NEG_REPEAT,
                              ERR_MSG_RUNTIME_NEG_REPEAT);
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
        case S_INCLUDE:
            if (!stmt_emit_run(interp, s))
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_UNKNOWN_STMT,
                              ERR_MSG_RUNTIME_UNKNOWN_STMT);
            break;

        case S_NAMESPACE: {
            const char *outer_ns = interp->ns;
            interp->ns = s->name;
            for (size_t i = 0; i < s->nbody && !interp->returning; i++)
                exec_stmt(interp, s->body[i]);
            interp->ns = outer_ns;
            break;
        }

        case S_IMPORT: {
            Output outer_out = interp->out;
            Region saved_prev[MAX_REGIONS];
            Region saved_cur[MAX_REGIONS];
            size_t saved_nprev = interp->nprev;
            size_t saved_ncur = interp->ncur;
            memcpy(saved_prev, interp->prev, saved_nprev * sizeof(saved_prev[0]));
            memcpy(saved_cur, interp->cur, saved_ncur * sizeof(saved_cur[0]));
            const unsigned char *saved_in = interp->in;
            size_t saved_in_n = interp->in_n;
            size_t saved_in_pos = interp->in_pos;
            size_t saved_in_bit = interp->in_bit;
            bool saved_has_input = interp->has_input;
            const char *saved_source = interp->source_path;
            const char *saved_ns = interp->ns;
            bool saved_returning = interp->returning;
            Value saved_ret = interp->ret;
            Scope *saved_scope = interp->scope;

            memset(&interp->out, 0, sizeof interp->out);
            interp->out.little = true;
            interp->nprev = 0;
            interp->ncur = 0;
            interp->in = NULL;
            interp->in_n = 0;
            interp->in_pos = 0;
            interp->in_bit = 0;
            interp->has_input = false;
            interp->source_path = s->name;
            interp->ns = s->module_prefix;
            interp->returning = false;
            interp->ret = vint(0);

            Scope module_scope;
            module_scope.parent = NULL;
            module_scope.vars = NULL;
            interp->scope = &module_scope;

            for (size_t i = 0; i < s->nmodule && !interp->returning; i++)
                exec_stmt(interp, s->module_prog[i]);

            const unsigned char *module_in = interp->in;
            free(interp->out.data);
            if (module_in != saved_in) free((void *)module_in);

            interp->scope = saved_scope;
            if (saved_scope) {
                for (Binding *b = module_scope.vars; b; b = b->next) {
                    if (b->name[0] != '@') continue;
                    Binding *copy = xmalloc(sizeof *copy);
                    *copy = *b;
                    copy->next = saved_scope->vars;
                    saved_scope->vars = copy;
                }
            }

            interp->out = outer_out;
            memcpy(interp->prev, saved_prev, saved_nprev * sizeof(saved_prev[0]));
            memcpy(interp->cur, saved_cur, saved_ncur * sizeof(saved_cur[0]));
            interp->nprev = saved_nprev;
            interp->ncur = saved_ncur;
            interp->in = saved_in;
            interp->in_n = saved_in_n;
            interp->in_pos = saved_in_pos;
            interp->in_bit = saved_in_bit;
            interp->has_input = saved_has_input;
            interp->source_path = saved_source;
            interp->ns = saved_ns;
            interp->returning = saved_returning;
            interp->ret = saved_ret;

            for (size_t i = 0; i < s->nimports; i++) {
                ImportBinding *b = &s->imports[i];
                if (b->is_fn) continue;
                Binding *mb = lookup_exact(interp, b->module_name);
                if (!mb)
                    codegen_error(interp, s->line, s->col, ERR_RUNTIME_UNDEF_VAR,
                                  ERR_MSG_RUNTIME_UNDEF_VAR, b->module_name);
                decl_bind(interp, b->local_name, mb->v, b->type, true, s->line, s->col);
            }

            break;
        }

        case S_OUTPUT:
            break;

        case S_ENDIAN:
            out_flush_bits(&interp->out);
            interp->out.little = (s->op == 1);
            break;
        case S_REGION: {
            if (find_cur_region(interp, s->name))
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_DUP_REGION,
                              ERR_MSG_RUNTIME_DUP_REGION, s->name);
            if (interp->ncur >= MAX_REGIONS)
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_TOO_MANY_REGIONS,
                              ERR_MSG_RUNTIME_TOO_MANY_REGIONS, MAX_REGIONS);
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
                runtime_error(interp, s->line, s->col, ERR_RUNTIME_BYTES_EXPR,
                              ERR_MSG_RUNTIME_BYTES_EXPR);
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
            runtime_error(interp, s->line, s->col, ERR_RUNTIME_UNKNOWN_STMT,
                          ERR_MSG_RUNTIME_UNKNOWN_STMT);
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

static char *lex_source(const char *path, Lexer *lx) {
    size_t got = 0;
    char *src = (char *)read_source_file(path, &got);
    src[got] = '\0';

    memset(lx, 0, sizeof *lx);
    lx->src = src;
    lx->len = got;
    lx->line = 1;
    lx->col = 1;
    lx->path = path;

    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(lx->toks);
        lx->toks = NULL;
        ERROR_POP(ctx);
        error_raise();
    }

    lex_all(lx);
    ERROR_POP(ctx);
    return src;
}

static void dump_tokens(const Lexer *lx) {
    for (size_t i = 0; i < lx->n; i++) {
        const Token *t = &lx->toks[i];
        bem_err("%4d:%-3d %-7s ", t->line, t->col, token_kind_name(t->kind));
        if (t->kind == TK_IDENT) {
            bem_err("%s", t->text);
        } else if (t->kind == TK_INT && t->is_unsigned) {
            bem_err("%lluu", (unsigned long long)(uint64_t)t->ival);
        } else if (t->kind == TK_INT) {
            bem_err("%lld", (long long)t->ival);
        } else if (t->kind == TK_STRING || t->kind == TK_BYTES) {
            bem_err("\"");
            for (size_t k = 0; k < t->ndata; k++) {
                unsigned char ch = t->data[k];
                if (ch >= 32 && ch < 127) bem_err("%c", ch);
                else bem_err("\\x%02X", ch);
            }

            bem_err("\"");
        } else if (t->kind == TK_SYM) {
            for (size_t k = 0; k < NSYMS; k++)
                if (SYMS[k].sym == t->sym) bem_err("%s", SYMS[k].text);
        }

        bem_err("\n");
    }
}

static bool uncomment_is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static bool uncomment_needs_separator(char prev, char next) {
    if (prev == '\0' || next == '\0') return false;
    if (uncomment_is_ident_char(prev) && uncomment_is_ident_char(next)) return true;
    if (prev == '/' && (next == '/' || next == '*')) return true;

    char pair[3] = { prev, next, '\0' };
    for (size_t i = 0; i < NSYMS; i++) {
        if (SYMS[i].len == 2 && memcmp(SYMS[i].text, pair, 2) == 0)
            return true;
    }

    return false;
}

static void uncomment_append(char **buf, size_t *on, size_t *cap, char c) {
    if (*on == *cap) {
        *cap = xgrow_cap(*cap, 64);
        *buf = xrealloc(*buf, *cap);
    }

    (*buf)[(*on)++] = c;
}

static int cmd_uncomment(const char *source) {
    size_t n = 0;
    char *src = NULL;
    char *out = NULL;
    size_t cap = 0;

    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(out);
        ERROR_POP(ctx);
        return 1;
    }

    src = (char *)read_source_file(source, &n);
    src[n] = '\0';
    cap = xchecked_add(xchecked_add(n, n), 64);
    out = xmalloc(cap);
    size_t on = 0;
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)src[i];

        /* Preserve string and byte literals verbatim. */
        if (c == '"') {
            uncomment_append(&out, &on, &cap, src[i++]);
            while (i < n) {
                uncomment_append(&out, &on, &cap, src[i]);
                if (src[i] == '\\' && i + 1 < n) {
                    i++;
                    uncomment_append(&out, &on, &cap, src[i]);
                    i++;
                    continue;
                }

                if (src[i] == '"') {
                    i++;
                    break;
                }

                i++;
            }

            continue;
        }

        /* Line comments: keep TODO comments, otherwise drop the comment
           text but retain the terminating newline. */
        if (c == '/' && i + 1 < n && src[i + 1] == '/') {
            size_t j = i + 2;
            while (j < n && (src[j] == ' ' || src[j] == '\t' || src[j] == '\r'))
                j++;
            bool keep = (j + 4 <= n && memcmp(src + j, "TODO", 4) == 0);
            if (keep) {
                while (i < n && src[i] != '\n')
                    uncomment_append(&out, &on, &cap, src[i++]);
            } else {
                i += 2;
                while (i < n && src[i] != '\n')
                    i++;
            }

            continue;
        }

        /* Block comments. */
        if (c == '/' && i + 1 < n && src[i + 1] == '*') {
            size_t end = n;
            for (size_t t = i + 2; t + 1 < n; t++) {
                if (src[t] == '*' && src[t + 1] == '/') {
                    end = t + 2;
                    break;
                }
            }

            size_t j = i + 2;
            while (j < end && (src[j] == ' ' || src[j] == '\t' ||
                               src[j] == '\r' || src[j] == '\n'))
                j++;
            bool keep = (j + 4 <= end && memcmp(src + j, "TODO", 4) == 0);

            if (keep) {
                while (i < end)
                    uncomment_append(&out, &on, &cap, src[i++]);
            } else {
                /* Preserve newlines from the comment to keep line structure. */
                bool had_nl = false;
                for (size_t t = i; t < end; t++) {
                    if (src[t] == '\n') {
                        uncomment_append(&out, &on, &cap, '\n');
                        had_nl = true;
                    }
                }

                if (!had_nl) {
                    char prev = (on > 0) ? out[on - 1] : '\0';
                    size_t p = end;
                    while (p < n && (src[p] == ' ' || src[p] == '\t' ||
                                     src[p] == '\r' || src[p] == '\n'))
                        p++;
                    char next = (p < n) ? src[p] : '\0';
                    bool ws_before = (on > 0 && (out[on - 1] == ' ' ||
                                                out[on - 1] == '\t' ||
                                                out[on - 1] == '\r' ||
                                                out[on - 1] == '\n'));
                    bool ws_after = (p > end);
                    if (!ws_before && !ws_after &&
                        uncomment_needs_separator(prev, next))
                        uncomment_append(&out, &on, &cap, ' ');
                }

                i = end;
            }

            continue;
        }

        uncomment_append(&out, &on, &cap, src[i++]);
    }

    FILE *wf = fopen(source, "wb");
    if (!wf) {
        cli_error("cannot write '%s': %s", source, strerror(errno));
        free(src);
        free(out);
        ERROR_POP(ctx);
        return 1;
    }

    if (on > 0) {
        if (fwrite(out, 1, on, wf) != on) {
            fclose(wf);
            cli_error("cannot write '%s': %s", source, strerror(errno));
            free(src);
            free(out);
            ERROR_POP(ctx);
            return 1;
        }

        fwrite(out, 1, on, stdout);
    }
    fflush(stdout);
    fclose(wf);

    free(src);
    free(out);
    ERROR_POP(ctx);
    return 0;
}

static int cmd_token(const char *source) {
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    char *src = NULL;

    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(lx.toks);
        ERROR_POP(ctx);
        return 1;
    }

    src = lex_source(source, &lx);
    dump_tokens(&lx);

    free(src);
    free(lx.toks);
    ERROR_POP(ctx);
    return 0;
}

static int cmd_build(const char *source) {
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    char *src = NULL;
    char *derived = NULL;
    Parser p;
    memset(&p, 0, sizeof p);
    StmtList prog;
    memset(&prog, 0, sizeof prog);
    Interp interp;
    memset(&interp, 0, sizeof interp);

    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(lx.toks);
        free(derived);
        free(prog.v);
        free(interp.out.data);
        free(interp.output_path);
        free(interp.inc_paths);
        dep_graph_free();
        ast_arena_free();
        ERROR_POP(ctx);
        return 1;
    }

    src = lex_source(source, &lx);

    p.t = lx.toks;
    p.n = lx.n;
    p.path = source;
    p.root = true;

    parse_program(&p, &prog);

    interp.fns = p.fns;
    interp.source_path = source;
    interp.out.little = true;
    interp.ret = vint(0);

    if (prog.n > 0 && prog.v[0]->kind == S_OUTPUT)
        interp.output_path = xstrndup(prog.v[0]->name, strlen(prog.v[0]->name));

    dep_graph_load(source, &prog);

    for (int pass = 0; pass < MAX_PASSES; pass++) {
        interp.pass = pass;
        interp.ns = NULL;
        interp.ninc = 0;
        include_push(&interp, (char *)source);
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
            error_warn(ERR_INTERNAL_CONSISTENCY, ERR_MSG_WARN_REGION_CONVERGE, MAX_PASSES);
    }

    int rc = 0;
    const char *out_path = interp.output_path;
    if (!out_path) {
        derived = out_default_path(source);
        out_path = derived;
    }

    if (!out_save(&interp.out, out_path)) rc = 1;

    free(derived);
    free(src);
    free(lx.toks);
    free(prog.v);
    free(interp.out.data);
    free(interp.output_path);
    free(interp.inc_paths);
    dep_graph_free();
    ast_arena_free();
    ERROR_POP(ctx);
    return rc;
}

typedef struct {
    char **v;
    size_t n, cap;
} PathList;

static void path_list_add(PathList *pl, const char *path) {
    if (pl->n == pl->cap) {
        pl->cap = xgrow_cap(pl->cap, 16);
        pl->v = xrealloc_array(pl->v, pl->cap, sizeof(*pl->v));
    }

    pl->v[pl->n++] = xstrndup(path, strlen(path));
}

static bool has_glob_meta(const char *s) {
    for (const char *p = s; *p; p++)
        if (*p == '*' || *p == '?' || *p == '[') return true;
    return false;
}

static void collect_directory(PathList *pl, const char *dirpath) {
    DIR *d = opendir(dirpath);
    if (!d) {
        cli_error("cannot open directory '%s': %s", dirpath, strerror(errno));
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;

        size_t dlen = strlen(dirpath);
        size_t nlen = strlen(ent->d_name);
        bool slash = dlen > 0 && dirpath[dlen - 1] != '/';
        char *full = xmalloc(xchecked_add(xchecked_add(dlen, nlen), slash ? 2 : 1));
        memcpy(full, dirpath, dlen);
        if (slash) full[dlen++] = '/';
        memcpy(full + dlen, ent->d_name, nlen + 1);

        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
            free(full);
            continue;
        }

        if (nlen < 4 || strcmp(ent->d_name + nlen - 4, ".bem") != 0) {
            free(full);
            continue;
        }

        path_list_add(pl, full);
        free(full);
    }

    closedir(d);
}

static void collect_argument(PathList *pl, const char *arg, bool *had_error) {
    if (has_glob_meta(arg)) {
        glob_t g;
        memset(&g, 0, sizeof g);
        int rc = glob(arg, 0, NULL, &g);
        if (rc == GLOB_NOMATCH) {
            cli_error("no matches for '%s'", arg);
            *had_error = true;
            globfree(&g);
            return;
        }

        if (rc != 0) {
            cli_error("glob failed for '%s'", arg);
            *had_error = true;
            globfree(&g);
            return;
        }

        for (size_t i = 0; i < g.gl_pathc; i++) {
            struct stat st;
            if (stat(g.gl_pathv[i], &st) == 0 && S_ISDIR(st.st_mode))
                collect_directory(pl, g.gl_pathv[i]);
            else
                path_list_add(pl, g.gl_pathv[i]);
        }

        globfree(&g);
        return;
    }

    struct stat st;
    if (stat(arg, &st) != 0) {
        cli_error("cannot access '%s': %s", arg, strerror(errno));
        *had_error = true;
        return;
    }

    if (S_ISDIR(st.st_mode))
        collect_directory(pl, arg);
    else
        path_list_add(pl, arg);
}

static int cmp_path(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int bem_cli(int argc, char **argv) {
    if (argc < 2) {
        cli_usage();
        return 2;
    }

    const char *command = argv[1];
    if (!strcmp(command, "help")) {
        cli_usage();
        return 0;
    }

    if (!strcmp(command, "version")) {
        cli_version();
        return 0;
    }

    bool build = !strcmp(command, "build");
    bool uncomment = !strcmp(command, "uncomment");
    if (!build && !uncomment && strcmp(command, "token")) {
        cli_error("unknown command '%s' (try 'bem help')", command);
        return 2;
    }

    if (argc < 3) {
        cli_error("'%s' requires a source file or directory (try 'bem help')", command);
        return 2;
    }

    PathList files = {0};
    bool had_error = false;
    for (int i = 2; i < argc; i++)
        collect_argument(&files, argv[i], &had_error);

    if (had_error) {
        for (size_t i = 0; i < files.n; i++) free(files.v[i]);
        free(files.v);
        return 2;
    }

    qsort(files.v, files.n, sizeof(*files.v), cmp_path);

    if (files.n == 0) {
        cli_error("'%s' matched no source files", command);
        for (size_t i = 0; i < files.n; i++) free(files.v[i]);
        free(files.v);
        return 2;
    }

    int rc = 0;
    for (size_t i = 0; i < files.n; i++) {
        int r = 0;
        if (build) r = cmd_build(files.v[i]);
        else if (uncomment) r = cmd_uncomment(files.v[i]);
        else r = cmd_token(files.v[i]);
        if (r != 0) rc = r;
    }

    for (size_t i = 0; i < files.n; i++) free(files.v[i]);
    free(files.v);
    return rc;
}

#endif
