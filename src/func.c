#include "bem.h"


static Builtin *builtins;
static size_t builtin_len;
static size_t builtin_cap;

static StmtEmitter *emitters;
static size_t emitter_len;
static size_t emitter_cap;

static void registry_load(void);

void builtin_define(const Builtin *item) {
    registry_load();
    if (builtin_len == builtin_cap) {
        if (builtin_cap == 0) {
            builtin_cap = 8;
        } else {
            builtin_cap *= 2;
        }

        builtins = xrealloc(builtins, builtin_cap * sizeof(*builtins));
    }

    builtins[builtin_len++] = *item;
}

const Builtin *builtin_find(const char *name) {
    registry_load();
    for (size_t i = 0; i < builtin_len; i++)
        if (!strcmp(builtins[i].name, name)) return &builtins[i];
    return NULL;
}

size_t builtin_count(void) {
    registry_load();
    return builtin_len;
}

const Builtin *builtin_at(size_t i) {
    registry_load();
    return i < builtin_len ? &builtins[i] : NULL;
}

void builtin_free(void) {
    free(builtins);
    builtins = NULL;
    builtin_len = 0;
    builtin_cap = 0;
    free(emitters);
    emitters = NULL;
    emitter_len = 0;
    emitter_cap = 0;
}

void stmt_emit_define(StmtKind kind, StmtEmitFn emit) {
    registry_load();
    if (emitter_len == emitter_cap) {
        if (emitter_cap == 0) {
            emitter_cap = 8;
        } else {
            emitter_cap *= 2;
        }

        emitters = xrealloc(emitters, emitter_cap * sizeof(*emitters));
    }

    emitters[emitter_len].kind = kind;
    emitters[emitter_len].emit = emit;
    emitter_len++;
}

bool stmt_emit_run(Interp *interp, Stmt *stmt) {
    registry_load();
    for (size_t i = 0; i < emitter_len; i++) {
        if (emitters[i].kind != stmt->kind) continue;
        emitters[i].emit(interp, stmt);
        return true;
    }

    return false;
}


static Value fn_tell(Interp *interp, Expr *e) {
    (void)e;
    return vint((int64_t)interp->out.pos);
}

static Value fn_readat(Interp *interp, Expr *e) {
    int line = e->line, col = e->col;
    need_input(interp, line, col);
    Value pv = eval(interp, e->args[0]);
    Value cv = eval(interp, e->args[1]);
    int64_t pos = as_int(interp, pv, line, col, "readat position");
    int64_t count = as_int(interp, cv, line, col, "readat count");
    if (pos < 0 || count < 0)
        runtime_error(interp, line, col, ERR_RUNTIME_READAT_NEG, ERR_MSG_RUNTIME_READAT_NEG);
    if ((uint64_t)pos + (uint64_t)count > (uint64_t)interp->in_n)
        runtime_error(interp, line, col, ERR_RUNTIME_READAT_RANGE, ERR_MSG_RUNTIME_READAT_RANGE,
                      (long long)pos, (long long)count, interp->in_n);
    unsigned char *buf = xmalloc((size_t)count + 1);
    memcpy(buf, interp->in + pos, (size_t)count);
    return vbytes(buf, (size_t)count);
}

static Value fn_readseek(Interp *interp, Expr *e) {
    int line = e->line, col = e->col;
    need_input(interp, line, col);
    Value pv = eval(interp, e->args[0]);
    int64_t pos = as_int(interp, pv, line, col, "readseek position");
    if (pos < 0 || (uint64_t)pos > (uint64_t)interp->in_n)
        runtime_error(interp, line, col, ERR_RUNTIME_READSEEK_RANGE, ERR_MSG_RUNTIME_READSEEK_RANGE,
                      (long long)pos, interp->in_n);
    interp->in_pos = (size_t)pos;
    interp->in_bit = 0;
    return vint(pos);
}

static Value fn_readtell(Interp *interp, Expr *e) {
    need_input(interp, e->line, e->col);
    return vint((int64_t)interp->in_pos);
}


static void emit_write(Interp *interp, Stmt *s) {
    switch (s->op) {
        case WR_BYTE: {
            Value v = eval(interp, s->e1);
            out_flush_bits(&interp->out);
            if (v.kind == V_BYTES) {
                out_write(&interp->out, v.b.p, v.b.n);
                return;
            }

            int64_t x = v.i;
            if (x < 0 || x > 255)
                codegen_error(interp, s->line, s->col, ERR_CODEGEN_WRITE_RANGE,
                              ERR_MSG_CODEGEN_WRITE_RANGE, (long long)x);
            out_byte(&interp->out, (unsigned)x);
            return;
        }

        case WR_BITS: {
            Value vv = eval(interp, s->e1);
            int64_t value = as_int(interp, vv, s->line, s->col, "writebits value");
            int64_t n = as_int(interp, eval(interp, s->e2), s->line, s->col, "writebits<> width");
            if (n < 0 || n > 64)
                codegen_error(interp, s->line, s->col, ERR_CODEGEN_WRITEBITS_WIDTH,
                              ERR_MSG_CODEGEN_WRITEBITS_WIDTH);
            out_bits(&interp->out, (uint64_t)value, (int)n);
            return;
        }

        case WR_WIDTH: {
            int64_t value = as_int(interp, eval(interp, s->e1), s->line, s->col, "write<> value");
            int64_t n = as_int(interp, eval(interp, s->e2), s->line, s->col, "write<> width");
            if (n < 0 || n > 8)
                codegen_error(interp, s->line, s->col, ERR_CODEGEN_WRITE_WIDTH,
                              ERR_MSG_CODEGEN_WRITE_WIDTH);
            if (n == 0) return;
            out_fixed(&interp->out, (uint64_t)value & out_mask((int)n), (int)n);
            return;
        }

        default:
            codegen_error(interp, s->line, s->col, ERR_CODEGEN_UNKNOWN_WRITE,
                          ERR_MSG_CODEGEN_UNKNOWN_WRITE);
    }
}

static void emit_fill(Interp *interp, Stmt *s) {
    Value cv = eval(interp, s->e1);
    Value bv = eval(interp, s->e2);
    int64_t count = as_int(interp, cv, s->line, s->col, "fill count");
    int64_t byte = as_int(interp, bv, s->line, s->col, "fill byte");
    if (count < 0)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_NEG_FILL, ERR_MSG_CODEGEN_NEG_FILL);
    if ((uint64_t)count > (uint64_t)SIZE_MAX)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_FILL_TOO_LARGE,
                      ERR_MSG_CODEGEN_FILL_TOO_LARGE);
    if (byte < 0 || byte > 255)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_FILL_BYTE, ERR_MSG_CODEGEN_FILL_BYTE);
    out_flush_bits(&interp->out);
    out_repeat(&interp->out, (unsigned char)byte, (size_t)count);
}

static void emit_pad(Interp *interp, Stmt *s) {
    int64_t target = as_int(interp, eval(interp, s->e1), s->line, s->col, "pad position");
    out_flush_bits(&interp->out);
    if (target < 0)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_NEG_PAD, ERR_MSG_CODEGEN_NEG_PAD);
    if ((uint64_t)target > (uint64_t)interp->out.pos)
        out_move_to(&interp->out, (size_t)target);
}

static void emit_seek(Interp *interp, Stmt *s) {
    int64_t target = as_int(interp, eval(interp, s->e1), s->line, s->col, "seek position");
    if (target < 0)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_NEG_SEEK, ERR_MSG_CODEGEN_NEG_SEEK);
    out_move_to(&interp->out, (size_t)target);
}

static void emit_skip(Interp *interp, Stmt *s) {
    int64_t n = as_int(interp, eval(interp, s->e1), s->line, s->col, "skip amount");
    if (n < 0)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_NEG_SKIP, ERR_MSG_CODEGEN_NEG_SKIP);
    if ((uint64_t)interp->out.pos + (uint64_t)n > (uint64_t)SIZE_MAX)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_SKIP_OVERFLOW,
                      ERR_MSG_CODEGEN_SKIP_OVERFLOW);
    out_move_to(&interp->out, interp->out.pos + (size_t)n);
}

static void emit_alignto(Interp *interp, Stmt *s) {
    int64_t a = as_int(interp, eval(interp, s->e1), s->line, s->col, "alignment");
    if (a <= 0)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_ALIGN_POS, ERR_MSG_CODEGEN_ALIGN_POS);
    out_align_bits(&interp->out, (size_t)a);
}

static void emit_align(Interp *interp, Stmt *s) {
    int64_t a = as_int(interp, eval(interp, s->e1), s->line, s->col, "alignment");
    if (a <= 0)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_ALIGN_POS_GEN, ERR_MSG_CODEGEN_ALIGN_POS_GEN);
    out_flush_bits(&interp->out);
    size_t p = interp->out.pos;
    size_t rem = p % (size_t)a;
    if (rem) out_move_to(&interp->out, p + ((size_t)a - rem));
}

static void emit_embed(Interp *interp, Stmt *s) {
    Value pv = eval(interp, s->e1);
    if (pv.kind != V_BYTES)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_EMBED_PATH, ERR_MSG_CODEGEN_EMBED_PATH);
    if (memchr(pv.b.p, '\0', pv.b.n))
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_EMBED_NUL, ERR_MSG_CODEGEN_EMBED_NUL);
    char *path = xstrndup((const char *)pv.b.p, pv.b.n);
    size_t n = 0;
    unsigned char *buf = read_file_bytes(path, interp->source_path, &n);
    free(path);
    if (!buf)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_EMBED_LOAD, ERR_MSG_CODEGEN_EMBED_LOAD);
    out_flush_bits(&interp->out);
    out_write(&interp->out, buf, n);
    free(buf);
}


void include_push(Interp *interp, char *path) {
    if (interp->ninc == interp->capinc) {
        size_t cap = interp->capinc == 0 ? 8 : interp->capinc * 2;
        interp->inc_paths = xrealloc(interp->inc_paths, cap * sizeof(*interp->inc_paths));
        interp->capinc = cap;
    }

    interp->inc_paths[interp->ninc++] = path;
}

/*
 * include "file.bem" composes another BEM source file into this emission
 * process: the file is read, lexed and parsed now, and its instructions run
 * against the current output and emission position. Nested includes resolve
 * relative to the file that names them, and a file that includes itself is a
 * compile-time error.
 */
static void emit_include(Interp *interp, Stmt *s) {
    char *path = xstrndup(s->name, strlen(s->name));
    for (size_t i = 0; i < interp->ninc; i++) {
        if (!strcmp(interp->inc_paths[i], path))
            codegen_error(interp, s->line, s->col, ERR_CODEGEN_INCLUDE_CIRCULAR,
                          ERR_MSG_CODEGEN_INCLUDE_CIRCULAR, path);
    }

    size_t n = 0;
    unsigned char *src = read_path_bytes(path, &n);
    if (!src)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_INPUT_LOAD, ERR_MSG_CODEGEN_INPUT_LOAD);

    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.src = (const char *)src;
    lx.len = n;
    lx.line = 1;
    lx.col = 1;
    lx.path = path;
    if (!lex_all(&lx)) {
        free(src);
        free(lx.toks);
        free(path);
        longjmp(interp->jb, 1);
    }

    Parser p;
    memset(&p, 0, sizeof p);
    p.t = lx.toks;
    p.n = lx.n;
    p.path = path;
    p.fns = interp->fns;
    StmtList prog;
    memset(&prog, 0, sizeof prog);
    if (setjmp(p.jb)) {
        free(src);
        free(lx.toks);
        free(path);
        longjmp(interp->jb, 1);
    }

    parse_program(&p, &prog);
    interp->fns = p.fns;

    include_push(interp, path);
    const char *outer = interp->source_path;
    interp->source_path = path;
    for (size_t i = 0; i < prog.n && !interp->returning; i++) exec_stmt(interp, prog.v[i]);
    interp->source_path = outer;
    interp->ninc--;

    free(prog.v);
    free(lx.toks);
    free(src);
    free(path);
}

static const BuiltinParam PARAMS_READAT[] = {
    { "position", { TY_INT, 64 }, false, { V_INT, 0, { NULL, 0 } } },
    { "count",    { TY_INT, 64 }, false, { V_INT, 0, { NULL, 0 } } }
};

static const BuiltinParam PARAMS_READSEEK[] = {
    { "position", { TY_INT, 64 }, false, { V_INT, 0, { NULL, 0 } } }
};

static const Builtin ITEM_TELL = {
    "tell", NULL, 0, { V_INT, 0, { NULL, 0 } }, "tell() takes no arguments", fn_tell
};

static const Builtin ITEM_READAT = {
    "readat", PARAMS_READAT, 2, { V_BYTES, 0, { NULL, 0 } },
    "readat(position, count) takes 2 arguments", fn_readat
};

static const Builtin ITEM_READSEEK = {
    "readseek", PARAMS_READSEEK, 1, { V_INT, 0, { NULL, 0 } },
    "readseek(position) takes 1 argument", fn_readseek
};

static const Builtin ITEM_READTELL = {
    "readtell", NULL, 0, { V_INT, 0, { NULL, 0 } }, "readtell() takes no arguments", fn_readtell
};

static void registry_load(void) {
    static bool loaded;
    if (loaded) return;
    loaded = true;

    builtin_define(&ITEM_TELL);
    builtin_define(&ITEM_READAT);
    builtin_define(&ITEM_READSEEK);
    builtin_define(&ITEM_READTELL);

    stmt_emit_define(S_WRITE, emit_write);
    stmt_emit_define(S_FILL, emit_fill);
    stmt_emit_define(S_PAD, emit_pad);
    stmt_emit_define(S_SEEK, emit_seek);
    stmt_emit_define(S_SKIP, emit_skip);
    stmt_emit_define(S_ALIGNTO, emit_alignto);
    stmt_emit_define(S_ALIGN, emit_align);
    stmt_emit_define(S_EMBED, emit_embed);
    stmt_emit_define(S_INCLUDE, emit_include);
}


Value builtin_call(Interp *interp, Expr *e, bool *handled) {
    const Builtin *b = builtin_find(e->name);
    if (!b) {
        *handled = false;
        return vint(0);
    }

    *handled = true;
    if (e->nargs != b->nparams)
        runtime_error(interp, e->line, e->col, ERR_RUNTIME_BUILTIN_ARITY,
                      ERR_MSG_RUNTIME_BUILTIN_ARITY, b->arity_error);
    if (!b->fn) return b->result;
    return b->fn(interp, e);
}

Value builtin_meta(Interp *interp, Expr *e) {
    bool is_offset = keyword_lookup(e->name) == KW_OFFSET;
    int line = e->line, col = e->col;
    if (!e->a) {
        if (is_offset)
            runtime_error(interp, line, col, ERR_RUNTIME_OFFSET_REGION,
                          ERR_MSG_RUNTIME_OFFSET_REGION);
        return vint((int64_t)interp->out.n);
    }

    if (e->a->kind == E_IDENT) {
        const char *rn = e->a->name;
        Region *r = find_prev_region(interp, rn);
        if (!r) {
            Binding *b = lookup(interp, rn);
            if (b && b->v.kind == V_BYTES) {
                if (is_offset)
                    runtime_error(interp, line, col, ERR_RUNTIME_NOT_REGION,
                                  ERR_MSG_RUNTIME_NOT_REGION, rn);
                return vint((int64_t)b->v.b.n);
            }

            if (interp->pass == 0) return vint(0);
            runtime_error(interp, line, col, ERR_RUNTIME_UNKNOWN_REGION,
                          ERR_MSG_RUNTIME_UNKNOWN_REGION, rn);
        }

        if (is_offset) {
            return vint(r->off);
        }

        return vint(r->size);
    }

    Value v = eval(interp, e->a);
    if (is_offset)
        runtime_error(interp, line, col, ERR_RUNTIME_OFFSET_REGION, ERR_MSG_RUNTIME_OFFSET_REGION);
    if (v.kind != V_BYTES)
        runtime_error(interp, line, col, ERR_RUNTIME_SIZE_BYTES, ERR_MSG_RUNTIME_SIZE_BYTES);
    return vint((int64_t)v.b.n);
}

Value builtin_include(Interp *interp, Expr *e) {
    Value pv = eval(interp, e->a);
    if (pv.kind != V_BYTES)
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_INPUT_REQ, ERR_MSG_CODEGEN_INPUT_REQ);
    char *path = xstrndup((const char *)pv.b.p, pv.b.n);
    if (memchr(pv.b.p, '\0', pv.b.n))
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_INPUT_NUL, ERR_MSG_CODEGEN_INPUT_NUL);
    size_t n = 0;
    unsigned char *buf = read_file_bytes(path, interp->source_path, &n);
    free(path);
    if (!buf)
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_INPUT_LOAD, ERR_MSG_CODEGEN_INPUT_LOAD);
    interp->in = buf;
    interp->in_n = n;
    interp->in_pos = 0;
    interp->in_bit = 0;
    interp->has_input = true;
    return vbytes(buf, n);
}

Value builtin_read_bytes(Interp *interp, Expr *e) {
    int64_t n = as_int(interp, eval(interp, e->a), e->line, e->col, "read<> width");
    if (n < 1 || n > 8)
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_READ_WIDTH, ERR_MSG_CODEGEN_READ_WIDTH);

    return vint(read_fixed(interp, (int)n, e->line, e->col));
}

Value builtin_read_bits(Interp *interp, Expr *e) {
    int64_t n = as_int(interp, eval(interp, e->a), e->line, e->col, "readbits<> width");
    if (n < 0 || n > 64)
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_READBITS_WIDTH,
                      ERR_MSG_CODEGEN_READBITS_WIDTH);

    return vint(read_bits(interp, (int)n, e->line, e->col));
}
