#include "bem.h"

static bool path_sep(char c) {
    return c == '/' || c == '\\';
}

static bool path_absolute(const char *path) {
    if (path[0] == '\0') return false;
    if (path_sep(path[0])) return true;
    if (path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        (path[2] == '\0' || path_sep(path[2])))
        return true;
    return false;
}

static char *path_dir(const char *path) {
    size_t cut = 0;
    for (size_t i = 0; path[i] != '\0'; i++)
        if (path_sep(path[i])) cut = i + 1;
    char *dir = xmalloc(xchecked_add(cut, 1));
    memcpy(dir, path, cut);
    dir[cut] = '\0';
    return dir;
}

static char *path_beside(const char *base, const char *path) {
    char *dir = path_dir(base);
    if (dir[0] == '\0') {
        free(dir);
        return xstrndup(path, strlen(path));
    }

    size_t dlen = strlen(dir);
    size_t plen = strlen(path);
    char *beside = xmalloc(xchecked_add(xchecked_add(dlen, plen), 1));
    memcpy(beside, dir, dlen);
    memcpy(beside + dlen, path, plen + 1);
    free(dir);
    return beside;
}

char *read_resolve_path(const char *path, const char *source_path) {
    if (path_absolute(path)) return xstrndup(path, strlen(path));

    char *beside = path_beside(source_path, path);
    if (!strcmp(beside, path)) return beside;

    errno = 0;
    FILE *probe = fopen(beside, "rb");
    if (probe) {
        fclose(probe);
        return beside;
    }

    if (errno != ENOENT) return beside;

    free(beside);
    return xstrndup(path, strlen(path));
}

static unsigned char *read_path_bytes_impl(const char *path, size_t *out_n, bool report) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (report) io_error(path, ERR_IO_READ_FILE, ERR_MSG_IO_READ_FILE, path, strerror(errno));
        return NULL;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        int e = errno;
        fclose(f);
        if (report) io_error(path, ERR_IO_SEEK_FILE, ERR_MSG_IO_SEEK_FILE, path, strerror(e));
        return NULL;
    }

    long sz = ftell(f);
    if (sz < 0) {
        int e = errno;
        fclose(f);
        if (report) io_error(path, ERR_IO_SIZE_FILE, ERR_MSG_IO_SIZE_FILE, path, strerror(e));
        return NULL;
    }

    rewind(f);
    unsigned char *buf = xmalloc(xchecked_add((size_t)sz, 1));
    size_t got = fread(buf, 1, (size_t)sz, f);
    bool bad = ferror(f) != 0;
    fclose(f);
    if (bad || got != (size_t)sz) {
        free(buf);
        if (report) io_error(path, ERR_IO_READ_BYTES, ERR_MSG_IO_READ_BYTES, path);
        return NULL;
    }

    *out_n = got;
    return buf;
}

unsigned char *read_path_bytes(const char *path, size_t *out_n) {
    return read_path_bytes_impl(path, out_n, true);
}

unsigned char *read_path_bytes_quiet(const char *path, size_t *out_n) {
    return read_path_bytes_impl(path, out_n, false);
}

unsigned char *read_file_bytes(const char *path, const char *source_path, size_t *out_n) {
    char *resolved = read_resolve_path(path, source_path);
    unsigned char *buf = read_path_bytes_quiet(resolved, out_n);
    free(resolved);
    return buf;
}

unsigned char *read_source_file(const char *path, size_t *out_n) {
    return read_path_bytes(path, out_n);
}


static Dep *dep_head;

Dep *dep_find(const char *path) {
    for (Dep *d = dep_head; d; d = d->next)
        if (!strcmp(d->path, path)) return d;
    return NULL;
}

static Dep *dep_new(const char *path) {
    Dep *d = xmalloc(sizeof *d);
    memset(d, 0, sizeof *d);
    d->path = xstrndup(path, strlen(path));
    d->inert = true;
    d->next = dep_head;
    dep_head = d;
    return d;
}

static bool expr_inert(const Expr *e) {
    if (!e) return true;
    switch (e->kind) {
        case E_INT:
        case E_BOOL:
        case E_STRING:
        case E_BYTES:
        case E_IDENT:
            return true;
        case E_UNARY:
            return expr_inert(e->a);
        case E_BINARY:
            return expr_inert(e->a) && expr_inert(e->b);
        case E_META:
            return expr_inert(e->a);
        case E_INDEX:
            return expr_inert(e->a) && expr_inert(e->b);
        case E_SLICE:
            return expr_inert(e->a) && expr_inert(e->b) && expr_inert(e->c);
        default:
            return false;
    }
}

static bool stmt_declaration_only(const Stmt *s) {
    switch (s->kind) {
        case S_CONST:  return expr_inert(s->e1);
        case S_FN:     return true;
        case S_OUTPUT: return true;
        default:       return false;
    }
}

static void dep_parse(Dep *d, const char *site_path, int line, int col) {
    size_t n = 0;
    unsigned char *src = read_path_bytes_quiet(d->path, &n);
    if (!src)
        parse_error(site_path, line, col, ERR_CODEGEN_INCLUDE_LOAD,
                    ERR_MSG_CODEGEN_INCLUDE_LOAD, d->path);

    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.src = (const char *)src;
    lx.len = n;
    lx.line = 1;
    lx.col = 1;
    lx.path = d->path;

    Parser p;
    memset(&p, 0, sizeof p);
    p.path = d->path;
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

    d->prog = prog;
    d->fns = p.fns;
    d->owns_prog = true;
    for (size_t i = 0; i < prog.n; i++)
        if (!stmt_declaration_only(prog.v[i])) d->inert = false;
}

static void dep_scan(Dep *d) {
    d->visiting = true;
    for (size_t i = 0; i < d->prog.n; i++) {
        Stmt *s = d->prog.v[i];
        if (s->kind != S_INCLUDE) continue;
        Dep *child = dep_find(s->name);
        if (child) {
            if (child->visiting)
                parse_error(d->path, s->line, s->col, ERR_CODEGEN_INCLUDE_CIRCULAR,
                            ERR_MSG_CODEGEN_INCLUDE_CIRCULAR, child->path);
            continue;
        }
        child = dep_new(s->name);
        dep_parse(child, d->path, s->line, s->col);
        dep_scan(child);
    }
    d->visiting = false;
}

static bool expr_refs(const Expr *e, const char *name) {
    if (!e) return false;
    if ((e->kind == E_IDENT || e->kind == E_CALL) && e->name && !strcmp(e->name, name))
        return true;
    switch (e->kind) {
        case E_UNARY:
            return expr_refs(e->a, name);
        case E_BINARY:
            return expr_refs(e->a, name) || expr_refs(e->b, name);
        case E_CALL:
            for (size_t i = 0; i < e->nargs; i++)
                if (expr_refs(e->args[i], name)) return true;
            return false;
        case E_INDEX:
            return expr_refs(e->a, name) || expr_refs(e->b, name);
        case E_SLICE:
            return expr_refs(e->a, name) || expr_refs(e->b, name) || expr_refs(e->c, name);
        case E_META:
        case E_READ_BYTES:
        case E_READ_BITS:
        case E_INCLUDE:
            return expr_refs(e->a, name);
        default:
            return false;
    }
}

static bool stmt_refs(const Stmt *s, const char *name) {
    if (!s) return false;
    if (s->kind == S_ASSIGN && s->name && !strcmp(s->name, name)) return true;
    if (expr_refs(s->e1, name) || expr_refs(s->e2, name) || expr_refs(s->e3, name)) return true;
    if (s->init_stmt && stmt_refs(s->init_stmt, name)) return true;
    if (s->step_stmt && stmt_refs(s->step_stmt, name)) return true;
    for (size_t i = 0; i < s->nbody; i++)
        if (stmt_refs(s->body[i], name)) return true;
    return s->els && stmt_refs(s->els, name);
}

static bool dep_uses_decl(const Dep *needed, const Dep *candidate) {
    for (size_t i = 0; i < candidate->prog.n; i++) {
        const Stmt *dec = candidate->prog.v[i];
        if (dec->kind != S_CONST && dec->kind != S_FN) continue;
        if (!dec->name) continue;
        for (size_t k = 0; k < needed->prog.n; k++)
            if (stmt_refs(needed->prog.v[k], dec->name)) return true;
    }
    return false;
}

static bool stmt_has_dynamic_include(const Stmt *s) {
    if (!s) return false;
    if (s->kind == S_INCLUDE && s->op == 0) return true;
    if (s->init_stmt && stmt_has_dynamic_include(s->init_stmt)) return true;
    if (s->step_stmt && stmt_has_dynamic_include(s->step_stmt)) return true;
    for (size_t i = 0; i < s->nbody; i++)
        if (stmt_has_dynamic_include(s->body[i])) return true;
    return s->els && stmt_has_dynamic_include(s->els);
}

static bool dep_referenced_by_required(const Dep *candidate) {
    for (Dep *r = dep_head; r; r = r->next) {
        if (!r->required) continue;
        if (dep_uses_decl(r, candidate)) return true;
    }
    return false;
}

static void dep_closure(void) {
    bool changed = true;
    while (changed) {
        changed = false;
        for (Dep *r = dep_head; r; r = r->next) {
            if (!r->required) continue;

            bool dynamic = false;
            for (size_t i = 0; i < r->prog.n; i++)
                if (stmt_has_dynamic_include(r->prog.v[i])) dynamic = true;
            if (dynamic) {
                for (Dep *d = dep_head; d; d = d->next) {
                    if (d->required) continue;
                    d->required = true;
                    changed = true;
                }
                continue;
            }

            for (size_t i = 0; i < r->prog.n; i++) {
                Stmt *s = r->prog.v[i];
                if (s->kind != S_INCLUDE) continue;
                Dep *c = dep_find(s->name);
                if (!c || c->required) continue;
                if (!c->inert || dep_referenced_by_required(c)) {
                    c->required = true;
                    changed = true;
                }
            }
        }
    }
}

void dep_graph_load(const char *root_path, StmtList *root_prog) {
    Dep *root = dep_new(root_path);
    root->prog = *root_prog;
    root->owns_prog = false;
    root->inert = false;
    root->required = true;
    dep_scan(root);
    dep_closure();
}

void dep_graph_free(void) {
    while (dep_head) {
        Dep *next = dep_head->next;
        if (dep_head->owns_prog) free(dep_head->prog.v);
        free(dep_head->path);
        free(dep_head);
        dep_head = next;
    }
}

void canon_path(char *out, size_t cap, const char *path) {
    if (!out || cap == 0) return;

    size_t len = strlen(path);
    size_t on = 0;
    size_t i = 0;

    if (len > 0 && (path[0] == '/' || path[0] == '\\')) {
        out[on++] = '/';
        i = 1;
    } else if (len >= 2 && path[1] == ':' &&
               ((path[0] >= 'A' && path[0] <= 'Z') ||
                (path[0] >= 'a' && path[0] <= 'z'))) {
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
