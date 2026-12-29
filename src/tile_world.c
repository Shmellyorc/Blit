#include "tile_world.h"
#include "tile_import_internal.h"
#include "paths.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

enum { WORLD_LEVEL_LIMIT = 65535 };

struct TileWorld {
    char *path;
    TileImportFormat format;
    bool standalone;
    Arena arena;
    TileWorldLevel *levels;
    size_t count, capacity;
};

typedef enum { PROJECT_ROOT, PROJECT_LEVELS, PROJECT_WORLDS, PROJECT_WORLD, PROJECT_LEVEL } ProjectNode;

typedef struct {
    size_t group, ordinal;
    bool standalone;
} WorldSelection;

static bool key_in(Text key, const char *const *names, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (tile_text_is(key, names[i])) {
            return true;
        }
    }
    return false;
}

#define KEY_IN(key, names) key_in(key, names, sizeof names / sizeof *names)

static int world_projection(void *context, int parent, bool object, Text key, size_t index)
{
    const WorldSelection *selection = context;
    switch (parent) {
    case PROJECT_ROOT: {
        static const char *const root_fields[] = {
            "type", "iid", "dummyWorldIid", "identifier", "worldLayout", "defaultLevelBgColor", "maps", "patterns",
        };
        if (tile_text_is(key, "worlds")) {
            return !selection || selection->group != SIZE_MAX ? PROJECT_WORLDS : JSON_PROJECT_SKIP;
        }
        if (tile_text_is(key, "levels")) {
            return !selection || selection->group == SIZE_MAX ? PROJECT_LEVELS : JSON_PROJECT_SKIP;
        }
        if (selection && (selection->standalone || tile_text_is(key, "defs") || tile_text_is(key, "defaultGridSize"))) {
            return JSON_PROJECT_KEEP;
        }
        if (KEY_IN(key, root_fields)) {
            return JSON_PROJECT_KEEP;
        }
        break;
    }
    case PROJECT_WORLDS:
        return !object && (!selection || index == selection->group) ? PROJECT_WORLD : JSON_PROJECT_SKIP;
    case PROJECT_WORLD:
        if (tile_text_is(key, "levels")) {
            return PROJECT_LEVELS;
        }
        if (tile_text_is(key, "identifier") || tile_text_is(key, "iid") || tile_text_is(key, "worldLayout")) {
            return JSON_PROJECT_KEEP;
        }
        break;
    case PROJECT_LEVELS:
        return !object && (!selection || index == selection->ordinal) ?
            (selection ? JSON_PROJECT_KEEP : PROJECT_LEVEL) : JSON_PROJECT_SKIP;
    case PROJECT_LEVEL: break;
    default: return JSON_PROJECT_SKIP;
    }
    static const char *const level_fields[] = {
        "identifier", "iid", "uid", "worldX", "worldY", "worldDepth", "pxWid", "pxHei",
        "externalRelPath", "__neighbours", "__bgColor", "bgColor", "bgRelPath", "fieldInstances",
    };
    return KEY_IN(key, level_fields) ? JSON_PROJECT_KEEP : JSON_PROJECT_SKIP;
}

static int ldtk_header(void *context, int parent, bool object, Text key, size_t index)
{
    (void)context;
    (void)parent;
    (void)object;
    (void)index;
    return world_projection(NULL, PROJECT_LEVEL, true, key, 0);
}

static int tiled_header(void *context, int parent, bool object, Text key, size_t index)
{
    (void)context;
    (void)parent;
    (void)object;
    (void)index;
    static const char *const fields[] = {
        "type", "orientation", "width", "height", "tilewidth", "tileheight", "infinite", "backgroundcolor", "properties",
    };
    return KEY_IN(key, fields) ? JSON_PROJECT_KEEP : JSON_PROJECT_SKIP;
}

static bool retain_text(TileWorld *world, Text *text)
{
    if (!text->length) {
        *text = (Text){0};
        return true;
    }
    char *copy = arena_alloc(&world->arena, text->length);
    if (!copy) {
        return false;
    }
    memcpy(copy, text->data, text->length);
    text->data = copy;
    return true;
}

static const char *retain_level(TileWorld *world, TileWorldLevel level)
{
    if (world->count == WORLD_LEVEL_LIMIT) {
        return "world contains more than 65535 levels";
    }
    Text *texts[] = {&level.id, &level.identifier, &level.iid, &level.world_identifier, &level.world_iid,
        &level.file, &level.external, &level.background_path, &level.properties};
    for (size_t i = 0; i < sizeof texts / sizeof *texts; ++i) {
        if (!retain_text(world, texts[i])) {
            return "out of memory retaining world level metadata";
        }
    }
    if (!reserve(&world->levels, &world->capacity, world->count + 1, sizeof *world->levels)) {
        return "out of memory retaining world levels";
    }
    world->levels[world->count++] = level;
    return NULL;
}

static const char *color_metadata(Text color, TileWorldLevel *level)
{
    if (color.length) {
        if (!tile_import_color(color, &level->background_color)) {
            return "invalid world level background color";
        }
        level->has_background_color = true;
    }
    return NULL;
}

static Text ldtk_color(TileImport *io, Value source)
{
    Text color = tile_json_text(io, source, "__bgColor");
    return color.length ? color : tile_json_text(io, source, "bgColor");
}

static const char *ldtk_world_neighbors(TileImport *io, TileWorld *world, Value entries, TileWorldLevel *level)
{
    if (entries.kind == VALUE_NIL) {
        return NULL;
    }
    size_t count;
    if (!tile_json_count(io, entries, WORLD_LEVEL_LIMIT, &count)) {
        return "invalid LDtk world level neighbors";
    }
    if (!count) {
        return NULL;
    }
    TileNeighbor *neighbors = arena_alloc(&world->arena, count * sizeof *neighbors);
    if (!neighbors) {
        return "out of memory retaining world neighbors";
    }
    for (size_t i = 0; i < count; ++i) {
        Value entry = tile_json_at(io, entries, i);
        TileNeighbor neighbor = {.iid = tile_json_text(io, entry, "levelIid"),
                                 .direction = tile_json_text(io, entry, "dir")};
        if (!tile_json_int(io, entry, "levelUid", -1, -1, INT32_MAX, &neighbor.uid) ||
            (!neighbor.iid.length && neighbor.uid < 0) || !neighbor.direction.length) {
            return "LDtk world neighbor needs an identifier and direction";
        }
        if (!retain_text(world, &neighbor.iid) || !retain_text(world, &neighbor.direction)) {
            return "out of memory retaining world neighbor metadata";
        }
        neighbors[i] = neighbor;
    }
    level->neighbors = neighbors;
    level->neighbor_count = count;
    return NULL;
}

static const char *ldtk_level_entry(TileImport *io, TileWorld *world, Value source, TileWorldLevel level, Text fallback_color,
                                    Text layout, double *linear_offset)
{
    level.identifier = tile_json_text(io, source, "identifier");
    level.iid = tile_json_text(io, source, "iid");
    level.id = level.iid.length ? level.iid : level.identifier;
    level.external = tile_json_text(io, source, "externalRelPath");
    level.background_path = tile_json_text(io, source, "bgRelPath");
    Text name = path_basename(world->path);
    level.file = level.external.length ? level.external : name;
    int64_t width, height, x, y;
    if (source.kind != VALUE_DICT ||
        !tile_json_int(io, source, "pxWid", 0, 1, INT32_MAX, &width) ||
        !tile_json_int(io, source, "pxHei", 0, 1, INT32_MAX, &height) ||
        !tile_json_int(io, source, "worldX", 0, INT32_MIN, INT32_MAX, &x) ||
        !tile_json_int(io, source, "worldY", 0, INT32_MIN, INT32_MAX, &y) ||
        !tile_json_int(io, source, "uid", -1, -1, INT32_MAX, &level.uid) ||
        !tile_json_int(io, source, "worldDepth", 0, INT32_MIN, INT32_MAX, &level.depth)) {
        return "invalid LDtk world level dimensions or position";
    }
    if (!level.id.length) {
        level.id = level.identifier = name;
    }
    level.size = (Vec2){(double)width, (double)height};
    level.position = (Vec2){(double)x, (double)y};
    if (tile_text_is(layout, "LinearHorizontal")) {
        level.position = (Vec2){*linear_offset, 0};
        *linear_offset += level.size.x;
    } else if (tile_text_is(layout, "LinearVertical")) {
        level.position = (Vec2){0, *linear_offset};
        *linear_offset += level.size.y;
    }
    Text color = ldtk_color(io, source);
    const char *failure = color_metadata(color.length ? color : fallback_color, &level);
    Value neighbors = tile_json_get(io, source, "__neighbours");
    level.infer_neighbors = neighbors.kind == VALUE_NIL || tile_text_is(layout, "LinearHorizontal") ||
        tile_text_is(layout, "LinearVertical");
    if (!failure) {
        failure = ldtk_world_neighbors(io, world, neighbors, &level);
    }
    Value fields = tile_json_get(io, source, "fieldInstances");
    Value encoded = {0};
    if (!failure && fields.kind != VALUE_NIL) {
        Value properties;
        failure = tile_import_property_values(io, fields, "__identifier", "__value", &properties);
        if (!failure) {
            failure = json_encode(io->heap, properties, &encoded);
            heap_free(io->heap, properties);
            if (!failure) {
                level.properties = value_string_text(encoded);
            }
        }
    }
    if (!failure) {
        failure = retain_level(world, level);
    }
    value_release(encoded);
    return failure;
}

static const char *ldtk_world_group(TileImport *io, TileWorld *world, Value root, Value source, size_t group)
{
    Value entries = tile_json_get(io, source, "levels");
    if (entries.kind == VALUE_NIL) {
        return NULL;
    }
    size_t count;
    if (!tile_json_count(io, entries, WORLD_LEVEL_LIMIT, &count)) {
        return "invalid LDtk world levels";
    }
    TileWorldLevel level = {.group = group, .world_identifier = tile_json_text(io, source, "identifier"),
                            .world_iid = tile_json_text(io, source, "iid")};
    if (group == SIZE_MAX && !level.world_iid.length) {
        level.world_iid = tile_json_text(io, source, "dummyWorldIid");
    }
    Text layout = tile_json_text(io, source, "worldLayout"), color = tile_json_text(io, root, "defaultLevelBgColor");
    double offset = 0;
    for (size_t i = 0; i < count; ++i) {
        level.ordinal = i;
        const char *failure = ldtk_level_entry(io, world, tile_json_at(io, entries, i), level, color, layout, &offset);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *ldtk_catalog(TileImport *io, TileWorld *world, Value root)
{
    world->format = TILE_IMPORT_LDTK;
    if (tile_json_get(io, root, "pxWid").kind != VALUE_NIL) {
        world->standalone = true;
        double ignored = 0;
        return ldtk_level_entry(io, world, root, (TileWorldLevel){.group = SIZE_MAX}, (Text){0}, (Text){0}, &ignored);
    }
    const char *failure = ldtk_world_group(io, world, root, root, SIZE_MAX);
    Value groups = tile_json_get(io, root, "worlds");
    size_t count = 0;
    if (!failure && groups.kind != VALUE_NIL && !tile_json_count(io, groups, WORLD_LEVEL_LIMIT, &count)) {
        return "invalid LDtk worlds array";
    }
    for (size_t i = 0; !failure && i < count; ++i) {
        Value group = tile_json_at(io, groups, i);
        failure = group.kind == VALUE_DICT ? ldtk_world_group(io, world, root, group, i) : "invalid LDtk world entry";
    }
    return failure;
}

static Text filename_identifier(Text filename)
{
    Text base = path_basename(filename.data);
    Text extension = path_extension(filename.data);
    if (extension.length && extension.length < base.length) {
        base.length -= extension.length + 1;
    }
    return base;
}

static const char *tiled_level_entry(TileWorld *world, Text filename, Vec2 position, Vec2 size)
{
    char *path;
    const char *failure = path_normalize(filename, &path);
    if (failure) {
        return failure;
    }
    if (!*path || path_root_length(path)) {
        free(path);
        return "Tiled world maps need a relative filename";
    }
    Text file = text_from_cstr(path);
    TileWorldLevel level = {.id = file, .file = file, .identifier = filename_identifier(file), .uid = -1,
                            .position = position, .size = size, .group = SIZE_MAX, .infer_neighbors = true};
    failure = retain_level(world, level);
    free(path);
    return failure;
}

typedef struct {
    pcre2_code *code;
    pcre2_match_data *match;
    Vec2 multiplier, offset, size;
} TiledWorldPattern;

static void destroy_patterns(TiledWorldPattern *patterns, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        pcre2_match_data_free(patterns[i].match);
        pcre2_code_free(patterns[i].code);
    }
    free(patterns);
}

static const char *compile_pattern(TileImport *io, const char *path, Value entry, TiledWorldPattern *pattern)
{
    Text expression = tile_json_text(io, entry, "regexp");
    int64_t x, y, mx, my, width, height;
    if (entry.kind != VALUE_DICT || !expression.length ||
        !tile_json_int(io, entry, "multiplierX", 1, INT32_MIN + 1, INT32_MAX, &mx) || !mx ||
        !tile_json_int(io, entry, "multiplierY", 1, INT32_MIN + 1, INT32_MAX, &my) || !my ||
        !tile_json_int(io, entry, "offsetX", 0, INT32_MIN, INT32_MAX, &x) ||
        !tile_json_int(io, entry, "offsetY", 0, INT32_MIN, INT32_MAX, &y) ||
        !tile_json_int(io, entry, "mapWidth", llabs(mx), 1, INT32_MAX, &width) ||
        !tile_json_int(io, entry, "mapHeight", llabs(my), 1, INT32_MAX, &height)) {
        return "invalid Tiled world filename pattern or dimensions";
    }
    int error;
    PCRE2_SIZE offset;
    pattern->code = pcre2_compile((PCRE2_SPTR)expression.data, expression.length, PCRE2_UTF, &error, &offset, NULL);
    if (!pattern->code) {
        PCRE2_UCHAR message[160];
        if (pcre2_get_error_message(error, message, sizeof message) < 0) {
            return "invalid Tiled world filename pattern";
        }
        char reason[240];
        snprintf(reason, sizeof reason, "invalid Tiled world pattern at byte %zu: %s", (size_t)offset, (char *)message);
        return tile_import_error(io, path, reason);
    }
    uint32_t captures = 0;
    pcre2_pattern_info(pattern->code, PCRE2_INFO_CAPTURECOUNT, &captures);
    if (captures != 2) {
        return "Tiled world filename patterns need two coordinate captures";
    }
    pattern->match = pcre2_match_data_create_from_pattern(pattern->code, NULL);
    if (!pattern->match) {
        return "out of memory preparing Tiled filename pattern";
    }
    pattern->multiplier = (Vec2){(double)mx, (double)my};
    pattern->offset = (Vec2){(double)x, (double)y};
    pattern->size = (Vec2){(double)width, (double)height};
    return NULL;
}

static bool pattern_coordinate(Text filename, PCRE2_SIZE first, PCRE2_SIZE end, int64_t *value)
{
    if (first >= end || end > filename.length) {
        return false;
    }
    bool negative = filename.data[first] == '-';
    if (negative || filename.data[first] == '+') {
        ++first;
    }
    if (first == end) {
        return false;
    }
    int64_t magnitude = 0;
    for (size_t i = first; i < end; ++i) {
        int digit = filename.data[i] - '0';
        if (digit < 0 || digit > 9) {
            return false;
        }
        magnitude = magnitude * 10 + digit;
        if (magnitude > (int64_t)INT32_MAX + (int64_t)negative) {
            return false;
        }
    }
    *value = negative ? -magnitude : magnitude;
    return true;
}

static int compare_paths(const void *left, const void *right)
{
    const char *const *a = left, *const *b = right;
    return strcmp(*a, *b);
}

static int compare_world_files(const void *left, const void *right)
{
    const Text *a = left, *b = right;
    size_t length = a->length < b->length ? a->length : b->length;
    int order = memcmp(a->data, b->data, length);
    return order ? order : (a->length > b->length) - (a->length < b->length);
}

static const char *tiled_world_patterns(TileImport *io, TileWorld *world, Value entries)
{
    size_t count;
    if (!tile_json_count(io, entries, WORLD_LEVEL_LIMIT, &count)) {
        return "invalid Tiled world patterns array";
    }
    if (!count) {
        return NULL;
    }
    TiledWorldPattern *patterns = calloc(count, sizeof *patterns);
    if (!patterns) {
        return "out of memory preparing Tiled world patterns";
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        failure = compile_pattern(io, world->path, tile_json_at(io, entries, i), &patterns[i]);
    }
    FileNames files = {0};
    char *directory = NULL;
    Text *explicit_files = NULL;
    size_t explicit_count = world->count;
    pcre2_match_context *limits = NULL;
    if (!failure) {
        directory = path_directory(world->path);
        limits = pcre2_match_context_create(NULL);
        explicit_files = explicit_count ? malloc(explicit_count * sizeof *explicit_files) : NULL;
        if (!directory || !limits || (explicit_count && !explicit_files)) {
            failure = "out of memory enumerating Tiled world files";
        }
    }
    if (!failure) {
        int status = vfs_list(io->vfs, directory, &files);
        if (status) {
            char reason[256];
            snprintf(reason, sizeof reason, "cannot list Tiled world directory: %s", strerror(status));
            failure = tile_import_error(io, world->path, reason);
        }
    }
    if (!failure) {
        pcre2_set_match_limit(limits, 100000);
        pcre2_set_depth_limit(limits, 1000);
        if (files.count > 1) {
            qsort(files.data, files.count, sizeof *files.data, compare_paths);
        }
        for (size_t i = 0; i < explicit_count; ++i) {
            explicit_files[i] = world->levels[i].file;
        }
        if (explicit_count) {
            qsort(explicit_files, explicit_count, sizeof *explicit_files, compare_world_files);
        }
    }
    for (size_t i = 0; i < files.count && !failure; ++i) {
        Text filename = text_from_cstr(files.data[i]);
        if (explicit_count && bsearch(&filename, explicit_files, explicit_count, sizeof *explicit_files, compare_world_files)) {
            continue;
        }
        Text extension = path_extension(files.data[i]);
        if (!tile_text_is(extension, "tmj") && !tile_text_is(extension, "json") && !tile_text_is(extension, "tmx")) {
            continue;
        }
        char *path;
        failure = path_join(text_from_cstr(directory), filename, &path);
        if (failure) {
            break;
        }
        FileInfo info;
        int status = vfs_info(io->vfs, path, &info);
        free(path);
        if (status || info.kind != FILE_REGULAR) {
            continue;
        }
        for (size_t j = 0; j < count; ++j) {
            TiledWorldPattern pattern = patterns[j];
            int matches = pcre2_match(pattern.code, (PCRE2_SPTR)filename.data, filename.length, 0, 0, pattern.match, limits);
            if (matches == PCRE2_ERROR_NOMATCH) {
                continue;
            }
            if (matches < 0) {
                failure = "Tiled filename pattern matching failed or exceeded its limits";
                break;
            }
            const PCRE2_SIZE *capture = pcre2_get_ovector_pointer(pattern.match);
            int64_t x, y;
            if (matches != 3 || !pattern_coordinate(filename, capture[2], capture[3], &x) ||
                !pattern_coordinate(filename, capture[4], capture[5], &y)) {
                failure = "Tiled world pattern captures must be signed integer coordinates";
                break;
            }
            Vec2 position = {(double)x * pattern.multiplier.x + pattern.offset.x,
                             (double)y * pattern.multiplier.y + pattern.offset.y};
            if (!(fabs(position.x) <= INT32_MAX + 1.0 && fabs(position.y) <= INT32_MAX + 1.0)) {
                failure = "Tiled world pattern position exceeds the supported range";
            } else {
                failure = tiled_level_entry(world, filename, position, pattern.size);
            }
            break;
        }
    }
    free(directory);
    free(explicit_files);
    file_names_destroy(&files);
    pcre2_match_context_free(limits);
    destroy_patterns(patterns, count);
    return failure;
}

static const char *tiled_catalog(TileImport *io, TileWorld *world, Value root)
{
    world->format = TILE_IMPORT_TILED;
    Value maps = tile_json_get(io, root, "maps");
    size_t count = 0;
    if (maps.kind != VALUE_NIL && !tile_json_count(io, maps, WORLD_LEVEL_LIMIT, &count)) {
        return "invalid Tiled world maps array";
    }
    for (size_t i = 0; i < count; ++i) {
        Value entry = tile_json_at(io, maps, i);
        Text filename = tile_json_text(io, entry, "fileName");
        int64_t x, y, width, height;
        if (!filename.length ||
            !tile_json_int(io, entry, "x", 0, INT32_MIN, INT32_MAX, &x) ||
            !tile_json_int(io, entry, "y", 0, INT32_MIN, INT32_MAX, &y) ||
            !tile_json_int(io, entry, "width", 0, 0, INT32_MAX, &width) ||
            !tile_json_int(io, entry, "height", 0, 0, INT32_MAX, &height)) {
            return "invalid Tiled world map filename or bounds";
        }
        const char *failure = tiled_level_entry(world, filename, (Vec2){(double)x, (double)y},
                                                (Vec2){(double)width, (double)height});
        if (failure) {
            return failure;
        }
    }
    Value patterns = tile_json_get(io, root, "patterns");
    return patterns.kind == VALUE_NIL ? NULL : tiled_world_patterns(io, world, patterns);
}

void tile_world_destroy(TileWorld *world)
{
    free(world->levels);
    free(world->path);
    arena_destroy(&world->arena);
    free(world);
}

const char *tile_world_open(TileImport *io, Text path, TileWorld **result)
{
    TileWorld *world = calloc(1, sizeof *world);
    if (!world) {
        return "out of memory opening tile world";
    }
    const char *failure = path_project(io->vfs->root, path, &world->path);
    if (!failure) {
        Value root;
        failure = tile_import_projected_json(io, world->path, world_projection, NULL, &root);
        if (!failure) {
            Text type = tile_json_text(io, root, "type");
            if (tile_text_is(type, "world")) {
                failure = tiled_catalog(io, world, root);
            } else if (tile_json_get(io, root, "levels").kind != VALUE_NIL ||
                       tile_json_get(io, root, "worlds").kind != VALUE_NIL ||
                       tile_json_get(io, root, "pxWid").kind != VALUE_NIL) {
                failure = ldtk_catalog(io, world, root);
            } else {
                failure = "expected an LDtk project or Tiled world file";
            }
            failure = tile_import_error(io, world->path, failure);
            heap_free(io->heap, root);
        }
    }
    if (failure) {
        tile_world_destroy(world);
    } else {
        *result = world;
    }
    return failure;
}

const TileWorldLevel *tile_world_levels(const TileWorld *world, size_t *count)
{
    *count = world->count;
    return world->levels;
}

TileImportFormat tile_world_format(const TileWorld *world)
{
    return world->format;
}

const char *tile_world_select(const TileWorld *world, Value selector, size_t *index)
{
    if (value_type(selector) == TYPE_STRING) {
        Text text = value_string_text(selector);
        size_t match = SIZE_MAX, same_name = SIZE_MAX;
        bool ambiguous_name = false;
        for (size_t i = 0; i < world->count; ++i) {
            const TileWorldLevel *level = &world->levels[i];
            if (text_equal(text, level->id)) {
                if (match != SIZE_MAX) {
                    return "ambiguous world level identifier; select its index";
                }
                match = i;
            }
            if (text_equal(text, level->identifier)) {
                ambiguous_name |= same_name != SIZE_MAX;
                same_name = i;
            }
        }
        if (match != SIZE_MAX) {
            *index = match;
            return NULL;
        }
        if (ambiguous_name) {
            return "ambiguous world level name; select its ID or index";
        }
        if (same_name != SIZE_MAX) {
            *index = same_name;
            return NULL;
        }
        return "world level was not found";
    }
    int64_t value;
    if (!value_as_integer(selector, &value) || value < 0 || (uint64_t)value >= world->count) {
        return "world level must be a valid zero-based index or identifier";
    }
    *index = (size_t)value;
    return NULL;
}

static const char *read_property_snapshot(TileImport *io, Value source, const char *key, const char *field, Value *out)
{
    Value properties;
    const char *failure = tile_import_property_values(io, source, key, field, &properties);
    if (failure) {
        return failure;
    }
    Value encoded;
    failure = json_encode(io->heap, properties, &encoded);
    heap_free(io->heap, properties);
    if (!failure) {
        size_t offset;
        failure = json_parse(io->heap, value_string_text(encoded), io->frame, io->site, out, &offset);
        value_release(encoded);
    }
    return failure;
}

static const char *tiled_details(TileImport *io, Value root, TileWorldLevel *level, Value *properties)
{
    Text orientation = tile_json_text(io, root, "orientation");
    TilemapProjection projection;
    if (tile_text_is(orientation, "orthogonal")) {
        projection = TILEMAP_ORTHOGONAL;
    } else if (tile_text_is(orientation, "isometric")) {
        projection = TILEMAP_ISOMETRIC;
    } else {
        return "Tiled world map orientation must be orthogonal or isometric";
    }
    if (!level->size.x || !level->size.y) {
        int64_t width, height, tile_width, tile_height;
        bool infinite;
        if (!tile_json_int(io, root, "width", 0, 0, TILEMAP_COORDINATE_LIMIT, &width) ||
            !tile_json_int(io, root, "height", 0, 0, TILEMAP_COORDINATE_LIMIT, &height) ||
            !tile_json_int(io, root, "tilewidth", 0, 1, 16384, &tile_width) ||
            !tile_json_int(io, root, "tileheight", 0, 1, 16384, &tile_height) ||
            !tile_json_bool(io, root, "infinite", false, &infinite)) {
            return "invalid Tiled world map dimensions";
        }
        if (!infinite) {
            level->size = tilemap_extent_pixels(width, height, tile_width, tile_height, projection);
        }
    }
    const char *failure = color_metadata(tile_json_text(io, root, "backgroundcolor"), level);
    return failure ? failure : read_property_snapshot(io, tile_json_get(io, root, "properties"), "name", "value", properties);
}

static const char *ldtk_details(TileImport *io, Value root, TileWorldLevel *level, Value *properties)
{
    Text background = tile_json_text(io, root, "bgRelPath");
    if (background.length) {
        level->background_path = background;
    }
    const char *failure = color_metadata(ldtk_color(io, root), level);
    if (failure) {
        return failure;
    }
    Value fields = tile_json_get(io, root, "fieldInstances");
    if (fields.kind != VALUE_NIL) {
        return read_property_snapshot(io, fields, "__identifier", "__value", properties);
    }
    Text source = level->properties.length ? level->properties : text_from_cstr("{}");
    size_t offset;
    return json_parse(io->heap, source, io->frame, io->site, properties, &offset);
}

const char *tile_world_details(TileImport *io, const TileWorld *world, size_t index, TileWorldLevel *level,
                               Value *storage, Value *properties)
{
    *level = world->levels[index];
    *storage = (Value){0};
    Text file = world->format == TILE_IMPORT_TILED ? level->file : level->external;
    char *path = NULL;
    if (file.length) {
        const char *failure = tile_import_path(world->path, file, &path);
        if (failure) {
            return tile_import_error(io, world->path, failure);
        }
        if (world->format == TILE_IMPORT_TILED && tile_text_is(path_extension(path), "tmx")) {
            free(path);
            return tile_import_error(io, world->path, "Tiled world levels must reference maps exported as JSON");
        }
        JsonProjection project = world->format == TILE_IMPORT_TILED ? tiled_header : ldtk_header;
        failure = tile_import_projected_json(io, path, project, NULL, storage);
        if (failure) {
            free(path);
            return failure;
        }
    }
    const char *failure = world->format == TILE_IMPORT_TILED ? tiled_details(io, *storage, level, properties) :
        ldtk_details(io, *storage, level, properties);
    failure = tile_import_error(io, path ? path : world->path, failure);
    free(path);
    if (failure && storage->kind == VALUE_DICT) {
        heap_free(io->heap, *storage);
        *storage = (Value){0};
    }
    return failure;
}

static Text touching_direction(const TileWorldLevel *from, const TileWorldLevel *to)
{
    if (from->size.x <= 0 || from->size.y <= 0 || to->size.x <= 0 || to->size.y <= 0) {
        return (Text){0};
    }
    Vec2 p = from->position, q = to->position;
    double right = p.x + from->size.x, bottom = p.y + from->size.y;
    double other_right = q.x + to->size.x, other_bottom = q.y + to->size.y;
    if (q.x > right || p.x > other_right || q.y > bottom || p.y > other_bottom) {
        return (Text){0};
    }
    size_t x = other_right == p.x ? 0u : q.x == right ? 2u : 1u;
    size_t y = other_bottom == p.y ? 0u : q.y == bottom ? 2u : 1u;
    static const char *const directions[][3] = {{"nw", "n", "ne"}, {"w", "o", "e"}, {"sw", "s", "se"}};
    return text_from_cstr(directions[y][x]);
}

static size_t resolve_neighbor(const TileWorld *world, TileNeighbor neighbor, size_t group)
{
    size_t found = SIZE_MAX;
    bool ambiguous = false;
    for (size_t i = 0; i < world->count; ++i) {
        const TileWorldLevel *level = &world->levels[i];
        if (neighbor.iid.length && text_equal(neighbor.iid, level->iid)) {
            return i;
        }
        if (!neighbor.iid.length && level->uid == neighbor.uid) {
            if (level->group == group) {
                return i;
            }
            ambiguous |= found != SIZE_MAX;
            found = i;
        }
    }
    return ambiguous ? SIZE_MAX : found;
}

static TileWorldLink world_link(const TileWorld *world, size_t index, TileNeighbor neighbor)
{
    if (index != SIZE_MAX) {
        const TileWorldLevel *level = &world->levels[index];
        return (TileWorldLink){.id = level->id, .iid = level->iid, .direction = neighbor.direction,
                               .uid = level->uid, .index = index};
    }
    return (TileWorldLink){.id = neighbor.iid, .iid = neighbor.iid, .direction = neighbor.direction,
                           .uid = neighbor.uid, .index = SIZE_MAX};
}

const char *tile_world_neighbors(const TileWorld *world, size_t index, TileWorldLink **links, size_t *count)
{
    const TileWorldLevel *level = &world->levels[index];
    struct {
        TileWorldLink *data;
        size_t count, capacity;
    } output = {0};
    if (level->neighbor_count) {
        for (size_t i = 0; i < level->neighbor_count; ++i) {
            TileNeighbor neighbor = level->neighbors[i];
            size_t target = resolve_neighbor(world, neighbor, level->group);
            if (!VECTOR_PUSH(&output, world_link(world, target, neighbor))) {
                free(output.data);
                return "out of memory collecting authored world neighbors";
            }
        }
    } else if (level->infer_neighbors) {
        for (size_t i = 0; i < world->count; ++i) {
            const TileWorldLevel *other = &world->levels[i];
            if (i == index || level->group != other->group) {
                continue;
            }
            Text direction = touching_direction(level, other);
            if (direction.length && !VECTOR_PUSH(&output, world_link(world, i, ((TileNeighbor){.direction = direction})))) {
                free(output.data);
                return "out of memory collecting adjacent world levels";
            }
        }
    }
    *links = output.data;
    *count = output.count;
    return NULL;
}

static bool selected_ldtk_level(TileImport *io, const TileWorld *world, const TileWorldLevel *level, Value root)
{
    Value source = root;
    if (!world->standalone) {
        if (level->group != SIZE_MAX) {
            source = tile_json_at(io, tile_json_get(io, root, "worlds"), 0);
            if (level->world_iid.length && !text_equal(level->world_iid, tile_json_text(io, source, "iid"))) {
                return false;
            }
        }
        source = tile_json_at(io, tile_json_get(io, source, "levels"), 0);
    }
    Text name = tile_json_text(io, source, level->iid.length ? "iid" : "identifier");
    return source.kind == VALUE_DICT && (text_equal(name, level->id) || (!name.length && !level->iid.length));
}

const char *tile_world_load_level(TileImport *io, const TileWorld *world, size_t index,
                                 bool automatic, bool unscaled, Tilemap **result)
{
    const TileWorldLevel *level = &world->levels[index];
    Value root;
    const char *failure;
    if (world->format == TILE_IMPORT_LDTK) {
        WorldSelection selection = {.group = level->group, .ordinal = level->ordinal, .standalone = world->standalone};
        failure = tile_import_projected_json(io, world->path, world_projection, &selection, &root);
        if (!failure) {
            failure = selected_ldtk_level(io, world, level, root) ?
                tile_import_ldtk(io, world->path, root, (Text){0}, automatic, unscaled, result) :
                tile_import_error(io, world->path, "LDtk level no longer matches the catalog; reopen the world");
            heap_free(io->heap, root);
        }
    } else {
        char *path;
        failure = tile_import_path(world->path, level->file, &path);
        if (failure) {
            return tile_import_error(io, world->path, failure);
        }
        if (tile_text_is(path_extension(path), "tmx")) {
            free(path);
            return tile_import_error(io, world->path, "Tiled world levels must reference maps exported as JSON");
        }
        failure = tile_import_json(io, path, &root);
        if (!failure) {
            failure = tile_import_tiled(io, path, root, automatic, unscaled, result);
            heap_free(io->heap, root);
        }
        free(path);
    }
    if (!failure) {
        tilemap_place_level(*result, level->position, level->depth);
    }
    return failure;
}
