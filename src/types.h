#ifndef BLIT_TYPES_H
#define BLIT_TYPES_H

#include "source.h"

typedef uint32_t Type;
struct Module;
struct ParameterInfo;

typedef struct {
    Text name;
    Type type;
    Type call_result;
    const struct ParameterInfo *parameters;
    uint32_t parameter_count;
    uint32_t minimum_arguments;
} NativeMember;

enum {
    TYPE_INFER, TYPE_ANY, TYPE_NIL, TYPE_VOID, TYPE_BOOL, TYPE_STRING, TYPE_FN,
    TYPE_NUMBER, TYPE_BYTE, TYPE_SHORT, TYPE_INT, TYPE_FLOAT, TYPE_ARRAY, TYPE_DICT,
    TYPE_VEC2, TYPE_RECT, TYPE_COLOR, TYPE_SIGNAL, TYPE_RANDOM_GENERATOR, TYPE_FILE, TYPE_FILE_MODE, TYPE_ARCHIVE,
    TYPE_DATE, TYPE_TIMER, TYPE_PLATFORM_ID, TYPE_ARCHITECTURE_ID, TYPE_ENUM, TYPE_IMAGE, TYPE_CANVAS, TYPE_CAMERA,
    TYPE_FONT, TYPE_PHYSICS_WORLD, TYPE_PHYSICS_BODY, TYPE_PHYSICS_BODY_KIND,
    TYPE_PHYSICS_JOINT, TYPE_PHYSICS_JOINT_KIND,
    TYPE_SOUND, TYPE_VOICE, TYPE_ANIMATION, TYPE_ANIMATOR, TYPE_TWEEN, TYPE_TILEMAP, TYPE_PATH_GRID, TYPE_PARTICLE_EMITTER,
    TYPE_UI_NODE, TYPE_SCENE, TYPE_NET_HOST, TYPE_NET_PEER, TYPE_SOCKET, TYPE_HTTP_REQUEST, TYPE_WEBSOCKET,
    TYPE_WINDOW_SCALE, TYPE_IMAGE_FORMAT, TYPE_BLEND_MODE, TYPE_MASK_MODE, TYPE_FONT_ALIGN, TYPE_FONT_DIRECTION,
    TYPE_AUDIO_FILTER, TYPE_AUDIO_FINISH_REASON,
    TYPE_INPUT_DEVICE, TYPE_CURSOR_SHAPE, TYPE_TOUCH_KIND,
    TYPE_ANIMATION_DIRECTION, TYPE_EASING_CURVE, TYPE_TWEEN_STATE,
    TYPE_TILEMAP_PROJECTION, TYPE_TILEMAP_FORMAT, TYPE_PATH_CORNERS,
    TYPE_PARTICLE_SHAPE, TYPE_PARTICLE_PRIMITIVE, TYPE_PARTICLE_COLLISION_MODE,
    TYPE_UI_ALIGN,
    TYPE_SCENE_TRANSITION, TYPE_SCENE_DIRECTION,
    TYPE_LOCALE_PLURAL_FORM,
    TYPE_HTTP_METHOD, TYPE_TCP_STATE, TYPE_WS_STATE, TYPE_WS_MESSAGE_KIND, TYPE_NET_STATE,
    TYPE_FILE_ORIGIN, TYPE_FILE_KIND,
    TYPE_BINARY_ENDIAN,
    TYPE_COMPRESSION_FORMAT, TYPE_NOISE_KIND, TYPE_GAMEPAD_TYPE, TYPE_MONITOR_ORIENTATION, TYPE_MONITOR_EVENT_KIND,
    TYPE_WINDOW_MODE, TYPE_WINDOW_EVENT_KIND, TYPE_WINDOW_FILTER, TYPE_TILEMAP_LAYER_KIND, TYPE_TILEMAP_ENTITY_KIND,
    TYPE_TILE_COLLISION, TYPE_TILEMAP_NAVIGATION_BLOCK, TYPE_TILE_WORLD, TYPE_ROOM_STREAM, TYPE_TILE_ROOM,
    TYPE_UI_THEME, TYPE_UI_CONTROL, TYPE_GRID_CONNECTIVITY, TYPE_CHECKED_BINARY, TYPE_SPATIAL_INDEX, TYPE_PRELOAD_BATCH,
    TYPE_NINEPATCH, TYPE_PATCH_MODE, TYPE_PATCH_FILL,
    TYPE_UI_PART, TYPE_UI_PART_STATE, TYPE_UI_AXIS, TYPE_UI_IMAGE_MODE,
    TYPE_UI_BLUEPRINT, TYPE_UI_REFS,
    TYPE_BUILTIN_COUNT, TYPE_REFERENCE = TYPE_BUILTIN_COUNT,
};

typedef struct {
    Text qualifier;
    Text name;
    Span span;
} TypeReference;

typedef struct {
    Text name;
    Type type;
    size_t offset;
} RecordField;

typedef struct {
    Text name;
    uint32_t function;
    bool exported;
} RecordMethod;

typedef struct {
    RecordField *fields;
    size_t count;
    size_t stride;
    RecordMethod *methods;
    size_t method_count;
    uint32_t enter_callback; // Function index plus one, or zero.
    uint32_t exit_callback;
} RecordShape;

typedef struct {
    Text name;
    Span span;
    int64_t value;
} EnumMember;

typedef struct {
    const char *name;
    Type kind;
    Type key;
    Type element;
    TypeReference reference;
    RecordShape *shape;
    EnumMember *members;
    size_t member_count;
    const struct Module *module;
    bool unresolved;
} CompoundType;

typedef struct {
    Arena arena;
    CompoundType *data;
    size_t count;
    size_t capacity;
} Types;

const char *type_name(Type type);
const char *types_name(const Types *types, Type type);
Type type_base(Type type);
Type types_offset(Type type, uint32_t offset);
Type types_rebase(Type type, Type base);
bool types_known(const Types *types, Type type);
bool types_valid(const Types *types, Type type);
Type types_key(const Types *types, Type type);
Type types_element(const Types *types, Type type);
Type types_array(Types *types, Type element);
Type types_dict(Types *types, Type key, Type element);
Type types_enum(Types *types, const struct Module *module, Text name, size_t count, EnumMember **members);
const EnumMember *types_enum_members(const Types *types, Type type, size_t *count);
Text types_enum_member_name(const Types *types, Type type, int64_t value);
Type types_record(Types *types, const struct Module *module, Text name, const RecordField *fields, size_t count);
const struct Module *types_nominal_module(const Types *types, Type type);
Type types_find_nominal(const Types *types, const struct Module *module, Text name);
RecordShape *types_shape(const Types *types, Type type);
int record_method_name_order(Text left, Text right);
const RecordMethod *record_method(const RecordShape *shape, Text name);
void types_finalize_records(Types *types, size_t first);
Type types_reference(Types *types, TypeReference reference);
const TypeReference *types_get_reference(const Types *types, Type type);
bool types_clone(Types *destination, const Types *source);
void types_destroy(Types *types);

#endif
