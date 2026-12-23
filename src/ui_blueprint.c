#include "ui_blueprint.h"
#include "animation.h"
#include "archive.h"
#include "binary.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum {
    BLUEPRINT_HEADER = 20, BLUEPRINT_STRING_BYTES = 65536, BLUEPRINT_REF_BYTES = 128,
};

static const uint8_t blueprint_magic[] = {'B', 'L', 'I', 'T', 'U', 'I', 0, 0};

typedef enum { BLUEPRINT_AUTHORING, BLUEPRINT_RUNTIME, BLUEPRINT_RESOURCES } BlueprintRead;

typedef struct {
    const uint8_t *input;
    BlueprintRead read;
    uint32_t version;
    size_t position, end, allocated, prepared_text_bytes;
    FileBytes output;
    UiBlueprint definition;
    const char *error;
} BlueprintCodec;

static bool invalid(BlueprintCodec *codec, const char *message)
{
    if (!codec->error) codec->error = message;
    return false;
}

static bool append(BlueprintCodec *codec, const void *data, size_t size)
{
    FileBytes *file = &codec->output;
    if (size > UI_BLUEPRINT_SIZE_LIMIT - file->count) return invalid(codec, "UI blueprint exceeds its file size limit");
    if (!size) return true;
    if (!reserve(&file->data, &file->capacity, file->count + size, 1))
        return invalid(codec, "out of memory encoding UI blueprint");
    memcpy(file->data + file->count, data, size);
    file->count += size;
    return true;
}

static const uint8_t *consume(BlueprintCodec *codec, size_t size)
{
    if (size > codec->end - codec->position) {
        invalid(codec, "truncated UI blueprint section");
        return NULL;
    }
    const uint8_t *bytes = codec->input + codec->position;
    codec->position += size;
    return bytes;
}

static bool index_word(BlueprintCodec *codec, uint32_t *value)
{
    if (codec->input) {
        if (!binary_load_var_u32(codec->input, codec->end, &codec->position, value))
            return invalid(codec, "invalid UI blueprint index");
        return true;
    }
    uint8_t bytes[5];
    size_t size = binary_store_var_u32(bytes, *value);
    return append(codec, bytes, size);
}

static bool fixed_word(BlueprintCodec *codec, unsigned width, uint64_t *value)
{
    if (codec->input) {
        const uint8_t *bytes = consume(codec, width);
        if (!bytes) return false;
        *value = binary_load_word(bytes, width, true);
        return true;
    }
    uint8_t bytes[8];
    binary_store_word(bytes, width, true, *value);
    return append(codec, bytes, width);
}

static bool byte_word(BlueprintCodec *codec, uint8_t *value)
{
    uint64_t word = *value;
    if (!fixed_word(codec, 1, &word)) return false;
    *value = (uint8_t)word;
    return true;
}

static bool signed_word(BlueprintCodec *codec, unsigned width, int64_t *value)
{
    uint64_t bits = (uint64_t)*value;
    if (!fixed_word(codec, width, &bits)) return false;
    if (codec->input) *value = binary_signed_word(bits, width);
    return true;
}

static bool real_word(BlueprintCodec *codec, double *value)
{
    uint64_t bits;
    memcpy(&bits, value, sizeof bits);
    if (!fixed_word(codec, 8, &bits)) return false;
    if (codec->input) memcpy(value, &bits, sizeof bits);
    return isfinite(*value) || invalid(codec, "UI blueprint coordinates and numbers must be finite");
}

static bool rect_words(BlueprintCodec *codec, Rect *rect)
{
    return real_word(codec, &rect->x) && real_word(codec, &rect->y) &&
           real_word(codec, &rect->width) && real_word(codec, &rect->height);
}

static void *decode_storage(BlueprintCodec *codec, size_t size)
{
    if (size > UI_BLUEPRINT_STORAGE_LIMIT - codec->allocated) {
        invalid(codec, "UI blueprint exceeds its decoded storage limit");
        return NULL;
    }
    void *storage = arena_alloc(&codec->definition.storage, size);
    if (!storage) invalid(codec, "out of memory reading UI blueprint");
    else codec->allocated += size;
    return storage;
}

static bool section_count(BlueprintCodec *codec, uint32_t *count, uint32_t limit, size_t record_minimum)
{
    if (!index_word(codec, count)) return false;
    if (*count > limit || (codec->input && *count > (codec->end - codec->position) / record_minimum))
        return invalid(codec, "UI blueprint section count is out of bounds");
    return true;
}

static int compare_text(Text first, Text second)
{
    size_t count = first.length < second.length ? first.length : second.length;
    int order = count ? memcmp(first.data, second.data, count) : 0;
    return order ? order : (first.length > second.length) - (first.length < second.length);
}

static bool valid_text(Text text)
{
    if (text.length && !text.data) return false;
    for (size_t i = 0; i < text.length;) {
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width || text.data[i] == '\0') return false;
        i += width;
    }
    return true;
}

static bool codec_text(BlueprintCodec *codec, Text *text)
{
    if (text->length > BLUEPRINT_STRING_BYTES) return invalid(codec, "UI blueprint string exceeds 65536 bytes");
    uint32_t length = (uint32_t)text->length;
    if (!section_count(codec, &length, BLUEPRINT_STRING_BYTES, 1)) return false;
    if (codec->input) {
        const uint8_t *bytes = consume(codec, length);
        char *storage = bytes ? decode_storage(codec, (size_t)length + 1) : NULL;
        if (!storage) return false;
        memcpy(storage, bytes, length);
        *text = (Text){storage, length};
    }
    return (valid_text(*text) || invalid(codec, "UI blueprint string must contain valid UTF-8 without NUL bytes")) &&
           (codec->input || append(codec, text->data, text->length));
}

static bool codec_strings(BlueprintCodec *codec)
{
    UiBlueprint *def = &codec->definition;
    if (!section_count(codec, &def->string_count, UI_BLUEPRINT_STRING_LIMIT, 1)) return false;
    if (codec->input && def->string_count) def->strings = decode_storage(codec, def->string_count * sizeof *def->strings);
    if (def->string_count && !def->strings) return invalid(codec, "UI blueprint has no string records");
    for (uint32_t i = 0; i < def->string_count; ++i) {
        Text text = codec->input ? (Text){0} : def->strings[i];
        if (!codec_text(codec, &text)) return false;
        if (i && compare_text(def->strings[i - 1], text) >= 0)
            return invalid(codec, "UI blueprint strings must be unique and sorted");
        if (codec->input) def->strings[i] = text;
    }
    return true;
}

static bool text_index(BlueprintCodec *codec, uint32_t *index)
{
    return index_word(codec, index) &&
           (*index < codec->definition.string_count || invalid(codec, "UI blueprint string index is out of bounds"));
}

static bool asset_path(BlueprintCodec *codec, uint32_t *index, const char *suffix)
{
    if (!text_index(codec, index)) return false;
    Text path = codec->definition.strings[*index];
    if (!archive_path_valid(path)) return invalid(codec, "UI blueprint resource path must be project relative");
    if (suffix) {
        size_t length = strlen(suffix);
        if (path.length <= length || memcmp(path.data + path.length - length, suffix, length) != 0)
            return invalid(codec, "UI blueprint resource has the wrong asset extension");
    }
    return true;
}

static bool codec_resource(BlueprintCodec *codec, UiBlueprintResource *res)
{
    uint8_t kind = (uint8_t)res->kind;
    unsigned limit = codec->version >= 3 ? UI_BLUEPRINT_DEFINITIONS : UI_BLUEPRINT_THEME;
    if ((unsigned)res->kind > limit || !byte_word(codec, &kind) || kind > limit)
        return invalid(codec, "invalid UI blueprint resource type");
    res->kind = (UiBlueprintResourceKind)kind;
    if (!asset_path(codec, &res->path, kind == UI_BLUEPRINT_THEME ? ".uitheme" : kind == UI_BLUEPRINT_DEFINITIONS ? ".blitdefs" : NULL)) return false;
    uint8_t region = res->has_region;
    if (!byte_word(codec, &region) || region > 1) return invalid(codec, "invalid UI blueprint resource flags");
    res->has_region = region != 0;
    if (!res->has_region) return true;
    if (kind != UI_BLUEPRINT_IMAGE || !rect_words(codec, &res->region) ||
        res->region.x < 0 || res->region.y < 0 || res->region.width <= 0 || res->region.height <= 0)
        return invalid(codec, "invalid UI blueprint image region");
    return true;
}

static bool resource_index(BlueprintCodec *codec, uint32_t *index, UiBlueprintResourceKind kind)
{
    UiBlueprint *def = &codec->definition;
    return index_word(codec, index) &&
           ((*index < def->resource_count && def->resources[*index].kind == kind) ||
            invalid(codec, "UI blueprint resource index has the wrong type or is out of bounds"));
}

static bool patch_rect(BlueprintCodec *codec, uint16_t rect[4])
{
    for (unsigned i = 0; i < 4; ++i) {
        uint64_t value = rect[i];
        if (!fixed_word(codec, 2, &value)) return false;
        rect[i] = (uint16_t)value;
    }
    return true;
}

static bool codec_patch(BlueprintCodec *codec, UiBlueprintPatch *patch)
{
    NinepatchValue *value = &patch->patch;
    if (!resource_index(codec, &patch->image, UI_BLUEPRINT_IMAGE) ||
        !patch_rect(codec, value->source) || !patch_rect(codec, value->borders) ||
        !byte_word(codec, &value->mode) || !byte_word(codec, &value->edges) || !byte_word(codec, &value->center)) return false;
    Value canonical;
    const char *error = value_ninepatch(ninepatch_geometry(*value), &canonical);
    return !error || invalid(codec, error);
}

static void *codec_table(BlueprintCodec *codec, void *records, uint32_t *count, uint32_t limit,
                         size_t record_size, size_t wire_minimum)
{
    if (!section_count(codec, count, limit, wire_minimum)) return NULL;
    if (codec->input && *count) records = decode_storage(codec, *count * record_size);
    if (*count && !records) invalid(codec, "UI blueprint has a missing record table");
    return records;
}

static bool validate_item_branches(BlueprintCodec *codec, const UiBlueprintItem *items, uint32_t count)
{
    enum { UNVISITED, ACTIVE, DONE };
    uint8_t *state = calloc(count, 1);
    if (!state) return invalid(codec, "out of memory checking blueprint item branches");
    bool valid = true;
    for (uint32_t i = 0; i < count && valid; ++i) {
        uint32_t node = i;
        while (node != UI_BLUEPRINT_NONE && state[node] == UNVISITED) {
            state[node] = ACTIVE;
            node = items[node].parent;
        }
        valid = node == UI_BLUEPRINT_NONE || state[node] == DONE;
        node = i;
        while (node != UI_BLUEPRINT_NONE && state[node] == ACTIVE) {
            state[node] = DONE;
            node = items[node].parent;
        }
    }
    free(state);
    return valid || invalid(codec, "UI blueprint item hierarchy contains a parent cycle");
}

static bool codec_items(BlueprintCodec *codec, UiKind kind, UiBlueprintProperty *property)
{
    uint32_t count = property->as.list.count;
    UiBlueprintItem *items = codec_table(codec, codec->input ? NULL : property->as.list.items, &count,
                                         UI_ITEM_LIMIT, sizeof *items, 11);
    if (codec->error) return false;
    bool forward_parent = false;
    for (uint32_t i = 0; i < count; ++i) {
        UiBlueprintItem item = items[i];
        uint8_t flags = (uint8_t)(item.disabled | (item.expanded << 1));
        uint32_t parent = item.parent == UI_BLUEPRINT_NONE ? 0 : item.parent + 1;
        if (!signed_word(codec, 8, &item.id) || !text_index(codec, &item.text) ||
            !index_word(codec, &parent) || !byte_word(codec, &flags)) return false;
        if (item.id < 0 || codec->definition.strings[item.text].length > UI_ITEM_CAPTION_BYTES)
            return invalid(codec, "UI blueprint items need nonnegative IDs and captions up to 4096 bytes");
        if (flags > 3 || parent > count || parent == i + 1 || (codec->version == 1 && parent > i) ||
            (kind != UI_TREEVIEW && (parent || (flags & 2))))
            return invalid(codec, "invalid UI blueprint item parent or state");
        forward_parent |= parent > i;
        if (codec->input) {
            items[i] = (UiBlueprintItem){item.id, item.text, parent ? parent - 1 : UI_BLUEPRINT_NONE,
                                        (flags & 1) != 0, (flags & 2) != 0};
        }
    }
    if (codec->input) {
        property->as.list.count = count;
        property->as.list.items = items;
    }
    return !forward_parent || validate_item_branches(codec, items, count);
}

static bool codec_choices(BlueprintCodec *codec, UiBlueprintProperty *property)
{
    const UiPropertySpec *spec = &ui_property_specs[property->id];
    uint32_t count = property->as.list.count;
    uint32_t *choices = codec_table(codec, codec->input ? NULL : property->as.list.choices, &count,
                                    (uint32_t)spec->maximum, sizeof *choices, 1);
    if (codec->error) return false;
    if (count < spec->minimum) return invalid(codec, "UI blueprint choices are empty");
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t index = choices[i];
        if (!text_index(codec, &index)) return false;
        if (codec->definition.strings[index].length > UI_CHOICE_CAPTION_BYTES)
            return invalid(codec, "UI choice captions are limited to 4096 bytes");
        if (codec->input) choices[i] = index;
    }
    if (codec->input) {
        property->as.list.count = count;
        property->as.list.choices = choices;
    }
    return true;
}

static bool codec_text_runs(BlueprintCodec *codec, UiBlueprintProperty *property)
{
    uint32_t count = property->as.list.count;
    UiBlueprintTextRun *runs = codec_table(codec, codec->input ? NULL : property->as.list.runs, &count,
                                          UI_TEXT_RUN_LIMIT, sizeof *runs, 2);
    if (codec->error) return false;
    size_t bytes = 0;
    size_t limit = (size_t)ui_property_specs[UI_PROP_TEXT].maximum;
    for (uint32_t i = 0; i < count; ++i) {
        UiBlueprintTextRun run = runs[i];
        uint8_t colored = run.colored;
        uint64_t color = run.color;
        if (!text_index(codec, &run.text) || !byte_word(codec, &colored)) return false;
        if (colored > 1) return invalid(codec, "invalid UI blueprint text run color flag");
        if (colored && !fixed_word(codec, 4, &color)) return false;
        size_t length = codec->definition.strings[run.text].length;
        if (length > limit - bytes) return invalid(codec, "UI blueprint label text exceeds 65536 bytes");
        bytes += length;
        if (codec->input) runs[i] = (UiBlueprintTextRun){run.text, (uint32_t)color, colored != 0};
    }
    // A small file can refer to the same long string many times.
    size_t expanded = bytes + (size_t)count * sizeof(TextColorRun);
    if (expanded > UI_BLUEPRINT_STORAGE_LIMIT - codec->prepared_text_bytes)
        return invalid(codec, "UI blueprint exceeds its prepared text storage limit");
    codec->prepared_text_bytes += expanded;
    if (codec->input) {
        property->as.list.count = count;
        property->as.list.runs = runs;
    }
    return true;
}

static bool codec_animations(BlueprintCodec *codec, UiBlueprintProperty *property)
{
    uint32_t count = property->as.list.count;
    UiBlueprintAnimation *clips = codec_table(codec, codec->input ? NULL : property->as.list.animations, &count,
                                                ANIMATION_CLIP_LIMIT, sizeof *clips, 11);
    if (codec->error) return false;
    if (!count) return invalid(codec, "AnimatedImage requires at least one named animation");
    for (uint32_t i = 0; i < count; ++i) {
        UiBlueprintAnimation clip = clips[i];
        uint8_t loop = clip.loop ? 1 : 0;
        if (!text_index(codec, &clip.name) || !real_word(codec, &clip.fps) || !byte_word(codec, &loop)) return false;
        Text name = codec->definition.strings[clip.name];
        uint64_t duration;
        if (!name.length || name.length > 128 || memchr(name.data, '\0', name.length) || loop > 1 ||
            !(clip.fps > 0) || !game_clock_duration(1 / clip.fps, &duration) || !duration ||
            duration >= UINT64_C(3600000000000))
            return invalid(codec, "invalid AnimatedImage animation name, FPS or loop setting");
        for (uint32_t j = 0; j < i; ++j)
            if (clips[j].name == clip.name) return invalid(codec, "AnimatedImage animation names must be unique");
        clip.loop = loop != 0;
        clip.frames = codec_table(codec, codec->input ? NULL : clip.frames, &clip.count,
                                  ANIMATION_FRAME_LIMIT, sizeof *clip.frames, 10);
        if (codec->error) return false;
        for (uint32_t j = 0; j < clip.count; ++j) {
            UiBlueprintAnimationFrame frame = clip.frames[j];
            uint32_t slice = frame.slice == UI_BLUEPRINT_NONE ? 0 : frame.slice + 1;
            if (!resource_index(codec, &frame.image, UI_BLUEPRINT_IMAGE) || !index_word(codec, &slice) ||
                !real_word(codec, &frame.duration)) return false;
            if (slice > codec->definition.string_count || (slice && codec->definition.strings[slice - 1].length > 128) ||
                (frame.duration != 0 && (!game_clock_duration(frame.duration, &duration) || !duration ||
                                        duration >= UINT64_C(3600000000000))))
                return invalid(codec, "invalid AnimatedImage frame slice or duration");
            frame.slice = slice ? slice - 1 : UI_BLUEPRINT_NONE;
            if (codec->input) clip.frames[j] = frame;
        }
        if (codec->input) clips[i] = clip;
    }
    if (codec->input) {
        property->as.list.count = count;
        property->as.list.animations = clips;
    }
    return true;
}

static bool scalar_bounds(BlueprintCodec *codec, UiPropertyId id, double value)
{
    const UiPropertySpec *spec = &ui_property_specs[id];
    return spec->domain == UI_DOMAIN_NONE || ui_property_number_valid(id, value) ||
           invalid(codec, "UI blueprint property value is out of range");
}

static bool codec_scalar(BlueprintCodec *codec, UiKind kind, UiBlueprintProperty *property)
{
    UiPropertyId id = property->id;
    Type type = ui_property_specs[id].type;
    Value value = {0};
    if (!codec->input && value_coerce(property->as.value, type, &value))
        return invalid(codec, "UI blueprint property has the wrong value type");
    switch (type) {
    case TYPE_BOOL: {
        uint8_t bit = codec->input ? 0 : value.as.boolean;
        if (!byte_word(codec, &bit) || bit > 1) return invalid(codec, "invalid UI blueprint boolean");
        value = value_bool(bit != 0);
        break;
    }
    case TYPE_INT: {
        int64_t integer = codec->input ? 0 : value.as.integer;
        if (!codec->input && (integer < INT32_MIN || integer > INT32_MAX))
            return invalid(codec, "UI blueprint integer exceeds its storage width");
        if (!signed_word(codec, 4, &integer) || !scalar_bounds(codec, id, (double)integer)) return false;
        value = (Value){.kind = VALUE_INT, .as.integer = integer};
        break;
    }
    case TYPE_COLOR: {
        uint64_t color = codec->input ? 0 : value.as.color;
        if (!fixed_word(codec, 4, &color)) return false;
        value = (Value){.kind = VALUE_COLOR, .as.color = (uint32_t)color};
        break;
    }
    case TYPE_FLOAT:
        value.kind = VALUE_FLOAT;
        if (!real_word(codec, &value.as.decimal) || !scalar_bounds(codec, id, value.as.decimal)) return false;
        break;
    case TYPE_VEC2: {
        value.kind = VALUE_VEC2;
        Vec2 *pair = &value.as.vec2;
        if (!real_word(codec, &pair->x) || !real_word(codec, &pair->y)) return false;
        if (id == UI_PROP_ITEM_SIZE) {
            double lower = ui_property_component_minimum(kind, id).x;
            if (pair->x < lower || pair->x > ui_property_specs[id].maximum)
                return invalid(codec, "UI blueprint item width is out of range");
        } else if (!scalar_bounds(codec, id, pair->x)) return false;
        if (!scalar_bounds(codec, id, pair->y)) return false;
        break;
    }
    case TYPE_RECT: {
        value.kind = VALUE_RECT;
        Rect *rect = &value.as.rect;
        if (!rect_words(codec, rect) || !scalar_bounds(codec, id, rect->x) || !scalar_bounds(codec, id, rect->y) ||
            !scalar_bounds(codec, id, rect->width) || !scalar_bounds(codec, id, rect->height)) return false;
        break;
    }
    default: {
        size_t choices = ui_property_enum_count(id);
        int64_t code = codec->input ? 0 : value.as.enumeration.integer;
        if (!choices || code < 0 || (uint64_t)code >= choices) return invalid(codec, "invalid UI blueprint enum property");
        uint32_t ordinal = (uint32_t)code;
        if (!index_word(codec, &ordinal) || ordinal >= choices) return invalid(codec, "invalid UI blueprint enum ordinal");
        value = (Value){.kind = VALUE_ENUM, .as.enumeration = {type, ordinal}};
        break;
    }
    }
    if (codec->input) property->as.value = value;
    return true;
}

static bool codec_property(BlueprintCodec *codec, UiKind kind, UiBlueprintProperty *property)
{
    uint32_t id = property->id;
    if (!index_word(codec, &id)) return false;
    if (id >= UI_PROPERTY_COUNT || !ui_property_applies(kind, (UiPropertyId)id))
        return invalid(codec, "UI blueprint property does not apply to its control");
    property->id = (UiPropertyId)id;
    const UiPropertySpec *spec = &ui_property_specs[id];
    if (spec->runtime_only) return invalid(codec, "UI blueprint property requires a live runtime value");
    switch (spec->type) {
    case TYPE_STRING:
        if (!text_index(codec, &property->as.index)) return false;
        return spec->domain != UI_DOMAIN_BYTES || codec->definition.strings[property->as.index].length <= spec->maximum ||
               invalid(codec, "UI blueprint property string is too long");
    case TYPE_IMAGE: return resource_index(codec, &property->as.index, UI_BLUEPRINT_IMAGE);
    case TYPE_FONT: return resource_index(codec, &property->as.index, UI_BLUEPRINT_FONT);
    case TYPE_UI_THEME: return resource_index(codec, &property->as.index, UI_BLUEPRINT_THEME);
    case TYPE_NINEPATCH:
        return index_word(codec, &property->as.index) &&
               (property->as.index < codec->definition.patch_count || invalid(codec, "UI blueprint patch index is out of bounds"));
    case TYPE_ARRAY:
        if (id == UI_PROP_ITEMS) return codec_items(codec, kind, property);
        if (id == UI_PROP_TEXT_RUNS && codec->version >= 2) return codec_text_runs(codec, property);
        if (id == UI_PROP_CHOICES) return codec_choices(codec, property);
        if (id == UI_PROP_ANIMATIONS && codec->version >= 4) return codec_animations(codec, property);
        return invalid(codec, "unsupported UI blueprint list property");
    default: return codec_scalar(codec, kind, property);
    }
}

static bool codec_node(BlueprintCodec *codec, UiBlueprintNode *node)
{
    uint32_t kind = node->kind;
    uint8_t relation = (uint8_t)node->relation;
    if ((unsigned)node->relation > UI_BLUEPRINT_ITEM_TEMPLATE ||
        !index_word(codec, &kind) || !byte_word(codec, &relation) ||
        kind >= UI_CONTROL_COUNT || kind == UI_ALL || (kind == UI_ANIMATEDIMAGE && codec->version < 4) ||
        relation > UI_BLUEPRINT_ITEM_TEMPLATE)
        return invalid(codec, "invalid UI blueprint control or relationship");
    node->kind = (UiKind)kind;
    node->relation = (UiBlueprintRelation)relation;
    uint32_t parent = node->parent == UI_BLUEPRINT_NONE ? 0 : node->parent + 1;
    if (!index_word(codec, &parent) || !index_word(codec, &node->property_count) ||
        node->property_count > UI_PROPERTY_COUNT) return invalid(codec, "invalid UI blueprint node record");
    node->parent = parent ? parent - 1 : UI_BLUEPRINT_NONE;
    return true;
}

static bool validate_parent(BlueprintCodec *codec, uint32_t index,
                            UiBlueprintTopology *topology, uint32_t *ancestors, size_t *depth)
{
    UiBlueprintNode *nodes = codec->definition.nodes;
    const UiBlueprintNode *node = &nodes[index];
    if (!index) {
        if (node->parent != UI_BLUEPRINT_NONE || node->relation != UI_BLUEPRINT_CHILD)
            return invalid(codec, "UI blueprint must start with its root control");
    } else {
        while (*depth && ancestors[*depth - 1] != node->parent) topology[ancestors[--*depth]].end = index;
        if (!*depth || *depth == UI_DEPTH_LIMIT)
            return invalid(codec, "UI blueprint hierarchy must be in depth-first order and within the UI depth limit");
        const UiBlueprintNode *parent = &nodes[node->parent];
        UiBlueprintTopology *owner = &topology[node->parent];
        switch (node->relation) {
        case UI_BLUEPRINT_CHILD:
            if (owner->children >= ui_child_policy_limit(ui_control_specs[parent->kind].children) ||
                (codec->read == BLUEPRINT_AUTHORING && !ui_controls_accept_child(parent->kind, node->kind, true)))
                return invalid(codec, "UI blueprint parent cannot contain this child");
            ++owner->children;
            break;
        case UI_BLUEPRINT_TOOLTIP:
            if (owner->tooltip || node->kind != UI_TOOLTIP || owner->template_root)
                return invalid(codec, "invalid UI blueprint tooltip attachment");
            owner->tooltip = true;
            break;
        case UI_BLUEPRINT_ITEM_TEMPLATE:
            if (owner->item_template || !ui_is_collection_kind(parent->kind) ||
                ui_control_has(node->kind, UI_CONTROL_FLOATING))
                return invalid(codec, "invalid UI blueprint item template attachment");
            owner->item_template = index;
            break;
        }
        topology[index].template_root = node->relation == UI_BLUEPRINT_ITEM_TEMPLATE ? index : owner->template_root;
    }
    ancestors[(*depth)++] = index;
    return true;
}

static bool codec_nodes(BlueprintCodec *codec, UiBlueprintTopology *topology)
{
    UiBlueprint *def = &codec->definition;
    uint32_t ancestors[UI_DEPTH_LIMIT];
    size_t depth = 0;
    uint32_t next_property = 0;
    for (uint32_t i = 0; i < def->node_count; ++i) {
        UiBlueprintNode node = def->nodes[i];
        if (!codec_node(codec, &node)) return false;
        if (!codec->input && node.first_property != next_property)
            return invalid(codec, "UI blueprint node properties must appear in node order");
        node.first_property = next_property;
        if (node.property_count > def->property_count - next_property)
            return invalid(codec, "UI blueprint node has an invalid property span");
        UiPropertyId previous = UI_PROPERTY_COUNT;
        bool plain_text = false;
        uint32_t initial_animation = UI_BLUEPRINT_NONE;
        UiBlueprintProperty animations = {0};
        for (uint32_t j = 0; j < node.property_count; ++j, ++next_property) {
            UiBlueprintProperty property = def->properties[next_property];
            if (!codec_property(codec, node.kind, &property)) return false;
            if (j && previous >= property.id) return invalid(codec, "UI blueprint node properties must be unique and sorted");
            if (property.id == UI_PROP_TEXT_RUNS && plain_text)
                return invalid(codec, "UI blueprint labels accept either text or text_runs");
            plain_text |= property.id == UI_PROP_TEXT;
            if (property.id == UI_PROP_ANIMATIONS) animations = property;
            if (property.id == UI_PROP_ANIMATION) initial_animation = property.as.index;
            previous = property.id;
            if (codec->input) def->properties[next_property] = property;
        }
        if (node.kind == UI_ANIMATEDIMAGE && initial_animation != UI_BLUEPRINT_NONE) {
            bool found = !animations.as.list.count &&
                text_equal(def->strings[initial_animation], text_from_cstr("default"));
            for (uint32_t j = 0; j < animations.as.list.count && !found; ++j)
                found = animations.as.list.animations[j].name == initial_animation;
            if (!found) return invalid(codec, "AnimatedImage initial animation does not exist");
        }
        if (codec->input) def->nodes[i] = node;
        if (!validate_parent(codec, i, topology, ancestors, &depth)) return false;
    }
    while (depth) topology[ancestors[--depth]].end = def->node_count;
    return next_property == def->property_count || invalid(codec, "UI blueprint contains unassigned properties");
}

static bool codec_references(BlueprintCodec *codec, const UiBlueprintTopology *topology)
{
    UiBlueprint *def = &codec->definition;
    def->refs = codec_table(codec, def->refs, &def->ref_count, UI_BLUEPRINT_NODE_LIMIT, sizeof *def->refs,
                            codec->version >= 2 ? 4 : 2);
    if (codec->error) return false;
    for (uint32_t i = 0; i < def->ref_count; ++i) {
        UiBlueprintReference ref = def->refs[i];
        if (codec->version >= 2) {
            uint8_t flags = (uint8_t)ref.inherited;
            if (!index_word(codec, &ref.scope) || !byte_word(codec, &flags)) return false;
            if (flags > 1) return invalid(codec, "invalid UI blueprint reference flags");
            ref.inherited = flags != 0;
        }
        if (!text_index(codec, &ref.name) || !index_word(codec, &ref.node)) return false;
        Text name = def->strings[ref.name];
        if (codec->read == BLUEPRINT_AUTHORING && (name.length > BLUEPRINT_REF_BYTES || !source_identifier(name)))
            return invalid(codec, "UI blueprint exposed reference must be a valid Blit identifier of at most 128 bytes");
        if (ref.scope >= def->node_count || ref.node < ref.scope || ref.node >= topology[ref.scope].end ||
            topology[ref.node].template_root != topology[ref.scope].template_root)
            return invalid(codec, "UI blueprint exposed reference must identify a concrete node in its scope");
        const UiBlueprintReference *previous = i ? &def->refs[i - 1] : NULL;
        if (previous && (previous->scope > ref.scope || (previous->scope == ref.scope && previous->name >= ref.name)))
            return invalid(codec, "UI blueprint exposed reference names must be unique and sorted");
        if (codec->input) def->refs[i] = ref;
    }
    return true;
}

static bool codec_components(BlueprintCodec *codec)
{
    UiBlueprint *def = &codec->definition;
    def->components = codec_table(codec, def->components, &def->component_count, def->node_count,
                                  sizeof *def->components, codec->version >= 3 ? 3 : 2);
    if (codec->error) return false;
    for (uint32_t i = 0; i < def->component_count; ++i) {
        UiBlueprintComponent component = def->components[i];
        if (!index_word(codec, &component.node)) return false;
        if (codec->read == BLUEPRINT_RUNTIME ? !text_index(codec, &component.path) :
                                             !asset_path(codec, &component.path, ".ui")) return false;
        if (codec->version >= 3) {
            uint8_t flags = (uint8_t)component.name_overridden;
            if (!byte_word(codec, &flags) || flags > 1) return invalid(codec, "invalid UI blueprint component flags");
            component.name_overridden = flags != 0;
        } else if (codec->input) component.name_overridden = true;
        if (component.node >= def->node_count || (i && def->components[i - 1].node >= component.node))
            return invalid(codec, "UI blueprint component roots must be valid, unique and sorted");
        if (codec->input) def->components[i] = component;
    }
    return true;
}

static bool codec_metadata(BlueprintCodec *codec)
{
    UiBlueprint *def = &codec->definition;
    if (codec->version < 3) return true;
    uint32_t limit = UI_BLUEPRINT_NODE_LIMIT * UI_BLUEPRINT_METADATA_KIND_COUNT;
    def->blobs = codec_table(codec, def->blobs, &def->blob_count, limit, sizeof *def->blobs, 2);
    if (codec->error) return false;
    for (uint32_t i = 0; i < def->blob_count; ++i) {
        FileBytes blob = def->blobs[i];
        if (blob.count > UI_BLUEPRINT_SIZE_LIMIT) return invalid(codec, "UI blueprint metadata exceeds its size limit");
        uint32_t length = (uint32_t)blob.count;
        if (!section_count(codec, &length, (uint32_t)UI_BLUEPRINT_SIZE_LIMIT, 1) || !length)
            return invalid(codec, "invalid UI blueprint metadata blob size");
        if (codec->input) {
            const uint8_t *bytes = consume(codec, length);
            uint8_t *storage = bytes ? decode_storage(codec, length) : NULL;
            if (!storage) return false;
            memcpy(storage, bytes, length);
            def->blobs[i] = (FileBytes){.data = storage, .count = length};
        } else if (!blob.data || !append(codec, blob.data, length))
            return invalid(codec, "missing UI blueprint metadata blob");
    }
    def->metadata = codec_table(codec, def->metadata, &def->metadata_count, limit, sizeof *def->metadata, 3);
    if (codec->error) return false;
    for (uint32_t i = 0; i < def->metadata_count; ++i) {
        UiBlueprintMetadata entry = def->metadata[i];
        uint8_t kind = (uint8_t)entry.kind;
        const UiBlueprintMetadata *previous = i ? &def->metadata[i - 1] : NULL;
        if (!index_word(codec, &entry.node) || !byte_word(codec, &kind) || !index_word(codec, &entry.blob)) return false;
        if (entry.node >= def->node_count || kind >= UI_BLUEPRINT_METADATA_KIND_COUNT || entry.blob >= def->blob_count ||
            (previous && (previous->node > entry.node || (previous->node == entry.node && previous->kind >= kind))))
            return invalid(codec, "UI blueprint metadata records must identify unique, sorted nodes and fields");
        entry.kind = (UiBlueprintMetadataKind)kind;
        if (codec->input) def->metadata[i] = entry;
    }
    return true;
}

static int compare_node_names(const void *first, const void *second)
{
    const UiBlueprintReference *a = first, *b = second;
    if (a->scope != b->scope) return a->scope < b->scope ? -1 : 1;
    if (a->name != b->name) return a->name < b->name ? -1 : 1;
    return a->node < b->node ? -1 : a->node > b->node;
}

static bool index_node_names(BlueprintCodec *codec, const UiBlueprintTopology *topology)
{
    UiBlueprint *def = &codec->definition;
    size_t count = 0;
    for (uint32_t i = 0; i < def->property_count; ++i) {
        const UiBlueprintProperty *property = &def->properties[i];
        if (property->id == UI_PROP_NAME && def->strings[property->as.index].length) ++count;
    }
    if (!count) return true;
    def->names = decode_storage(codec, count * sizeof *def->names);
    if (!def->names) return false;

    uint32_t scopes[UI_DEPTH_LIMIT] = {0};
    size_t depth = 1;
    uint32_t component = 0, reference = 0;
    for (uint32_t i = 1; i < def->node_count; ++i) {
        while (depth > 1 && i == topology[scopes[depth - 1]].end) --depth;
        while (component < def->component_count && def->components[component].node < i) ++component;
        while (reference < def->ref_count && def->refs[reference].scope < i) ++reference;
        bool linked = component < def->component_count && def->components[component].node == i;
        // Older flattened links can retain a nested scope through an explicit reference.
        bool legacy_scope = reference < def->ref_count && def->refs[reference].scope == i;
        const UiBlueprintNode *node = &def->nodes[i];
        bool template = node->relation == UI_BLUEPRINT_ITEM_TEMPLATE;
        if (!template) {
            for (uint32_t j = 0; j < node->property_count; ++j) {
                const UiBlueprintProperty *property = &def->properties[node->first_property + j];
                if (property->id == UI_PROP_NAME && def->strings[property->as.index].length) {
                    def->names[def->name_count++] = (UiBlueprintReference){.name = property->as.index,
                        .node = i, .scope = scopes[depth - 1]};
                    break;
                }
            }
        }
        if (template || linked || legacy_scope) scopes[depth++] = i;
    }
    if (def->name_count > 1) qsort(def->names, def->name_count, sizeof *def->names, compare_node_names);
    return true;
}

static bool codec_resources(BlueprintCodec *codec)
{
    UiBlueprint *def = &codec->definition;
    if (!codec_strings(codec)) return false;
    def->resources = codec_table(codec, def->resources, &def->resource_count, UI_BLUEPRINT_STRING_LIMIT,
                                 sizeof *def->resources, 3);
    if (codec->error) return false;
    for (uint32_t i = 0; i < def->resource_count; ++i) {
        UiBlueprintResource res = def->resources[i];
        if (!codec_resource(codec, &res)) return false;
        if (codec->input) def->resources[i] = res;
    }
    return true;
}

static bool codec_definition(BlueprintCodec *codec)
{
    if (!codec_resources(codec)) return false;
    UiBlueprint *def = &codec->definition;
    def->patches = codec_table(codec, def->patches, &def->patch_count, UI_BLUEPRINT_STRING_LIMIT, sizeof *def->patches, 20);
    if (codec->error) return false;
    for (uint32_t i = 0; i < def->patch_count; ++i) {
        UiBlueprintPatch patch = def->patches[i];
        if (!codec_patch(codec, &patch)) return false;
        if (codec->input) def->patches[i] = patch;
    }
    def->nodes = codec_table(codec, def->nodes, &def->node_count, UI_BLUEPRINT_NODE_LIMIT, sizeof *def->nodes, 4);
    def->properties = codec_table(codec, def->properties, &def->property_count, UI_BLUEPRINT_PROPERTY_LIMIT,
                                  sizeof *def->properties, 2);
    if (codec->error) return false;
    if (!def->node_count) return invalid(codec, "UI blueprint needs a root control");
    UiBlueprintTopology *topology = codec->read == BLUEPRINT_RUNTIME ?
        decode_storage(codec, def->node_count * sizeof *topology) : calloc(def->node_count, sizeof *topology);
    if (!topology) return invalid(codec, "out of memory reading UI blueprint hierarchy");
    bool valid = codec_nodes(codec, topology) && codec_references(codec, topology) && codec_components(codec) && codec_metadata(codec) &&
                 (!codec->input || index_node_names(codec, topology));
    if (codec->read == BLUEPRINT_RUNTIME) def->topology = topology;
    else free(topology);
    return valid;
}

const char *ui_blueprint_encode(const UiBlueprint *definition, FileBytes *file)
{
    uint32_t version = definition->version >= 3 || definition->metadata_count || definition->blob_count ? 3 : 2;
    for (uint32_t i = 0; i < definition->node_count; ++i)
        if (definition->nodes[i].kind == UI_ANIMATEDIMAGE) version = 4;
    BlueprintCodec codec = {.version = version, .definition = *definition};
    uint8_t header[BLUEPRINT_HEADER] = {0};
    if (!append(&codec, header, sizeof header) || !codec_definition(&codec)) {
        free(codec.output.data);
        return codec.error;
    }
    uint8_t *bytes = codec.output.data;
    size_t body_size = codec.output.count - BLUEPRINT_HEADER;
    memcpy(bytes, blueprint_magic, sizeof blueprint_magic);
    binary_store_word(bytes + 8, 2, true, version);
    binary_store_word(bytes + 12, 4, true, body_size);
    binary_store_word(bytes + 16, 4, true, crc32(0, bytes + BLUEPRINT_HEADER, (uInt)body_size));
    *file = codec.output;
    return NULL;
}

static const char *decode(const FileBytes *file, UiBlueprint *definition, BlueprintRead read)
{
    if (!file->data || file->count < BLUEPRINT_HEADER || file->count > UI_BLUEPRINT_SIZE_LIMIT ||
        memcmp(file->data, blueprint_magic, sizeof blueprint_magic) != 0) return "invalid UI blueprint header";
    const uint8_t *bytes = file->data;
    uint32_t version = (uint32_t)binary_load_word(bytes + 8, 2, true);
    if (!version || version > UI_BLUEPRINT_VERSION) return "unsupported UI blueprint version";
    if (binary_load_word(bytes + 10, 2, true) != 0) return "unsupported UI blueprint flags";
    size_t body_size = file->count - BLUEPRINT_HEADER;
    if (binary_load_word(bytes + 12, 4, true) != body_size) return "inconsistent UI blueprint size";
    if (binary_load_word(bytes + 16, 4, true) != crc32(0, bytes + BLUEPRINT_HEADER, (uInt)body_size))
        return "UI blueprint checksum mismatch";
    BlueprintCodec codec = {.input = bytes, .read = read, .version = version, .position = BLUEPRINT_HEADER, .end = file->count};
    codec.definition.version = version;
    bool valid = read == BLUEPRINT_RESOURCES ? codec_resources(&codec) : codec_definition(&codec) && codec.position == codec.end;
    if (!valid) {
        ui_blueprint_destroy(&codec.definition);
        return codec.error ? codec.error : "trailing bytes in UI blueprint";
    }
    *definition = codec.definition;
    return NULL;
}

const FileBytes *ui_blueprint_metadata(const UiBlueprint *definition, uint32_t node, UiBlueprintMetadataKind kind)
{
    uint32_t low = 0, high = definition->metadata_count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        const UiBlueprintMetadata *entry = &definition->metadata[middle];
        if (entry->node < node || (entry->node == node && entry->kind < kind)) low = middle + 1;
        else high = middle;
    }
    if (low < definition->metadata_count) {
        const UiBlueprintMetadata *entry = &definition->metadata[low];
        if (entry->node == node && entry->kind == kind) return &definition->blobs[entry->blob];
    }
    return NULL;
}

const char *ui_blueprint_decode(const FileBytes *file, UiBlueprint *definition)
{
    return decode(file, definition, BLUEPRINT_AUTHORING);
}

const char *ui_blueprint_decode_runtime(const FileBytes *file, UiBlueprint *definition)
{
    return decode(file, definition, BLUEPRINT_RUNTIME);
}

const char *ui_blueprint_decode_resources(const FileBytes *file, UiBlueprint *definition)
{
    return decode(file, definition, BLUEPRINT_RESOURCES);
}

void ui_blueprint_destroy(UiBlueprint *definition)
{
    arena_destroy(&definition->storage);
    *definition = (UiBlueprint){0};
}

uint32_t ui_blueprint_next_component(const UiBlueprint *definition, uint32_t component)
{
    uint32_t next = component + 1;
    if (next >= definition->component_count) return next;
    uint32_t root = definition->components[component].node;
    uint32_t end = root + 1;
    while (end < definition->node_count && definition->nodes[end].parent >= root) ++end;
    while (next < definition->component_count && definition->components[next].node < end) ++next;
    return next;
}

static uint32_t scope_begin(const UiBlueprintReference *table, uint32_t count, uint32_t scope)
{
    uint32_t start = 0, end = count;
    while (start < end) {
        uint32_t middle = start + (end - start) / 2;
        if (table[middle].scope < scope) start = middle + 1;
        else end = middle;
    }
    return start;
}

uint32_t ui_blueprint_scope_begin(const UiBlueprint *definition, uint32_t scope)
{
    return scope_begin(definition->refs, definition->ref_count, scope);
}

uint32_t ui_blueprint_names_begin(const UiBlueprint *definition, uint32_t scope)
{
    return scope_begin(definition->names, definition->name_count, scope);
}

static const UiBlueprintReference *find_reference(const UiBlueprint *definition, const UiBlueprintReference *table,
                                                   uint32_t count, uint32_t scope, Text name, bool *ambiguous)
{
    if (ambiguous) *ambiguous = false;
    uint32_t start = 0, end = count;
    while (start < end) {
        uint32_t middle = start + (end - start) / 2;
        UiBlueprintReference ref = table[middle];
        int order = scope < ref.scope ? -1 : scope > ref.scope ? 1 : compare_text(name, definition->strings[ref.name]);
        if (!order) {
            if (ambiguous && ((middle > 0 && table[middle - 1].scope == scope &&
                               text_equal(definition->strings[table[middle - 1].name], name)) ||
                              (middle + 1 < count && table[middle + 1].scope == scope &&
                               text_equal(definition->strings[table[middle + 1].name], name)))) {
                *ambiguous = true;
                return NULL;
            }
            return &table[middle];
        }
        if (order < 0) end = middle;
        else start = middle + 1;
    }
    return NULL;
}

const UiBlueprintReference *ui_blueprint_reference(const UiBlueprint *definition, uint32_t scope, Text name)
{
    return find_reference(definition, definition->refs, definition->ref_count, scope, name, NULL);
}

const UiBlueprintReference *ui_blueprint_named_node(const UiBlueprint *definition, uint32_t scope,
                                                    Text name, bool *ambiguous)
{
    return find_reference(definition, definition->names, definition->name_count, scope, name, ambiguous);
}
