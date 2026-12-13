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
    runtime_error(interp, line, col, ERR_RUNTIME_READAT_NEG,
                  ERR_MSG_RUNTIME_READAT_NEG);
  if ((uint64_t)pos + (uint64_t)count > (uint64_t)interp->in_n)
    runtime_error(interp, line, col, ERR_RUNTIME_READAT_RANGE,
                  ERR_MSG_RUNTIME_READAT_RANGE, (long long)pos,
                  (long long)count, interp->in_n);
  unsigned char *buf = xmalloc(xchecked_add((size_t)count, 1));
  memcpy(buf, interp->in + pos, (size_t)count);
  return vbytes(buf, (size_t)count);
}

static Value fn_readseek(Interp *interp, Expr *e) {
  int line = e->line, col = e->col;
  need_input(interp, line, col);
  Value pv = eval(interp, e->args[0]);
  int64_t pos = as_int(interp, pv, line, col, "readseek position");
  if (pos < 0 || (uint64_t)pos > (uint64_t)interp->in_n)
    runtime_error(interp, line, col, ERR_RUNTIME_READSEEK_RANGE,
                  ERR_MSG_RUNTIME_READSEEK_RANGE, (long long)pos, interp->in_n);
  interp->in_pos = (size_t)pos;
  interp->in_bit = 0;
  return vint(pos);
}

static Value fn_readtell(Interp *interp, Expr *e) {
  need_input(interp, e->line, e->col);
  return vint((int64_t)interp->in_pos);
}

static Value fn_flush(Interp *interp, Expr *e) {
  (void)e;
  out_flush_bits(&interp->out);
  return vint((int64_t)interp->out.pos);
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

static Value fn_abort(Interp *interp, Expr *e) {
  Value v = eval(interp, e->args[0]);
  if (v.kind != V_BYTES)
    runtime_error(interp, e->line, e->col, ERR_RUNTIME_REQ_BYTES,
                  ERR_MSG_RUNTIME_REQ_BYTES);
  if (memchr(v.b.p, '\0', v.b.n))
    runtime_error(interp, e->line, e->col, ERR_RUNTIME_ABORT,
                  "abort() message contains a NUL byte");
  char *msg = xstrndup((const char *)v.b.p, v.b.n);
  runtime_error(interp, e->line, e->col, ERR_RUNTIME_ABORT, "%s", msg);
  return vint(0);
}

static const BuiltinParam PARAMS_READAT[] = {
    {"position", {TY_INT, 64}, false, {V_INT, 0, {NULL, 0}, false, 64}},
    {"count", {TY_INT, 64}, false, {V_INT, 0, {NULL, 0}, false, 64}}};

static const BuiltinParam PARAMS_READSEEK[] = {
    {"position", {TY_INT, 64}, false, {V_INT, 0, {NULL, 0}, false, 64}}};

static const Builtin ITEM_TELL = {"tell",
                                  NULL,
                                  0,
                                  {V_INT, 0, {NULL, 0}, false, 64},
                                  "tell() takes no arguments",
                                  fn_tell};

static const Builtin ITEM_READAT = {"readat",
                                    PARAMS_READAT,
                                    2,
                                    {V_BYTES, 0, {NULL, 0}, false, 0},
                                    "readat(position, count) takes 2 arguments",
                                    fn_readat};

static const Builtin ITEM_READSEEK = {"readseek",
                                      PARAMS_READSEEK,
                                      1,
                                      {V_INT, 0, {NULL, 0}, false, 64},
                                      "readseek(position) takes 1 argument",
                                      fn_readseek};

static const Builtin ITEM_READTELL = {"readtell",
                                      NULL,
                                      0,
                                      {V_INT, 0, {NULL, 0}, false, 64},
                                      "readtell() takes no arguments",
                                      fn_readtell};

static const BuiltinParam PARAMS_SEEKBITS[] = {
    {"position", {TY_INT, 64}, false, {V_INT, 0, {NULL, 0}, false, 64}}};

static const BuiltinParam PARAMS_ABORT[] = {
    {"message", {TY_BYTES, 0}, false, {V_BYTES, 0, {NULL, 0}, false, 0}}};

static const Builtin ITEM_FLUSH = {"flush",
                                   NULL,
                                   0,
                                   {V_INT, 0, {NULL, 0}, false, 64},
                                   "flush() takes no arguments",
                                   fn_flush};

static const Builtin ITEM_BITTELL = {"bittell",
                                     NULL,
                                     0,
                                     {V_INT, 0, {NULL, 0}, false, 64},
                                     "bittell() takes no arguments",
                                     fn_bittell};

static const Builtin ITEM_SEEKBITS = {"seekbits",
                                      PARAMS_SEEKBITS,
                                      1,
                                      {V_INT, 0, {NULL, 0}, false, 64},
                                      "seekbits(position) takes 1 argument",
                                      fn_seekbits};

static const Builtin ITEM_ABORT = {"abort",
                                   PARAMS_ABORT,
                                   1,
                                   {V_INT, 0, {NULL, 0}, false, 64},
                                   "abort(message) takes 1 argument",
                                   fn_abort};

static void registry_load(void) {
  static bool loaded;
  if (loaded)
    return;
  loaded = true;

  builtin_define(&ITEM_TELL);
  builtin_define(&ITEM_READAT);
  builtin_define(&ITEM_READSEEK);
  builtin_define(&ITEM_READTELL);
  builtin_define(&ITEM_FLUSH);
  builtin_define(&ITEM_BITTELL);
  builtin_define(&ITEM_SEEKBITS);
  builtin_define(&ITEM_ABORT);

  emit_register();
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

      if (interp->pass == 0)
        return vint(0);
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
    runtime_error(interp, line, col, ERR_RUNTIME_OFFSET_REGION,
                  ERR_MSG_RUNTIME_OFFSET_REGION);
  if (v.kind != V_BYTES)
    runtime_error(interp, line, col, ERR_RUNTIME_SIZE_BYTES,
                  ERR_MSG_RUNTIME_SIZE_BYTES);
  return vint((int64_t)v.b.n);
}

Value builtin_read_bytes(Interp *interp, Expr *e) {
  int64_t n =
      as_int(interp, eval(interp, e->a), e->line, e->col, "read<> width");
  if (n < 1 || n > 8)
    codegen_error(interp, e->line, e->col, ERR_CODEGEN_READ_WIDTH,
                  ERR_MSG_CODEGEN_READ_WIDTH);

  return vint(read_fixed(interp, (int)n, e->line, e->col));
}

Value builtin_read_bits(Interp *interp, Expr *e) {
  int64_t n =
      as_int(interp, eval(interp, e->a), e->line, e->col, "readbits<> width");
  if (n < 0 || n > 64)
    codegen_error(interp, e->line, e->col, ERR_CODEGEN_READBITS_WIDTH,
                  ERR_MSG_CODEGEN_READBITS_WIDTH);

  return vint(read_bits(interp, (int)n, e->line, e->col));
}
