#ifndef BLIT_MATH_LIBRARY_H
#define BLIT_MATH_LIBRARY_H

#include "bytecode.h"

// Decimal precision is shared by the scalar natives and vec2 methods.
const char *math_round_digits(Value value, unsigned *digits);
double math_round_decimal(NativeId operation, double value, unsigned digits);
const char *math_apply(NativeId operation, const Value *arguments, Value *result);
double math_lerp(double start, double end, double amount);

#endif
