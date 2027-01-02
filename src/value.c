#include "value.h"
#include "date.h"
#include "string_value.h"
#include "closure.h"
#include "game_value.h"
#include "integer_math.h"
#include "numeric_literal.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(FLT_RADIX == 2 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024,
               "Blit float requires binary64");

static bool pack_patch_rect(Rect rect, uint16_t pixels[4])
{
    double coordinates[] = {rect.x, rect.y, rect.width, rect.height};
    for (size_t i = 0; i < 4; ++i) {
        double value = coordinates[i];
        if (!(value >= 0 && value <= UINT16_MAX && value == trunc(value))) {
            return false;
        }
        pixels[i] = (uint16_t)value;
    }
    return true;
}

const char *value_ninepatch(Ninepatch patch, Value *result)
{
    NinepatchValue packed = {0};
    if (!pack_patch_rect(patch.source, packed.source) || !pack_patch_rect(patch.borders, packed.borders) ||
        patch.source.width == 0 || patch.source.height == 0) {
        return "ninepatch needs a nonempty source and unsigned whole-pixel coordinates and borders";
    }
    if ((unsigned)patch.mode >= PATCH_MODE_COUNT || (unsigned)patch.edges >= PATCH_FILL_COUNT ||
        (unsigned)patch.center >= PATCH_FILL_COUNT) {
        return "invalid ninepatch mode or fill";
    }
    if ((patch.mode != PATCH_VERTICAL && patch.borders.x + patch.borders.width > patch.source.width) ||
        (patch.mode != PATCH_HORIZONTAL && patch.borders.y + patch.borders.height > patch.source.height)) {
        return "ninepatch borders exceed source dimensions";
    }
    packed.mode = (uint8_t)patch.mode;
    packed.edges = (uint8_t)patch.edges;
    packed.center = (uint8_t)patch.center;
    *result = (Value){VALUE_NINEPATCH, {.ninepatch = packed}};
    return NULL;
}

Ninepatch ninepatch_geometry(NinepatchValue value)
{
    return (Ninepatch){
        .source = {value.source[0], value.source[1], value.source[2], value.source[3]},
        .borders = {value.borders[0], value.borders[1], value.borders[2], value.borders[3]},
        .mode = (PatchMode)value.mode, .edges = (PatchFill)value.edges, .center = (PatchFill)value.center,
    };
}

Value value_integer(int64_t integer)
{
    if (integer >= 0 && integer <= UINT8_MAX) {
        return (Value){VALUE_BYTE, {.byte = (uint8_t)integer}};
    }
    if (integer >= 0 && integer <= UINT16_MAX) {
        return (Value){VALUE_SHORT, {.short_int = (uint16_t)integer}};
    }
    return (Value){VALUE_INT, {.integer = integer}};
}

Value value_bool(bool boolean)
{
    return (Value){VALUE_BOOL, {.boolean = boolean}};
}

Value value_string(Text string)
{
    return (Value){VALUE_STRING, {.string = string}};
}

Value value_function(uint32_t function)
{
    return value_scene_function(function, 0);
}

Value value_scene_function(uint32_t function, uint64_t scene)
{
    return (Value){VALUE_FN, {.script = {function, scene}}};
}

bool value_scalar_default(Type type, Value *result)
{
    switch (type) {
    case TYPE_ANY: case TYPE_NIL: *result = (Value){.kind = VALUE_NIL}; return true;
    case TYPE_BOOL: *result = value_bool(false); return true;
    case TYPE_STRING: *result = value_string(text_from_cstr("")); return true;
    case TYPE_NUMBER: case TYPE_BYTE: case TYPE_SHORT: case TYPE_INT: *result = value_integer(0); return true;
    case TYPE_FLOAT: *result = (Value){.kind = VALUE_FLOAT}; return true;
    case TYPE_VEC2: *result = (Value){.kind = VALUE_VEC2}; return true;
    case TYPE_NINEPATCH:
        *result = (Value){VALUE_NINEPATCH, {.ninepatch = {.source = {0, 0, 1, 1}}}};
        return true;
    case TYPE_RECT: *result = (Value){.kind = VALUE_RECT}; return true;
    case TYPE_COLOR: *result = (Value){.kind = VALUE_COLOR}; return true;
    default: return false;
    }
}

uint32_t value_script_function(Value value)
{
    if (value.kind == VALUE_RECORD_METHOD) return value.as.record_method.function;
    return value.kind == VALUE_CLOSURE ? value.as.closure->function : value.as.script.index;
}

uint64_t value_script_scene(Value value)
{
    if (value.kind == VALUE_RECORD_METHOD) return value.as.record_method.scene;
    if (value.kind == VALUE_CLOSURE) {
        return value.as.closure->scene;
    }
    return value.kind == VALUE_FN ? value.as.script.scene : 0;
}

bool integer_magnitude(Text text, uint64_t limit, uint64_t *number)
{
    *number = 0;
    for (size_t i = 0; i < text.length; ++i) {
        uint64_t digit = (uint64_t)(text.data[i] - '0');
        if (digit > 9 || digit > limit || *number > (limit - digit) / 10) {
            return false;
        }
        *number = *number * 10 + digit;
    }
    return text.length != 0;
}

bool value_decimal(const char *text, Value *result)
{
    char *end;
    double value = strtod(text, &end);
    if (end == text || *end || !isfinite(value)) {
        return false;
    }
    if (value == 0.0) {
        for (const char *p = text; *p && *p != 'e' && *p != 'E'; ++p) {
            if (*p >= '1' && *p <= '9') {
                return false;
            }
        }
    }
    *result = (Value){VALUE_FLOAT, {.decimal = value}};
    return true;
}

Type value_type(Value value)
{
    switch (value.kind) {
    case VALUE_VOID: case VALUE_PENDING: return TYPE_VOID;
    case VALUE_NIL: return TYPE_NIL;
    case VALUE_BOOL: return TYPE_BOOL;
    case VALUE_STRING: case VALUE_DYNAMIC_STRING: return TYPE_STRING;
    case VALUE_FN: case VALUE_NATIVE: case VALUE_CLOSURE: case VALUE_SIGNAL_METHOD:
    case VALUE_VECTOR_METHOD: case VALUE_OBJECT_METHOD: case VALUE_STRING_METHOD: case VALUE_ENUM_METHOD: return TYPE_FN;
    case VALUE_RECT_CENTER_METHOD: case VALUE_RECT_CONTAINS_METHOD: case VALUE_RECT_INTERSECTS_METHOD:
    case VALUE_RECT_INTERSECTION_METHOD: case VALUE_RECT_MERGE_METHOD: case VALUE_RECT_GROW_METHOD:
    case VALUE_COLOR_METHOD: case VALUE_RECORD_METHOD: return TYPE_FN;
    case VALUE_ARRAY: return TYPE_ARRAY;
    case VALUE_DICT: return TYPE_DICT;
    case VALUE_ENUM: return value.as.enumeration.type;
    case VALUE_SIGNAL: return TYPE_SIGNAL;
    case VALUE_VEC2: return TYPE_VEC2;
    case VALUE_RECT: return TYPE_RECT;
    case VALUE_NINEPATCH: return TYPE_NINEPATCH;
    case VALUE_COLOR: return TYPE_COLOR;
    case VALUE_RANDOM_GENERATOR: return TYPE_RANDOM_GENERATOR;
    case VALUE_FILE: return TYPE_FILE;
    case VALUE_ARCHIVE: return TYPE_ARCHIVE;
    case VALUE_DATE: return TYPE_DATE;
    case VALUE_TIMER: return TYPE_TIMER;
    case VALUE_IMAGE: return TYPE_IMAGE;
    case VALUE_CANVAS: return TYPE_CANVAS;
    case VALUE_CAMERA: return TYPE_CAMERA;
    case VALUE_FONT: return TYPE_FONT;
    case VALUE_PHYSICS_WORLD: return TYPE_PHYSICS_WORLD;
    case VALUE_PHYSICS_BODY: return TYPE_PHYSICS_BODY;
    case VALUE_PHYSICS_JOINT: return TYPE_PHYSICS_JOINT;
    case VALUE_SOUND: return TYPE_SOUND;
    case VALUE_VOICE: return TYPE_VOICE;
    case VALUE_ANIMATION: return TYPE_ANIMATION;
    case VALUE_ANIMATOR: return TYPE_ANIMATOR;
    case VALUE_TWEEN: return TYPE_TWEEN;
    case VALUE_TILEMAP: return TYPE_TILEMAP;
    case VALUE_TILE_COLLISION: return TYPE_TILE_COLLISION;
    case VALUE_TILE_WORLD: return TYPE_TILE_WORLD;
    case VALUE_ROOM_STREAM: return TYPE_ROOM_STREAM;
    case VALUE_TILE_ROOM: return TYPE_TILE_ROOM;
    case VALUE_PATH_GRID: return TYPE_PATH_GRID;
    case VALUE_PARTICLE_EMITTER: return TYPE_PARTICLE_EMITTER;
    case VALUE_CHECKED_BINARY: return TYPE_CHECKED_BINARY;
    case VALUE_SPATIAL_INDEX: return TYPE_SPATIAL_INDEX;
    case VALUE_PRELOAD_BATCH: return TYPE_PRELOAD_BATCH;
    case VALUE_SCENE: return TYPE_SCENE;
    case VALUE_NET_HOST: return TYPE_NET_HOST;
    case VALUE_NET_PEER: return TYPE_NET_PEER;
    case VALUE_SOCKET: return TYPE_SOCKET;
    case VALUE_HTTP_REQUEST: return TYPE_HTTP_REQUEST;
    case VALUE_WEBSOCKET: return TYPE_WEBSOCKET;
    case VALUE_BYTE: case VALUE_SHORT: case VALUE_INT: case VALUE_FLOAT: return TYPE_NUMBER;
    }
    return TYPE_INFER;
}

bool type_is_number(Type type)
{
    return type >= TYPE_NUMBER && type <= TYPE_FLOAT;
}

bool object_handle_equal(ObjectHandle left, ObjectHandle right)
{
    return left.index == right.index && left.generation == right.generation;
}

static int64_t stored_integer(Value value)
{
    switch (value.kind) {
    case VALUE_BYTE: return value.as.byte;
    case VALUE_SHORT: return value.as.short_int;
    default: return value.as.integer;
    }
}

bool value_as_integer(Value value, int64_t *integer)
{
    if (value.kind >= VALUE_BYTE && value.kind <= VALUE_INT) {
        *integer = stored_integer(value);
        return true;
    }
    if (value.kind != VALUE_FLOAT) {
        return false;
    }
    double decimal = value.as.decimal;
    if (!isfinite(decimal) || decimal < -0x1p63 || decimal >= 0x1p63 || trunc(decimal) != decimal) {
        return false;
    }
    *integer = (int64_t)decimal;
    return true;
}

static int compare_int_float(int64_t integer, double decimal)
{
    if (decimal >= 0x1p63) {
        return -1;
    }
    if (decimal < -0x1p63) {
        return 1;
    }
    int64_t whole = (int64_t)decimal;
    if (integer != whole) {
        return integer < whole ? -1 : 1;
    }
    double exact = (double)whole;
    return (exact > decimal) - (exact < decimal);
}

static bool exact_float(Value value, double *result)
{
    if (value.kind == VALUE_FLOAT) {
        *result = value.as.decimal;
        return true;
    }
    if (value.kind < VALUE_BYTE || value.kind > VALUE_INT) {
        return false;
    }
    int64_t integer = stored_integer(value);
    *result = (double)integer;
    return compare_int_float(integer, *result) == 0;
}

const char *value_coerce(Value value, Type type, Value *result)
{
    if (value.kind == VALUE_PENDING) {
        return "await a function to use its suspended result";
    }
    *result = value;
    if (type == TYPE_ANY && value.kind != VALUE_VOID) {
        return NULL;
    }
    if (type == value_type(value) || (type == TYPE_ENUM && value.kind == VALUE_ENUM)) {
        return NULL;
    }
    if (type == TYPE_FLOAT) {
        double decimal;
        if (!exact_float(value, &decimal)) {
            return "expected a number representable as a binary64 float without integer rounding";
        }
        *result = (Value){VALUE_FLOAT, {.decimal = decimal}};
        return NULL;
    }
    if (type == TYPE_BYTE || type == TYPE_SHORT || type == TYPE_INT) {
        int64_t integer;
        if (!value_as_integer(value, &integer)) {
            return "expected an exact signed 64-bit integer";
        }
        if (type == TYPE_BYTE) {
            if (integer < 0 || integer > UINT8_MAX) {
                return "byte value must be in 0..255";
            }
            *result = (Value){VALUE_BYTE, {.byte = (uint8_t)integer}};
        } else if (type == TYPE_SHORT) {
            if (integer < 0 || integer > UINT16_MAX) {
                return "short value must be in 0..65535";
            }
            *result = (Value){VALUE_SHORT, {.short_int = (uint16_t)integer}};
        } else {
            *result = (Value){VALUE_INT, {.integer = integer}};
        }
        return NULL;
    }
    return value.kind == VALUE_VOID ? "void has no value" : "incompatible value type";
}

static const char *parse_number_text(Text text, Value *result)
{
    if (!text.length) {
        return "expected a complete numeric literal";
    }
    bool negative = text.data[0] == '-';
    bool signed_text = negative || text.data[0] == '+';
    Text digits = {text.data + (size_t)signed_text, text.length - (size_t)signed_text};
    Token token = numeric_literal_scan(digits);
    if (token.kind == TOK_ERROR || token.span.end != digits.length) {
        return "expected a complete numeric literal";
    }
    if (token.kind == TOK_INTEGER) {
        uint64_t limit = negative ? UINT64_C(1) << 63 : (uint64_t)INT64_MAX;
        uint64_t magnitude;
        if (!integer_magnitude(digits, limit, &magnitude)) {
            return "integer text is outside the signed 64-bit range";
        }
        int64_t integer = magnitude == (UINT64_C(1) << 63) ? INT64_MIN :
                          negative ? -(int64_t)magnitude : (int64_t)magnitude;
        *result = value_integer(integer);
        return NULL;
    }
    if (token.kind != TOK_DECIMAL) {
        return "expected a complete numeric literal";
    }
    char local[64];
    char *buffer = text.length < sizeof local ? local :
        text.length < SIZE_MAX ? malloc(text.length + 1) : NULL;
    if (!buffer) {
        return "cannot allocate numeric conversion buffer";
    }
    memcpy(buffer, text.data, text.length);
    buffer[text.length] = '\0';
    bool ok = value_decimal(buffer, result);
    if (buffer != local) {
        free(buffer);
    }
    return ok ? NULL : "decimal text is outside the finite binary64 range";
}

bool type_is_conversion_target(Type type)
{
    return type == TYPE_BOOL || type == TYPE_STRING || type_is_number(type);
}

const char *value_convert(Value value, Text target, Value *result)
{
    if (text_equal(target, text_from_cstr("string"))) {
        if (value_type(value) == TYPE_STRING) {
            *result = value;
            value_retain(value);
            return NULL;
        }
        if (value.kind != VALUE_NIL && value.kind != VALUE_BOOL && value.kind != VALUE_ENUM &&
            value.kind != VALUE_DATE && !type_is_number(value_type(value)) && !game_value_type(value_type(value))) {
            return "string conversion requires a scalar value";
        }
        char buffer[VALUE_FORMAT_CAPACITY];
        Text text = value_format(value, buffer);
        StringBuilder builder = {0};
        if (!text.data || !string_builder_append(&builder, text)) {
            return "cannot allocate converted string";
        }
        *result = string_builder_finish(&builder);
        return NULL;
    }
    if (text_equal(target, text_from_cstr("bool"))) {
        if (value.kind == VALUE_BOOL) {
            *result = value;
            return NULL;
        }
        if (value_type(value) == TYPE_STRING) {
            Text text = value_string_text(value);
            if (text_equal(text, text_from_cstr("true")) || text_equal(text, text_from_cstr("false"))) {
                *result = value_bool(text.data[0] == 't');
                return NULL;
            }
        }
        int64_t number;
        if (value_as_integer(value, &number) && (number == 0 || number == 1)) {
            *result = value_bool(number == 1);
            return NULL;
        }
        return "bool conversion accepts a bool, 0, 1, or the string true or false";
    }
    for (Type type = TYPE_NUMBER; type <= TYPE_FLOAT; ++type) {
        if (!text_equal(target, text_from_cstr(type_name(type)))) {
            continue;
        }
        if (value.kind == VALUE_ENUM) {
            value = value_integer(value.as.enumeration.integer);
        } else if (value.kind == VALUE_BOOL) {
            value = value_integer(value.as.boolean ? 1 : 0);
        } else if (value_type(value) == TYPE_STRING) {
            const char *failure = parse_number_text(value_string_text(value), &value);
            if (failure) {
                return failure;
            }
        }
        return value_coerce(value, type, result);
    }
    return "unknown or unsupported conversion type";
}

const char *value_unary(TokenKind op, Value operand, Value *result)
{
    if (operand.kind == VALUE_PENDING) {
        return "await a function to use its suspended result";
    }
    if (op == TOK_NOT) {
        if (operand.kind != VALUE_BOOL) {
            return "not requires a bool operand";
        }
        *result = value_bool(!operand.as.boolean);
        return NULL;
    }
    if (operand.kind == VALUE_VEC2 && (op == TOK_PLUS || op == TOK_MINUS)) {
        *result = op == TOK_PLUS ? operand : value_vec2(-operand.as.vec2.x, -operand.as.vec2.y);
        return NULL;
    }
    if (!type_is_number(value_type(operand))) {
        return "operator requires a number";
    }
    if (op == TOK_PLUS) {
        *result = operand;
        return NULL;
    }
    if (op == TOK_BIT_NOT) {
        int64_t integer;
        if (!value_as_integer(operand, &integer)) {
            return "bitwise complement requires an exact integer";
        }
        *result = value_integer(signed_word(~(uint64_t)integer));
        return NULL;
    }
    if (operand.kind == VALUE_FLOAT) {
        *result = (Value){VALUE_FLOAT, {.decimal = -operand.as.decimal}};
    } else {
        int64_t integer = stored_integer(operand);
        if (integer == INT64_MIN) {
            return "signed integer overflow";
        }
        *result = value_integer(-integer);
    }
    return NULL;
}

static int compare_numbers(Value left, Value right)
{
    if (left.kind == VALUE_FLOAT && right.kind == VALUE_FLOAT) {
        return (left.as.decimal > right.as.decimal) - (left.as.decimal < right.as.decimal);
    }
    if (left.kind == VALUE_FLOAT) {
        return -compare_int_float(stored_integer(right), left.as.decimal);
    }
    if (right.kind == VALUE_FLOAT) {
        return compare_int_float(stored_integer(left), right.as.decimal);
    }
    int64_t a = stored_integer(left);
    int64_t b = stored_integer(right);
    return (a > b) - (a < b);
}

bool value_equal(Value left, Value right)
{
    if (left.kind >= VALUE_BYTE && left.kind <= VALUE_FLOAT && right.kind >= VALUE_BYTE && right.kind <= VALUE_FLOAT) {
        return compare_numbers(left, right) == 0;
    }
    if (value_type(left) == TYPE_STRING && value_type(right) == TYPE_STRING) {
        return text_equal(value_string_text(left), value_string_text(right));
    }
    if (left.kind != right.kind) {
        return false;
    }
    switch (left.kind) {
    case VALUE_NIL: return true;
    case VALUE_BOOL: return left.as.boolean == right.as.boolean;
    case VALUE_FN: return left.as.script.index == right.as.script.index && left.as.script.scene == right.as.script.scene;
    case VALUE_NATIVE: return left.as.function == right.as.function;
    case VALUE_SCENE: return left.as.scene == right.as.scene;
    case VALUE_NET_PEER:
        return object_handle_equal(left.as.peer.host, right.as.peer.host) &&
               object_handle_equal(left.as.peer.peer, right.as.peer.peer);
    case VALUE_CLOSURE: return left.as.closure == right.as.closure;
    case VALUE_ARRAY: case VALUE_DICT: case VALUE_SIGNAL: case VALUE_RANDOM_GENERATOR:
    case VALUE_FILE: case VALUE_ARCHIVE: case VALUE_TIMER: case VALUE_IMAGE: case VALUE_CANVAS: case VALUE_CAMERA:
    case VALUE_FONT: case VALUE_PHYSICS_WORLD: case VALUE_PHYSICS_BODY: case VALUE_PHYSICS_JOINT:
    case VALUE_SOUND: case VALUE_VOICE: case VALUE_ANIMATION: case VALUE_ANIMATOR: case VALUE_TWEEN: case VALUE_TILEMAP:
    case VALUE_PATH_GRID: case VALUE_PARTICLE_EMITTER: case VALUE_NET_HOST: case VALUE_SOCKET:
    case VALUE_HTTP_REQUEST: case VALUE_WEBSOCKET: case VALUE_TILE_COLLISION: case VALUE_TILE_WORLD:
    case VALUE_ROOM_STREAM: case VALUE_TILE_ROOM: case VALUE_CHECKED_BINARY: case VALUE_SPATIAL_INDEX:
    case VALUE_PRELOAD_BATCH:
        return object_handle_equal(left.as.object.handle, right.as.object.handle);
    case VALUE_SIGNAL_METHOD:
        return left.as.signal_method.method == right.as.signal_method.method &&
               object_handle_equal(left.as.signal_method.handle, right.as.signal_method.handle);
    case VALUE_OBJECT_METHOD:
        return left.as.object_method.native == right.as.object_method.native &&
               left.as.object_method.receiver == right.as.object_method.receiver &&
               object_handle_equal(left.as.object_method.handle, right.as.object_method.handle);
    case VALUE_RECORD_METHOD:
        return left.as.record_method.function == right.as.record_method.function &&
               left.as.record_method.scene == right.as.record_method.scene &&
               object_handle_equal(left.as.record_method.handle, right.as.record_method.handle);
    case VALUE_STRING_METHOD:
        return left.as.string_method.native == right.as.string_method.native &&
               text_equal(left.as.string_method.text, right.as.string_method.text);
    case VALUE_ENUM_METHOD:
        return left.as.enum_method.native == right.as.enum_method.native &&
               left.as.enum_method.enumeration.type == right.as.enum_method.enumeration.type &&
               left.as.enum_method.enumeration.integer == right.as.enum_method.enumeration.integer;
    case VALUE_ENUM:
        return left.as.enumeration.type == right.as.enumeration.type &&
               left.as.enumeration.integer == right.as.enumeration.integer;
    case VALUE_NINEPATCH:
        return !memcmp(left.as.ninepatch.source, right.as.ninepatch.source, sizeof left.as.ninepatch.source) &&
               !memcmp(left.as.ninepatch.borders, right.as.ninepatch.borders, sizeof left.as.ninepatch.borders) &&
               left.as.ninepatch.mode == right.as.ninepatch.mode && left.as.ninepatch.edges == right.as.ninepatch.edges &&
               left.as.ninepatch.center == right.as.ninepatch.center;
    case VALUE_VEC2: return left.as.vec2.x == right.as.vec2.x && left.as.vec2.y == right.as.vec2.y;
    case VALUE_RECT: case VALUE_RECT_CENTER_METHOD: case VALUE_RECT_CONTAINS_METHOD: case VALUE_RECT_INTERSECTS_METHOD:
    case VALUE_RECT_INTERSECTION_METHOD: case VALUE_RECT_MERGE_METHOD: case VALUE_RECT_GROW_METHOD:
        return left.as.rect.x == right.as.rect.x && left.as.rect.y == right.as.rect.y &&
               left.as.rect.width == right.as.rect.width && left.as.rect.height == right.as.rect.height;
    case VALUE_COLOR_METHOD:
        return left.as.color_method.native == right.as.color_method.native &&
               left.as.color_method.color == right.as.color_method.color;
    case VALUE_COLOR: return left.as.color == right.as.color;
    case VALUE_DATE: return left.as.date.timestamp == right.as.date.timestamp;
    case VALUE_VECTOR_METHOD:
        return left.as.vector_method.method == right.as.vector_method.method &&
               left.as.vector_method.vector.x == right.as.vector_method.vector.x &&
               left.as.vector_method.vector.y == right.as.vector_method.vector.y;
    default: return false;
    }
}

static uint32_t hash_word(uint64_t word)
{
    return (uint32_t)(word ^ (word >> 32));
}

static uint32_t hash_component(double number)
{
    if (number == 0) return 0;
    uint64_t bits;
    memcpy(&bits, &number, sizeof bits);
    return hash_word(bits);
}

static uint32_t hash_pair(uint32_t first, uint32_t second)
{
    return first * UINT32_C(16777619) ^ second;
}

static uint32_t hash_handle(ObjectHandle handle)
{
    return hash_pair(handle.index, handle.generation);
}

static uint32_t hash_text(Text text)
{
    uint32_t hash = UINT32_C(2166136261);
    for (size_t i = 0; i < text.length; ++i) {
        hash = hash_pair(hash, (unsigned char)text.data[i]);
    }
    return hash;
}

// Equal keys must hash alike. Ignore storage, ownership claims, mutable
// contents and display metadata. value_equal decides every hash collision.
uint32_t value_key_hash(Value value)
{
    if (value_is_managed(value)) return hash_handle(value.as.object.handle);
    switch (value.kind) {
    case VALUE_NIL: return 0;
    case VALUE_BOOL: return value.as.boolean;
    case VALUE_BYTE: case VALUE_SHORT: case VALUE_INT: case VALUE_FLOAT: {
        int64_t integer;
        return value_as_integer(value, &integer) ? hash_word((uint64_t)integer) : hash_component(value.as.decimal);
    }
    case VALUE_STRING: case VALUE_DYNAMIC_STRING: return hash_text(value_string_text(value));
    case VALUE_ENUM: return hash_pair(value.as.enumeration.type, hash_word((uint64_t)value.as.enumeration.integer));
    case VALUE_COLOR: return value.as.color;
    case VALUE_DATE: return hash_word((uint64_t)value.as.date.timestamp);
    case VALUE_VEC2: return hash_pair(hash_component(value.as.vec2.x), hash_component(value.as.vec2.y));
    case VALUE_RECT: case VALUE_RECT_CENTER_METHOD: case VALUE_RECT_CONTAINS_METHOD:
    case VALUE_RECT_INTERSECTS_METHOD: case VALUE_RECT_INTERSECTION_METHOD:
    case VALUE_RECT_MERGE_METHOD: case VALUE_RECT_GROW_METHOD: {
        Rect r = value.as.rect;
        return hash_pair(hash_pair(hash_component(r.x), hash_component(r.y)),
                         hash_pair(hash_component(r.width), hash_component(r.height)));
    }
    case VALUE_NINEPATCH: {
        const NinepatchValue *patch = &value.as.ninepatch;
        uint32_t hash = hash_pair(patch->mode, hash_pair(patch->edges, patch->center));
        for (size_t i = 0; i < 4; ++i) {
            hash = hash_pair(hash, hash_pair(patch->source[i], patch->borders[i]));
        }
        return hash;
    }
    case VALUE_SCENE: return hash_word(value.as.scene);
    case VALUE_VOICE: return hash_handle(value.as.object.handle);
    case VALUE_NET_PEER: return hash_pair(hash_handle(value.as.peer.host), hash_handle(value.as.peer.peer));
    case VALUE_FN: return hash_pair(value.as.script.index, hash_word(value.as.script.scene));
    case VALUE_NATIVE: return value.as.function;
    case VALUE_CLOSURE: return hash_word((uintptr_t)value.as.closure);
    case VALUE_SIGNAL_METHOD: return hash_pair(hash_handle(value.as.signal_method.handle), value.as.signal_method.method);
    case VALUE_OBJECT_METHOD: return hash_pair(hash_handle(value.as.object_method.handle), value.as.object_method.native);
    case VALUE_RECORD_METHOD: return hash_pair(hash_handle(value.as.record_method.handle), value.as.record_method.function);
    case VALUE_STRING_METHOD: return hash_pair(hash_text(value.as.string_method.text), value.as.string_method.native);
    case VALUE_ENUM_METHOD: return hash_pair(hash_word((uint64_t)value.as.enum_method.enumeration.integer),
                                             value.as.enum_method.native);
    case VALUE_COLOR_METHOD: return hash_pair(value.as.color_method.color, value.as.color_method.native);
    case VALUE_VECTOR_METHOD: {
        Vec2 v = value.as.vector_method.vector;
        return hash_pair(hash_pair(hash_component(v.x), hash_component(v.y)), value.as.vector_method.method);
    }
    default: return (uint32_t)value.kind;
    }
}

static const char *integer_arithmetic(TokenKind op, int64_t a, int64_t b, Value *result)
{
    int64_t integer;
    switch (op) {
    case TOK_PLUS:
        if (!integer_add(a, b, &integer)) {
            return "signed integer overflow";
        }
        *result = value_integer(integer);
        return NULL;
    case TOK_MINUS:
        if (!integer_subtract(a, b, &integer)) {
            return "signed integer overflow";
        }
        *result = value_integer(integer);
        return NULL;
    case TOK_STAR:
        if (!integer_multiply(a, b, &integer)) {
            return "signed integer overflow";
        }
        *result = value_integer(integer);
        return NULL;
    case TOK_PERCENT:
        if (!b) {
            return "modulo by zero";
        }
        *result = value_integer(b == -1 ? 0 : a % b);
        return NULL;
    case TOK_BIT_AND: *result = value_integer(signed_word((uint64_t)a & (uint64_t)b)); return NULL;
    case TOK_BIT_OR: *result = value_integer(signed_word((uint64_t)a | (uint64_t)b)); return NULL;
    case TOK_BIT_XOR: *result = value_integer(signed_word((uint64_t)a ^ (uint64_t)b)); return NULL;
    case TOK_SHL: case TOK_SHR: {
        if (b < 0 || b >= 64) {
            return "shift count must be in 0..63";
        }
        uint64_t bits = (uint64_t)a;
        if (op == TOK_SHL) {
            bits <<= (unsigned)b;
        } else {
            bits >>= (unsigned)b;
            if (a < 0) {
                bits |= ~(UINT64_MAX >> (unsigned)b);
            }
        }
        *result = value_integer(signed_word(bits));
        return NULL;
    }
    default: return "invalid integer operator";
    }
}

static const char *float_arithmetic(TokenKind op, Value left, Value right, Value *result)
{
    double a, b, value;
    if (!exact_float(left, &a) || !exact_float(right, &b)) {
        return "operation would round an integer operand to a binary64 float";
    }
    switch (op) {
    case TOK_PLUS: value = a + b; break;
    case TOK_MINUS: value = a - b; break;
    case TOK_STAR: value = a * b; break;
    case TOK_SLASH:
        if (b == 0.0) {
            return "division by zero";
        }
        value = a / b;
        break;
    default:
        return "invalid floating-point operator";
    }
    if (!isfinite(value)) {
        return "non-finite floating-point result";
    }
    *result = (Value){VALUE_FLOAT, {.decimal = value}};
    return NULL;
}

const char *value_binary(TokenKind op, Value left, Value right, Value *result)
{
    if (left.kind == VALUE_PENDING || right.kind == VALUE_PENDING) {
        return "await a function to use its suspended result";
    }
    if (left.kind == VALUE_VOID || right.kind == VALUE_VOID) {
        return "void has no value";
    }
    if (op == TOK_EQ || op == TOK_NE) {
        *result = value_bool(value_equal(left, right) == (op == TOK_EQ));
        return NULL;
    }
    if (op == TOK_AND || op == TOK_OR) {
        if (left.kind != VALUE_BOOL || right.kind != VALUE_BOOL) {
            return "boolean operators require bool operands";
        }
        *result = value_bool(op == TOK_AND ? left.as.boolean && right.as.boolean
                                          : left.as.boolean || right.as.boolean);
        return NULL;
    }
    if (op == TOK_PLUS && (left.kind == VALUE_STRING || left.kind == VALUE_DYNAMIC_STRING ||
                           right.kind == VALUE_STRING || right.kind == VALUE_DYNAMIC_STRING)) {
        if (value_type(left) != TYPE_STRING || value_type(right) != TYPE_STRING) {
            return "string concatenation requires two strings";
        }
        return string_concat(left, right, result) ? NULL : "cannot allocate concatenated string";
    }
    if (left.kind == VALUE_VEC2 || right.kind == VALUE_VEC2) {
        return vector_binary(op, left, right, result);
    }
    if (!type_is_number(value_type(left)) || !type_is_number(value_type(right))) {
        return "operator requires number operands";
    }
    if (op == TOK_LT || op == TOK_LE || op == TOK_GT || op == TOK_GE) {
        int order = compare_numbers(left, right);
        bool matched = op == TOK_LT ? order < 0 : op == TOK_LE ? order <= 0 :
                       op == TOK_GT ? order > 0 : order >= 0;
        *result = value_bool(matched);
        return NULL;
    }
    bool integer_only = op == TOK_PERCENT || op == TOK_BIT_AND || op == TOK_BIT_OR ||
                        op == TOK_BIT_XOR || op == TOK_SHL || op == TOK_SHR;
    if (integer_only || (op != TOK_SLASH && left.kind != VALUE_FLOAT && right.kind != VALUE_FLOAT)) {
        int64_t a, b;
        if (!value_as_integer(left, &a) || !value_as_integer(right, &b)) {
            return "operator requires exact integers";
        }
        return integer_arithmetic(op, a, b, result);
    }
    return float_arithmetic(op, left, right, result);
}

const char *value_binary_int(TokenKind op, Value left, Value right, Value *result)
{
    if (left.kind < VALUE_BYTE || left.kind > VALUE_INT ||
        right.kind < VALUE_BYTE || right.kind > VALUE_INT) {
        return "specialized arithmetic requires integer operands";
    }
    return integer_arithmetic(op, stored_integer(left), stored_integer(right), result);
}

const char *value_integer_divide(Value left, Value right, Value *result)
{
    int64_t a, b;
    if (!value_as_integer(left, &a) || !value_as_integer(right, &b)) {
        return "math.div requires exact integers";
    }
    if (b == 0) {
        return "integer division by zero";
    }
    if (a == INT64_MIN && b == -1) {
        return "signed integer overflow";
    }
    *result = value_integer(a / b);
    return NULL;
}

Text value_format(Value value, char buffer[VALUE_FORMAT_CAPACITY])
{
    int size;
    switch (value.kind) {
    case VALUE_VOID: return text_from_cstr("<void>");
    case VALUE_PENDING: return text_from_cstr("<pending>");
    case VALUE_NIL: return text_from_cstr("nil");
    case VALUE_BOOL: return text_from_cstr(value.as.boolean ? "true" : "false");
    case VALUE_STRING: case VALUE_DYNAMIC_STRING: return value_string_text(value);
    case VALUE_FN: case VALUE_NATIVE: case VALUE_CLOSURE: case VALUE_SIGNAL_METHOD:
    case VALUE_VECTOR_METHOD: case VALUE_OBJECT_METHOD: case VALUE_STRING_METHOD: case VALUE_ENUM_METHOD:
    case VALUE_RECT_CENTER_METHOD: case VALUE_RECT_CONTAINS_METHOD: case VALUE_RECT_INTERSECTS_METHOD:
    case VALUE_RECT_INTERSECTION_METHOD: case VALUE_RECT_MERGE_METHOD: case VALUE_RECT_GROW_METHOD:
    case VALUE_COLOR_METHOD: case VALUE_RECORD_METHOD:
        return text_from_cstr("<fn>");
    case VALUE_ARRAY: return text_from_cstr("<array>");
    case VALUE_DICT: return text_from_cstr("<dict>");
    case VALUE_SIGNAL: return text_from_cstr("<signal>");
    case VALUE_RANDOM_GENERATOR: return text_from_cstr("<random_generator>");
    case VALUE_FILE: return text_from_cstr("<file>");
    case VALUE_ARCHIVE: return text_from_cstr("<archive>");
    case VALUE_DATE: return date_display(value.as.date, buffer);
    case VALUE_TIMER: return text_from_cstr("<timer>");
    case VALUE_IMAGE: return text_from_cstr("<image>");
    case VALUE_CANVAS: return text_from_cstr("<canvas>");
    case VALUE_CAMERA: return text_from_cstr("<camera>");
    case VALUE_FONT: return text_from_cstr("<font>");
    case VALUE_PHYSICS_WORLD: return text_from_cstr("<physics_world>");
    case VALUE_PHYSICS_BODY: return text_from_cstr("<physics_body>");
    case VALUE_PHYSICS_JOINT: return text_from_cstr("<physics_joint>");
    case VALUE_SOUND: return text_from_cstr("<sound>");
    case VALUE_VOICE: return text_from_cstr("<voice>");
    case VALUE_ANIMATION: return text_from_cstr("<animation>");
    case VALUE_ANIMATOR: return text_from_cstr("<animator>");
    case VALUE_TWEEN: return text_from_cstr("<tween>");
    case VALUE_TILEMAP: return text_from_cstr("<tilemap>");
    case VALUE_TILE_COLLISION: return text_from_cstr("<tile_collision>");
    case VALUE_TILE_WORLD: return text_from_cstr("<tile_world>");
    case VALUE_ROOM_STREAM: return text_from_cstr("<room_stream>");
    case VALUE_TILE_ROOM: return text_from_cstr("<tile_room>");
    case VALUE_PATH_GRID: return text_from_cstr("<path_grid>");
    case VALUE_PARTICLE_EMITTER: return text_from_cstr("<particle_emitter>");
    case VALUE_CHECKED_BINARY: return text_from_cstr("<checked_binary>");
    case VALUE_SPATIAL_INDEX: return text_from_cstr("<spatial_index>");
    case VALUE_PRELOAD_BATCH: return text_from_cstr("<preload_batch>");
    case VALUE_SCENE: return text_from_cstr("<scene_instance>");
    case VALUE_NET_HOST: return text_from_cstr("<net_host>");
    case VALUE_NET_PEER: return text_from_cstr("<net_peer>");
    case VALUE_SOCKET: return text_from_cstr("<socket_handle>");
    case VALUE_HTTP_REQUEST: return text_from_cstr("<http_request>");
    case VALUE_WEBSOCKET: return text_from_cstr("<websocket>");
    case VALUE_VEC2:
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "vec2(%.17g, %.17g)", value.as.vec2.x, value.as.vec2.y);
        break;
    case VALUE_RECT:
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "rect(%.17g, %.17g, %.17g, %.17g)",
            value.as.rect.x, value.as.rect.y, value.as.rect.width, value.as.rect.height);
        break;
    case VALUE_NINEPATCH: {
        NinepatchValue p = value.as.ninepatch;
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY,
                        "ninepatch(rect(%u, %u, %u, %u), rect(%u, %u, %u, %u), mode=%u, edges=%u, center=%u)",
                        (unsigned)p.source[0], (unsigned)p.source[1], (unsigned)p.source[2], (unsigned)p.source[3],
                        (unsigned)p.borders[0], (unsigned)p.borders[1], (unsigned)p.borders[2], (unsigned)p.borders[3],
                        (unsigned)p.mode, (unsigned)p.edges, (unsigned)p.center);
        break;
    }
    case VALUE_COLOR:
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "#%08" PRIx32, value.as.color);
        break;
    case VALUE_ENUM: {
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "%" PRId64, value.as.enumeration.integer);
        break;
    }
    case VALUE_FLOAT: {
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "%.17g", value.as.decimal);
        if (size < 0 || size > VALUE_FORMAT_CAPACITY - 3) {
            return (Text){0};
        }
        if (!strpbrk(buffer, ".eE")) {
            buffer[size++] = '.';
            buffer[size++] = '0';
        }
        break;
    }
    default: {
        size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "%" PRId64, stored_integer(value));
        break;
    }
    }
    return size < 0 || size >= VALUE_FORMAT_CAPACITY ? (Text){0} : (Text){buffer, (size_t)size};
}

bool value_print(FILE *out, Value value)
{
    char buffer[VALUE_FORMAT_CAPACITY];
    Text text = value_format(value, buffer);
    return text.data && (text.length == 0 || fwrite(text.data, 1, text.length, out) == text.length);
}
