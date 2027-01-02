#ifndef BLIT_VALUE_H
#define BLIT_VALUE_H

#include "ast.h"

typedef enum {
    VALUE_VOID, VALUE_PENDING, VALUE_NIL, VALUE_BOOL, VALUE_STRING, VALUE_DYNAMIC_STRING, VALUE_FN, VALUE_NATIVE,
    VALUE_ARRAY, VALUE_DICT, VALUE_ENUM, VALUE_CLOSURE, VALUE_SIGNAL, VALUE_SIGNAL_METHOD,
    VALUE_VEC2, VALUE_RECT, VALUE_COLOR, VALUE_VECTOR_METHOD, VALUE_RANDOM_GENERATOR, VALUE_OBJECT_METHOD,
    VALUE_FILE, VALUE_ARCHIVE, VALUE_DATE, VALUE_TIMER,
    VALUE_BYTE, VALUE_SHORT, VALUE_INT, VALUE_FLOAT, VALUE_IMAGE, VALUE_CANVAS, VALUE_CAMERA, VALUE_FONT,
    VALUE_PHYSICS_WORLD, VALUE_PHYSICS_BODY, VALUE_PHYSICS_JOINT,
    VALUE_SOUND, VALUE_VOICE, VALUE_ANIMATION, VALUE_ANIMATOR, VALUE_TWEEN, VALUE_TILEMAP, VALUE_PATH_GRID, VALUE_PARTICLE_EMITTER,
    VALUE_SCENE = 44, VALUE_NET_HOST, VALUE_NET_PEER, VALUE_SOCKET, VALUE_HTTP_REQUEST, VALUE_WEBSOCKET,
    VALUE_TILE_COLLISION, VALUE_TILE_WORLD, VALUE_ROOM_STREAM, VALUE_TILE_ROOM,
    VALUE_STRING_METHOD = 55, VALUE_ENUM_METHOD,
    VALUE_RECT_CENTER_METHOD, VALUE_RECT_CONTAINS_METHOD, VALUE_RECT_INTERSECTS_METHOD,
    VALUE_RECT_INTERSECTION_METHOD, VALUE_RECT_MERGE_METHOD, VALUE_RECT_GROW_METHOD, VALUE_COLOR_METHOD,
    VALUE_CHECKED_BINARY, VALUE_SPATIAL_INDEX, VALUE_PRELOAD_BATCH, VALUE_NINEPATCH,
    VALUE_RECORD_METHOD = 70,
} ValueKind;

typedef struct String String;
typedef struct Closure Closure;

typedef struct {
    uint32_t index;
    uint32_t generation;
} ObjectHandle;

typedef struct {
    ObjectHandle handle;
    uint64_t claim;
} ObjectRef;

typedef struct {
    ObjectHandle host;
    ObjectHandle peer;
} NetPeerRef;

typedef struct {
    Type type;
    int64_t integer;
} EnumValue;

typedef struct {
    EnumValue enumeration;
    uint32_t native;
} BoundEnumMethod;

typedef enum {
    SIGNAL_CONNECT, SIGNAL_DISCONNECT, SIGNAL_EMIT,
} SignalMethod;

typedef struct {
    ObjectHandle handle;
    SignalMethod method;
} BoundSignalMethod;

typedef struct {
    ObjectHandle handle;
    uint32_t native;
    ValueKind receiver;
    uint64_t claim;
} BoundObjectMethod;

typedef struct {
    ObjectHandle handle;
    uint32_t function;
    uint64_t scene;
} BoundRecordMethod;

typedef struct {
    Text text;
    String *storage;
    uint32_t native;
} BoundStringMethod;

typedef struct {
    double x;
    double y;
} Vec2;

typedef struct {
    double x;
    double y;
    double width;
    double height;
} Rect;

typedef enum {
    PATCH_NINE, PATCH_HORIZONTAL, PATCH_VERTICAL, PATCH_MODE_COUNT,
} PatchMode;

typedef enum {
    PATCH_STRETCH, PATCH_TILE, PATCH_NONE, PATCH_FILL_COUNT,
} PatchFill;

typedef struct {
    Rect source;
    Rect borders;
    PatchMode mode;
    PatchFill edges;
    PatchFill center;
} Ninepatch;

typedef struct {
    uint16_t source[4];
    uint16_t borders[4];
    uint8_t mode, edges, center;
} NinepatchValue;

typedef struct {
    int64_t timestamp;
    int32_t offset;
    bool local;
} DateValue;

typedef enum {
    VECTOR_LENGTH, VECTOR_NORMALIZED, VECTOR_ANGLE, VECTOR_DOT, VECTOR_ROTATED,
    VECTOR_LENGTH_SQUARED, VECTOR_DISTANCE, VECTOR_DISTANCE_SQUARED, VECTOR_DIRECTION_TO,
    VECTOR_ANGLE_TO, VECTOR_LERP, VECTOR_MOVE_TOWARD, VECTOR_CROSS, VECTOR_REFLECT,
    VECTOR_ABS, VECTOR_FLOOR, VECTOR_CEIL, VECTOR_ROUND, VECTOR_TRUNC, VECTOR_PERPENDICULAR,
} VectorMethod;

typedef struct {
    Vec2 vector;
    VectorMethod method;
} BoundVectorMethod;

typedef struct {
    uint32_t color;
    uint32_t native;
} BoundColorMethod;

enum { VALUE_FORMAT_CAPACITY = 128 };

typedef struct {
    ValueKind kind;
    union {
        bool boolean;
        Text string;
        struct { String *storage; size_t length; } dynamic_string;
        Closure *closure;
        ObjectRef object;
        NetPeerRef peer;
        EnumValue enumeration;
        BoundEnumMethod enum_method;
        BoundSignalMethod signal_method;
        BoundObjectMethod object_method;
        BoundRecordMethod record_method;
        BoundStringMethod string_method;
        Vec2 vec2;
        Rect rect;
        NinepatchValue ninepatch;
        DateValue date;
        uint32_t color;
        BoundVectorMethod vector_method;
        BoundColorMethod color_method;
        uint32_t function;
        struct { uint32_t index; uint64_t scene; } script;
        uint64_t scene;
        uint8_t byte;
        uint16_t short_int;
        int64_t integer;
        double decimal;
    } as;
} Value;

_Static_assert(sizeof(((Value *)0)->as) == sizeof(Rect), "Value payload must remain rectangle-sized");

// Only these kinds carry an ObjectRef checked against the managed heap.
// Strings and closures use separate reference counts.
static inline bool value_is_managed(Value value)
{
    switch (value.kind) {
    case VALUE_ARRAY: case VALUE_DICT: case VALUE_SIGNAL:
    case VALUE_RANDOM_GENERATOR: case VALUE_FILE: case VALUE_ARCHIVE:
    case VALUE_TIMER: case VALUE_IMAGE: case VALUE_CANVAS:
    case VALUE_CAMERA: case VALUE_FONT: case VALUE_PHYSICS_WORLD:
    case VALUE_PHYSICS_BODY: case VALUE_PHYSICS_JOINT: case VALUE_SOUND:
    case VALUE_ANIMATION: case VALUE_ANIMATOR: case VALUE_TWEEN:
    case VALUE_TILEMAP: case VALUE_TILE_COLLISION: case VALUE_TILE_WORLD:
    case VALUE_ROOM_STREAM: case VALUE_TILE_ROOM: case VALUE_PATH_GRID:
    case VALUE_PARTICLE_EMITTER: case VALUE_NET_HOST: case VALUE_SOCKET:
    case VALUE_HTTP_REQUEST: case VALUE_WEBSOCKET: case VALUE_CHECKED_BINARY:
    case VALUE_SPATIAL_INDEX: case VALUE_PRELOAD_BATCH:
        return true;
    default: return false;
    }
}

// Ordinary copies only adjust references for strings, closures and bound
// string methods. Managed objects keep their separate heap ownership.
void string_retain(String *string);
void string_release(String *string);
void closure_retain(Closure *closure);
void closure_release(Closure *closure);

static inline void value_retain(Value value)
{
    if (value.kind == VALUE_DYNAMIC_STRING) {
        string_retain(value.as.dynamic_string.storage);
    } else if (value.kind == VALUE_CLOSURE) {
        closure_retain(value.as.closure);
    } else if (value.kind == VALUE_STRING_METHOD && value.as.string_method.storage) {
        string_retain(value.as.string_method.storage);
    }
}

static inline void value_release(Value value)
{
    if (value.kind == VALUE_DYNAMIC_STRING) {
        string_release(value.as.dynamic_string.storage);
    } else if (value.kind == VALUE_CLOSURE) {
        closure_release(value.as.closure);
    } else if (value.kind == VALUE_STRING_METHOD && value.as.string_method.storage) {
        string_release(value.as.string_method.storage);
    }
}

const char *value_ninepatch(Ninepatch patch, Value *result);
Ninepatch ninepatch_geometry(NinepatchValue value);
Value value_integer(int64_t integer);
Value value_bool(bool boolean);
Value value_string(Text string);
bool value_scalar_default(Type type, Value *result);
Value value_function(uint32_t function);
Value value_scene_function(uint32_t function, uint64_t scene);
uint32_t value_script_function(Value value);
uint64_t value_script_scene(Value value);
Text value_string_text(Value value);
Text value_format(Value value, char buffer[VALUE_FORMAT_CAPACITY]);
bool integer_magnitude(Text text, uint64_t limit, uint64_t *number);
bool value_decimal(const char *text, Value *result);
Type value_type(Value value);
bool type_is_number(Type type);
bool type_is_conversion_target(Type type);
bool object_handle_equal(ObjectHandle left, ObjectHandle right);
bool value_equal(Value left, Value right);
uint32_t value_key_hash(Value value);
bool value_as_integer(Value value, int64_t *integer);
const char *value_coerce(Value value, Type type, Value *result);
const char *value_convert(Value value, Text target, Value *result);
const char *value_unary(TokenKind op, Value operand, Value *result);
// On success the caller owns the result, including any dynamic string.
const char *value_binary(TokenKind op, Value left, Value right, Value *result);
const char *value_binary_int(TokenKind op, Value left, Value right, Value *result);
const char *value_integer_divide(Value left, Value right, Value *result);
bool value_print(FILE *out, Value value);

#endif
