#include "bem.h"
#include "func.h"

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

void emit_register(void) {
    stmt_emit_define(S_WRITE, emit_write);
    stmt_emit_define(S_FILL, emit_fill);
    stmt_emit_define(S_PAD, emit_pad);
    stmt_emit_define(S_SEEK, emit_seek);
    stmt_emit_define(S_SKIP, emit_skip);
    stmt_emit_define(S_ALIGNTO, emit_alignto);
    stmt_emit_define(S_ALIGN, emit_align);
}

