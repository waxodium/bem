#include "bem.h"

ErrorCtx *error_ctx;

_Noreturn void error_raise(void) {
  if (error_ctx)
    longjmp(error_ctx->jb, 1);
  exit(1);
}

static void report_v(const char *path, int line, int col, const char *fmt,
                     va_list ap) {
  fprintf(stderr, "bem: %s:%d:%d: error: ", path, line, col);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
}

static void message_v(const char *prefix, const char *fmt, va_list ap) {
  fputs(prefix, stderr);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
}

void bem_err(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
}

void cli_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  message_v("bem: ", fmt, ap);
  va_end(ap);
}

void cli_usage(void) {
  fputs(
      "Usage: bem <command> [<args>]\n"
      "\n"
      "Compiler Commands:\n"
      "    build           Compile entry file; discover imports automatically\n"
      "    compile         Compile entry file; use only explicitly supplied "
      "dependencies\n"
      "    token           Dump Lexer tokens from source code\n"
      "    uncomment       Remove comments from BEM source (keeps TODO)\n"
      "\n"
      "General Commands:\n"
      "    version         Display version and exit\n"
      "    help            Display help and exit\n",
      stdout);
}

void cli_version(void) { fprintf(stdout, "bem %s\n", BVERSION); }

ErrorStatus lex_verror(const char *path, int line, int col, enum ErrorCode code,
                       const char *fmt, va_list ap) {
  (void)code;
  report_v(path, line, col, fmt, ap);
  return ERR_LEX;
}

ErrorStatus lex_error(const char *path, int line, int col, enum ErrorCode code,
                      const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  ErrorStatus status = lex_verror(path, line, col, code, fmt, ap);
  va_end(ap);
  return status;
}

_Noreturn void parse_verror(const char *path, int line, int col,
                            enum ErrorCode code, const char *fmt, va_list ap) {
  (void)code;
  report_v(path, line, col, fmt, ap);
  error_raise();
}

_Noreturn void parse_error(const char *path, int line, int col,
                           enum ErrorCode code, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  parse_verror(path, line, col, code, fmt, ap);
  va_end(ap);
  error_raise();
}

_Noreturn void codegen_error(Interp *interp, int line, int col,
                             enum ErrorCode code, const char *fmt, ...) {
  va_list ap;
  (void)code;
  va_start(ap, fmt);
  report_v(interp->source_path, line, col, fmt, ap);
  va_end(ap);
  error_raise();
}

_Noreturn void runtime_error(Interp *interp, int line, int col,
                             enum ErrorCode code, const char *fmt, ...) {
  va_list ap;
  (void)code;
  va_start(ap, fmt);
  report_v(interp->source_path, line, col, fmt, ap);
  va_end(ap);
  error_raise();
}

_Noreturn void io_error(const char *path, enum ErrorCode code, const char *fmt,
                        ...) {
  va_list ap;
  (void)path;
  (void)code;
  va_start(ap, fmt);
  message_v("bem: ", fmt, ap);
  va_end(ap);
  error_raise();
}

_Noreturn void error_exit(enum ErrorCode code, const char *fmt, ...) {
  va_list ap;
  (void)code;
  va_start(ap, fmt);
  message_v("bem: ", fmt, ap);
  va_end(ap);
  exit(1);
}

void error_warn(enum ErrorCode code, const char *fmt, ...) {
  va_list ap;
  (void)code;
  va_start(ap, fmt);
  message_v("bem: warning: ", fmt, ap);
  va_end(ap);
}

static const char *const ERROR_STRINGS[ERR_MAX] = {
    [ERR_LEX_UNTERMINATED_LITERAL] = ERR_MSG_LEX_UNTERMINATED_LITERAL,
    [ERR_LEX_NEWLINE_IN_LITERAL] = ERR_MSG_LEX_NEWLINE_IN_LITERAL,
    [ERR_LEX_UNKNOWN_ESCAPE] = ERR_MSG_LEX_UNKNOWN_ESCAPE,
    [ERR_LEX_INVALID_INT_LITERAL] = ERR_MSG_LEX_INVALID_INT_LITERAL,
    [ERR_LEX_INT_LITERAL_OUT_OF_RANGE] = ERR_MSG_LEX_INT_LITERAL_OUT_OF_RANGE,
    [ERR_LEX_INVALID_SUFFIX] = ERR_MSG_LEX_INVALID_SUFFIX,
    [ERR_LEX_UNEXPECTED_CHAR] = ERR_MSG_LEX_UNEXPECTED_CHAR,
    [ERR_LEX_UNTERMINATED_COMMENT] = ERR_MSG_LEX_UNTERMINATED_COMMENT,

    [ERR_PARSE_UNEXPECTED_EOF] = ERR_MSG_PARSE_UNEXPECTED_EOF,
    [ERR_PARSE_EXPECTED_TOKEN] = ERR_MSG_PARSE_EXPECTED_TOKEN,
    [ERR_PARSE_EXPECTED] = ERR_MSG_PARSE_EXPECTED,
    [ERR_PARSE_EXPECTED_IDENT] = ERR_MSG_PARSE_EXPECTED_IDENT,
    [ERR_PARSE_EOF_IDENT] = ERR_MSG_PARSE_EOF_IDENT,
    [ERR_PARSE_UNKNOWN_TYPE] = ERR_MSG_PARSE_UNKNOWN_TYPE,
    [ERR_PARSE_EXPECTED_WIDTH] = ERR_MSG_PARSE_EXPECTED_WIDTH,
    [ERR_PARSE_WIDTH_RANGE] = ERR_MSG_PARSE_WIDTH_RANGE,
    [ERR_PARSE_UNEXPECTED_EOF_EXPR] = ERR_MSG_PARSE_UNEXPECTED_EOF_EXPR,
    [ERR_PARSE_UNEXPECTED_SYMBOL] = ERR_MSG_PARSE_UNEXPECTED_SYMBOL,
    [ERR_PARSE_UNEXPECTED_TOKEN] = ERR_MSG_PARSE_UNEXPECTED_TOKEN,
    [ERR_PARSE_EXPECTED_ASSIGN] = ERR_MSG_PARSE_EXPECTED_ASSIGN,
    [ERR_PARSE_EXPECTED_ENDIAN] = ERR_MSG_PARSE_EXPECTED_ENDIAN,
    [ERR_PARSE_NUL_PATH] = ERR_MSG_PARSE_NUL_PATH,
    [ERR_PARSE_MISSING_CLOSE] = ERR_MSG_PARSE_MISSING_CLOSE,
    [ERR_PARSE_INCLUDE_PATH] = ERR_MSG_PARSE_INCLUDE_PATH,
    [ERR_PARSE_OUTPUT_POSITION] = ERR_MSG_PARSE_OUTPUT_POSITION,
    [ERR_PARSE_OUTPUT_DUP] = ERR_MSG_PARSE_OUTPUT_DUP,
    [ERR_PARSE_IMPORT_PATH] = ERR_MSG_PARSE_IMPORT_PATH,
    [ERR_PARSE_IMPORT_DUP] = ERR_MSG_PARSE_IMPORT_DUP,
    [ERR_PARSE_DUP_VAR] = ERR_MSG_PARSE_DUP_VAR,
    [ERR_PARSE_IMPORT_STRING] = ERR_MSG_PARSE_IMPORT_STRING,
    [ERR_PARSE_MODULE_EXPORT] = ERR_MSG_PARSE_MODULE_EXPORT,
    [ERR_PARSE_MODULE_NOT_SUPPLIED] = ERR_MSG_PARSE_MODULE_NOT_SUPPLIED,
    [ERR_PARSE_EXPORT_TARGET] = ERR_MSG_PARSE_EXPORT_TARGET,

    [ERR_RUNTIME_REQ_INT] = ERR_MSG_RUNTIME_REQ_INT,
    [ERR_RUNTIME_REQ_BYTES] = ERR_MSG_RUNTIME_REQ_BYTES,
    [ERR_RUNTIME_DIVISION_ZERO] = ERR_MSG_RUNTIME_DIVISION_ZERO,
    [ERR_RUNTIME_INT_OVERFLOW] = ERR_MSG_RUNTIME_INT_OVERFLOW,
    [ERR_RUNTIME_MODULO_ZERO] = ERR_MSG_RUNTIME_MODULO_ZERO,
    [ERR_RUNTIME_SHIFT_COUNT] = ERR_MSG_RUNTIME_SHIFT_COUNT,
    [ERR_RUNTIME_INTERNAL] = ERR_MSG_RUNTIME_INTERNAL,
    [ERR_RUNTIME_NO_INPUT] = ERR_MSG_RUNTIME_NO_INPUT,
    [ERR_RUNTIME_READ_EOF_BYTES] = ERR_MSG_RUNTIME_READ_EOF_BYTES,
    [ERR_RUNTIME_READ_EOF_BITS] = ERR_MSG_RUNTIME_READ_EOF_BITS,
    [ERR_RUNTIME_FUNC_ARGS] = ERR_MSG_RUNTIME_FUNC_ARGS,
    [ERR_RUNTIME_BUILTIN_ARITY] = ERR_MSG_RUNTIME_BUILTIN_ARITY,
    [ERR_RUNTIME_RECURSION_LIMIT] = ERR_MSG_RUNTIME_RECURSION_LIMIT,
    [ERR_RUNTIME_ITERATION_LIMIT] = ERR_MSG_RUNTIME_ITERATION_LIMIT,
    [ERR_RUNTIME_UNDEF_VAR] = ERR_MSG_RUNTIME_UNDEF_VAR,
    [ERR_RUNTIME_INDEX_BYTES] = ERR_MSG_RUNTIME_INDEX_BYTES,
    [ERR_RUNTIME_INDEX_OUT_RANGE] = ERR_MSG_RUNTIME_INDEX_OUT_RANGE,
    [ERR_RUNTIME_SLICE_BYTES] = ERR_MSG_RUNTIME_SLICE_BYTES,
    [ERR_RUNTIME_SLICE_OUT_RANGE] = ERR_MSG_RUNTIME_SLICE_OUT_RANGE,
    [ERR_RUNTIME_UNDEF_FUNC] = ERR_MSG_RUNTIME_UNDEF_FUNC,
    [ERR_RUNTIME_UNKNOWN_EXPR] = ERR_MSG_RUNTIME_UNKNOWN_EXPR,
    [ERR_RUNTIME_ASSIGN_INT] = ERR_MSG_RUNTIME_ASSIGN_INT,
    [ERR_RUNTIME_NEG_REPEAT] = ERR_MSG_RUNTIME_NEG_REPEAT,
    [ERR_RUNTIME_DUP_REGION] = ERR_MSG_RUNTIME_DUP_REGION,
    [ERR_RUNTIME_TOO_MANY_REGIONS] = ERR_MSG_RUNTIME_TOO_MANY_REGIONS,
    [ERR_RUNTIME_BYTES_EXPR] = ERR_MSG_RUNTIME_BYTES_EXPR,
    [ERR_RUNTIME_CONST_ASSIGN] = ERR_MSG_RUNTIME_CONST_ASSIGN,
    [ERR_RUNTIME_DUP_VAR] = ERR_MSG_RUNTIME_DUP_VAR,
    [ERR_RUNTIME_UNKNOWN_STMT] = ERR_MSG_RUNTIME_UNKNOWN_STMT,
    [ERR_RUNTIME_READAT_NEG] = ERR_MSG_RUNTIME_READAT_NEG,
    [ERR_RUNTIME_READAT_RANGE] = ERR_MSG_RUNTIME_READAT_RANGE,
    [ERR_RUNTIME_READSEEK_RANGE] = ERR_MSG_RUNTIME_READSEEK_RANGE,
    [ERR_RUNTIME_OFFSET_REGION] = ERR_MSG_RUNTIME_OFFSET_REGION,
    [ERR_RUNTIME_NOT_REGION] = ERR_MSG_RUNTIME_NOT_REGION,
    [ERR_RUNTIME_UNKNOWN_REGION] = ERR_MSG_RUNTIME_UNKNOWN_REGION,
    [ERR_RUNTIME_SIZE_BYTES] = ERR_MSG_RUNTIME_SIZE_BYTES,
    [ERR_RUNTIME_NEG_SEEKBITS] = ERR_MSG_RUNTIME_NEG_SEEKBITS,
    [ERR_RUNTIME_ABORT] = ERR_MSG_RUNTIME_ABORT,

    [ERR_CODEGEN_UNKNOWN_WRITE] = ERR_MSG_CODEGEN_UNKNOWN_WRITE,
    [ERR_CODEGEN_NEG_FILL] = ERR_MSG_CODEGEN_NEG_FILL,
    [ERR_CODEGEN_FILL_TOO_LARGE] = ERR_MSG_CODEGEN_FILL_TOO_LARGE,
    [ERR_CODEGEN_FILL_BYTE] = ERR_MSG_CODEGEN_FILL_BYTE,
    [ERR_CODEGEN_NEG_PAD] = ERR_MSG_CODEGEN_NEG_PAD,
    [ERR_CODEGEN_NEG_SEEK] = ERR_MSG_CODEGEN_NEG_SEEK,
    [ERR_CODEGEN_NEG_SKIP] = ERR_MSG_CODEGEN_NEG_SKIP,
    [ERR_CODEGEN_SKIP_OVERFLOW] = ERR_MSG_CODEGEN_SKIP_OVERFLOW,
    [ERR_CODEGEN_ALIGN_POS] = ERR_MSG_CODEGEN_ALIGN_POS,
    [ERR_CODEGEN_ALIGN_POS_GEN] = ERR_MSG_CODEGEN_ALIGN_POS_GEN,
    [ERR_CODEGEN_INPUT_REQ] = ERR_MSG_CODEGEN_INPUT_REQ,
    [ERR_CODEGEN_INPUT_NUL] = ERR_MSG_CODEGEN_INPUT_NUL,
    [ERR_CODEGEN_INPUT_LOAD] = ERR_MSG_CODEGEN_INPUT_LOAD,
    [ERR_CODEGEN_READ_WIDTH] = ERR_MSG_CODEGEN_READ_WIDTH,
    [ERR_CODEGEN_READBITS_WIDTH] = ERR_MSG_CODEGEN_READBITS_WIDTH,
    [ERR_CODEGEN_WRITE_WIDTH] = ERR_MSG_CODEGEN_WRITE_WIDTH,
    [ERR_CODEGEN_WRITEBITS_WIDTH] = ERR_MSG_CODEGEN_WRITEBITS_WIDTH,
    [ERR_CODEGEN_WRITE_RANGE] = ERR_MSG_CODEGEN_WRITE_RANGE,
    [ERR_CODEGEN_INCLUDE_CIRCULAR] = ERR_MSG_CODEGEN_INCLUDE_CIRCULAR,
    [ERR_CODEGEN_MODULE_LOAD] = ERR_MSG_CODEGEN_MODULE_LOAD,
    [ERR_CODEGEN_IMPORT_CIRCULAR] = ERR_MSG_CODEGEN_IMPORT_CIRCULAR,
    [ERR_CODEGEN_INCLUDE_LOAD] = ERR_MSG_CODEGEN_INCLUDE_LOAD,

    [ERR_IO_CREATE_FILE] = ERR_MSG_IO_CREATE_FILE,
    [ERR_IO_WRITE_FILE] = ERR_MSG_IO_WRITE_FILE,
    [ERR_IO_READ_FILE] = ERR_MSG_IO_READ_FILE,
    [ERR_IO_READ_BYTES] = ERR_MSG_IO_READ_BYTES,
    [ERR_IO_SEEK_FILE] = ERR_MSG_IO_SEEK_FILE,
    [ERR_IO_SIZE_FILE] = ERR_MSG_IO_SIZE_FILE,

    [ERR_LIMIT_TOO_LARGE] = ERR_MSG_LIMIT_TOO_LARGE,
    [ERR_LIMIT_OUTPUT] = ERR_MSG_LIMIT_OUTPUT,

    [ERR_INTERNAL_CONSISTENCY] = ERR_MSG_INTERNAL_CONSISTENCY,
    [ERR_UNSUPPORTED_FEATURE] = ERR_MSG_UNSUPPORTED_FEATURE};

const char *error_str(enum ErrorCode code) {
  if (code <= 0 || code >= ERR_MAX)
    return ERR_MSG_INTERNAL_CONSISTENCY;
  return ERROR_STRINGS[code];
}

bool error_is_fatal(ErrorStatus status) { return status != ERR_NONE; }

const char *error_category(enum ErrorCode code) {
  if (code >= ERR_LEX_UNTERMINATED_LITERAL &&
      code <= ERR_LEX_UNTERMINATED_COMMENT)
    return "lex";
  if (code >= ERR_PARSE_UNEXPECTED_EOF && code <= ERR_PARSE_EXPORT_TARGET)
    return "parse";
  if (code == ERR_PARSE_MODULE_NOT_SUPPLIED)
    return "parse";
  if (code >= ERR_RUNTIME_REQ_INT && code <= ERR_RUNTIME_ABORT)
    return "runtime";
  if (code >= ERR_CODEGEN_UNKNOWN_WRITE && code <= ERR_CODEGEN_IMPORT_CIRCULAR)
    return "codegen";
  if (code >= ERR_IO_CREATE_FILE && code <= ERR_IO_SIZE_FILE)
    return "io";
  if (code >= ERR_LIMIT_TOO_LARGE && code <= ERR_LIMIT_OUTPUT)
    return "limit";
  if (code == ERR_INTERNAL_CONSISTENCY)
    return "internal";
  if (code == ERR_UNSUPPORTED_FEATURE)
    return "unsupported";
  return "unknown";
}
