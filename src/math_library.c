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

double math_lerp(double start, double end, double amount)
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

static double angle_difference(double start, double target)
{
    double delta = remainder(target, 360.0) - remainder(start, 360.0);
    return delta >= 180.0 ? delta - 360.0 : delta < -180.0 ? delta + 360.0 : delta;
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
    Value first = arguments[0];
    switch (operation) {
    case NATIVE_MATH_MIN:
        *result = greater(first, arguments[1]) ? arguments[1] : first;
        return NULL;
    case NATIVE_MATH_MAX:
        *result = greater(arguments[1], first) ? arguments[1] : first;
        return NULL;
    case NATIVE_MATH_ABS:
        if (first.kind == VALUE_FLOAT) {
            *result = (Value){VALUE_FLOAT, {.decimal = fabs(first.as.decimal)}};
            return NULL;
        }
        return value_unary(greater(value_integer(0), first) ? TOK_MINUS : TOK_PLUS, first, result);
    case NATIVE_MATH_SIGN: {
        Value zero = value_integer(0);
        *result = value_integer(greater(first, zero) - greater(zero, first));
        return NULL;
    }
    case NATIVE_MATH_FLOOR: case NATIVE_MATH_CEIL: case NATIVE_MATH_ROUND: case NATIVE_MATH_TRUNC:
        if (first.kind != VALUE_FLOAT) {
            *result = first;
            return NULL;
        }
        break;
    default:
        break;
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
    case NATIVE_MATH_LERP: value = math_lerp(a[0], a[1], a[2]); break;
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
        value = math_lerp(a[3], a[4], (a[0] - a[1]) / width);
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
    case NATIVE_MATH_FLOOR: value = floor(a[0]); break;
    case NATIVE_MATH_CEIL: value = ceil(a[0]); break;
    case NATIVE_MATH_ROUND: value = round(a[0]); break;
    case NATIVE_MATH_TRUNC: value = trunc(a[0]); break;
    case NATIVE_MATH_SQRT:
        if (a[0] < 0.0) {
            return "sqrt requires a nonnegative value";
        }
        value = sqrt(a[0]);
        break;
    case NATIVE_MATH_POW:
        if ((a[0] < 0.0 && trunc(a[1]) != a[1]) || (a[0] == 0.0 && a[1] < 0.0)) {
            return "pow is undefined for this base and exponent";
        }
        value = pow(a[0], a[1]);
        break;
    case NATIVE_MATH_EXP: value = exp(a[0]); break;
    case NATIVE_MATH_LOG: case NATIVE_MATH_LOG2: case NATIVE_MATH_LOG10:
        if (a[0] <= 0.0) {
            return "logarithms require a positive value";
        }
        value = operation == NATIVE_MATH_LOG ? log(a[0]) : operation == NATIVE_MATH_LOG2 ? log2(a[0]) : log10(a[0]);
        break;
    case NATIVE_MATH_APPROXIMATELY: {
        if (a[2] < 0.0) {
            return "approximately requires a nonnegative epsilon";
        }
        double scale = fmax(1.0, fmax(fabs(a[0]), fabs(a[1])));
        double difference = a[0] - a[1];
        double relative = isfinite(difference) ? difference / scale : a[0] / scale - a[1] / scale;
        *result = value_bool(a[2] == 0.0 ? a[0] == a[1] : fabs(relative) <= a[2]);
        return NULL;
    }
    case NATIVE_MATH_DEG_TO_RAD: value = a[0] * radians_per_degree; break;
    case NATIVE_MATH_RAD_TO_DEG: value = a[0] * degrees_per_radian; break;
    case NATIVE_MATH_LERP_ANGLE: value = fma(a[2], angle_difference(a[0], a[1]), a[0]); break;
    case NATIVE_MATH_MOVE_TOWARD_ANGLE:
        if (a[2] < 0.0) {
            return "move_toward_angle requires a nonnegative delta";
        }
        value = a[0] + fmax(-a[2], fmin(a[2], angle_difference(a[0], a[1])));
        break;
    default: return "invalid math operation";
    }
    if (!isfinite(value)) {
        return "math result is outside the finite binary64 range";
    }
    *result = (Value){VALUE_FLOAT, {.decimal = value}};
    return NULL;
}
