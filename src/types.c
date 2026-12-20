#include "types.h"
#include "value.h"

#include <stdlib.h>
#include <string.h>

static const char *const builtin_names[] = {
    [TYPE_INFER] = "inferred", [TYPE_ANY] = "any", [TYPE_NIL] = "nil",
    [TYPE_VOID] = "void", [TYPE_BOOL] = "bool", [TYPE_STRING] = "string",
    [TYPE_FN] = "fn", [TYPE_NUMBER] = "number", [TYPE_BYTE] = "byte",
    [TYPE_SHORT] = "short", [TYPE_INT] = "int", [TYPE_FLOAT] = "float",
    [TYPE_ARRAY] = "array", [TYPE_DICT] = "dict", [TYPE_SIGNAL] = "signal", [TYPE_ENUM] = "enum",
    [TYPE_VEC2] = "vec2", [TYPE_RECT] = "rect", [TYPE_COLOR] = "color",
    [TYPE_RANDOM_GENERATOR] = "random_generator",
    [TYPE_FILE] = "file", [TYPE_FILE_MODE] = "file_mode",
    [TYPE_ARCHIVE] = "archive",
    [TYPE_DATE] = "date",
    [TYPE_TIMER] = "timer", [TYPE_IMAGE] = "image", [TYPE_CANVAS] = "canvas", [TYPE_CAMERA] = "camera",
    [TYPE_FONT] = "font",
    [TYPE_PHYSICS_WORLD] = "physics_world", [TYPE_PHYSICS_BODY] = "physics_body",
    [TYPE_PHYSICS_BODY_KIND] = "physics_body_kind",
    [TYPE_PHYSICS_JOINT] = "physics_joint", [TYPE_PHYSICS_JOINT_KIND] = "physics_joint_kind",
    [TYPE_SOUND] = "sound", [TYPE_VOICE] = "voice", [TYPE_ANIMATION] = "animation", [TYPE_ANIMATOR] = "animator",
    [TYPE_TWEEN] = "tween",
    [TYPE_TILEMAP] = "tilemap",
    [TYPE_TILE_COLLISION] = "tile_collision",
    [TYPE_TILE_WORLD] = "tile_world",
    [TYPE_ROOM_STREAM] = "room_stream",
    [TYPE_TILE_ROOM] = "tile_room",
    [TYPE_PATH_GRID] = "path_grid",
    [TYPE_PARTICLE_EMITTER] = "particle_emitter",
    [TYPE_UI_NODE] = "ui_node",
    [TYPE_SCENE] = "scene_instance",
    [TYPE_NET_HOST] = "net_host", [TYPE_NET_PEER] = "net_peer",
    [TYPE_SOCKET] = "socket_handle",
    [TYPE_HTTP_REQUEST] = "http_request", [TYPE_WEBSOCKET] = "websocket",
    [TYPE_PLATFORM_ID] = "platform_id", [TYPE_ARCHITECTURE_ID] = "architecture_id",
    [TYPE_WINDOW_SCALE] = "window_scale", [TYPE_IMAGE_FORMAT] = "image_format",
    [TYPE_BLEND_MODE] = "blend_mode", [TYPE_MASK_MODE] = "mask_mode",
    [TYPE_FONT_ALIGN] = "font_align", [TYPE_FONT_DIRECTION] = "font_direction",
    [TYPE_AUDIO_FILTER] = "audio_filter", [TYPE_AUDIO_FINISH_REASON] = "audio_finish_reason",
    [TYPE_INPUT_DEVICE] = "input_device_type", [TYPE_CURSOR_SHAPE] = "cursor_shape", [TYPE_TOUCH_KIND] = "touch_kind",
    [TYPE_ANIMATION_DIRECTION] = "animation_direction", [TYPE_EASING_CURVE] = "easing_curve", [TYPE_TWEEN_STATE] = "tween_state",
    [TYPE_TILEMAP_PROJECTION] = "tilemap_projection", [TYPE_TILEMAP_FORMAT] = "tilemap_format",
    [TYPE_PATH_CORNERS] = "path_corners",
    [TYPE_PARTICLE_SHAPE] = "particle_shape", [TYPE_PARTICLE_PRIMITIVE] = "particle_primitive",
    [TYPE_PARTICLE_COLLISION_MODE] = "particle_collision_mode",
    [TYPE_UI_ALIGN] = "ui_align",
    [TYPE_UI_THEME] = "ui_theme", [TYPE_UI_CONTROL] = "ui_control",
    [TYPE_SCENE_TRANSITION] = "scene_transition_type", [TYPE_SCENE_DIRECTION] = "scene_direction",
    [TYPE_LOCALE_PLURAL_FORM] = "locale_plural_form",
    [TYPE_HTTP_METHOD] = "http_method", [TYPE_TCP_STATE] = "tcp_state", [TYPE_WS_STATE] = "ws_state",
    [TYPE_WS_MESSAGE_KIND] = "ws_message_kind", [TYPE_NET_STATE] = "net_state",
    [TYPE_FILE_ORIGIN] = "file_origin", [TYPE_FILE_KIND] = "file_kind",
    [TYPE_BINARY_ENDIAN] = "binary_endian",
    [TYPE_COMPRESSION_FORMAT] = "compression_format",
    [TYPE_NOISE_KIND] = "noise_kind",
    [TYPE_GAMEPAD_TYPE] = "gamepad_type",
    [TYPE_MONITOR_ORIENTATION] = "monitor_orientation",
    [TYPE_MONITOR_EVENT_KIND] = "monitor_event_kind",
    [TYPE_WINDOW_MODE] = "window_mode", [TYPE_WINDOW_EVENT_KIND] = "window_event_kind",
    [TYPE_WINDOW_FILTER] = "window_filter",
    [TYPE_TILEMAP_LAYER_KIND] = "tilemap_layer_kind",
    [TYPE_TILEMAP_ENTITY_KIND] = "tilemap_entity_kind",
    [TYPE_TILEMAP_NAVIGATION_BLOCK] = "tilemap_navigation_block",
    [TYPE_GRID_CONNECTIVITY] = "grid_connectivity",
    [TYPE_CHECKED_BINARY] = "checked_binary",
    [TYPE_SPATIAL_INDEX] = "spatial_index",
    [TYPE_PRELOAD_BATCH] = "preload_batch",
    [TYPE_NINEPATCH] = "ninepatch", [TYPE_PATCH_MODE] = "patch_mode", [TYPE_PATCH_FILL] = "patch_fill",
    [TYPE_UI_PART] = "ui_part", [TYPE_UI_PART_STATE] = "ui_part_state", [TYPE_UI_AXIS] = "ui_axis",
    [TYPE_UI_IMAGE_MODE] = "ui_image_mode",
    [TYPE_UI_BLUEPRINT] = "ui_blueprint", [TYPE_UI_REFS] = "ui_refs",
};

#define TYPE_ID_STRIDE UINT32_C(16777216)

const char *type_name(Type type)
{
    Type base = type_base(type);
    return base < TYPE_BUILTIN_COUNT ? builtin_names[base] : "unknown";
}

Type type_base(Type type)
{
    return type < TYPE_ID_STRIDE ? type : type / TYPE_ID_STRIDE;
}

Type types_offset(Type type, uint32_t offset)
{
    return type < TYPE_ID_STRIDE ? type : type + offset;
}

Type types_rebase(Type type, Type base)
{
    return base * TYPE_ID_STRIDE + type % TYPE_ID_STRIDE;
}

static const CompoundType *compound_type(const Types *types, Type type)
{
    if (!types || type < TYPE_ID_STRIDE) {
        return NULL;
    }
    uint32_t index = type % TYPE_ID_STRIDE;
    if (!index || index > types->count || types->data[index - 1].kind != type_base(type)) {
        return NULL;
    }
    return &types->data[index - 1];
}

bool types_known(const Types *types, Type type)
{
    return type < TYPE_BUILTIN_COUNT || compound_type(types, type) != NULL;
}

bool types_valid(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return type < TYPE_BUILTIN_COUNT || (compound && !compound->unresolved);
}

const char *types_name(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return compound ? compound->name : type_name(type);
}

Type types_key(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return compound ? (compound->shape ? TYPE_STRING : compound->key) :
                       type == TYPE_DICT ? TYPE_ANY : TYPE_INFER;
}

Type types_element(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return compound ? (compound->shape ? TYPE_ANY : compound->element) :
                      type == TYPE_ARRAY || type == TYPE_DICT ? TYPE_ANY :
                                                                         TYPE_INFER;
}

static Type intern_type(Types *types, Type kind, Type key, Type element)
{
    for (size_t i = 0; i < types->count; ++i) {
        CompoundType type = types->data[i];
        if (type.kind == kind && !type.shape && type.key == key && type.element == element) {
            return kind * TYPE_ID_STRIDE + (Type)i + 1;
        }
    }
    if (types->count >= TYPE_ID_STRIDE - 1) {
        return TYPE_INFER;
    }
    const char *element_name = types_name(types, element);
    const char *key_name = kind == TYPE_DICT ? types_name(types, key) : "";
    size_t length = strlen(element_name);
    size_t key_length = strlen(key_name);
    if (key_length > SIZE_MAX - sizeof "dict[, ]" || length > SIZE_MAX - key_length - sizeof "dict[, ]") {
        return TYPE_INFER;
    }
    size_t size = length + key_length + sizeof "dict[, ]";
    char *display = arena_alloc(&types->arena, size);
    if (!display) {
        return TYPE_INFER;
    }
    if (kind == TYPE_DICT) {
        snprintf(display, size, "dict[%s, %s]", key_name, element_name);
    } else {
        snprintf(display, size, "array[%s]", element_name);
    }
    Type index = kind * TYPE_ID_STRIDE + (Type)types->count + 1;
    CompoundType entry = {
        .name = display, .kind = kind, .key = key, .element = element,
        .unresolved = !types_valid(types, key) || !types_valid(types, element),
    };
    return VECTOR_PUSH(types, entry) ? index : TYPE_INFER;
}

Type types_array(Types *types, Type element)
{
    return intern_type(types, TYPE_ARRAY, TYPE_INFER, element);
}

Type types_dict(Types *types, Type key, Type element)
{
    return intern_type(types, TYPE_DICT, key, element);
}

static Type add_named(Types *types, Type kind, Text name, TypeReference reference)
{
    if (types->count >= TYPE_ID_STRIDE - 1 || name.length == SIZE_MAX) {
        return TYPE_INFER;
    }
    char *display = arena_alloc(&types->arena, name.length + 1);
    if (!display) {
        return TYPE_INFER;
    }
    memcpy(display, name.data, name.length);
    display[name.length] = '\0';
    CompoundType entry = {
        .name = display, .kind = kind, .reference = reference, .unresolved = kind == TYPE_REFERENCE,
    };
    Type index = kind * TYPE_ID_STRIDE + (Type)types->count + 1;
    return VECTOR_PUSH(types, entry) ? index : TYPE_INFER;
}

Type types_enum(Types *types, const struct Module *module, Text name, size_t count, EnumMember **members)
{
    if (count > SIZE_MAX / sizeof **members) {
        return TYPE_INFER;
    }
    *members = count ? arena_alloc(&types->arena, count * sizeof **members) : NULL;
    if (count && !*members) {
        return TYPE_INFER;
    }
    Type type = add_named(types, TYPE_ENUM, name, (TypeReference){0});
    if (type != TYPE_INFER) {
        types->data[types->count - 1].members = *members;
        types->data[types->count - 1].member_count = count;
        types->data[types->count - 1].module = module;
    }
    return type;
}

const EnumMember *types_enum_members(const Types *types, Type type, size_t *count)
{
    const CompoundType *compound = compound_type(types, type);
    *count = compound ? compound->member_count : 0;
    return compound ? compound->members : NULL;
}

Text types_enum_member_name(const Types *types, Type type, int64_t value)
{
    size_t count;
    const EnumMember *members = types_enum_members(types, type, &count);
    for (size_t i = 0; i < count; ++i) {
        if (members[i].value == value) {
            return members[i].name;
        }
    }
    return (Text){0};
}

Type types_record(Types *types, const struct Module *module, Text name, const RecordField *fields, size_t count)
{
    if (count > SIZE_MAX / sizeof *fields) {
        return TYPE_INFER;
    }
    RecordShape *shape = arena_alloc(&types->arena, sizeof *shape);
    RecordField *owned = count ? arena_alloc(&types->arena, count * sizeof *owned) : NULL;
    if (!shape || (count && !owned)) {
        return TYPE_INFER;
    }
    if (count) {
        memcpy(owned, fields, count * sizeof *owned);
    }
    *shape = (RecordShape){.fields = owned, .count = count};
    Type type = add_named(types, TYPE_DICT, name, (TypeReference){0});
    if (type != TYPE_INFER) {
        types->data[types->count - 1].shape = shape;
        types->data[types->count - 1].module = module;
    }
    return type;
}

const struct Module *types_nominal_module(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return compound ? compound->module : NULL;
}

Type types_find_nominal(const Types *types, const struct Module *module, Text name)
{
    for (size_t i = 0; i < types->count; ++i) {
        const CompoundType *type = &types->data[i];
        if (type->module == module && text_equal(text_from_cstr(type->name), name)) {
            return type->kind * TYPE_ID_STRIDE + (Type)i + 1;
        }
    }
    return TYPE_INFER;
}

RecordShape *types_shape(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return compound ? compound->shape : NULL;
}

static size_t scalar_storage(Type type)
{
    switch (type_base(type)) {
    case TYPE_NIL: return 0;
    case TYPE_BYTE: case TYPE_BOOL: return 1;
    case TYPE_SHORT: return sizeof(uint16_t);
    case TYPE_INT: case TYPE_ENUM: return sizeof(int64_t);
    case TYPE_FLOAT: return sizeof(double);
    case TYPE_NUMBER: return 1 + sizeof(int64_t);
    case TYPE_VEC2: return sizeof(Vec2);
    case TYPE_RECT: return sizeof(Rect);
    case TYPE_COLOR: return sizeof(uint32_t);
    default: return SIZE_MAX;
    }
}

void types_finalize_records(Types *types, size_t first)
{
    for (size_t i = first; i < types->count; ++i) {
        RecordShape *shape = types->data[i].shape;
        if (!shape) {
            continue;
        }
        size_t stride = 0;
        for (size_t j = 0; j < shape->count; ++j) {
            RecordField *field = &shape->fields[j];
            size_t width = scalar_storage(field->type);
            if (width == SIZE_MAX || width > SIZE_MAX - stride) {
                stride = SIZE_MAX;
                break;
            }
            field->offset = stride;
            stride += width;
        }
        shape->stride = stride == SIZE_MAX ? 0 : stride ? stride : 1;
    }
}

int record_method_name_order(Text left, Text right)
{
    size_t common = left.length < right.length ? left.length : right.length;
    int order = common ? memcmp(left.data, right.data, common) : 0;
    return order ? order : (left.length > right.length) - (left.length < right.length);
}

const RecordMethod *record_method(const RecordShape *shape, Text name)
{
    size_t low = 0, high = shape->method_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        const RecordMethod *method = &shape->methods[middle];
        int order = record_method_name_order(name, method->name);
        if (!order) return method;
        if (order > 0) low = middle + 1;
        else high = middle;
    }
    return NULL;
}

Type types_reference(Types *types, TypeReference reference)
{
    return add_named(types, TYPE_REFERENCE, reference.name, reference);
}

const TypeReference *types_get_reference(const Types *types, Type type)
{
    const CompoundType *compound = compound_type(types, type);
    return compound && compound->kind == TYPE_REFERENCE ? &compound->reference : NULL;
}

bool types_clone(Types *destination, const Types *source)
{
    if (!source->count) {
        return true;
    }
    if (!reserve(&destination->data, &destination->capacity, source->count,
                 sizeof *destination->data)) {
        return false;
    }
    memcpy(destination->data, source->data, source->count * sizeof *destination->data);
    destination->count = source->count;
    return true;
}

void types_destroy(Types *types)
{
    free(types->data);
    arena_destroy(&types->arena);
    *types = (Types){0};
}
