#include "func.h"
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
    builtin_cap = xgrow_cap(builtin_cap, 8);
    builtins = xrealloc_array(builtins, builtin_cap, sizeof(*builtins));
  }

  builtins[builtin_len++] = *item;
}

const Builtin *builtin_find(const char *name) {
  registry_load();
  for (size_t i = 0; i < builtin_len; i++)
    if (!strcmp(builtins[i].name, name))
      return &builtins[i];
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
    emitter_cap = xgrow_cap(emitter_cap, 8);
    emitters = xrealloc_array(emitters, emitter_cap, sizeof(*emitters));
  }

  emitters[emitter_len].kind = kind;
  emitters[emitter_len].emit = emit;
  emitter_len++;
}

bool stmt_emit_run(Interp *interp, Stmt *stmt) {
  registry_load();
  for (size_t i = 0; i < emitter_len; i++) {
    if (emitters[i].kind != stmt->kind)
      continue;
    emitters[i].emit(interp, stmt);
    return true;
  }

  return false;
}

static Value fn_bittell(Interp *interp, Expr *e) {
  (void)e;
  return vint((int64_t)(interp->out.pos * 8 + (size_t)interp->out.bit_cnt));
}

static Value fn_seekbits(Interp *interp, Expr *e) {
  int line = e->line, col = e->col;
  int64_t target =
      as_int(interp, eval(interp, e->args[0]), line, col, "seekbits position");
  if (target < 0)
    runtime_error(interp, line, col, ERR_RUNTIME_NEG_SEEKBITS,
                  ERR_MSG_RUNTIME_NEG_SEEKBITS);
  out_seek_bits(&interp->out, (size_t)target);
  return vint((int64_t)(interp->out.pos * 8 + (size_t)interp->out.bit_cnt));
}

static Value fn_bits(Interp *interp, Expr *e) {
  int line = e->line, col = e->col;
  int64_t width =
      as_int(interp, eval(interp, e->args[0]), line, col, "bits width");
  if (width < 0 || width > 64)
    runtime_error(interp, line, col, ERR_RUNTIME_INTERNAL,
                  ERR_MSG_RUNTIME_INTERNAL, "bits width");
  Value vv = eval(interp, e->args[1]);
  int64_t val = as_int(interp, vv, line, col, "bits value");
  Value r = vint(val);
  r.bits = (int)width;
  r.is_unsigned = true;
  return r;
}

static Value fn_readbit(Interp *interp, Expr *e) {
  int line = e->line, col = e->col;
  need_input(interp, line, col);
  int64_t pos = as_int(interp, eval(interp, e->args[0]), line, col, "readbit position");
  if (pos < 0)
    return vint(-1);
  size_t bitpos = (size_t)pos;
  if (bitpos >= interp->in_n * 8)
    return vint(-1);
  unsigned byte = interp->in[bitpos / 8];
  unsigned bit = (byte >> (7 - (unsigned)(bitpos % 8))) & 1u;
  return vint((int64_t)bit);
}

static Value fn_abort(Interp *interp, Expr *e) {
  int line = e->line, col = e->col;
  int64_t code = as_int(interp, eval(interp, e->args[0]), line, col, "abort code");
  runtime_error(interp, line, col, ERR_RUNTIME_ABORT, "abort(%lld)",
                (long long)code);
  return vint(0);
}

static const BuiltinParam PARAMS_BITS[] = {
    {"width", {TY_INT, 64}, false, {V_INT, 0, false, 64}},
    {"value", {TY_UINT, 64}, false, {V_INT, 0, true, 64}}};

static const BuiltinParam PARAMS_SEEKBITS[] = {
    {"position", {TY_INT, 64}, false, {V_INT, 0, false, 64}}};

static const BuiltinParam PARAMS_READBIT[] = {
    {"position", {TY_INT, 64}, false, {V_INT, 0, false, 64}}};

static const BuiltinParam PARAMS_ABORT[] = {
    {"code", {TY_INT, 64}, false, {V_INT, 0, false, 64}}};

static const Builtin ITEM_BITS = {"bits",
                                   PARAMS_BITS,
                                   2,
                                   {V_INT, 0, true, 0},
                                   "bits(width, value) takes 2 arguments",
                                   fn_bits};

static const Builtin ITEM_BITTELL = {"bittell",
                                     NULL,
                                     0,
                                     {V_INT, 0, false, 64},
                                     "bittell() takes no arguments",
                                     fn_bittell};

static const Builtin ITEM_SEEKBITS = {"seekbits",
                                      PARAMS_SEEKBITS,
                                      1,
                                      {V_INT, 0, false, 64},
                                      "seekbits(position) takes 1 argument",
                                      fn_seekbits};

static const Builtin ITEM_READBIT = {"readbit",
                                     PARAMS_READBIT,
                                     1,
                                     {V_INT, 0, false, 64},
                                     "readbit(position) takes 1 argument",
                                     fn_readbit};

static const Builtin ITEM_ABORT = {"abort",
                                   PARAMS_ABORT,
                                   1,
                                   {V_INT, 0, false, 64},
                                   "abort(code) takes 1 argument",
                                   fn_abort};

static void registry_load(void) {
  static bool loaded;
  if (loaded)
    return;
  loaded = true;

  builtin_define(&ITEM_BITS);
  builtin_define(&ITEM_BITTELL);
  builtin_define(&ITEM_SEEKBITS);
  builtin_define(&ITEM_READBIT);
  builtin_define(&ITEM_ABORT);

  include_register();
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
  if (!b->fn)
    return b->result;
  return b->fn(interp, e);
}

