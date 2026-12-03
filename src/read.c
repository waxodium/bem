/*
    Inclusions and Embed

 * Everything that loads bytes from the filesystem for the source program
 * lives here: the source file itself, and the files named by include(...)
 * and embed(...).
 */
#include "bem.h"

unsigned char *read_file_bytes(const char *path, const char *source_path, size_t *out_n) {
    FILE *f = fopen(path, "rb");
    char *alt = NULL;
    if (!f && path[0] != '/') {
        const char *slash = strrchr(source_path, '/');
        if (slash) {
            size_t dlen = (size_t)(slash - source_path) + 1;
            alt = xmalloc(dlen + strlen(path) + 1);
            memcpy(alt, source_path, dlen);
            strcpy(alt + dlen, path);
            f = fopen(alt, "rb");
        }
    }

    if (!f) {
        io_error(path, ERR_IO_READ_FILE, ERR_MSG_IO_READ_FILE, path, strerror(errno));
        free(alt);
        return NULL;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        io_error(path, ERR_IO_SEEK_FILE, ERR_MSG_IO_SEEK_FILE, path, strerror(errno));
        fclose(f);
        free(alt);
        return NULL;
    }

    long sz = ftell(f);
    if (sz < 0) {
        io_error(path, ERR_IO_SIZE_FILE, ERR_MSG_IO_SIZE_FILE, path, strerror(errno));
        fclose(f);
        free(alt);
        return NULL;
    }

    rewind(f);
    unsigned char *buf = xmalloc((size_t)sz + 1);
    size_t got = fread(buf, 1, (size_t)sz, f);
    bool bad = ferror(f) != 0;
    fclose(f);
    free(alt);
    if (bad || got != (size_t)sz) {
        io_error(path, ERR_IO_READ_BYTES, ERR_MSG_IO_READ_BYTES, path);
        free(buf);
        return NULL;
    }

    *out_n = got;
    return buf;
}

/* Load the BEM source file itself. */
unsigned char *read_source_file(const char *path, size_t *out_n) {
    return read_file_bytes(path, path, out_n);
}
