#include "bem.h"

void out_ensure(Output *o, size_t need) {
    if (need <= o->cap) return;
    size_t nc = o->cap;
    if (nc == 0) {
        nc = 1024;
    }

    while (nc < need) {
        if (nc > SIZE_MAX / 2) {
            error_exit(ERR_LIMIT_OUTPUT, ERR_MSG_LIMIT_OUTPUT);
        }

        nc *= 2;
    }

    o->data = xrealloc(o->data, nc);
    o->cap = nc;
}

void out_byte(Output *o, unsigned b) {
    out_ensure(o, o->pos + 1);
    if (o->pos + 1 > o->n) {
        memset(o->data + o->n, 0, o->pos + 1 - o->n);
        o->n = o->pos + 1;
    }

    o->data[o->pos++] = (unsigned char)(b & 0xFFu);
}

void out_write(Output *o, const unsigned char *data, size_t n) {
    if (n == 0) return;
    if (n > SIZE_MAX - o->pos) {
        error_exit(ERR_LIMIT_OUTPUT, ERR_MSG_LIMIT_OUTPUT);
    }

    size_t end = o->pos + n;
    out_ensure(o, end);
    if (o->pos > o->n) {
        memset(o->data + o->n, 0, o->pos - o->n);
    }
    memcpy(o->data + o->pos, data, n);
    o->pos = end;
    if (end > o->n) o->n = end;
}

void out_repeat(Output *o, unsigned char byte, size_t n) {
    if (n == 0) return;
    if (n > SIZE_MAX - o->pos) {
        error_exit(ERR_LIMIT_OUTPUT, ERR_MSG_LIMIT_OUTPUT);
    }

    size_t end = o->pos + n;
    out_ensure(o, end);
    if (o->pos > o->n) {
        memset(o->data + o->n, 0, o->pos - o->n);
    }
    memset(o->data + o->pos, byte, n);
    o->pos = end;
    if (end > o->n) o->n = end;
}

void out_flush_bits(Output *o) {
    if (o->bit_cnt == 0) return;
    unsigned b = (o->bit_acc << (8 - o->bit_cnt)) & 0xFFu;
    o->bit_acc = 0;
    o->bit_cnt = 0;
    out_byte(o, b);
}

void out_bits(Output *o, uint64_t v, int nbits) {
    for (int i = nbits - 1; i >= 0; i--) {
        o->bit_acc = (o->bit_acc << 1) | (unsigned)((v >> i) & 1u);
        if (++o->bit_cnt == 8) {
            unsigned b = o->bit_acc & 0xFFu;
            o->bit_acc = 0;
            o->bit_cnt = 0;
            out_byte(o, b);
        }
    }
}

void out_seek_bits(Output *o, size_t target) {
    size_t bitpos = o->pos * 8 + (size_t)o->bit_cnt;
    size_t byte = target / 8;
    int bit = (int)(target % 8);
    if (target >= bitpos && byte == o->pos) {
        /* stay in the current byte: extend the pending zero bits */
        o->bit_acc <<= (unsigned)(bit - o->bit_cnt);
        o->bit_cnt = bit;
        return;
    }

    if (target < bitpos) {
        /* rewind: drop pending bits, then reposition */
        o->bit_acc = 0;
        o->bit_cnt = 0;
        out_move_to(o, byte);
        o->bit_cnt = bit;
        return;
    }

    out_flush_bits(o);
    out_move_to(o, byte);
    o->bit_cnt = bit;
}

void out_align_bits(Output *o, size_t unit) {
    size_t bitpos = o->pos * 8 + (size_t)o->bit_cnt;
    size_t rem = bitpos % unit;
    if (rem == 0) return;
    out_seek_bits(o, bitpos + (unit - rem));
}

void out_move_to(Output *o, size_t target) {
    out_flush_bits(o);
    if (target > o->n) {
        out_ensure(o, target);
        memset(o->data + o->n, 0, target - o->n);
        o->n = target;
    }

    o->pos = target;
}

uint64_t out_mask(int width) {
    if (width >= 8) return UINT64_MAX;
    return (1ULL << (unsigned)(width * 8)) - 1ULL;
}

void out_fixed(Output *o, uint64_t v, int width) {
    out_flush_bits(o);
    if (o->little) {
        for (int i = 0; i < width; i++) out_byte(o, (unsigned)((v >> (8 * i)) & 0xFFu));
    } else {
        for (int i = width - 1; i >= 0; i--) out_byte(o, (unsigned)((v >> (8 * i)) & 0xFFu));
    }
}

char *out_default_path(const char *source) {
    size_t n = strlen(source);
    char *path = xmalloc(xchecked_add(n, 5));
    memcpy(path, source, n);
    memcpy(path + n, ".bin", 5);
    return path;
}



bool out_save(const Output *o, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        io_error(path, ERR_IO_CREATE_FILE, ERR_MSG_IO_CREATE_FILE, path, strerror(errno));
        return false;
    }

    bool ok = true;
    if (o->n > 0 && fwrite(o->data, 1, o->n, f) != o->n) {
        ok = false;
    }

    if (fclose(f) != 0) {
        ok = false;
    }

    if (!ok) {
        io_error(path, ERR_IO_WRITE_FILE, ERR_MSG_IO_WRITE_FILE, path);
    }

    return ok;
}
