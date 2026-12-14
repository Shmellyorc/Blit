#include "game_value.h"

#include <math.h>

static const double radians_per_degree = 0.017453292519943295769236907684886;
static const double degrees_per_radian = 57.295779513082320876798154814105;

uint32_t color_lerp(uint32_t from, uint32_t to, double ratio)
{
    uint32_t color = 0;
    long double weight = ratio;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        double channel = (double)(((from >> shift) & 255u) * (1 - weight) + ((to >> shift) & 255u) * weight);
        color |= (uint32_t)lround(fmax(0, fmin(channel, 255))) << shift;
    }
    return color;
}

uint32_t color_multiply(uint32_t first, uint32_t second)
{
    uint32_t color = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        uint32_t product = ((first >> shift) & 255u) * ((second >> shift) & 255u);
        color |= ((product + 127u) / 255u) << shift;
    }
    return color;
}

typedef struct {
    const char *name;
    Type type;
    Type call_result;
} Member;

static const Member vector_members[] = {
    {.name = "x", .type = TYPE_NUMBER}, {.name = "y", .type = TYPE_NUMBER},
    {"length", TYPE_FN, TYPE_NUMBER}, {"normalized", TYPE_FN, TYPE_VEC2},
    {"angle", TYPE_FN, TYPE_NUMBER}, {"dot", TYPE_FN, TYPE_NUMBER}, {"rotated", TYPE_FN, TYPE_VEC2},
};

static const Member rect_members[] = {
    {.name = "x", .type = TYPE_NUMBER}, {.name = "y", .type = TYPE_NUMBER},
    {.name = "width", .type = TYPE_NUMBER}, {.name = "height", .type = TYPE_NUMBER},
    {.name = "position", .type = TYPE_VEC2}, {.name = "size", .type = TYPE_VEC2},
};

static const Member color_members[] = {
    {.name = "r", .type = TYPE_NUMBER}, {.name = "g", .type = TYPE_NUMBER},
    {.name = "b", .type = TYPE_NUMBER}, {.name = "a", .type = TYPE_NUMBER},
};

bool game_value_type(Type type)
{
    return type >= TYPE_VEC2 && type <= TYPE_COLOR;
}

Value value_vec2(double x, double y)
{
    return (Value){VALUE_VEC2, {.vec2 = {x, y}}};
}

Value value_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return (Value){VALUE_COLOR, {.color = (uint32_t)r << 24 | (uint32_t)g << 16 |
                                        (uint32_t)b << 8 | a}};
}

Value color_literal(Text text)
{
    uint32_t color = 0;
    for (size_t i = 1; i < text.length; ++i) {
        char c = text.data[i];
        uint32_t digit = (uint32_t)(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
        color = (color << 4) | digit;
    }
    return (Value){VALUE_COLOR, {.color = text.length == 7 ? (color << 8) | UINT32_C(255) : color}};
}

static const Member *game_members(Type type, size_t *count)
{
    switch (type) {
    case TYPE_VEC2: *count = sizeof vector_members / sizeof *vector_members; return vector_members;
    case TYPE_RECT: *count = sizeof rect_members / sizeof *rect_members; return rect_members;
    case TYPE_COLOR: *count = sizeof color_members / sizeof *color_members; return color_members;
    default: *count = 0; return NULL;
    }
}

NativeMember game_member_at(Type type, size_t index)
{
    size_t count;
    const Member *members = game_members(type, &count);
    return index < count ? (NativeMember){text_from_cstr(members[index].name), members[index].type,
                                         members[index].call_result} :
                           (NativeMember){0};
}

static const Member *find_member(Type type, Text name, size_t *index)
{
    size_t count;
    const Member *members = game_members(type, &count);
    for (size_t i = 0; i < count; ++i) {
        if (text_equal(name, text_from_cstr(members[i].name))) {
            *index = i;
            return &members[i];
        }
    }
    return NULL;
}

Type game_member_type(Type type, Text name)
{
    size_t index;
    const Member *member = find_member(type, name, &index);
    return member ? member->type : TYPE_INFER;
}

static Value decimal(double value)
{
    return (Value){VALUE_FLOAT, {.decimal = value}};
}

const char *game_member(Value receiver, Text name, Value *result)
{
    size_t index;
    if (!find_member(value_type(receiver), name, &index)) {
        return "unknown game value member";
    }
    if (receiver.kind == VALUE_VEC2) {
        Vec2 vector = receiver.as.vec2;
        if (index < 2) {
            *result = decimal(index == 0 ? vector.x : vector.y);
        } else {
            *result = (Value){VALUE_VECTOR_METHOD, {.vector_method = {vector, (VectorMethod)(index - 2)}}};
        }
    } else if (receiver.kind == VALUE_RECT) {
        Rect rect = receiver.as.rect;
        switch (index) {
        case 0: *result = decimal(rect.x); break;
        case 1: *result = decimal(rect.y); break;
        case 2: *result = decimal(rect.width); break;
        case 3: *result = decimal(rect.height); break;
        case 4: *result = value_vec2(rect.x, rect.y); break;
        default: *result = value_vec2(rect.width, rect.height); break;
        }
    } else {
        *result = value_integer((receiver.as.color >> (24 - (unsigned)index * 8)) & UINT32_C(255));
    }
    return NULL;
}

const char *game_member_set(Value receiver, Text name, Value input, Value *result)
{
    size_t index;
    const Member *member = find_member(value_type(receiver), name, &index);
    if (!member || member->type == TYPE_FN) {
        return "game value has no writable member with that name";
    }
    *result = receiver;
    Value cast;
    if (receiver.kind == VALUE_COLOR) {
        const char *failure = value_coerce(input, TYPE_BYTE, &cast);
        if (failure) {
            return failure;
        }
        unsigned shift = 24 - (unsigned)index * 8;
        result->as.color &= ~(UINT32_C(255) << shift);
        result->as.color |= (uint32_t)cast.as.byte << shift;
        return NULL;
    }
    const char *failure = value_coerce(input, member->type == TYPE_VEC2 ? TYPE_VEC2 : TYPE_FLOAT, &cast);
    if (failure) {
        return failure;
    }
    if (receiver.kind == VALUE_VEC2) {
        if (index == 0) {
            result->as.vec2.x = cast.as.decimal;
        } else {
            result->as.vec2.y = cast.as.decimal;
        }
        return NULL;
    }
    switch (index) {
    case 0: result->as.rect.x = cast.as.decimal; break;
    case 1: result->as.rect.y = cast.as.decimal; break;
    case 2: result->as.rect.width = cast.as.decimal; break;
    case 3: result->as.rect.height = cast.as.decimal; break;
    case 4: result->as.rect.x = cast.as.vec2.x; result->as.rect.y = cast.as.vec2.y; break;
    default: result->as.rect.width = cast.as.vec2.x; result->as.rect.height = cast.as.vec2.y; break;
    }
    return result->as.rect.width < 0 || result->as.rect.height < 0 ?
        "rectangle dimensions must be nonnegative" : NULL;
}

static const char *checked_vector(double x, double y, Value *result)
{
    if (!isfinite(x) || !isfinite(y)) {
        return "non-finite vector component";
    }
    *result = value_vec2(x, y);
    return NULL;
}

const char *vector_binary(TokenKind operation, Value left, Value right, Value *result)
{
    bool a = left.kind == VALUE_VEC2;
    bool b = right.kind == VALUE_VEC2;
    if (a && b && (operation == TOK_PLUS || operation == TOK_MINUS)) {
        Vec2 x = left.as.vec2, y = right.as.vec2;
        return operation == TOK_PLUS ? checked_vector(x.x + y.x, x.y + y.y, result) :
                                       checked_vector(x.x - y.x, x.y - y.y, result);
    }
    if (a != b && (operation == TOK_STAR || (operation == TOK_SLASH && a))) {
        Vec2 vector = a ? left.as.vec2 : right.as.vec2;
        Value cast;
        const char *failure = value_coerce(a ? right : left, TYPE_FLOAT, &cast);
        if (failure) {
            return failure;
        }
        double scalar = cast.as.decimal;
        if (operation == TOK_SLASH) {
            return scalar == 0.0 ? "division by zero" :
                checked_vector(vector.x / scalar, vector.y / scalar, result);
        }
        return checked_vector(vector.x * scalar, vector.y * scalar, result);
    }
    return "invalid arithmetic for vec2 operands";
}

const char *vector_method(BoundVectorMethod method, Value argument, Value *result)
{
    Vec2 vector = method.vector;
    double number;
    switch (method.method) {
    case VECTOR_LENGTH: number = hypot(vector.x, vector.y); break;
    case VECTOR_NORMALIZED: {
        double scale = fmax(fabs(vector.x), fabs(vector.y));
        if (scale == 0.0) {
            *result = value_vec2(0.0, 0.0);
        } else {
            double x = vector.x / scale, y = vector.y / scale;
            double length = hypot(x, y);
            *result = value_vec2(x / length, y / length);
        }
        return NULL;
    }
    case VECTOR_ANGLE:
        number = vector.x == 0.0 && vector.y == 0.0 ? 0.0 :
            atan2(vector.y, vector.x) * degrees_per_radian;
        break;
    case VECTOR_DOT:
        number = fma(vector.x, argument.as.vec2.x, vector.y * argument.as.vec2.y);
        break;
    case VECTOR_ROTATED: {
        Value angle;
        const char *failure = value_coerce(argument, TYPE_FLOAT, &angle);
        if (failure) {
            return failure;
        }
        double radians = remainder(angle.as.decimal, 360.0) * radians_per_degree;
        double c = cos(radians), s = sin(radians);
        return checked_vector(fma(vector.x, c, -vector.y * s), fma(vector.x, s, vector.y * c), result);
    }
    default: return "unknown vector method";
    }
    if (!isfinite(number)) {
        return "non-finite vector result";
    }
    *result = decimal(number);
    return NULL;
}
