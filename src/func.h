#ifndef BEM_FUNC_H
#define BEM_FUNC_H

#include "bem.h"

void emit_register(void);
void include_register(void);

Value compile_module(Interp *interp, const char *path, int line, int col);

#endif
