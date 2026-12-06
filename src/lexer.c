#include "bem.h"

#define SYM(text, value) {text, value, sizeof(text) - 1}

const SymEntry SYMS[] = {
    SYM("<<=", SYM_SHL_EQ), SYM(">>=", SYM_SHR_EQ),
    SYM("==", SYM_EQ), SYM("!=", SYM_NE), SYM("<=", SYM_LE), SYM(">=", SYM_GE),
    SYM("<<", SYM_SHL), SYM(">>", SYM_SHR), SYM("&&", SYM_AMPAMP), SYM("||", SYM_PIPEPIPE),
    SYM("+=", SYM_PLUS_EQ), SYM("-=", SYM_MINUS_EQ), SYM("*=", SYM_STAR_EQ),
    SYM("/=", SYM_SLASH_EQ), SYM("%=", SYM_PERCENT_EQ), SYM("&=", SYM_AMP_EQ),
    SYM("|=", SYM_PIPE_EQ), SYM("^=", SYM_CARET_EQ),
    SYM("(", SYM_LPAREN), SYM(")", SYM_RPAREN), SYM("{", SYM_LBRACE), SYM("}", SYM_RBRACE),
    SYM("[", SYM_LBRACKET), SYM("]", SYM_RBRACKET), SYM(",", SYM_COMMA),
    SYM(";", SYM_SEMI), SYM(":", SYM_COLON), SYM(".", SYM_DOT),
    SYM("+", SYM_PLUS), SYM("-", SYM_MINUS), SYM("*", SYM_STAR), SYM("/", SYM_SLASH),
    SYM("%", SYM_PERCENT), SYM("&", SYM_AMP), SYM("|", SYM_PIPE), SYM("^", SYM_CARET),
    SYM("~", SYM_TILDE), SYM("<", SYM_LT), SYM(">", SYM_GT), SYM("!", SYM_BANG),
    SYM("=", SYM_ASSIGN)
};

const size_t NSYMS = sizeof(SYMS) / sizeof(SYMS[0]);

const char *token_kind_name(TokKind kind) {
    switch (kind) {
        case TK_EOF:    return "EOF";
        case TK_IDENT:  return "IDENT";
        case TK_INT:    return "INT";
        case TK_STRING: return "STRING";
        case TK_BYTES:  return "BYTES";
        case TK_SYM:    return "SYM";
    }

    return "?";
}

static void lex_push(Lexer *l, Token t) {
    if (l->n == l->cap) {
        l->cap = xgrow_cap(l->cap, 256);
        l->toks = xrealloc_array(l->toks, l->cap, sizeof(*l->toks));
    }

    l->toks[l->n++] = t;
}

static void lex_fail(Lexer *l, int line, int col, enum ErrorCode code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    lex_verror(l->path, line, col, code, fmt, ap);
    va_end(ap);
    l->errors++;
}

static char lex_peek_at(const Lexer *l, size_t off) {
    if (l->pos + off < l->len) {
        return l->src[l->pos + off];
    }

    return '\0';
}

static char lex_peek(const Lexer *l) {
    return lex_peek_at(l, 0);
}

static char lex_take(Lexer *l) {
    char c = l->src[l->pos++];
    if (c == '\n') {
        l->line++;
        l->col = 1;
    } else {
        l->col++;
    }

    return c;
}

static bool id_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool id_cont(char c) {
    return id_start(c) || (c >= '0' && c <= '9');
}

static int digit_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void lex_skip_literal(Lexer *l) {
    while (l->pos < l->len) {
        char c = lex_peek(l);
        if (c == '"' || c == '\n' || c == '\r') break;
        lex_take(l);
    }

    if (lex_peek(l) == '"') lex_take(l);
}

static void lex_literal(Lexer *l, TokKind kind, int line, int col) {
    size_t cap = 16, n = 0;
    unsigned char *buf = xmalloc(cap);
    lex_take(l);
    for (;;) {
        char c = lex_peek(l);
        if (c == '\0') {
            free(buf);
            lex_fail(l, line, col, ERR_LEX_UNTERMINATED_LITERAL, ERR_MSG_LEX_UNTERMINATED_LITERAL);
            return;
        }

        if (c == '"') {
            lex_take(l);
            break;
        }

        if (c == '\n' || c == '\r') {
            free(buf);
            lex_fail(l, line, col, ERR_LEX_NEWLINE_IN_LITERAL, ERR_MSG_LEX_NEWLINE_IN_LITERAL);
            return;
        }

        if (c == '\\') {
            lex_take(l);
            char e = lex_take(l);
            unsigned char out;
            switch (e) {
                case 'n':  out = '\n'; break;
                case 'r':  out = '\r'; break;
                case 't':  out = '\t'; break;
                case '0':  out = '\0'; break;
                case '\\': out = '\\'; break;
                case '"':  out = '"';  break;
                default:
                    lex_fail(l, l->line, l->col, ERR_LEX_UNKNOWN_ESCAPE, ERR_MSG_LEX_UNKNOWN_ESCAPE, e);
                    free(buf);
                    lex_skip_literal(l);
                    return;
            }

            if (n == cap) {
                cap = xgrow_cap(cap, 16);
                buf = xrealloc(buf, cap);
            }

            buf[n++] = out;
            continue;
        }

        if (n == cap) {
            cap = xgrow_cap(cap, 16);
            buf = xrealloc(buf, cap);
        }

        buf[n++] = (unsigned char)lex_take(l);
    }

    Token t;
    memset(&t, 0, sizeof t);
    t.kind = kind;
    t.data = buf;
    t.ndata = n;
    t.line = line;
    t.col = col;
    lex_push(l, t);
}

static void lex_number(Lexer *l, int line, int col) {
    int base = 10;
    if (lex_peek(l) == '0') {
        char d = lex_peek_at(l, 1);
        if (d == 'x' || d == 'X') base = 16;
        else if (d == 'b' || d == 'B') base = 2;
        else if (d == 'o' || d == 'O') base = 8;
        if (base != 10) {
            lex_take(l);
            lex_take(l);
        }
    }

    uint64_t value = 0;
    bool any = false;
    bool overflow = false;
    for (;;) {
        char c = lex_peek(l);
        if (c == '_') {
            lex_take(l);
            continue;
        }

        int d = digit_value(c);
        if (d < 0 || d >= base) break;
        any = true;
        if (value > (UINT64_MAX - (uint64_t)d) / (uint64_t)base) overflow = true;
        else value = value * (uint64_t)base + (uint64_t)d;
        lex_take(l);
    }

    if (!any) {
        lex_fail(l, line, col, ERR_LEX_INVALID_INT_LITERAL, ERR_MSG_LEX_INVALID_INT_LITERAL);
        return;
    }

    bool uns = false;
    if (lex_peek(l) == 'u' || lex_peek(l) == 'U') {
        uns = true;
        lex_take(l);
    }

    if (overflow || (base == 10 && value > (uns ? UINT64_MAX : (uint64_t)INT64_MAX))) {
        lex_fail(l, line, col, ERR_LEX_INT_LITERAL_OUT_OF_RANGE, ERR_MSG_LEX_INT_LITERAL_OUT_OF_RANGE);
        return;
    }

    if (id_cont(lex_peek(l))) {
        lex_fail(l, line, col, ERR_LEX_INVALID_SUFFIX, ERR_MSG_LEX_INVALID_SUFFIX);
        return;
    }

    Token t;
    memset(&t, 0, sizeof t);
    t.kind = TK_INT;
    t.ival = (int64_t)value;
    t.is_unsigned = uns;
    t.line = line;
    t.col = col;
    lex_push(l, t);
}

void lex_all(Lexer *l) {
    while (l->pos < l->len) {
        char c = lex_peek(l);
        int line = l->line, col = l->col;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            lex_take(l);
            continue;
        }

        if (c == '/' && lex_peek_at(l, 1) == '/') {
            while (l->pos < l->len && lex_peek(l) != '\n') lex_take(l);
            continue;
        }

        if (c == '/' && lex_peek_at(l, 1) == '*') {
            lex_take(l);
            lex_take(l);
            bool closed = false;
            while (l->pos < l->len) {
                if (lex_peek(l) == '*' && lex_peek_at(l, 1) == '/') {
                    lex_take(l);
                    lex_take(l);
                    closed = true;
                    break;
                }

                lex_take(l);
            }

            if (!closed) lex_fail(l, line, col, ERR_LEX_UNTERMINATED_COMMENT, ERR_MSG_LEX_UNTERMINATED_COMMENT);
            continue;
        }

        if (c == 'b' && lex_peek_at(l, 1) == '"') {
            lex_take(l);
            lex_literal(l, TK_BYTES, line, col);
            continue;
        }

        if (c == '"') {
            lex_literal(l, TK_STRING, line, col);
            continue;
        }

        if (id_start(c)) {
            size_t start = l->pos;
            while (l->pos < l->len && id_cont(lex_peek(l))) lex_take(l);
            Token t;
            memset(&t, 0, sizeof t);
            t.kind = TK_IDENT;
            t.text = xstrndup(l->src + start, l->pos - start);
            t.line = line;
            t.col = col;
            lex_push(l, t);
            continue;
        }

        if (c >= '0' && c <= '9') {
            lex_number(l, line, col);
            continue;
        }

        bool matched = false;
        for (size_t i = 0; i < NSYMS; i++) {
            size_t slen = SYMS[i].len;
            if (l->pos + slen <= l->len &&
                memcmp(l->src + l->pos, SYMS[i].text, slen) == 0) {
                for (size_t k = 0; k < slen; k++) lex_take(l);
                Token t;
                memset(&t, 0, sizeof t);
                t.kind = TK_SYM;
                t.sym = SYMS[i].sym;
                t.line = line;
                t.col = col;
                lex_push(l, t);
                matched = true;
                break;
            }
        }

        if (matched) continue;
        lex_fail(l, line, col, ERR_LEX_UNEXPECTED_CHAR, ERR_MSG_LEX_UNEXPECTED_CHAR, c,
                  (unsigned)(unsigned char)c);
        lex_take(l);
    }

    Token eof;
    memset(&eof, 0, sizeof eof);
    eof.kind = TK_EOF;
    eof.line = l->line;
    eof.col = l->col;
    lex_push(l, eof);
    if (l->errors) error_raise();
}
