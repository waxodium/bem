#include "bem.h"
#include "func.h"

void include_push(Interp *interp, char *path) {
    if (interp->ninc == interp->capinc) {
        size_t cap = xgrow_cap(interp->capinc, 8);
        interp->inc_paths = xrealloc_array(interp->inc_paths, cap, sizeof(*interp->inc_paths));
        interp->capinc = cap;
    }

    interp->inc_paths[interp->ninc++] = path;
}

static bool path_is_bem_source(const char *path) {
    size_t n = strlen(path);
    if (n < 4) return false;
    const char *ext = path + n - 4;
    return ext[0] == '.' &&
           (ext[1] == 'b' || ext[1] == 'B') &&
           (ext[2] == 'e' || ext[2] == 'E') &&
           (ext[3] == 'm' || ext[3] == 'M');
}

static bool regions_equal(const Interp *interp) {
    if (interp->ncur != interp->nprev) return false;
    for (size_t i = 0; i < interp->ncur; i++) {
        if (strcmp(interp->cur[i].name, interp->prev[i].name)) return false;
        if (interp->cur[i].off != interp->prev[i].off) return false;
        if (interp->cur[i].size != interp->prev[i].size) return false;
    }

    return true;
}

static void exec_module_program(Interp *interp, const StmtList *prog) {
    Scope root;
    root.parent = NULL;
    root.vars = NULL;
    interp->scope = &root;
    for (size_t i = 0; i < prog->n && !interp->returning; i++)
        exec_stmt(interp, prog->v[i]);
    interp->scope = NULL;
}

static char *path_canon(const char *path) {
    size_t len = strlen(path);
    char *out = xmalloc(xchecked_add(len, 2));
    size_t on = 0;
    size_t i = 0;
    if (path[0] == '/' || path[0] == '\\') {
        out[on++] = '/';
        i = 1;
    } else if (len >= 2 && path[1] == ':' &&
               ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))) {
        out[on++] = path[0];
        out[on++] = ':';
        i = 2;
        if (path[i] == '/' || path[i] == '\\') {
            out[on++] = '/';
            i++;
        }
    }
    size_t floor = on;
    while (i < len) {
        size_t start = i;
        while (i < len && path[i] != '/' && path[i] != '\\') i++;
        size_t clen = i - start;
        if (i < len) i++;
        if (clen == 0 || (clen == 1 && path[start] == '.')) continue;
        if (clen == 2 && path[start] == '.' && path[start + 1] == '.' && on > floor) {
            size_t p = on;
            while (p > floor && out[p - 1] != '/') p--;
            if (p > floor && out[p - 1] == '/') p--;
            on = p;
            continue;
        }
        if (on > 0 && out[on - 1] != '/' && out[on - 1] != ':') out[on++] = '/';
        memcpy(out + on, path + start, clen);
        on += clen;
    }
    if (on == 0) out[on++] = '.';
    out[on] = '\0';
    return out;
}

static bool same_file(const char *a, const char *b) {
    char *ca = path_canon(a);
    char *cb = path_canon(b);
    bool same = !strcmp(ca, cb);
    free(ca);
    free(cb);
    return same;
}

Value compile_module(Interp *interp, const char *path, int line, int col) {
    for (size_t i = 0; i < interp->ninc; i++) {
        if (!same_file(interp->inc_paths[i], path)) continue;
        char *shown = path_canon(path);
        codegen_error(interp, line, col, ERR_CODEGEN_INCLUDE_CIRCULAR,
                      ERR_MSG_CODEGEN_INCLUDE_CIRCULAR, shown);
    }

    size_t n = 0;
    unsigned char *src = read_path_bytes_quiet(path, &n);
    if (!src)
        codegen_error(interp, line, col, ERR_CODEGEN_INPUT_LOAD, ERR_MSG_CODEGEN_INPUT_LOAD);

    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.src = (const char *)src;
    lx.len = n;
    lx.line = 1;
    lx.col = 1;
    lx.path = path;

    Parser p;
    memset(&p, 0, sizeof p);
    p.path = path;
    StmtList prog;
    memset(&prog, 0, sizeof prog);

    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(lx.toks);
        ERROR_POP(ctx);
        error_raise();
    }

    lex_all(&lx);
    p.t = lx.toks;
    p.n = lx.n;
    parse_program(&p, &prog);
    ERROR_POP(ctx);

    free(src);
    free(lx.toks);

    Output outer_out = interp->out;
    Scope *outer_scope = interp->scope;
    Fn *outer_fns = interp->fns;
    Region outer_prev[MAX_REGIONS];
    memcpy(outer_prev, interp->prev, interp->nprev * sizeof(outer_prev[0]));
    size_t outer_nprev = interp->nprev;
    Region outer_cur[MAX_REGIONS];
    memcpy(outer_cur, interp->cur, interp->ncur * sizeof(outer_cur[0]));
    size_t outer_ncur = interp->ncur;
    const unsigned char *outer_in = interp->in;
    size_t outer_in_n = interp->in_n;
    size_t outer_in_pos = interp->in_pos;
    size_t outer_in_bit = interp->in_bit;
    bool outer_has_input = interp->has_input;
    const char *outer_source = interp->source_path;
    int outer_depth = interp->depth;
    bool outer_returning = interp->returning;
    Value outer_ret = interp->ret;
    int outer_pass = interp->pass;

    interp->fns = p.fns;
    interp->source_path = path;
    interp->scope = NULL;
    interp->depth = 0;
    interp->returning = false;
    interp->ret = vint(0);
    interp->has_input = false;
    interp->in = NULL;
    interp->in_n = 0;
    interp->in_pos = 0;
    interp->in_bit = 0;
    interp->nprev = 0;
    interp->ncur = 0;

    include_push(interp, (char *)path);

    Output result;
    memset(&result, 0, sizeof result);
    for (int pass = 0; pass < MAX_PASSES; pass++) {
        memset(&interp->out, 0, sizeof interp->out);
        interp->out.little = true;
        interp->pass = pass;
        interp->ncur = 0;
        interp->returning = false;
        interp->ret = vint(0);
        interp->depth = 0;
        exec_module_program(interp, &prog);
        out_flush_bits(&interp->out);
        bool stable = pass > 0 && regions_equal(interp);
        free(result.data);
        result = interp->out;
        if (stable) break;
        interp->nprev = interp->ncur;
        memcpy(interp->prev, interp->cur, interp->ncur * sizeof(interp->prev[0]));
    }

    interp->ninc--;
    interp->out = outer_out;
    interp->scope = outer_scope;
    interp->fns = outer_fns;
    memcpy(interp->prev, outer_prev, outer_nprev * sizeof(outer_prev[0]));
    interp->nprev = outer_nprev;
    memcpy(interp->cur, outer_cur, outer_ncur * sizeof(outer_cur[0]));
    interp->ncur = outer_ncur;
    interp->in = outer_in;
    interp->in_n = outer_in_n;
    interp->in_pos = outer_in_pos;
    interp->in_bit = outer_in_bit;
    interp->has_input = outer_has_input;
    interp->source_path = outer_source;
    interp->depth = outer_depth;
    interp->returning = outer_returning;
    interp->ret = outer_ret;
    interp->pass = outer_pass;
    free(prog.v);

    return vbytes(result.data, result.n);
}

static void run_dep(Interp *interp, Dep *dep) {
    if (!dep->fns_registered) {
        dep->fns_registered = true;
        if (dep->fns) {
            Fn *tail = dep->fns;
            while (tail->next) tail = tail->next;
            tail->next = interp->fns;
            interp->fns = dep->fns;
        }
    }

    include_push(interp, dep->path);
    const char *outer = interp->source_path;
    interp->source_path = dep->path;
    for (size_t i = 0; i < dep->prog.n && !interp->returning; i++)
        exec_stmt(interp, dep->prog.v[i]);
    interp->source_path = outer;
    interp->ninc--;
}

static void emit_include(Interp *interp, Stmt *s) {
    Dep *dep = dep_find(s->name);
    if (dep) {
        if (s->op != 0 && !dep->required) return;
        run_dep(interp, dep);
        return;
    }

    char *path = xstrndup(s->name, strlen(s->name));
    for (size_t i = 0; i < interp->ninc; i++) {
        if (!strcmp(interp->inc_paths[i], path))
            codegen_error(interp, s->line, s->col, ERR_CODEGEN_INCLUDE_CIRCULAR,
                          ERR_MSG_CODEGEN_INCLUDE_CIRCULAR, path);
    }

    size_t n = 0;
    unsigned char *src = read_path_bytes_quiet(path, &n);
    if (!src)
        codegen_error(interp, s->line, s->col, ERR_CODEGEN_INPUT_LOAD, ERR_MSG_CODEGEN_INPUT_LOAD);

    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.src = (const char *)src;
    lx.len = n;
    lx.line = 1;
    lx.col = 1;
    lx.path = path;

    Parser p;
    memset(&p, 0, sizeof p);
    p.path = path;
    p.fns = interp->fns;
    StmtList prog;
    memset(&prog, 0, sizeof prog);

    ErrorCtx ctx;
    ERROR_PUSH(ctx);
    if (ERROR_TRY(ctx)) {
        free(src);
        free(lx.toks);
        free(path);
        ERROR_POP(ctx);
        error_raise();
    }

    lex_all(&lx);
    p.t = lx.toks;
    p.n = lx.n;
    parse_program(&p, &prog);
    ERROR_POP(ctx);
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

Value builtin_include(Interp *interp, Expr *e) {
    Value pv = eval(interp, e->a);
    if (pv.kind != V_BYTES)
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_INPUT_REQ, ERR_MSG_CODEGEN_INPUT_REQ);
    char *path = xstrndup((const char *)pv.b.p, pv.b.n);
    if (memchr(pv.b.p, '\0', pv.b.n))
        codegen_error(interp, e->line, e->col, ERR_CODEGEN_INPUT_NUL, ERR_MSG_CODEGEN_INPUT_NUL);
    if (path_is_bem_source(path)) {
        char *resolved = read_resolve_path(path, interp->source_path);
        free(path);
        Value module = compile_module(interp, resolved, e->line, e->col);
        free(resolved);
        return module;
    }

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

void include_register(void) {
    stmt_emit_define(S_INCLUDE, emit_include);
}

