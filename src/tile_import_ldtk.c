#include "tile_import_internal.h"
#include "json.h"

#include <math.h>
#include <stdlib.h>

typedef struct {
    int64_t uid;
    int64_t first;
    int64_t columns;
    int64_t grid;
    int64_t margin;
    int64_t spacing;
    size_t count;
} LdtkSet;

typedef struct {
    TileImport *io;
    const char *path;
    const char *level_path;
    Tilemap *map;
    Value definitions;
    LdtkSet *sets;
    size_t set_count;
    size_t set_capacity;
    size_t cells;
    uint32_t order;
    int64_t grid;
    int64_t solid[256];
} LdtkMap;

static bool level_matches(TileImport *io, Value level, Text selector)
{
    return !selector.length || text_equal(tile_json_text(io, level, "identifier"), selector) ||
        text_equal(tile_json_text(io, level, "iid"), selector);
}

static const char *find_level(TileImport *io, const char *path, Value levels, Text selector, Value *result)
{
    if (levels.kind == VALUE_NIL) {
        return NULL;
    }
    size_t count;
    if (!tile_json_count(io, levels, 65535, &count)) {
        return tile_import_error(io, path, "invalid LDtk levels array");
    }
    for (size_t i = 0; i < count; ++i) {
        Value level = tile_json_at(io, levels, i);
        if (level.kind != VALUE_DICT) {
            return tile_import_error(io, path, "invalid LDtk level entry");
        }
        if (level_matches(io, level, selector)) {
            if (result->kind != VALUE_NIL) {
                return "multiple LDtk levels share that identifier; select the level IID";
            }
            *result = level;
            if (!selector.length) {
                return NULL;
            }
        }
    }
    return NULL;
}

static const char *choose_level(TileImport *io, const char *path, Value root, Text selector, Value *result)
{
    *result = (Value){.kind = VALUE_NIL};
    if (tile_json_get(io, root, "layerInstances").kind != VALUE_NIL && level_matches(io, root, selector)) {
        *result = root;
        return NULL;
    }
    const char *failure = find_level(io, path, tile_json_get(io, root, "levels"), selector, result);
    if (!failure && (!value_is_managed(*result) || selector.length)) {
        Value worlds = tile_json_get(io, root, "worlds");
        size_t count = 0;
        if (worlds.kind != VALUE_NIL && !tile_json_count(io, worlds, 65535, &count)) {
            return tile_import_error(io, path, "invalid LDtk worlds array");
        }
        for (size_t i = 0; i < count && !failure; ++i) {
            Value world = tile_json_at(io, worlds, i);
            failure = find_level(io, path, tile_json_get(io, world, "levels"), selector, result);
            if (!selector.length && result->kind != VALUE_NIL) {
                break;
            }
        }
    }
    if (!failure && result->kind == VALUE_NIL) {
        failure = selector.length ? "selected LDtk level was not found" :
            tile_import_error(io, path, "LDtk project contains no levels");
    }
    return failure;
}

static Value level_field(TileImport *io, Value level, Value header, const char *name)
{
    Value field = tile_json_get(io, level, name);
    return field.kind == VALUE_NIL ? tile_json_get(io, header, name) : field;
}

// External levels can inherit individual fields from the project header.
static const char *level_error(LdtkMap *context, Value level, const char *name, const char *failure)
{
    if (!failure || failure == context->io->error) {
        return failure;
    }
    const char *path = name && tile_json_get(context->io, level, name).kind != VALUE_NIL ?
        context->level_path : context->path;
    return tile_import_error(context->io, path, failure);
}

static Text level_text(TileImport *io, Value level, Value header, const char *name)
{
    Value field = level_field(io, level, header, name);
    return value_type(field) == TYPE_STRING ? value_string_text(field) : (Text){0};
}

static bool level_integer(TileImport *io, Value level, Value header, const char *name, int64_t fallback, int64_t *value)
{
    Value field = level_field(io, level, header, name);
    *value = fallback;
    return field.kind == VALUE_NIL || (value_as_integer(field, value) && *value >= INT32_MIN && *value <= INT32_MAX);
}

static bool level_number(TileImport *io, Value level, Value header, const char *name, double fallback, double *value)
{
    Value field = level_field(io, level, header, name), number;
    if (field.kind == VALUE_NIL) {
        *value = fallback;
        return true;
    }
    if (value_coerce(field, TYPE_FLOAT, &number) || !isfinite(number.as.decimal)) {
        return false;
    }
    *value = number.as.decimal;
    return true;
}

static void ldtk_default_background_placement(TileLevelInfo *info)
{
    ImageView image = image_view(info->background_image);
    Text mode = info->background_mode;
    Vec2 pivot = mode.length ? info->background_pivot : (Vec2){0, 0};
    Vec2 fit = {info->pixel_size.x / image.width, info->pixel_size.y / image.height};
    Vec2 scale = {1, 1};
    if (tile_text_is(mode, "Contain")) {
        scale.x = scale.y = fmin(fit.x, fit.y);
    } else if (tile_text_is(mode, "Cover")) {
        scale.x = scale.y = fmax(fit.x, fit.y);
    } else if (tile_text_is(mode, "CoverDirty")) {
        scale = fit;
    }
    Vec2 crop = {fmin(image.width, info->pixel_size.x / scale.x), fmin(image.height, info->pixel_size.y / scale.y)};
    info->background_scale = scale;
    info->background_crop = (Rect){pivot.x * (image.width - crop.x), pivot.y * (image.height - crop.y), crop.x, crop.y};
    info->background_position = (Vec2){trunc(pivot.x * (info->pixel_size.x - crop.x * scale.x)),
                                       trunc(pivot.y * (info->pixel_size.y - crop.y * scale.y))};
}

static const char *ldtk_neighbors(TileImport *io, Tilemap *map, Value neighbors)
{
    if (neighbors.kind == VALUE_NIL) {
        return NULL;
    }
    size_t count;
    if (!tile_json_count(io, neighbors, 65535, &count)) {
        return "invalid LDtk level neighbors";
    }
    for (size_t i = 0; i < count; ++i) {
        Value entry = tile_json_at(io, neighbors, i);
        TileNeighbor neighbor = {.iid = tile_json_text(io, entry, "levelIid"), .direction = tile_json_text(io, entry, "dir")};
        if (!tile_json_int(io, entry, "levelUid", -1, -1, INT32_MAX, &neighbor.uid) ||
            (!neighbor.iid.length && neighbor.uid < 0) || !neighbor.direction.length) {
            return "LDtk level neighbor needs an identifier and direction";
        }
        const char *failure = tilemap_add_neighbor(map, neighbor);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *ldtk_background(LdtkMap *context, Value root, Value level, Value header,
                                   TileLevelInfo *info)
{
    TileImport *io = context->io;
    const char *field = "__bgColor";
    Text color = level_text(io, level, header, field);
    if (!color.length) {
        field = "bgColor";
        color = level_text(io, level, header, field);
    }
    if (!color.length) {
        field = NULL;
        color = tile_json_text(io, root, "defaultLevelBgColor");
    }
    if (color.length) {
        if (color.length != 7 || !tile_import_color(color, &info->background_color)) {
            return level_error(context, level, field, "invalid LDtk level background color");
        }
        info->has_background_color = true;
    }
    info->background_path = level_text(io, level, header, "bgRelPath");
    info->background_mode = level_text(io, level, header, "bgPos");
    if (!info->background_path.length) {
        return NULL;
    }
    Vec2 pivot;
    if (!level_number(io, level, header, "bgPivotX", 0.5, &pivot.x)) {
        return level_error(context, level, "bgPivotX", "invalid LDtk background pivot");
    }
    if (!level_number(io, level, header, "bgPivotY", 0.5, &pivot.y)) {
        return level_error(context, level, "bgPivotY", "invalid LDtk background pivot");
    }
    info->background_pivot = (Vec2){fmax(0, fmin(1, pivot.x)), fmax(0, fmin(1, pivot.y))};
    Value placement = level_field(io, level, header, "__bgPos");
    info->background_scale = (Vec2){1, 1};
    if (placement.kind != VALUE_NIL &&
        (!tile_json_pair(io, tile_json_get(io, placement, "topLeftPx"), &info->background_position) ||
         !tile_json_pair(io, tile_json_get(io, placement, "scale"), &info->background_scale) ||
         !tile_json_rect(io, tile_json_get(io, placement, "cropRect"), &info->background_crop) ||
         info->background_scale.x <= 0 || info->background_scale.y <= 0 ||
         info->background_crop.width <= 0 || info->background_crop.height <= 0)) {
        return level_error(context, level, "__bgPos", "invalid LDtk level background placement");
    }
    const char *failure = tile_import_image(io, context->path, info->background_path, &info->background_image);
    if (!failure && placement.kind == VALUE_NIL) {
        ldtk_default_background_placement(info);
    }
    return level_error(context, level, "bgRelPath", failure);
}

static const char *ldtk_level_info(LdtkMap *context, Value root, Value level, Value header,
                                  Text external, int64_t width, int64_t height)
{
    TileImport *io = context->io;
    TileLevelInfo info = {
        .identifier = level_text(io, level, header, "identifier"), .iid = level_text(io, level, header, "iid"),
        .source_path = text_from_cstr(context->level_path),
        .external_path = external, .pixel_size = {(double)width, (double)height}, .format = TILE_IMPORT_LDTK,
    };
    info.name = info.identifier;
    int64_t x, y;
    const char *invalid = "invalid LDtk level UID or world position";
    if (!level_integer(io, level, header, "uid", -1, &info.uid) || info.uid < -1) {
        return level_error(context, level, "uid", invalid);
    }
    if (!level_integer(io, level, header, "worldX", 0, &x)) {
        return level_error(context, level, "worldX", invalid);
    }
    if (!level_integer(io, level, header, "worldY", 0, &y)) {
        return level_error(context, level, "worldY", invalid);
    }
    if (!level_integer(io, level, header, "worldDepth", 0, &info.world_depth)) {
        return level_error(context, level, "worldDepth", invalid);
    }
    info.world_position = (Vec2){(double)x, (double)y};
    const char *failure = ldtk_background(context, root, level, header, &info);
    if (!failure) {
        failure = tilemap_set_level_info(context->map, info);
    }
    if (failure) {
        image_destroy(info.background_image);
        return failure;
    }
    failure = ldtk_neighbors(io, context->map, level_field(io, level, header, "__neighbours"));
    return level_error(context, level, "__neighbours", failure);
}

static int64_t greatest_divisor(int64_t first, int64_t second)
{
    while (second) {
        int64_t remainder = first % second;
        first = second;
        second = remainder;
    }
    return first;
}

static const char *common_grid(TileImport *io, Value layers, size_t count, int64_t fallback, int64_t *result)
{
    *result = fallback;
    for (size_t i = 0; i < count; ++i) {
        Value layer = tile_json_at(io, layers, i);
        int64_t grid;
        if (!tile_json_int(io, layer, "__gridSize", fallback, 1, 16384, &grid)) {
            return "invalid LDtk layer grid size";
        }
        *result = greatest_divisor(*result, grid);
    }
    return NULL;
}

static const char *ldtk_metadata(TileImport *io, Tilemap *map, const LdtkSet *set, Value metadata)
{
    if (metadata.kind == VALUE_NIL) {
        return NULL;
    }
    size_t count;
    if (!tile_json_count(io, metadata, 65535, &count)) {
        return "invalid LDtk tileset custom data";
    }
    for (size_t i = 0; i < count; ++i) {
        Value entry = tile_json_at(io, metadata, i);
        int64_t local;
        Value data = tile_json_get(io, entry, "data");
        if (!tile_json_int(io, entry, "tileId", -1, 0, (int64_t)set->count - 1, &local) ||
            value_type(data) != TYPE_STRING) {
            return "invalid LDtk tile custom data entry";
        }
        Value properties;
        HeapStatus status = heap_make_dict(io->heap, TYPE_STRING, TYPE_ANY, false, io->frame, io->site, &properties);
        if (status != HEAP_OK) {
            return heap_status_message(status);
        }
        status = heap_dict_insert(io->heap, properties, value_string(text_from_cstr("data")), data, TYPE_INFER, false);
        const char *failure = status == HEAP_OK ? NULL : heap_status_message(status);
        Value encoded;
        if (!failure) {
            failure = json_encode(io->heap, properties, &encoded);
        }
        if (!failure) {
            failure = tilemap_set_properties(map, -1, set->first + local, value_string_text(encoded));
            value_release(encoded);
        }
        heap_free(io->heap, properties);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *ldtk_make_set(LdtkMap *context, Value source, Value layer, int64_t uid, LdtkSet *set)
{
    TileImport *io = context->io;
    Text filename = tile_json_text(io, source, "relPath");
    bool layer_path = !filename.length;
    if (layer_path) {
        filename = tile_json_text(io, layer, "__tilesetRelPath");
    }
    if (!filename.length && tile_json_text(io, source, "embedAtlas").length) {
        return "LDtk embedded editor atlases must be exported as an external image";
    }
    int64_t layer_grid;
    *set = (LdtkSet){.uid = uid};
    if (!tile_json_int(io, layer, "__gridSize", context->grid, 1, 16384, &layer_grid)) {
        return tile_import_error(io, context->level_path, "invalid LDtk tileset dimensions");
    }
    if (!tile_json_int(io, source, "tileGridSize", layer_grid, 1, 16384, &set->grid) ||
        !tile_json_int(io, source, "padding", 0, 0, 16384, &set->margin) ||
        !tile_json_int(io, source, "spacing", 0, 0, 16384, &set->spacing)) {
        return "invalid LDtk tileset dimensions";
    }
    Image *image;
    const char *failure = tile_import_image(io, context->path, filename, &image);
    if (failure) {
        return tile_import_error(io, layer_path ? context->level_path : context->path, failure);
    }
    ImageView size = image_view(image);
    set->columns = (size.width - 2 * set->margin + set->spacing) / (set->grid + set->spacing);
    size_t before = tilemap_tile_count(context->map);
    TilesetLayout layout = {(int)set->grid, (int)set->grid, (int)set->margin, (int)set->spacing,
                            {0, (double)(set->grid - context->grid)}};
    failure = tilemap_add_tileset(context->map, image, layout, &set->first);
    image_destroy(image);
    if (failure) {
        return failure;
    }
    set->count = tilemap_tile_count(context->map) - before;
    TileTilesetInfo info = {.name = tile_json_text(io, source, "identifier"), .image_path = filename,
        .image_size = {size.width, size.height}, .layout = layout, .uid = uid, .first_tile = set->first, .count = set->count};
    failure = tilemap_record_tileset(context->map, info);
    return failure ? failure : ldtk_metadata(io, context->map, set, tile_json_get(io, source, "customData"));
}

static const char *ldtk_tileset(LdtkMap *context, Value layer, const LdtkSet **result)
{
    TileImport *io = context->io;
    int64_t uid;
    if (!tile_json_int(io, layer, "__tilesetDefUid", -1, -1, INT32_MAX, &uid)) {
        return "invalid LDtk layer tileset UID";
    }
    if (uid >= 0) {
        for (size_t i = 0; i < context->set_count; ++i) {
            if (context->sets[i].uid == uid) {
                *result = context->sets + i;
                return NULL;
            }
        }
    }
    Value definitions = tile_json_get(io, context->definitions, "tilesets"), definition = {0};
    size_t count = 0;
    if (definitions.kind != VALUE_NIL && !tile_json_count(io, definitions, 65535, &count)) {
        return tile_import_error(io, context->path, "invalid LDtk tileset definitions");
    }
    for (size_t i = 0; i < count && uid >= 0; ++i) {
        Value candidate = tile_json_at(io, definitions, i);
        int64_t candidate_uid;
        if (!tile_json_int(io, candidate, "uid", -1, 0, INT32_MAX, &candidate_uid)) {
            return tile_import_error(io, context->path, "invalid LDtk tileset UID");
        }
        if (uid == candidate_uid) {
            definition = candidate;
            break;
        }
    }
    if (!reserve(&context->sets, &context->set_capacity, context->set_count + 1, sizeof *context->sets)) {
        return "out of memory importing LDtk tilesets";
    }
    LdtkSet *set = context->sets + context->set_count;
    const char *failure = ldtk_make_set(context, definition, layer, uid, set);
    if (failure) {
        return definition.kind == VALUE_DICT ? tile_import_error(io, context->path, failure) : failure;
    }
    ++context->set_count;
    *result = set;
    return NULL;
}

static const char *ldtk_tile_id(TileImport *io, Value entry, const LdtkSet *set, int64_t *result, uint8_t *opacity)
{
    Vec2 source;
    int64_t flip, id;
    double alpha;
    if (!tile_json_pair(io, tile_json_get(io, entry, "src"), &source) ||
        !tile_json_int(io, entry, "f", 0, 0, 3, &flip) ||
        !tile_json_number(io, entry, "a", 1, &alpha) || alpha < 0 || alpha > 1 ||
        source.x < (double)set->margin || source.y < (double)set->margin ||
        source.x > 16384 || source.y > 16384 || trunc(source.x) != source.x || trunc(source.y) != source.y) {
        return "invalid LDtk tile source, opacity or flip bits";
    }
    int64_t stride = set->grid + set->spacing;
    int64_t x = (int64_t)source.x - set->margin, y = (int64_t)source.y - set->margin;
    if (x % stride || y % stride || x / stride >= set->columns) {
        return "LDtk tile source does not align to the tileset";
    }
    id = x / stride + y / stride * set->columns;
    int64_t declared;
    if (id >= (int64_t)set->count || !tile_json_int(io, entry, "t", id, id, id, &declared)) {
        return "LDtk tile ID disagrees with its source rectangle";
    }
    *result = id + set->first;
    if (flip & 1) {
        *result |= TILEMAP_CELL_FLIP_X;
    }
    if (flip & 2) {
        *result |= TILEMAP_CELL_FLIP_Y;
    }
    *opacity = (uint8_t)lround(alpha * 255);
    return NULL;
}

static const char *ldtk_visual_tiles(LdtkMap *context, Value entries, size_t count, const LdtkSet *set,
                                     int64_t layer)
{
    TileImport *io = context->io;
    if (count > TILE_IMPORT_CELL_LIMIT - context->cells) {
        return "LDtk cell import limit exceeded";
    }
    context->cells += count;
    for (size_t i = 0; i < count; ++i) {
        Value entry = tile_json_at(io, entries, i);
        Vec2 position;
        if (!tile_json_pair(io, tile_json_get(io, entry, "px"), &position) || position.x < INT32_MIN ||
            position.y < INT32_MIN || position.x > INT32_MAX || position.y > INT32_MAX ||
            trunc(position.x) != position.x || trunc(position.y) != position.y) {
            return "invalid LDtk tile position";
        }
        int64_t px = (int64_t)position.x, py = (int64_t)position.y;
        int64_t x = (px < 0 ? px - context->grid + 1 : px) / context->grid;
        int64_t y = (py < 0 ? py - context->grid + 1 : py) / context->grid;
        int64_t id;
        uint8_t opacity;
        const char *failure = ldtk_tile_id(io, entry, set, &id, &opacity);
        if (failure) {
            return failure;
        }
        TilePlacement placement = {++context->order, (uint16_t)(px - x * context->grid),
                                   (uint16_t)(py - y * context->grid), opacity};
        failure = tilemap_insert_visual_cell(context->map, layer, x, y, (uint32_t)id, placement);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *ldtk_collision_tile(LdtkMap *context, int64_t value, int64_t *result)
{
    if (!context->solid[value]) {
        const char *failure = tilemap_add_tile(context->map, NULL, (Vec2){0, 0}, true, context->solid + value);
        if (failure) {
            return failure;
        }
        char json[32];
        int length = snprintf(json, sizeof json, "{\"value\":%lld}", (long long)value);
        if (length <= 0 || (size_t)length >= sizeof json) {
            return "cannot encode LDtk IntGrid value";
        }
        failure = tilemap_set_properties(context->map, -1, context->solid[value], (Text){json, (size_t)length});
        if (failure) {
            return failure;
        }
    }
    *result = context->solid[value];
    return NULL;
}

static const char *ldtk_collision_cells(LdtkMap *context, Value source, Value grid, TileLayerInfo info,
                                        int64_t layer, bool separate, TileLayerSource metadata)
{
    TileImport *io = context->io;
    size_t count;
    if (!tile_json_count(io, grid, TILE_IMPORT_CELL_LIMIT, &count)) {
        return "invalid LDtk IntGrid CSV";
    }
    if (!count) {
        return NULL;
    }
    int64_t width, height, grid_size;
    if (!tile_json_int(io, source, "__cWid", -1, 1, 1048576, &width) ||
        !tile_json_int(io, source, "__cHei", -1, 1, 1048576, &height) ||
        !tile_json_int(io, source, "__gridSize", context->grid, 1, 16384, &grid_size) ||
        (uint64_t)width * (uint64_t)height != count || grid_size % context->grid) {
        return "LDtk IntGrid dimensions disagree with its CSV";
    }
    if (separate) {
        char name[129];
        int length = snprintf(name, sizeof name, "%.*s [IntGrid]", (int)info.name.length, info.name.data);
        if (length <= 0 || (size_t)length >= sizeof name) {
            return "LDtk layer name is too long to add an IntGrid collision layer";
        }
        info.name = (Text){name, (size_t)length};
        info.visible = false;
        const char *failure = tilemap_add_layer(context->map, info, &layer);
        if (!failure) {
            metadata.iid = (Text){0};
            metadata.kind = TILE_LAYER_INT_GRID;
            failure = tilemap_set_layer_source(context->map, layer, metadata);
        }
        if (failure) {
            return failure;
        }
    }
    int64_t scale = grid_size / context->grid;
    Vec2 extent = tilemap_size(context->map);
    uint64_t writes = (uint64_t)scale * (uint64_t)scale * count;
    if (writes > TILE_IMPORT_CELL_LIMIT - context->cells) {
        return "LDtk IntGrid exceeds the cell import limit";
    }
    context->cells += (size_t)writes;
    for (size_t i = 0; i < count; ++i) {
        int64_t value;
        if (!value_as_integer(tile_json_at(io, grid, i), &value) || value < 0 || value > 255) {
            return "LDtk IntGrid values must be in 0..255";
        }
        if (!value) {
            continue;
        }
        int64_t tile;
        const char *failure = ldtk_collision_tile(context, value, &tile);
        if (failure) {
            return failure;
        }
        int64_t x = ((int64_t)i % width) * scale, y = ((int64_t)i / width) * scale;
        for (int64_t row = y; row < y + scale && row < (int64_t)extent.y; ++row) {
            for (int64_t column = x; column < x + scale && column < (int64_t)extent.x; ++column) {
                failure = tilemap_set_cell(context->map, layer, column, row, (uint32_t)tile);
                if (failure) {
                    return failure;
                }
            }
        }
    }
    return NULL;
}

static Text ldtk_layer_name(LdtkMap *context, Value source, int64_t uid)
{
    TileImport *io = context->io;
    Value definitions = tile_json_get(io, context->definitions, "layers");
    size_t count;
    if (uid >= 0 && tile_json_count(io, definitions, 65535, &count)) {
        for (size_t i = 0; i < count; ++i) {
            Value definition = tile_json_at(io, definitions, i);
            int64_t definition_uid;
            if (tile_json_int(io, definition, "uid", -1, -1, INT32_MAX, &definition_uid) && definition_uid == uid) {
                Text name = tile_json_text(io, definition, "identifier");
                if (name.length) {
                    return name;
                }
                break;
            }
        }
    }
    return tile_json_text(io, source, "__identifier");
}

static const char *ldtk_layer(LdtkMap *context, Value source)
{
    TileImport *io = context->io;
    int64_t uid;
    if (!tile_json_int(io, source, "layerDefUid", -1, -1, INT32_MAX, &uid)) {
        return "invalid LDtk layer grid information";
    }
    TileLayerInfo info = {.name = ldtk_layer_name(context, source, uid)};
    Vec2 offset;
    if (!tile_json_number(io, source, "pxOffsetX", 0, &offset.x) || !tile_json_number(io, source, "pxOffsetY", 0, &offset.y) ||
        !tile_json_number(io, source, "__pxTotalOffsetX", offset.x, &info.offset.x) ||
        !tile_json_number(io, source, "__pxTotalOffsetY", offset.y, &info.offset.y) ||
        !tile_json_number(io, source, "__opacity", 1, &info.opacity) ||
        !tile_json_bool(io, source, "visible", true, &info.visible) || !info.name.length) {
        return "invalid LDtk layer name, opacity, offset or visibility";
    }
    const TileLevelInfo *level = tilemap_level_info(context->map);
    int64_t width, height, grid_size;
    if (!tile_json_int(io, source, "__gridSize", context->grid, 1, 16384, &grid_size) ||
        !tile_json_int(io, source, "__cWid", (int64_t)ceil(level->pixel_size.x / (double)grid_size), 0, INT32_MAX, &width) ||
        !tile_json_int(io, source, "__cHei", (int64_t)ceil(level->pixel_size.y / (double)grid_size), 0, INT32_MAX, &height)) {
        return "invalid LDtk layer grid information";
    }
    Text type = tile_json_text(io, source, "__type");
    TileLayerKind kind = tile_text_is(type, "IntGrid") ? TILE_LAYER_INT_GRID :
                         tile_text_is(type, "Entities") ? TILE_LAYER_ENTITIES :
                         tile_text_is(type, "AutoLayer") ? TILE_LAYER_AUTO_TILES : TILE_LAYER_TILES;
    TileLayerSource metadata = {.iid = tile_json_text(io, source, "iid"), .definition_uid = uid, .parallax = {1, 1},
        .size = {(double)width, (double)height}, .cell_size = {(double)grid_size, (double)grid_size}, .kind = kind};
    int64_t base;
    const char *failure = tilemap_add_layer(context->map, info, &base);
    if (!failure) {
        failure = tilemap_set_layer_source(context->map, base, metadata);
    }
    if (failure) {
        return failure;
    }
    failure = tile_import_layer_data(io, context->map, base, tile_json_get(io, source, "entityInstances"));
    if (failure) {
        return failure;
    }
    Value grid = tile_json_get(io, source, "gridTiles"), automatic = tile_json_get(io, source, "autoLayerTiles");
    size_t grid_count = 0, auto_count = 0;
    if ((grid.kind != VALUE_NIL && !tile_json_count(io, grid, TILE_IMPORT_CELL_LIMIT, &grid_count)) ||
        (automatic.kind != VALUE_NIL && !tile_json_count(io, automatic, TILE_IMPORT_CELL_LIMIT, &auto_count))) {
        return "invalid LDtk tile instances array";
    }
    bool visual = grid_count || auto_count;
    if (visual) {
        const LdtkSet *set = NULL;
        failure = ldtk_tileset(context, source, &set);
        if (!failure) {
            failure = ldtk_visual_tiles(context, grid, grid_count, set, base);
            if (!failure) {
                failure = ldtk_visual_tiles(context, automatic, auto_count, set, base);
            }
        }
        if (failure) {
            return failure;
        }
    }
    Value collision = tile_json_get(io, source, "intGridCsv");
    return collision.kind == VALUE_NIL ? NULL : ldtk_collision_cells(context, source, collision, info, base, visual, metadata);
}

const char *tile_import_ldtk(TileImport *io, const char *path, Value root, Text selector,
                             bool automatic, bool unscaled, Tilemap **result)
{
    Value level;
    const char *failure = choose_level(io, path, root, selector, &level);
    if (failure) {
        return failure;
    }
    Value header = level;
    char *external_path = NULL;
    Value external = {0};
    Text filename = tile_json_text(io, level, "externalRelPath");
    if (tile_json_get(io, level, "layerInstances").kind == VALUE_NIL && filename.length) {
        failure = tile_import_path(path, filename, &external_path);
        if (!failure) {
            failure = tile_import_json(io, external_path, &external);
        }
        if (failure) {
            free(external_path);
            return tile_import_error(io, path, failure);
        }
        level = external;
    }
    LdtkMap context = {.io = io, .path = path, .level_path = external_path ? external_path : path,
                       .definitions = tile_json_get(io, root, "defs")};
    Value layers = tile_json_get(io, level, "layerInstances");
    int64_t width, height, fallback;
    size_t count;
    if (!tile_json_count(io, layers, 256, &count) ||
        !tile_json_int(io, level, "pxWid", -1, 1, INT32_MAX, &width) ||
        !tile_json_int(io, level, "pxHei", -1, 1, INT32_MAX, &height)) {
        failure = "invalid LDtk level layers or pixel dimensions";
    } else if (!tile_json_int(io, root, "defaultGridSize", count ? 0 : 1, 0, 16384, &fallback)) {
        failure = tile_import_error(io, path, "invalid LDtk level layers or pixel dimensions");
    }
    if (!failure) {
        failure = common_grid(io, layers, count, fallback, &context.grid);
    }
    if (!failure && !context.grid) {
        failure = tile_import_error(io, path, "LDtk level needs a positive layer or project grid size");
    }
    if (!failure) {
        int64_t columns = (width + context.grid - 1) / context.grid;
        int64_t rows = (height + context.grid - 1) / context.grid;
        failure = tilemap_create(columns, rows, context.grid, context.grid, TILEMAP_ORTHOGONAL, automatic, unscaled, &context.map);
    }
    if (!failure) {
        failure = ldtk_level_info(&context, root, level, header, filename, width, height);
    }
    if (!failure) {
        failure = tile_import_properties(io, context.map, -1, 0, level_field(io, level, header, "fieldInstances"),
                                         "__identifier", "__value");
        failure = level_error(&context, level, "fieldInstances", failure);
    }
    for (size_t i = !failure ? count : 0; i > 0 && !failure; --i) {
        failure = ldtk_layer(&context, tile_json_at(io, layers, i - 1));
    }
    failure = tile_import_error(io, context.level_path, failure);
    free(external_path);
    free(context.sets);
    if (external.kind == VALUE_DICT) {
        heap_free(io->heap, external);
    }
    if (failure) {
        tilemap_destroy(context.map);
    } else {
        tilemap_reset_dirty(context.map);
        *result = context.map;
    }
    return failure;
}
