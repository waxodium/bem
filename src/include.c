#include "bem.h"
#include "func.h"

void include_push(Interp *interp, char *path) {
  if (interp->ninc == interp->capinc) {
    size_t cap = xgrow_cap(interp->capinc, 8);
    interp->inc_paths =
        xrealloc_array(interp->inc_paths, cap, sizeof(*interp->inc_paths));
    interp->capinc = cap;
  }

  interp->inc_paths[interp->ninc++] = path;
}

static void run_dep(Interp *interp, Dep *dep) {
  if (!dep->fns_registered) {
    dep->fns_registered = true;
    if (dep->fns) {
      Fn *tail = dep->fns;
      while (tail->next)
        tail = tail->next;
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
    if (s->op != 0 && !dep->required)
      return;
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
    codegen_error(interp, s->line, s->col, ERR_CODEGEN_INPUT_LOAD,
                  ERR_MSG_CODEGEN_INPUT_LOAD);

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
  for (size_t i = 0; i < prog.n && !interp->returning; i++)
    exec_stmt(interp, prog.v[i]);
  interp->source_path = outer;
  interp->ninc--;

  free(prog.v);
  free(lx.toks);
  free(src);
  free(path);
}

void include_register(void) { stmt_emit_define(S_INCLUDE, emit_include); }
