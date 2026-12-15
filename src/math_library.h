#ifndef BLIT_MATH_LIBRARY_H
#define BLIT_MATH_LIBRARY_H

#include "bytecode.h"

const char *math_apply(NativeId operation, const Value *arguments, Value *result);
double math_lerp(double start, double end, double amount);

#endif
