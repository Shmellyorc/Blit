#include "math_library.h"

#include <math.h>

static const double radians_per_degree = 0.017453292519943295769236907684886;
static const double degrees_per_radian = 57.295779513082320876798154814105;

static bool greater(Value left, Value right)
{
    Value result = {0};
    value_binary(TOK_GT, left, right, &result);
    return result.as.boolean;
}

static double lerp(double start, double end, double amount)
{
    if (start == end || amount == 0.0) {
        return start;
    }
    if (amount == 1.0) {
        return end;
    }
    if (signbit(start) != signbit(end)) {
        return (1.0 - amount) * start + amount * end;
    }
    return fma(amount, end - start, start);
}

const char *math_apply(NativeId operation, const Value *arguments, Value *result)
{
    if (operation == NATIVE_MATH_DIV) {
        return value_integer_divide(arguments[0], arguments[1], result);
    }
    if (operation == NATIVE_MATH_CLAMP) {
        Value value = arguments[0], minimum = arguments[1], maximum = arguments[2];
        if (greater(minimum, maximum)) {
            return "clamp requires minimum <= maximum";
        }
        *result = greater(minimum, value) ? minimum : greater(value, maximum) ? maximum : value;
        return NULL;
    }
    double a[5] = {0};
    for (uint32_t i = 0; i < natives[operation].parameter_count; ++i) {
        Value value;
        const char *failure = value_coerce(arguments[i], TYPE_FLOAT, &value);
        if (failure) {
            return failure;
        }
        a[i] = value.as.decimal;
    }
    double value;
    switch (operation) {
    case NATIVE_MATH_LERP: value = lerp(a[0], a[1], a[2]); break;
    case NATIVE_MATH_MOVE_TOWARD:
        if (a[2] < 0.0) {
            return "move_toward requires a nonnegative delta";
        }
        value = a[0] < a[1] ? fmin(a[0] + a[2], a[1]) : fmax(a[0] - a[2], a[1]);
        break;
    case NATIVE_MATH_WRAP: {
        double width = a[2] - a[1];
        if (!(width > 0.0) || !isfinite(width)) {
            return "wrap requires a positive finite interval";
        }
        double offset = a[0] - a[1];
        if (!isfinite(offset)) {
            return "wrap offset is outside the finite binary64 range";
        }
        double residue = fmod(offset, width);
        if (residue < 0.0) {
            residue += width;
        }
        value = residue + a[1];
        if (value >= a[2]) {
            value = a[1];
        }
        break;
    }
    case NATIVE_MATH_REMAP: {
        double width = a[2] - a[1];
        if (width == 0.0 || !isfinite(width)) {
            return "remap requires distinct source bounds with a finite interval";
        }
        value = lerp(a[3], a[4], (a[0] - a[1]) / width);
        break;
    }
    case NATIVE_MATH_SNAP:
        if (a[1] <= 0.0) {
            return "snap requires a positive step";
        }
        value = round(a[0] / a[1]) * a[1];
        break;
    case NATIVE_MATH_SIN: value = sin(remainder(a[0], 360.0) * radians_per_degree); break;
    case NATIVE_MATH_COS: value = cos(remainder(a[0], 360.0) * radians_per_degree); break;
    case NATIVE_MATH_TAN: {
        double degrees = remainder(a[0], 180.0);
        if (fabs(degrees) == 90.0) {
            return "tan is undefined at odd multiples of 90 degrees";
        }
        value = tan(degrees * radians_per_degree);
        break;
    }
    case NATIVE_MATH_ASIN: case NATIVE_MATH_ACOS:
        if (a[0] < -1.0 || a[0] > 1.0) {
            return "inverse trigonometric input must be in [-1, 1]";
        }
        value = (operation == NATIVE_MATH_ASIN ? asin(a[0]) : acos(a[0])) * degrees_per_radian;
        break;
    case NATIVE_MATH_ATAN: value = atan(a[0]) * degrees_per_radian; break;
    case NATIVE_MATH_ATAN2: value = atan2(a[0], a[1]) * degrees_per_radian; break;
    default: return "invalid math operation";
    }
    if (!isfinite(value)) {
        return "math result is outside the finite binary64 range";
    }
    *result = (Value){VALUE_FLOAT, {.decimal = value}};
    return NULL;
}
