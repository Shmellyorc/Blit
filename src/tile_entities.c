#include "tile_import_internal.h"
#include "game_value.h"
#include "json.h"
#include "paths.h"
#include "string_value.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    Value value;
} EntityMember;

typedef struct {
    Value identifier, name, id, grid, color, points, tile, text, template;
    Vec2 position, size, pivot;
    double rotation;
    uint32_t packed_gid;
    TileEntityKind kind;
    bool visible;
} EntityInfo;

static const Value nil = {.kind = VALUE_NIL};

static const char *heap_failure(HeapStatus status)
{
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static void release_value(TileImport *io, Value value)
{
    if (value_is_managed(value)) {
        heap_free(io->heap, value);
    } else {
        value_release(value);
    }
}

static const char *copy_value(TileImport *io, Value value, Value *out)
{
    if (value_is_managed(value)) {
        return heap_failure(heap_copy(io->heap, value, true, io->frame, io->site, out));
    }
    value_retain(value);
    *out = value;
    return NULL;
}

static const char *insert_member(TileImport *io, Value dict, Value key, Value value, bool take)
{
    HeapStatus status = heap_dict_insert(io->heap, dict, key, value, TYPE_INFER, take);
    if (take && (status != HEAP_OK || !value_is_managed(value))) {
        release_value(io, value);
    }
    return heap_failure(status);
}

static const char *append_value(TileImport *io, Value list, Value value)
{
    HeapStatus status = heap_array_add(io->heap, list, value, true);
    if (status != HEAP_OK || !value_is_managed(value)) {
        release_value(io, value);
    }
    return heap_failure(status);
}

static const char *make_record(TileImport *io, const EntityMember *members, size_t count, Value *out)
{
    HeapStatus status = heap_make_dict(io->heap, TYPE_STRING, TYPE_ANY, false, io->frame, io->site, out);
    if (status != HEAP_OK) {
        return heap_failure(status);
    }
    const char *failure = heap_failure(heap_dict_reserve(io->heap, *out, count));
    for (size_t i = 0; i < count && !failure; ++i) {
        failure = insert_member(io, *out, value_string(text_from_cstr(members[i].name)), members[i].value, false);
    }
    if (failure) {
        heap_free(io->heap, *out);
    }
    return failure;
}

static const char *make_list(TileImport *io, Type element, size_t count, Value *out)
{
    HeapStatus status = heap_make_array(io->heap, element, 0, io->frame, io->site, out);
    if (status != HEAP_OK) {
        return heap_failure(status);
    }
    status = heap_array_reserve(io->heap, *out, count);
    if (status != HEAP_OK) {
        heap_free(io->heap, *out);
    }
    return heap_failure(status);
}

static Value string_member(TileImport *io, Value raw, const char *name)
{
    Value value = tile_json_get(io, raw, name);
    return value_type(value) == TYPE_STRING && value_string_text(value).length ? value : nil;
}

static const char *file_reference(TileImport *io, Value input, Value *out)
{
    if (value_type(input) != TYPE_STRING) {
        return "file reference must be a string";
    }
    Text text = value_string_text(input);
    if (!text.length) {
        return copy_value(io, input, out);
    }
    char *path;
    const char *failure = path_normalize(text, &path);
    if (failure) {
        return failure;
    }
    StringBuilder builder = {0};
    bool copied = string_builder_append(&builder, text_from_cstr(path));
    free(path);
    if (!copied) {
        return "out of memory copying entity asset path";
    }
    *out = string_builder_finish(&builder);
    return NULL;
}

static const char *ldtk_tile_reference(TileImport *io, Value input, Value *out)
{
    int64_t uid;
    Rect crop;
    if (input.kind != VALUE_DICT || !tile_json_int(io, input, "tilesetUid", -1, 0, INT32_MAX, &uid) ||
        !tile_json_number(io, input, "x", 0, &crop.x) || !tile_json_number(io, input, "y", 0, &crop.y) ||
        !tile_json_number(io, input, "w", 0, &crop.width) || !tile_json_number(io, input, "h", 0, &crop.height) ||
        crop.width <= 0 || crop.height <= 0) {
        return "invalid LDtk tile reference";
    }
    const EntityMember members[] = {
        {"tileset_uid", value_integer(uid)}, {"region", {VALUE_RECT, {.rect = crop}}},
    };
    return make_record(io, members, sizeof members / sizeof *members, out);
}

static const char *entity_reference(TileImport *io, Value input, bool ldtk, Value *out)
{
    if (ldtk) {
        Value id = string_member(io, input, "entityIid");
        if (id.kind == VALUE_NIL) {
            return "invalid LDtk entity reference";
        }
        const EntityMember members[] = {
            {"id", id}, {"layer_iid", string_member(io, input, "layerIid")},
            {"level_iid", string_member(io, input, "levelIid")}, {"world_iid", string_member(io, input, "worldIid")},
        };
        return make_record(io, members, sizeof members / sizeof *members, out);
    }
    int64_t id;
    if (!value_as_integer(input, &id) || id < 0) {
        return "invalid Tiled object reference";
    }
    if (!id) {
        *out = nil;
        return NULL;
    }
    const EntityMember member = {"id", value_integer(id)};
    return make_record(io, &member, 1, out);
}

static const char *normalize_field(TileImport *io, Value input, Text type, bool ldtk, Value *out);

static const char *normalize_field_list(TileImport *io, Value input, Text element, bool ldtk, Value *out)
{
    size_t count;
    if (!tile_json_count(io, input, TILE_IMPORT_CELL_LIMIT, &count)) {
        return "invalid entity field array";
    }
    const char *failure = make_list(io, TYPE_ANY, count, out);
    if (failure) {
        return failure;
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        Value entry = tile_json_at(io, input, i), normalized;
        if (!ldtk) {
            element = tile_json_text(io, entry, "type");
            if (entry.kind != VALUE_DICT || !element.length) {
                failure = "Tiled list items need a type";
                break;
            }
            entry = tile_json_get(io, entry, "value");
        }
        failure = normalize_field(io, entry, element, ldtk, &normalized);
        if (!failure) {
            failure = append_value(io, *out, normalized);
        }
    }
    if (failure) {
        heap_free(io->heap, *out);
    }
    return failure;
}

static const char *normalize_field(TileImport *io, Value input, Text type, bool ldtk, Value *out)
{
    if (input.kind == VALUE_NIL) {
        *out = nil;
        return NULL;
    }
    if (ldtk && type.length > 7 && memcmp(type.data, "Array<", 6) == 0 && type.data[type.length - 1] == '>') {
        return normalize_field_list(io, input, (Text){type.data + 6, type.length - 7}, true, out);
    }
    if (!ldtk && tile_text_is(type, "list")) {
        return normalize_field_list(io, input, (Text){0}, false, out);
    }
    if (tile_text_is(type, ldtk ? "Color" : "color")) {
        uint32_t color;
        if (value_type(input) != TYPE_STRING || !tile_import_color(value_string_text(input), &color)) {
            return "invalid entity field color";
        }
        *out = (Value){VALUE_COLOR, {.color = color}};
        return NULL;
    }
    if (ldtk && tile_text_is(type, "Point")) {
        int64_t x, y;
        if (!tile_json_int(io, input, "cx", INT64_MIN, INT32_MIN, INT32_MAX, &x) ||
            !tile_json_int(io, input, "cy", INT64_MIN, INT32_MIN, INT32_MAX, &y)) {
            return "invalid entity field grid point";
        }
        *out = value_vec2((double)x, (double)y);
        return NULL;
    }
    if (tile_text_is(type, ldtk ? "FilePath" : "file")) {
        return file_reference(io, input, out);
    }
    if (tile_text_is(type, ldtk ? "EntityRef" : "object")) {
        return entity_reference(io, input, ldtk, out);
    }
    if (ldtk && tile_text_is(type, "Tile")) {
        return ldtk_tile_reference(io, input, out);
    }
    if (tile_text_is(type, ldtk ? "Int" : "int")) {
        return value_coerce(input, TYPE_INT, out);
    }
    if (tile_text_is(type, ldtk ? "Float" : "float")) {
        return value_coerce(input, TYPE_FLOAT, out);
    }
    return copy_value(io, input, out);
}

static const char *entity_fields(TileImport *io, Value raw, bool ldtk, Value fields, Value types)
{
    Value entries = tile_json_get(io, raw, ldtk ? "fieldInstances" : "properties");
    size_t count = 0;
    if (entries.kind != VALUE_NIL && !tile_json_count(io, entries, 65535, &count)) {
        return "invalid entity custom fields";
    }
    for (size_t i = 0; i < count; ++i) {
        Value entry = tile_json_at(io, entries, i), normalized;
        Value name = string_member(io, entry, ldtk ? "__identifier" : "name");
        if (name.kind == VALUE_NIL) {
            return "entity field needs a nonempty name";
        }
        Value type = string_member(io, entry, ldtk ? "__type" : "type");
        Value custom_type = ldtk ? nil : string_member(io, entry, "propertytype");
        Value input = tile_json_get(io, entry, ldtk ? "__value" : "value");
        const char *failure = normalize_field(io, input, type.kind == VALUE_NIL ? (Text){0} : value_string_text(type),
                                             ldtk, &normalized);
        if (!failure) {
            failure = insert_member(io, fields, name, normalized, true);
        }
        if (!failure && (type.kind != VALUE_NIL || custom_type.kind != VALUE_NIL)) {
            failure = insert_member(io, types, name, custom_type.kind == VALUE_NIL ? type : custom_type, false);
        }
        if (failure) {
            Text label = value_string_text(name);
            int length = (int)(label.length < 128 ? label.length : 128);
            while (length && (size_t)length < label.length && ((unsigned char)label.data[length] & 0xc0) == 0x80) {
                --length;
            }
            snprintf(io->error, sizeof io->error, "entity field '%.*s': %s",
                     length, label.data, failure);
            return io->error;
        }
    }
    return NULL;
}

static Vec2 tiled_position(const Tilemap *map, Vec2 point)
{
    if (tilemap_projection(map) == TILEMAP_ORTHOGONAL) {
        return point;
    }
    double unit = tilemap_tile_size(map).y;
    return tilemap_to_world(map, (Vec2){point.x / unit, point.y / unit}, false);
}

static Vec2 tiled_pivot(const Tilemap *map, uint32_t gid)
{
    const TileTilesetInfo *found = tilemap_tileset_for_gid(map, gid);
    return found ? found->object_pivot : (Vec2){tilemap_projection(map) == TILEMAP_ISOMETRIC ? 0.5 : 0, 1};
}

static const char *read_ldtk_entity(TileImport *io, Value raw, EntityInfo *info)
{
    info->identifier = string_member(io, raw, "__identifier");
    info->name = info->identifier;
    info->id = string_member(io, raw, "iid");
    info->kind = TILE_ENTITY_ENTITY;
    if (info->identifier.kind == VALUE_NIL ||
        !tile_json_pair(io, tile_json_get(io, raw, "px"), &info->position) ||
        !tile_json_number(io, raw, "width", 0, &info->size.x) || !tile_json_number(io, raw, "height", 0, &info->size.y)) {
        return "invalid LDtk entity identifier or geometry";
    }
    Value pivot = tile_json_get(io, raw, "__pivot"), grid = tile_json_get(io, raw, "__grid");
    Vec2 cell;
    if ((pivot.kind != VALUE_NIL && !tile_json_pair(io, pivot, &info->pivot)) ||
        (grid.kind != VALUE_NIL && !tile_json_pair(io, grid, &cell))) {
        return "invalid LDtk entity pivot or grid position";
    }
    if (grid.kind != VALUE_NIL) {
        info->grid = value_vec2(cell.x, cell.y);
    }
    Text color = tile_json_text(io, raw, "__smartColor");
    uint32_t packed;
    if (color.length) {
        if (!tile_import_color(color, &packed)) {
            return "invalid LDtk entity color";
        }
        info->color = (Value){VALUE_COLOR, {.color = packed}};
    }
    info->tile = tile_json_get(io, raw, "__tile");
    return NULL;
}

static const char *read_tiled_entity(TileImport *io, const Tilemap *map, Value raw, EntityInfo *info)
{
    info->name = string_member(io, raw, "name");
    info->identifier = string_member(io, raw, "class");
    if (info->identifier.kind == VALUE_NIL) {
        info->identifier = string_member(io, raw, "type");
    }
    if (info->identifier.kind == VALUE_NIL) {
        info->identifier = info->name;
    }
    int64_t id, packed_gid;
    bool ellipse, point;
    if (!tile_json_int(io, raw, "id", 0, 0, INT32_MAX, &id) ||
        !tile_json_int(io, raw, "gid", 0, 0, UINT32_MAX, &packed_gid) ||
        !tile_json_number(io, raw, "x", 0, &info->position.x) || !tile_json_number(io, raw, "y", 0, &info->position.y) ||
        !tile_json_number(io, raw, "width", 0, &info->size.x) || !tile_json_number(io, raw, "height", 0, &info->size.y) ||
        !tile_json_number(io, raw, "rotation", 0, &info->rotation) || !tile_json_bool(io, raw, "visible", true, &info->visible) ||
        !tile_json_bool(io, raw, "ellipse", false, &ellipse) || !tile_json_bool(io, raw, "point", false, &point)) {
        return "invalid Tiled object geometry or ID";
    }
    info->id = id ? value_integer(id) : nil;
    info->position = tiled_position(map, info->position);
    info->points = tile_json_get(io, raw, "polygon");
    Value text = tile_json_get(io, raw, "text");
    Value content = tile_json_get(io, text, "text");
    if (value_type(content) == TYPE_STRING) {
        info->text = content;
    }
    info->template = string_member(io, raw, "template");
    uint32_t gid = (uint32_t)packed_gid & TILEMAP_CELL_ID;
    if (gid) {
        info->kind = TILE_ENTITY_TILE;
        info->packed_gid = (uint32_t)packed_gid;
        info->pivot = tiled_pivot(map, gid);
    } else if (info->points.kind != VALUE_NIL) {
        info->kind = TILE_ENTITY_POLYGON;
    } else if ((info->points = tile_json_get(io, raw, "polyline")).kind != VALUE_NIL) {
        info->kind = TILE_ENTITY_POLYLINE;
    } else if (text.kind == VALUE_DICT) {
        info->kind = TILE_ENTITY_TEXT;
    } else {
        info->kind = ellipse ? TILE_ENTITY_ELLIPSE : point ? TILE_ENTITY_POINT : TILE_ENTITY_RECTANGLE;
    }
    return NULL;
}

static const char *tiled_tile_reference(TileImport *io, uint32_t packed, Value *out)
{
    const EntityMember members[] = {
        {"gid", value_integer(packed & TILEMAP_CELL_ID)}, {"flip_x", value_bool((packed & TILEMAP_CELL_FLIP_X) != 0)},
        {"flip_y", value_bool((packed & TILEMAP_CELL_FLIP_Y) != 0)},
        {"diagonal", value_bool((packed & TILEMAP_CELL_DIAGONAL) != 0)},
    };
    return make_record(io, members, sizeof members / sizeof *members, out);
}

static const char *entity_points(TileImport *io, const Tilemap *map, Value raw, Value *out)
{
    size_t count;
    if (!tile_json_count(io, raw, TILE_IMPORT_CELL_LIMIT, &count)) {
        return "invalid Tiled object points";
    }
    const char *failure = make_list(io, TYPE_VEC2, count, out);
    if (failure) {
        return failure;
    }
    Vec2 origin = tiled_position(map, (Vec2){0, 0});
    for (size_t i = 0; i < count && !failure; ++i) {
        Value entry = tile_json_at(io, raw, i);
        Vec2 point;
        if (entry.kind != VALUE_DICT || !tile_json_number(io, entry, "x", 0, &point.x) ||
            !tile_json_number(io, entry, "y", 0, &point.y)) {
            failure = "invalid Tiled object point";
        } else {
            point = tiled_position(map, point);
            if (!isfinite(point.x) || !isfinite(point.y)) {
                failure = "Tiled object point is outside the projected coordinate range";
            } else {
                failure = append_value(io, *out, value_vec2(point.x - origin.x, point.y - origin.y));
            }
        }
    }
    if (failure) {
        heap_free(io->heap, *out);
    }
    return failure;
}

static const char *entity_tags(TileImport *io, Value source, bool ldtk, Value *out)
{
    size_t count;
    if (!ldtk && value_type(source) == TYPE_STRING) {
        count = value_string_text(source).length > 0;
    } else if (!tile_json_count(io, source, 65535, &count)) {
        if (ldtk && source.kind != VALUE_NIL) {
            return "invalid LDtk entity tags";
        }
        count = 0;
    }
    const char *failure = make_list(io, TYPE_STRING, count, out);
    if (failure) {
        return failure;
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        Value tag = source.kind == VALUE_ARRAY ? tile_json_at(io, source, i) : source;
        if (value_type(tag) == TYPE_STRING) {
            value_retain(tag);
            failure = append_value(io, *out, tag);
        } else if (ldtk) {
            failure = "LDtk entity tags must be strings";
        }
    }
    if (failure) {
        heap_free(io->heap, *out);
    }
    return failure;
}

static const char *attach_entity_fields(TileImport *io, Value record, Value raw, bool ldtk)
{
    Value fields, types;
    const char *failure = make_record(io, NULL, 0, &fields);
    if (!failure) {
        failure = insert_member(io, record, value_string(text_from_cstr("fields")), fields, true);
    }
    if (!failure) {
        failure = make_record(io, NULL, 0, &types);
    }
    if (!failure) {
        failure = insert_member(io, record, value_string(text_from_cstr("field_types")), types, true);
    }
    if (!failure) {
        failure = entity_fields(io, raw, ldtk, fields, types);
    }
    if (!failure) {
        Value source = ldtk ? tile_json_get(io, raw, "__tags") : tile_json_get(io, fields, "tags");
        Value tags;
        failure = entity_tags(io, source, ldtk, &tags);
        if (!failure) {
            failure = insert_member(io, record, value_string(text_from_cstr("tags")), tags, true);
        }
    }
    return failure;
}

static const char *normalize_entity(TileImport *io, const Tilemap *map, Value raw, TileLayerInfo layer,
                                    int64_t index, bool include_raw, Value *out)
{
    if (raw.kind != VALUE_DICT) {
        return "entity record must be an object";
    }
    bool ldtk = tilemap_level_info(map)->format == TILE_IMPORT_LDTK;
    EntityInfo info = {.identifier = nil, .name = nil, .id = nil, .grid = nil, .color = nil,
                       .points = nil, .tile = nil, .text = nil, .template = nil, .visible = true};
    const char *failure = ldtk ? read_ldtk_entity(io, raw, &info) : read_tiled_entity(io, map, raw, &info);
    if (failure) {
        return failure;
    }
    if (info.size.x < 0 || info.size.y < 0 || !isfinite(info.position.x) || !isfinite(info.position.y)) {
        return "invalid entity size or position";
    }
    const EntityMember members[] = {
        {"identifier", info.identifier}, {"name", info.name}, {"id", info.id},
        {"position", value_vec2(info.position.x + layer.offset.x, info.position.y + layer.offset.y)},
        {"size", value_vec2(info.size.x, info.size.y)}, {"pivot", value_vec2(info.pivot.x, info.pivot.y)},
        {"grid", info.grid}, {"kind", {VALUE_ENUM, {.enumeration = {TYPE_TILEMAP_ENTITY_KIND, info.kind}}}},
        {"layer", value_integer(index)}, {"rotation", {VALUE_FLOAT, {.decimal = info.rotation}}},
        {"visible", value_bool(info.visible)}, {"color", info.color}, {"text", info.text},
    };
    failure = make_record(io, members, sizeof members / sizeof *members, out);
    if (failure) {
        return failure;
    }
    failure = attach_entity_fields(io, *out, raw, ldtk);
    if (!failure) {
        Value tile = nil;
        if (info.packed_gid) {
            failure = tiled_tile_reference(io, info.packed_gid, &tile);
        } else if (info.tile.kind != VALUE_NIL) {
            failure = ldtk_tile_reference(io, info.tile, &tile);
        }
        if (!failure) {
            failure = insert_member(io, *out, value_string(text_from_cstr("tile")), tile, true);
        }
    }
    if (!failure) {
        Value points = nil;
        if (info.points.kind != VALUE_NIL) {
            failure = entity_points(io, map, info.points, &points);
        }
        if (!failure) {
            failure = insert_member(io, *out, value_string(text_from_cstr("points")), points, true);
        }
    }
    if (!failure) {
        Value template = nil;
        if (info.template.kind != VALUE_NIL) {
            failure = file_reference(io, info.template, &template);
        }
        if (!failure) {
            failure = insert_member(io, *out, value_string(text_from_cstr("template")), template, true);
        }
    }
    if (!failure && include_raw) {
        Value copy;
        failure = copy_value(io, raw, &copy);
        if (!failure) {
            failure = insert_member(io, *out, value_string(text_from_cstr("raw")), copy, true);
        }
    }
    if (failure) {
        heap_free(io->heap, *out);
    }
    return failure;
}

static const char *entity_error(TileImport *io, const Tilemap *map, const char *failure)
{
    Text path = tilemap_level_info(map)->source_path;
    if (!path.length) {
        return failure;
    }
    // Field validation may have used the same buffer to include a field name.
    char detail[sizeof io->error];
    if (failure == io->error) {
        memcpy(detail, failure, strlen(failure) + 1);
        failure = detail;
    }
    return tile_import_detail(io, path, failure);
}

const char *tile_import_entities(TileImport *io, const Tilemap *map, int64_t index, bool include_raw, Value *out)
{
    TileLayerInfo layer;
    const char *failure = tilemap_get_layer(map, index, &layer);
    Text json;
    if (!failure) {
        failure = tilemap_layer_data(map, index, &json);
    }
    if (failure) {
        return failure;
    }
    Value records;
    size_t offset, count;
    failure = json_parse(io->heap, json, io->frame, io->site, &records, &offset);
    if (failure) {
        return entity_error(io, map, failure);
    }
    if (!tile_json_count(io, records, TILE_IMPORT_CELL_LIMIT, &count)) {
        heap_free(io->heap, records);
        return entity_error(io, map, "invalid entity layer");
    }
    failure = make_list(io, TYPE_DICT, count, out);
    if (failure) {
        heap_free(io->heap, records);
        return failure;
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        Value entity;
        failure = normalize_entity(io, map, tile_json_at(io, records, i), layer, index, include_raw, &entity);
        if (!failure) {
            failure = append_value(io, *out, entity);
        }
    }
    heap_free(io->heap, records);
    if (failure) {
        heap_free(io->heap, *out);
        return entity_error(io, map, failure);
    }
    return NULL;
}
