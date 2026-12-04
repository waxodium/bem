/*
    Inclusions and Embed

 * Everything that loads bytes from the filesystem for the source program
 * lives here: the source file itself, the files named by include(...) and
 * embed(...), and the BEM source files pulled in by the include directive.
 *
 * Only the C standard library is used, so the same code runs on POSIX hosts,
 * Windows hosts and freestanding build machines, just like out.c does when it
 * writes output. Both '/' and '\\' separate path components, so a BEM source
 * tree resolves the same way on every machine.
 */
#include "bem.h"

static bool path_sep(char c) {
    return c == '/' || c == '\\';
}

/* Absolute path as the host understands it: POSIX root, Windows drive letter
   or Windows UNC path. A drive-relative path like "C:name" stays relative. */
static bool path_absolute(const char *path) {
    if (path[0] == '\0') return false;
    if (path_sep(path[0])) return true;
    if (path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        (path[2] == '\0' || path_sep(path[2])))
        return true;
    return false;
}

/* Directory holding 'path', with a trailing separator, or "". */
static char *path_dir(const char *path) {
    size_t cut = 0;
    for (size_t i = 0; path[i] != '\0'; i++)
        if (path_sep(path[i])) cut = i + 1;
    char *dir = xmalloc(cut + 1);
    memcpy(dir, path, cut);
    dir[cut] = '\0';
    return dir;
}

/* 'path' placed in the directory holding 'base'. */
static char *path_beside(const char *base, const char *path) {
    char *dir = path_dir(base);
    if (dir[0] == '\0') {
        free(dir);
        return xstrndup(path, strlen(path));
    }

    size_t dlen = strlen(dir);
    size_t plen = strlen(path);
    char *beside = xmalloc(dlen + plen + 1);
    memcpy(beside, dir, dlen);
    memcpy(beside + dlen, path, plen + 1);
    free(dir);
    return beside;
}

/*
 * Resolve the path named by 'path' for the file named by 'source_path'.
 * Absolute paths are left alone; relative paths resolve beside the file that
 * names them, falling back to the current directory when nothing is there.
 * The caller owns the returned path.
 */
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

    /* Keep the path beside the source for permission errors; fall back to
       the current directory only when the file is not there at all. */
    if (errno != ENOENT) return beside;

    free(beside);
    return xstrndup(path, strlen(path));
}

/* Load the file at exactly 'path'; no resolution is performed here. */
unsigned char *read_path_bytes(const char *path, size_t *out_n) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        io_error(path, ERR_IO_READ_FILE, ERR_MSG_IO_READ_FILE, path, strerror(errno));
        return NULL;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        io_error(path, ERR_IO_SEEK_FILE, ERR_MSG_IO_SEEK_FILE, path, strerror(errno));
        fclose(f);
        return NULL;
    }

    long sz = ftell(f);
    if (sz < 0) {
        io_error(path, ERR_IO_SIZE_FILE, ERR_MSG_IO_SIZE_FILE, path, strerror(errno));
        fclose(f);
        return NULL;
    }

    rewind(f);
    unsigned char *buf = xmalloc((size_t)sz + 1);
    size_t got = fread(buf, 1, (size_t)sz, f);
    bool bad = ferror(f) != 0;
    fclose(f);
    if (bad || got != (size_t)sz) {
        io_error(path, ERR_IO_READ_BYTES, ERR_MSG_IO_READ_BYTES, path);
        free(buf);
        return NULL;
    }

    *out_n = got;
    return buf;
}

unsigned char *read_file_bytes(const char *path, const char *source_path, size_t *out_n) {
    char *resolved = read_resolve_path(path, source_path);
    unsigned char *buf = read_path_bytes(resolved, out_n);
    free(resolved);
    return buf;
}

/* Load the BEM source file itself, exactly as named on the command line. */
unsigned char *read_source_file(const char *path, size_t *out_n) {
    return read_path_bytes(path, out_n);
}
