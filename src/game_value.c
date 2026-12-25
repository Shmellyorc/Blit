#include "game_value.h"
#include "bytecode.h"
#include "geometry.h"
#include "math_library.h"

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

uint32_t color_from_hsv(double hue, double saturation, double brightness, uint8_t alpha)
{
    double angle = fmod(hue, 360.0);
    if (angle < 0) {
        angle += 360.0;
    }
    double chroma = brightness * saturation;
    double secondary = chroma * (1 - fabs(fmod(angle / 60.0, 2.0) - 1.0));
    double offset = brightness - chroma;
    const double components[][3] = {
        {chroma, secondary, 0}, {secondary, chroma, 0}, {0, chroma, secondary},
        {0, secondary, chroma}, {secondary, 0, chroma}, {chroma, 0, secondary},
    };
    unsigned sector = (unsigned)(angle / 60.0) % 6;
    uint32_t color = alpha;
    for (unsigned channel = 0; channel < 3; ++channel) {
        double amount = (offset + components[sector][channel]) * 255.0;
        color |= (uint32_t)lround(fmax(0, fmin(amount, 255))) << (24 - 8 * channel);
    }
    return color;
}

Vec2 color_hue_saturation(uint32_t color, double *brightness)
{
    double red = (color >> 24) & 255u, green = (color >> 16) & 255u, blue = (color >> 8) & 255u;
    double light = fmax(red, fmax(green, blue));
    double chroma = light - fmin(red, fmin(green, blue));
    double hue = 0.0;
    if (chroma != 0.0) {
        hue = light == red ? (green - blue) / chroma : light == green ?
              (blue - red) / chroma + 2.0 : (red - green) / chroma + 4.0;
        if (hue < 0) {
            hue += 6.0;
        }
    }
    *brightness = light / 255.0;
    return (Vec2){60.0 * hue, light > 0.0 ? chroma / light : 0.0};
}

typedef struct {
    const char *name;
    Type type;
    Type call_result;
    bool read_only;
} Member;

static const Member vector_members[] = {
    {.name = "x", .type = TYPE_NUMBER}, {.name = "y", .type = TYPE_NUMBER},
    {"length", TYPE_FN, TYPE_NUMBER, false}, {"normalized", TYPE_FN, TYPE_VEC2, false},
    {"angle", TYPE_FN, TYPE_NUMBER, false}, {"dot", TYPE_FN, TYPE_NUMBER, false}, {"rotated", TYPE_FN, TYPE_VEC2, false},
};

enum { RECT_X, RECT_Y, RECT_WIDTH, RECT_HEIGHT, RECT_POSITION, RECT_SIZE, RECT_LEFT, RECT_RIGHT, RECT_TOP, RECT_BOTTOM };

static const Member rect_members[] = {
    [RECT_X] = {.name = "x", .type = TYPE_NUMBER}, [RECT_Y] = {.name = "y", .type = TYPE_NUMBER},
    [RECT_WIDTH] = {.name = "width", .type = TYPE_NUMBER}, [RECT_HEIGHT] = {.name = "height", .type = TYPE_NUMBER},
    [RECT_POSITION] = {.name = "position", .type = TYPE_VEC2}, [RECT_SIZE] = {.name = "size", .type = TYPE_VEC2},
    [RECT_LEFT] = {.name = "left", .type = TYPE_NUMBER, .read_only = true},
    [RECT_RIGHT] = {.name = "right", .type = TYPE_NUMBER, .read_only = true},
    [RECT_TOP] = {.name = "top", .type = TYPE_NUMBER, .read_only = true},
    [RECT_BOTTOM] = {.name = "bottom", .type = TYPE_NUMBER, .read_only = true},
};

static const Member color_members[] = {
    {.name = "r", .type = TYPE_NUMBER}, {.name = "g", .type = TYPE_NUMBER},
    {.name = "b", .type = TYPE_NUMBER}, {.name = "a", .type = TYPE_NUMBER},
};

static const Member patch_members[] = {
    {.name = "source", .type = TYPE_RECT}, {.name = "borders", .type = TYPE_RECT},
    {.name = "mode", .type = TYPE_PATCH_MODE}, {.name = "edges", .type = TYPE_PATCH_FILL},
    {.name = "center", .type = TYPE_PATCH_FILL},
};

bool game_value_type(Type type)
{
    return (type >= TYPE_VEC2 && type <= TYPE_COLOR) || type == TYPE_NINEPATCH;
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

const char *color_constructor_error(unsigned channels)
{
    bool red = (channels & 1u) != 0, green = (channels & 2u) != 0;
    bool blue = (channels & 4u) != 0, alpha = (channels & 8u) != 0;
    if (!red) return "color requires a red or grayscale channel";
    if (blue && !green) return "RGB color requires a green channel";
    if (!blue && green && alpha) return "grayscale color alpha was supplied twice";
    return NULL;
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
    case TYPE_NINEPATCH: *count = sizeof patch_members / sizeof *patch_members; return patch_members;
    case TYPE_COLOR: *count = sizeof color_members / sizeof *color_members; return color_members;
    default: *count = 0; return NULL;
    }
}

NativeMember game_member_at(Type type, size_t index)
{
    size_t count;
    const Member *members = game_members(type, &count);
    if (index >= count) return (NativeMember){0};
    const Member *member = &members[index];
    const ParameterInfo *parameter = type == TYPE_VEC2 && member->type == TYPE_FN ?
        game_vector_parameter((VectorMethod)(index - 2)) : NULL;
    return (NativeMember){.name = text_from_cstr(member->name), .type = member->type,
                          .call_result = member->call_result, .parameters = parameter,
                          .parameter_count = parameter ? 1 : 0, .minimum_arguments = parameter ? 1 : 0,
                          .read_only = member->read_only};
}

const ParameterInfo *game_vector_parameter(VectorMethod method)
{
    static const ParameterInfo dot = {.name = {"other", 5}, .type = TYPE_VEC2};
    static const ParameterInfo rotated = {.name = {"angle", 5}, .type = TYPE_NUMBER};
    return method == VECTOR_DOT ? &dot : method == VECTOR_ROTATED ? &rotated : NULL;
}

size_t game_member_count(Type type)
{
    size_t count;
    game_members(type, &count);
    return count;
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
    } else if (receiver.kind == VALUE_NINEPATCH) {
        Ninepatch patch = ninepatch_geometry(receiver.as.ninepatch);
        switch (index) {
        case 0: *result = (Value){VALUE_RECT, {.rect = patch.source}}; break;
        case 1: *result = (Value){VALUE_RECT, {.rect = patch.borders}}; break;
        case 2: *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_PATCH_MODE, patch.mode}}}; break;
        case 3: *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_PATCH_FILL, patch.edges}}}; break;
        default: *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_PATCH_FILL, patch.center}}}; break;
        }
    } else if (receiver.kind == VALUE_RECT) {
        Rect rect = receiver.as.rect;
        switch (index) {
        case RECT_X: case RECT_LEFT: *result = decimal(rect.x); break;
        case RECT_Y: case RECT_TOP: *result = decimal(rect.y); break;
        case RECT_WIDTH: *result = decimal(rect.width); break;
        case RECT_HEIGHT: *result = decimal(rect.height); break;
        case RECT_POSITION: *result = value_vec2(rect.x, rect.y); break;
        case RECT_SIZE: *result = value_vec2(rect.width, rect.height); break;
        case RECT_RIGHT: case RECT_BOTTOM: {
            double edge = index == RECT_RIGHT ? rect.x + rect.width : rect.y + rect.height;
            if (!isfinite(edge)) return "rectangle edge is outside the finite binary64 range";
            *result = decimal(edge);
            break;
        }
        default: return "unknown rectangle property";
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
    if (member->read_only) return "game value property is read-only";
    *result = receiver;
    Value cast;
    if (receiver.kind == VALUE_NINEPATCH) {
        const char *failure = value_coerce(input, member->type, &cast);
        if (failure) {
            return failure;
        }
        Ninepatch patch = ninepatch_geometry(receiver.as.ninepatch);
        switch (index) {
        case 0: patch.source = cast.as.rect; break;
        case 1: patch.borders = cast.as.rect; break;
        case 2: patch.mode = (PatchMode)cast.as.enumeration.integer; break;
        case 3: patch.edges = (PatchFill)cast.as.enumeration.integer; break;
        default: patch.center = (PatchFill)cast.as.enumeration.integer; break;
        }
        return value_ninepatch(patch, result);
    }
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
    case RECT_X: result->as.rect.x = cast.as.decimal; break;
    case RECT_Y: result->as.rect.y = cast.as.decimal; break;
    case RECT_WIDTH: result->as.rect.width = cast.as.decimal; break;
    case RECT_HEIGHT: result->as.rect.height = cast.as.decimal; break;
    case RECT_POSITION: result->as.rect.x = cast.as.vec2.x; result->as.rect.y = cast.as.vec2.y; break;
    case RECT_SIZE: result->as.rect.width = cast.as.vec2.x; result->as.rect.height = cast.as.vec2.y; break;
    default: return "game value property is read-only";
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

static Vec2 normalized(Vec2 vector)
{
    double scale = fmax(fabs(vector.x), fabs(vector.y));
    if (scale == 0.0) {
        return (Vec2){0, 0};
    }
    double x = vector.x / scale, y = vector.y / scale;
    double length = hypot(x, y);
    return (Vec2){x / length, y / length};
}

double vec2_distance(Vec2 first, Vec2 second)
{
    return hypot(first.x - second.x, first.y - second.y);
}

static Vec2 direction_to(Vec2 from, Vec2 to)
{
    Vec2 difference = {to.x - from.x, to.y - from.y};
    if (!isfinite(difference.x) || !isfinite(difference.y)) {
        difference = (Vec2){to.x * 0.5 - from.x * 0.5, to.y * 0.5 - from.y * 0.5};
    }
    return normalized(difference);
}

static double vector_cross(Vec2 first, Vec2 second)
{
    const double forward = first.x * second.y;
    const double backward = first.y * second.x;
    return forward - backward;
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
        Vec2 unit = normalized(vector);
        *result = value_vec2(unit.x, unit.y);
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

const char *vector_method_with_args(VectorMethod method, Vec2 vector, const Value *args, Value *result)
{
    Vec2 other = args[0].kind == VALUE_VEC2 ? args[0].as.vec2 : (Vec2){0, 0};
    double x = vector.x - other.x, y = vector.y - other.y;
    double number;
    switch (method) {
    case VECTOR_LENGTH_SQUARED: case VECTOR_DISTANCE_SQUARED: number = fma(x, x, y * y); break;
    case VECTOR_DISTANCE: number = vec2_distance(vector, other); break;
    case VECTOR_DIRECTION_TO: {
        Vec2 direction = direction_to(vector, other);
        *result = value_vec2(direction.x, direction.y);
        return NULL;
    }
    case VECTOR_ANGLE_TO: {
        Vec2 a = normalized(vector), b = normalized(other);
        double cross = vector_cross(a, b), dot = fma(a.x, b.x, a.y * b.y);
        number = (cross == 0 && dot == 0) ? 0 : atan2(cross, dot) * degrees_per_radian;
        break;
    }
    case VECTOR_LERP: {
        double amount = args[1].as.decimal;
        return checked_vector(math_lerp(vector.x, other.x, amount), math_lerp(vector.y, other.y, amount), result);
    }
    case VECTOR_MOVE_TOWARD: {
        double amount = args[1].as.decimal;
        if (amount < 0.0) {
            return "move_toward requires a nonnegative delta";
        }
        if (vec2_distance(vector, other) <= amount) {
            *result = value_vec2(other.x, other.y);
            return NULL;
        }
        Vec2 direction = direction_to(vector, other);
        return checked_vector(fma(amount, direction.x, vector.x), fma(amount, direction.y, vector.y), result);
    }
    case VECTOR_CROSS: number = vector_cross(vector, other); break;
    case VECTOR_REFLECT: {
        Vec2 normal = normalized(other);
        if (normal.x == 0 && normal.y == 0) {
            return "reflect requires a nonzero normal";
        }
        double scale = fmax(fabs(vector.x), fabs(vector.y));
        if (scale == 0.0) {
            *result = value_vec2(0, 0);
            return NULL;
        }
        double a = vector.x / scale, b = vector.y / scale;
        double product = 2 * fma(a, normal.x, b * normal.y);
        return checked_vector(fma(-product, normal.x, a) * scale, fma(-product, normal.y, b) * scale, result);
    }
    default: return "unknown vector method";
    }
    if (!isfinite(number)) {
        return "non-finite vector result";
    }
    *result = decimal(number);
    return NULL;
}

const char *rect_method(ValueKind method, Rect rect, Value argument, Value *result)
{
    Rect changed;
    switch (method) {
    case VALUE_RECT_CENTER_METHOD:
        return checked_vector(rect.x + rect.width * 0.5, rect.y + rect.height * 0.5, result);
    case VALUE_RECT_CONTAINS_METHOD:
        *result = value_bool(geometry_point_in_rect(argument.as.vec2, rect));
        return NULL;
    case VALUE_RECT_INTERSECTS_METHOD:
        *result = value_bool(geometry_rects_intersect(rect, argument.as.rect));
        return NULL;
    case VALUE_RECT_INTERSECTION_METHOD:
        if (!geometry_rects_intersect(rect, argument.as.rect)) {
            *result = (Value){.kind = VALUE_NIL};
            return NULL;
        }
        changed = geometry_rect_intersection(rect, argument.as.rect);
        break;
    case VALUE_RECT_MERGE_METHOD: {
        Rect other = argument.as.rect;
        double x = fmin(rect.x, other.x), y = fmin(rect.y, other.y);
        changed = (Rect){x, y, fmax(rect.x - x + rect.width, other.x - x + other.width),
                              fmax(rect.y - y + rect.height, other.y - y + other.height)};
        break;
    }
    case VALUE_RECT_GROW_METHOD: {
        double amount = argument.as.decimal;
        changed = (Rect){rect.x - amount, rect.y - amount, fma(2, amount, rect.width), fma(2, amount, rect.height)};
        break;
    }
    default: return "unknown rectangle method";
    }
    if (!isfinite(changed.x) || !isfinite(changed.y) || !isfinite(changed.width) || !isfinite(changed.height) ||
        changed.width < 0 || changed.height < 0) {
        return "rectangle result must have finite coordinates and nonnegative finite dimensions";
    }
    *result = (Value){VALUE_RECT, {.rect = changed}};
    return NULL;
}
