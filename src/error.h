#ifndef BEM_ERROR_H
#define BEM_ERROR_H

#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>

struct Interp;
typedef struct Interp Interp;

typedef struct ErrorCtx {
  jmp_buf jb;
  struct ErrorCtx *prev;
} ErrorCtx;

extern ErrorCtx *error_ctx;
_Noreturn void error_raise(void);

#define ERROR_PUSH(ctx) ((ctx).prev = error_ctx, error_ctx = &(ctx))
#define ERROR_TRY(ctx) setjmp((ctx).jb)
#define ERROR_POP(ctx) (error_ctx = (ctx).prev)

typedef enum {
  ERR_NONE = 0,
  ERR_LEX,
  ERR_PARSE,
  ERR_RUNTIME,
  ERR_CODEGEN,
  ERR_IO,
  ERR_LIMIT,
  ERR_INTERNAL,
  ERR_UNSUPPORTED
} ErrorStatus;

#define ERR_MSG_LEX_UNTERMINATED_LITERAL "unterminated literal"
#define ERR_MSG_LEX_NEWLINE_IN_LITERAL "newline in literal"
#define ERR_MSG_LEX_UNKNOWN_ESCAPE "unknown escape '\\%c'"
#define ERR_MSG_LEX_INVALID_INT_LITERAL "invalid integer literal"
#define ERR_MSG_LEX_INT_LITERAL_OUT_OF_RANGE "integer literal out of range"
#define ERR_MSG_LEX_INVALID_SUFFIX "invalid suffix on integer literal"
#define ERR_MSG_LEX_UNEXPECTED_CHAR "unexpected character '%c' (0x%02X)"
#define ERR_MSG_LEX_UNTERMINATED_COMMENT "unterminated block comment"

#define ERR_MSG_PARSE_UNEXPECTED_EOF "unexpected end of file, expected '%s'"
#define ERR_MSG_PARSE_EXPECTED_TOKEN "expected '%s', found '%s'"
#define ERR_MSG_PARSE_EXPECTED "expected '%s'"
#define ERR_MSG_PARSE_EXPECTED_IDENT "expected identifier"
#define ERR_MSG_PARSE_EOF_IDENT "unexpected end of file, expected identifier"
#define ERR_MSG_PARSE_UNKNOWN_TYPE "unknown type '%s'"
#define ERR_MSG_PARSE_EXPECTED_WIDTH "expected integer width"
#define ERR_MSG_PARSE_WIDTH_RANGE "integer width must be 1..64"
#define ERR_MSG_PARSE_UNEXPECTED_EOF_EXPR "unexpected end of file in expression"
#define ERR_MSG_PARSE_UNEXPECTED_SYMBOL "unexpected symbol in expression"
#define ERR_MSG_PARSE_UNEXPECTED_TOKEN "unexpected token in expression"
#define ERR_MSG_PARSE_EXPECTED_ASSIGN "expected assignment operator"
#define ERR_MSG_PARSE_EXPECTED_ENDIAN                                          \
  "expected 'little' or 'big' after 'endian'"
#define ERR_MSG_PARSE_NUL_PATH "output path contains a NUL byte"
#define ERR_MSG_PARSE_MISSING_CLOSE "unexpected end of file: missing '}'"
#define ERR_MSG_PARSE_INCLUDE_PATH "invalid include path"
#define ERR_MSG_PARSE_OUTPUT_POSITION                                          \
  "output must be the first declaration in the source file"
#define ERR_MSG_PARSE_OUTPUT_DUP "duplicate output declaration"
#define ERR_MSG_PARSE_IMPORT_PATH "import path '%s' is not a .bem source module"
#define ERR_MSG_PARSE_IMPORT_DUP "identifier '%s' has already been declared"
#define ERR_MSG_PARSE_DUP_VAR "variable '%s' is assigned before it is declared"
#define ERR_MSG_PARSE_IMPORT_STRING "import requires a string path"
#define ERR_MSG_PARSE_MODULE_EXPORT "module '%s' does not export '%s'"
#define ERR_MSG_PARSE_MODULE_NOT_SUPPLIED                                      \
  "unresolved module '%s': not supplied on the command line (imported by "     \
  "'%s')"
#define ERR_MSG_PARSE_EXPORT_TARGET                                            \
  "expected 'fn', 'const' or 'as' after 'export'"

#define ERR_MSG_RUNTIME_REQ_INT "%s requires an integer, got bytes"
#define ERR_MSG_RUNTIME_REQ_BYTES "expected a bytes value"
#define ERR_MSG_RUNTIME_DIVISION_ZERO "division by zero"
#define ERR_MSG_RUNTIME_INT_OVERFLOW "integer overflow"
#define ERR_MSG_RUNTIME_MODULO_ZERO "modulo by zero"
#define ERR_MSG_RUNTIME_SHIFT_COUNT "shift count out of range"
#define ERR_MSG_RUNTIME_INTERNAL "internal error: unknown %s operator"
#define ERR_MSG_RUNTIME_NO_INPUT                                               \
  "read operation without an input resource (use include(...) first)"
#define ERR_MSG_RUNTIME_READ_EOF_BYTES                                         \
  "read past end of input resource (%zu bytes left)"
#define ERR_MSG_RUNTIME_READ_EOF_BITS                                          \
  "read past end of input resource (%zu bits left)"
#define ERR_MSG_RUNTIME_FUNC_ARGS                                              \
  "function '%s' expects %zu argument(s), got %zu"
#define ERR_MSG_RUNTIME_BUILTIN_ARITY "%s"
#define ERR_MSG_RUNTIME_RECURSION_LIMIT "call depth limit exceeded (recursion?)"
#define ERR_MSG_RUNTIME_ITERATION_LIMIT                                        \
  "loop iteration limit (%lld) exceeded - infinite compile-time loop?"
#define ERR_MSG_RUNTIME_UNDEF_VAR "undefined variable '%s'"
#define ERR_MSG_RUNTIME_INDEX_BYTES "indexing requires a bytes value"
#define ERR_MSG_RUNTIME_INDEX_OUT_RANGE "index %lld out of range (0..%zu)"
#define ERR_MSG_RUNTIME_SLICE_BYTES "slicing requires a bytes value"
#define ERR_MSG_RUNTIME_SLICE_OUT_RANGE                                        \
  "slice [%lld:%lld] out of range (0..%zu)"
#define ERR_MSG_RUNTIME_UNDEF_FUNC "undefined function '%s'"
#define ERR_MSG_RUNTIME_UNKNOWN_EXPR "internal error: unknown expression"
#define ERR_MSG_RUNTIME_ASSIGN_INT "cannot assign an integer to bytes"
#define ERR_MSG_RUNTIME_NEG_REPEAT "negative repeat count"
#define ERR_MSG_RUNTIME_DUP_REGION "region '%s' declared twice"
#define ERR_MSG_RUNTIME_TOO_MANY_REGIONS "too many regions (max %d)"
#define ERR_MSG_RUNTIME_BYTES_EXPR                                             \
  "expression statement produces bytes; use writebytes/write"
#define ERR_MSG_RUNTIME_CONST_ASSIGN "cannot assign to constant '%s'"
#define ERR_MSG_RUNTIME_DUP_VAR "variable '%s' is already declared in an enclosing scope"
#define ERR_MSG_RUNTIME_UNKNOWN_STMT "internal error: unknown statement"
#define ERR_MSG_RUNTIME_READAT_NEG "readat: negative position or count"
#define ERR_MSG_RUNTIME_READAT_RANGE                                           \
  "readat: range %lld+%lld is outside the input (%zu bytes)"
#define ERR_MSG_RUNTIME_READSEEK_RANGE                                         \
  "readseek: position %lld outside the input (%zu bytes)"
#define ERR_MSG_RUNTIME_OFFSET_REGION "offset() requires a region name"
#define ERR_MSG_RUNTIME_NOT_REGION "'%s' is a bytes resource, not a region"
#define ERR_MSG_RUNTIME_UNKNOWN_REGION "unknown region or resource '%s'"
#define ERR_MSG_RUNTIME_SIZE_BYTES "size() requires a bytes value"
#define ERR_MSG_RUNTIME_NEG_SEEKBITS "seekbits: negative bit position"
#define ERR_MSG_RUNTIME_ABORT "abort()"

#define ERR_MSG_CODEGEN_UNKNOWN_WRITE "unknown write mode"
#define ERR_MSG_CODEGEN_NEG_FILL "negative fill count"
#define ERR_MSG_CODEGEN_FILL_TOO_LARGE "fill count is too large"
#define ERR_MSG_CODEGEN_FILL_BYTE "fill byte must be 0..255"
#define ERR_MSG_CODEGEN_NEG_PAD "negative pad position"
#define ERR_MSG_CODEGEN_NEG_SEEK "negative seek position"
#define ERR_MSG_CODEGEN_NEG_SKIP "negative skip amount"
#define ERR_MSG_CODEGEN_SKIP_OVERFLOW "skip would overflow the output position"
#define ERR_MSG_CODEGEN_ALIGN_POS "alignto<> alignment must be positive"
#define ERR_MSG_CODEGEN_ALIGN_POS_GEN "alignment must be positive"
#define ERR_MSG_CODEGEN_INPUT_REQ "include(...) requires a string path"
#define ERR_MSG_CODEGEN_INPUT_NUL "include path contains a NUL byte"
#define ERR_MSG_CODEGEN_INPUT_LOAD "cannot load included resource"
#define ERR_MSG_CODEGEN_READ_WIDTH "read<> width must be 1..8 bytes"
#define ERR_MSG_CODEGEN_READBITS_WIDTH "readbits<> width must be 0..64"
#define ERR_MSG_CODEGEN_WRITE_WIDTH "write<> width must be 0..8 bytes"
#define ERR_MSG_CODEGEN_WRITEBITS_WIDTH "writebits<> width must be 0..64"
#define ERR_MSG_CODEGEN_WRITE_RANGE                                            \
  "write() takes one byte or a bytes value, %lld is out of range"
#define ERR_MSG_CODEGEN_INCLUDE_CIRCULAR "circular inclusion of '%s'"
#define ERR_MSG_CODEGEN_INCLUDE_LOAD "cannot load included source '%s'"
#define ERR_MSG_CODEGEN_MODULE_LOAD "cannot load module '%s'"
#define ERR_MSG_CODEGEN_IMPORT_CIRCULAR "circular import of '%s'"

#define ERR_MSG_IO_CREATE_FILE "cannot create '%s': %s"
#define ERR_MSG_IO_WRITE_FILE "error writing '%s'"
#define ERR_MSG_IO_READ_FILE "cannot open '%s': %s"
#define ERR_MSG_IO_READ_BYTES "error reading '%s'"
#define ERR_MSG_IO_SEEK_FILE "cannot seek in '%s': %s"
#define ERR_MSG_IO_SIZE_FILE "cannot size '%s': %s"

#define ERR_MSG_LIMIT_TOO_LARGE "value is too large"
#define ERR_MSG_LIMIT_OUTPUT "output too large"
#define ERR_MSG_OUT_OF_MEMORY "out of memory"

#define ERR_MSG_INTERNAL_CONSISTENCY "internal consistency error"

#define ERR_MSG_UNSUPPORTED_FEATURE "feature not yet implemented"

#define ERR_MSG_WARN_REGION_CONVERGE                                           \
  "region layout did not converge after %d passes"

enum ErrorCode {
  ERR_LEX_UNTERMINATED_LITERAL = 1,
  ERR_LEX_NEWLINE_IN_LITERAL,
  ERR_LEX_UNKNOWN_ESCAPE,
  ERR_LEX_INVALID_INT_LITERAL,
  ERR_LEX_INT_LITERAL_OUT_OF_RANGE,
  ERR_LEX_INVALID_SUFFIX,
  ERR_LEX_UNEXPECTED_CHAR,
  ERR_LEX_UNTERMINATED_COMMENT,

  ERR_PARSE_UNEXPECTED_EOF,
  ERR_PARSE_EXPECTED_TOKEN,
  ERR_PARSE_EXPECTED,
  ERR_PARSE_EXPECTED_IDENT,
  ERR_PARSE_EOF_IDENT,
  ERR_PARSE_UNKNOWN_TYPE,
  ERR_PARSE_EXPECTED_WIDTH,
  ERR_PARSE_WIDTH_RANGE,
  ERR_PARSE_UNEXPECTED_EOF_EXPR,
  ERR_PARSE_UNEXPECTED_SYMBOL,
  ERR_PARSE_UNEXPECTED_TOKEN,
  ERR_PARSE_EXPECTED_ASSIGN,
  ERR_PARSE_EXPECTED_ENDIAN,
  ERR_PARSE_NUL_PATH,
  ERR_PARSE_MISSING_CLOSE,
  ERR_PARSE_INCLUDE_PATH,
  ERR_PARSE_OUTPUT_POSITION,
  ERR_PARSE_OUTPUT_DUP,
  ERR_PARSE_IMPORT_PATH,
  ERR_PARSE_IMPORT_DUP,
  ERR_PARSE_DUP_VAR,
  ERR_PARSE_IMPORT_STRING,
  ERR_PARSE_MODULE_EXPORT,
  ERR_PARSE_MODULE_NOT_SUPPLIED,
  ERR_PARSE_EXPORT_TARGET,

  ERR_RUNTIME_REQ_INT,
  ERR_RUNTIME_REQ_BYTES,
  ERR_RUNTIME_DIVISION_ZERO,
  ERR_RUNTIME_INT_OVERFLOW,
  ERR_RUNTIME_MODULO_ZERO,
  ERR_RUNTIME_SHIFT_COUNT,
  ERR_RUNTIME_INTERNAL,
  ERR_RUNTIME_NO_INPUT,
  ERR_RUNTIME_READ_EOF_BYTES,
  ERR_RUNTIME_READ_EOF_BITS,
  ERR_RUNTIME_FUNC_ARGS,
  ERR_RUNTIME_BUILTIN_ARITY,
  ERR_RUNTIME_RECURSION_LIMIT,
  ERR_RUNTIME_ITERATION_LIMIT,
  ERR_RUNTIME_UNDEF_VAR,
  ERR_RUNTIME_INDEX_BYTES,
  ERR_RUNTIME_INDEX_OUT_RANGE,
  ERR_RUNTIME_SLICE_BYTES,
  ERR_RUNTIME_SLICE_OUT_RANGE,
  ERR_RUNTIME_UNDEF_FUNC,
  ERR_RUNTIME_UNKNOWN_EXPR,
  ERR_RUNTIME_ASSIGN_INT,
  ERR_RUNTIME_NEG_REPEAT,
  ERR_RUNTIME_DUP_REGION,
  ERR_RUNTIME_TOO_MANY_REGIONS,
  ERR_RUNTIME_BYTES_EXPR,
  ERR_RUNTIME_CONST_ASSIGN,
  ERR_RUNTIME_DUP_VAR,
  ERR_RUNTIME_UNKNOWN_STMT,
  ERR_RUNTIME_READAT_NEG,
  ERR_RUNTIME_READAT_RANGE,
  ERR_RUNTIME_READSEEK_RANGE,
  ERR_RUNTIME_OFFSET_REGION,
  ERR_RUNTIME_NOT_REGION,
  ERR_RUNTIME_UNKNOWN_REGION,
  ERR_RUNTIME_SIZE_BYTES,
  ERR_RUNTIME_NEG_SEEKBITS,
  ERR_RUNTIME_ABORT,

  ERR_CODEGEN_UNKNOWN_WRITE,
  ERR_CODEGEN_NEG_FILL,
  ERR_CODEGEN_FILL_TOO_LARGE,
  ERR_CODEGEN_FILL_BYTE,
  ERR_CODEGEN_NEG_PAD,
  ERR_CODEGEN_NEG_SEEK,
  ERR_CODEGEN_NEG_SKIP,
  ERR_CODEGEN_SKIP_OVERFLOW,
  ERR_CODEGEN_ALIGN_POS,
  ERR_CODEGEN_ALIGN_POS_GEN,
  ERR_CODEGEN_INPUT_REQ,
  ERR_CODEGEN_INPUT_NUL,
  ERR_CODEGEN_INPUT_LOAD,
  ERR_CODEGEN_READ_WIDTH,
  ERR_CODEGEN_READBITS_WIDTH,
  ERR_CODEGEN_WRITE_WIDTH,
  ERR_CODEGEN_WRITEBITS_WIDTH,
  ERR_CODEGEN_WRITE_RANGE,
  ERR_CODEGEN_INCLUDE_LOAD,
  ERR_CODEGEN_INCLUDE_CIRCULAR,
  ERR_CODEGEN_MODULE_LOAD,
  ERR_CODEGEN_IMPORT_CIRCULAR,

  ERR_IO_CREATE_FILE,
  ERR_IO_WRITE_FILE,
  ERR_IO_READ_FILE,
  ERR_IO_READ_BYTES,
  ERR_IO_SEEK_FILE,
  ERR_IO_SIZE_FILE,

  ERR_LIMIT_TOO_LARGE,
  ERR_LIMIT_OUTPUT,

  ERR_INTERNAL_CONSISTENCY,

  ERR_UNSUPPORTED_FEATURE,

  ERR_MAX
};

ErrorStatus lex_error(const char *path, int line, int col, enum ErrorCode code,
                      const char *fmt, ...);
ErrorStatus lex_verror(const char *path, int line, int col, enum ErrorCode code,
                       const char *fmt, va_list ap);

_Noreturn void parse_error(const char *path, int line, int col,
                           enum ErrorCode code, const char *fmt, ...);
_Noreturn void parse_verror(const char *path, int line, int col,
                            enum ErrorCode code, const char *fmt, va_list ap);

_Noreturn void codegen_error(Interp *interp, int line, int col,
                             enum ErrorCode code, const char *fmt, ...);

_Noreturn void runtime_error(Interp *interp, int line, int col,
                             enum ErrorCode code, const char *fmt, ...);

_Noreturn void io_error(const char *path, enum ErrorCode code, const char *fmt,
                        ...);

void bem_err(const char *fmt, ...);
void cli_usage(void);
void cli_version(void);
void cli_error(const char *fmt, ...);

_Noreturn void error_exit(enum ErrorCode code, const char *fmt, ...);

void error_warn(enum ErrorCode code, const char *fmt, ...);

const char *error_str(enum ErrorCode code);

bool error_is_fatal(ErrorStatus status);

const char *error_category(enum ErrorCode code);

#endif /* BEM_ERROR_H */
