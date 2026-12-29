#include "tile_import_internal.h"
#include "json.h"
#include "paths.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

Value tile_json_get(TileImport *importer, Value object, const char *name)
{
    Value field = {.kind = VALUE_NIL};
    if (object.kind == VALUE_DICT) {
        heap_dict_get(importer->heap, object, value_string(text_from_cstr(name)), &field);
    }
    return field;
}

Value tile_json_at(TileImport *importer, Value array, size_t index)
{
    Value field = {.kind = VALUE_NIL};
    heap_array_get(importer->heap, array, index, &field);
    return field;
}

bool tile_json_count(TileImport *importer, Value array, size_t limit, size_t *count)
{
    return array.kind == VALUE_ARRAY && heap_count(importer->heap, array, count) == HEAP_OK && *count <= limit;
}

bool tile_json_int(TileImport *importer, Value object, const char *name, int64_t fallback,
                   int64_t lower, int64_t upper, int64_t *result)
{
    Value value = tile_json_get(importer, object, name);
    *result = fallback;
    if (value.kind != VALUE_NIL && !value_as_integer(value, result)) {
        return false;
    }
    return *result >= lower && *result <= upper;
}

static bool number(Value value, double *result)
{
    Value decimal;
    if (value_coerce(value, TYPE_FLOAT, &decimal)) {
        return false;
    }
    *result = decimal.as.decimal;
    return isfinite(*result);
}

bool tile_json_number(TileImport *importer, Value object, const char *name, double fallback, double *result)
{
    Value value = tile_json_get(importer, object, name);
    *result = fallback;
    return value.kind == VALUE_NIL ? isfinite(fallback) : number(value, result);
}

bool tile_json_pair(TileImport *importer, Value array, Vec2 *result)
{
    size_t count;
    return tile_json_count(importer, array, 2, &count) && count == 2 &&
           number(tile_json_at(importer, array, 0), &result->x) && number(tile_json_at(importer, array, 1), &result->y);
}

bool tile_json_rect(TileImport *importer, Value array, Rect *result)
{
    size_t count;
    return tile_json_count(importer, array, 4, &count) && count == 4 &&
           number(tile_json_at(importer, array, 0), &result->x) && number(tile_json_at(importer, array, 1), &result->y) &&
           number(tile_json_at(importer, array, 2), &result->width) && number(tile_json_at(importer, array, 3), &result->height);
}

bool tile_json_bool(TileImport *importer, Value object, const char *name, bool fallback, bool *result)
{
    Value value = tile_json_get(importer, object, name);
    *result = value.kind == VALUE_BOOL ? value.as.boolean : fallback;
    return value.kind == VALUE_NIL || value.kind == VALUE_BOOL;
}

Text tile_json_text(TileImport *importer, Value object, const char *name)
{
    Value value = tile_json_get(importer, object, name);
    return value_type(value) == TYPE_STRING ? value_string_text(value) : (Text){0};
}

bool tile_text_is(Text text, const char *expected)
{
    return text_equal(text, text_from_cstr(expected));
}

bool tile_import_color(Text text, uint32_t *color)
{
    if ((text.length != 7 && text.length != 9) || text.data[0] != '#') {
        return false;
    }
    uint32_t packed = 0;
    for (size_t i = 1; i < text.length; ++i) {
        unsigned char ch = (unsigned char)text.data[i];
        unsigned digit;
        if (ch >= '0' && ch <= '9') {
            digit = ch - '0';
        } else if (ch >= 'A' && ch <= 'F') {
            digit = ch - 'A' + 10u;
        } else if (ch >= 'a' && ch <= 'f') {
            digit = ch - 'a' + 10u;
        } else {
            return false;
        }
        packed = (packed << 4) | digit;
    }
    *color = (packed << 8) | (text.length == 9 ? packed >> 24 : 255u);
    return true;
}

static const char *path_error(TileImport *io, Text path, const char *prefix, const char *location, const char *reason)
{
    // Reserve space for the VM operation, punctuation and the entire reason.
    size_t used = 40 + strlen(prefix) + strlen(location) + strlen(reason);
    size_t limit = used < sizeof io->error ? sizeof io->error - used : 0;
    Text name = path_diagnostic_suffix(path, limit);
    snprintf(io->error, sizeof io->error, "%s%s%.*s%s: %s", prefix, name.length == path.length ? "" : "...",
             (int)name.length, name.data, location, reason);
    return io->error;
}

const char *tile_import_detail(TileImport *io, Text path, const char *reason)
{
    return path_error(io, path, "", "", reason);
}

const char *tile_import_error(TileImport *io, const char *path, const char *failure)
{
    // A nested dependency has already supplied the more specific path.
    if (!failure || failure == io->error) {
        return failure;
    }
    return tile_import_detail(io, text_from_cstr(path), failure);
}

static const char *json_error(TileImport *io, const char *path, size_t offset, const char *reason)
{
    char location[40];
    snprintf(location, sizeof location, " at byte %zu", offset);
    return path_error(io, text_from_cstr(path), "", location, reason);
}

static const char *read_error(TileImport *io, const char *path, int status)
{
    return path_error(io, text_from_cstr(path), "cannot read ", "", strerror(status));
}

static const char *read_bytes(TileImport *io, const char *path, size_t limit, FileBytes *bytes)
{
    int status = vfs_read_file(io->vfs, path, limit, bytes);
    return status ? read_error(io, path, status) : NULL;
}

const char *tile_import_json(TileImport *importer, const char *path, Value *result)
{
    FileBytes bytes = {0};
    const char *failure = read_bytes(importer, path, TILE_IMPORT_LIMIT, &bytes);
    if (!failure) {
        size_t offset = 0;
        Text text = {(const char *)bytes.data, bytes.count};
        if (bytes.count >= 3 && memcmp(bytes.data, "\xef\xbb\xbf", 3) == 0) {
            text = (Text){text.data + 3, text.length - 3};
        }
        failure = json_parse(importer->heap, text, importer->frame, importer->site, result, &offset);
        if (failure) {
            failure = json_error(importer, path, offset, failure);
        } else if (result->kind != VALUE_DICT) {
            if (value_is_managed(*result)) {
                heap_free(importer->heap, *result);
            } else {
                value_release(*result);
            }
            *result = (Value){0};
            failure = tile_import_error(importer, path, "tilemap file needs a JSON object at its root");
        }
    }
    free(bytes.data);
    return failure;
}

const char *tile_import_projected_json(TileImport *importer, const char *path, JsonProjection project,
                                       void *context, Value *result)
{
    FileStream stream;
    int status = vfs_open(importer->vfs, path, FILE_MODE_READ, &stream);
    if (status) {
        return read_error(importer, path, status);
    }
    size_t offset = 0;
    const char *failure = json_read_projected(importer->heap, &stream, importer->frame, importer->site,
                                              project, context, result, &offset);
    status = file_close(&stream);
    if (failure) {
        return json_error(importer, path, offset, failure);
    }
    if (status || result->kind != VALUE_DICT) {
        if (value_is_managed(*result)) {
            heap_free(importer->heap, *result);
        } else {
            value_release(*result);
        }
        *result = (Value){0};
        return status ? read_error(importer, path, status) :
            tile_import_error(importer, path, "tilemap file needs a JSON object at its root");
    }
    return NULL;
}

const char *tile_import_path(const char *referrer, Text relative, char **result)
{
    if (!relative.length) {
        return "missing referenced tileset or level path";
    }
    char *normalized;
    const char *failure = path_normalize(relative, &normalized);
    if (failure) {
        return failure;
    }
    failure = path_root_length(normalized) ? "tilemap dependencies must use paths relative to the referring file" :
        path_join(path_dirname(referrer), text_from_cstr(normalized), result);
    free(normalized);
    return failure;
}

const char *tile_import_image(TileImport *importer, const char *referrer, Text relative, Image **result)
{
    char *path;
    const char *failure = tile_import_path(referrer, relative, &path);
    if (!failure) {
        FileBytes bytes = {0};
        failure = read_bytes(importer, path, IMAGE_FILE_LIMIT, &bytes);
        if (!failure) {
            failure = tile_import_error(importer, path, image_load(importer->images, bytes, result));
        }
        free(bytes.data);
        free(path);
    }
    return failure;
}

const char *tile_import_property_values(TileImport *importer, Value fields, const char *key_field,
                                        const char *value_field, Value *result)
{
    size_t count = 0;
    if (fields.kind != VALUE_NIL && !tile_json_count(importer, fields, 65535, &count)) {
        return "invalid tilemap properties array";
    }
    Value dictionary;
    HeapStatus status = heap_make_dict(importer->heap, TYPE_STRING, TYPE_ANY, false,
                                      importer->frame, importer->site, &dictionary);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value field = tile_json_at(importer, fields, i);
        Value key = tile_json_get(importer, field, key_field);
        if (value_type(key) != TYPE_STRING || !value_string_text(key).length) {
            failure = "tilemap property needs a nonempty name";
        } else {
            Value value = tile_json_get(importer, field, value_field);
            status = heap_dict_insert(importer->heap, dictionary, key, value, TYPE_INFER, false);
            if (status != HEAP_OK) {
                failure = heap_status_message(status);
            }
        }
    }
    if (failure) {
        heap_free(importer->heap, dictionary);
    } else {
        *result = dictionary;
    }
    return failure;
}

const char *tile_import_properties(TileImport *importer, Tilemap *map, int64_t layer, int64_t tile,
                                   Value fields, const char *key_field, const char *value_field)
{
    if (fields.kind == VALUE_NIL) {
        return NULL;
    }
    Value dictionary;
    const char *failure = tile_import_property_values(importer, fields, key_field, value_field, &dictionary);
    if (failure) {
        return failure;
    }
    Value encoded;
    failure = json_encode(importer->heap, dictionary, &encoded);
    if (!failure) {
        failure = tilemap_set_properties(map, layer, tile, value_string_text(encoded));
        value_release(encoded);
    }
    heap_free(importer->heap, dictionary);
    return failure;
}

const char *tile_import_layer_data(TileImport *importer, Tilemap *map, int64_t layer, Value entries)
{
    if (entries.kind == VALUE_NIL) {
        return NULL;
    }
    if (entries.kind != VALUE_ARRAY) {
        return "tilemap objects or entities must be an array";
    }
    Value encoded;
    const char *failure = json_encode(importer->heap, entries, &encoded);
    if (!failure) {
        failure = tilemap_set_layer_data(map, layer, value_string_text(encoded));
        value_release(encoded);
    }
    return failure;
}

const char *tile_import_load(TileImport *importer, Text source, TileImportFormat format, Text level,
                              bool automatic, bool unscaled, Tilemap **result)
{
    char *path;
    const char *failure = path_project(importer->vfs->root, source, &path);
    if (failure) {
        return failure;
    }
    Value root = {0};
    failure = tile_import_json(importer, path, &root);
    if (!failure) {
        if (format == TILE_IMPORT_AUTO) {
            bool ldtk = tile_json_get(importer, root, "defs").kind == VALUE_DICT ||
                tile_text_is(path_extension(path), "ldtk") || tile_text_is(path_extension(path), "ldtkl");
            format = ldtk ? TILE_IMPORT_LDTK : TILE_IMPORT_TILED;
        }
        if (format == TILE_IMPORT_TILED) {
            failure = level.length ? "level selection applies to LDtk projects" :
                tile_import_tiled(importer, path, root, automatic, unscaled, result);
        } else if (format == TILE_IMPORT_LDTK) {
            failure = tile_import_ldtk(importer, path, root, level, automatic, unscaled, result);
        } else {
            failure = "tilemap format must be tiled or ldtk";
        }
        heap_free(importer->heap, root);
    }
    free(path);
    return failure;
}
