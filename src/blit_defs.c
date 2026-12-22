#include "blit_defs.h"
#include "archive.h"
#include "game_value.h"
#include "json.h"
#include "paths.h"
#include "ui_asset.h"
#include "ui_contract.h"
#include "ui_workspace.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DEFS_LIMIT (4u * 1024 * 1024)

bool blit_defs_path(Text path)
{
    const char suffix[] = ".blitdefs";
    return path.length > sizeof suffix - 1 &&
           !memcmp(path.data + path.length - sizeof suffix + 1, suffix, sizeof suffix - 1);
}

static bool same_text(Value value, const char *name)
{
    return value_type(value) == TYPE_STRING && text_equal(value_string_text(value), text_from_cstr(name));
}

static const char *decode_values(Heap *heap, Value data, unsigned depth, Value *result)
{
    if (depth >= 64) return "definition value exceeds nesting limit";
    *result = data;
    if (data.kind != VALUE_DICT && data.kind != VALUE_ARRAY) return NULL;
    size_t count;
    if (heap_count(heap, data, &count) != HEAP_OK) return "invalid definition collection";
    Value tag = ui_contract_field(heap, data, "$type");
    if (tag.kind != VALUE_NIL) {
        Value value = ui_contract_field(heap, data, "value");
        if (count != 2) return "invalid typed definition value";
        if (same_text(tag, "color")) {
            Text color = value_type(value) == TYPE_STRING ? value_string_text(value) : (Text){0};
            if (color.length != 9 || color.data[0] != '#') return "definition color requires #RRGGBBAA";
            for (size_t i = 1; i < color.length; ++i)
                if (!strchr("0123456789abcdefABCDEF", color.data[i])) return "invalid definition color";
            *result = color_literal(color);
        } else {
            bool rect = same_text(tag, "rect");
            size_t length;
            double numbers[4];
            if ((!rect && !same_text(tag, "vec2")) || value.kind != VALUE_ARRAY ||
                heap_count(heap, value, &length) != HEAP_OK || length != (rect ? 4u : 2u))
                return "invalid typed definition geometry";
            for (size_t i = 0; i < length; ++i) {
                Value item, converted;
                if (heap_array_get(heap, value, i, &item) != HEAP_OK || value_coerce(item, TYPE_FLOAT, &converted) ||
                    !isfinite(converted.as.decimal)) return "invalid typed definition coordinate";
                numbers[i] = converted.as.decimal;
            }
            *result = rect ? (Value){VALUE_RECT, {.rect = {numbers[0], numbers[1], numbers[2], numbers[3]}}} :
                             (Value){VALUE_VEC2, {.vec2 = {numbers[0], numbers[1]}}};
        }
        return NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        HeapEntry entry;
        if (heap_entry(heap, data, i, &entry) != HEAP_OK) return "invalid definition collection entry";
        Value normalized;
        const char *failure = decode_values(heap, entry.value, depth + 1, &normalized);
        if (failure) return failure;
        if (normalized.kind == entry.value.kind) continue;
        HeapStatus status = data.kind == VALUE_DICT ? heap_dict_set(heap, data, entry.key, normalized, TYPE_ANY) :
                                                     heap_array_set(heap, data, i, normalized);
        if (status != HEAP_OK) return heap_status_message(status);
    }
    return NULL;
}

static const char *validate_resource(Heap *heap, Value data)
{
    int64_t version;
    Value id = ui_contract_field(heap, data, "id");
    Value version_value = ui_contract_field(heap, data, "version");
    if (data.kind != VALUE_DICT || !value_as_integer(version_value, &version) || version != 1 ||
        value_type(id) != TYPE_STRING || !value_string_text(id).length || value_string_text(id).length > 128 ||
        ui_contract_field(heap, data, "properties").kind != VALUE_NIL ||
        ui_contract_field(heap, data, "signals").kind != VALUE_NIL)
        return "invalid shared definition resource identity or version";
    Text identity = value_string_text(id);
    for (size_t i = 0; i < identity.length;) {
        size_t width = utf8_width(identity.data + i, identity.length - i);
        if (!width || !identity.data[i]) return "invalid shared definition resource identity";
        i += width;
    }
    return ui_contract_validate(heap, data, NULL);
}

static const char *read_definitions(const char *root, Text path, Heap *heap, uint64_t frame, AllocationSite site,
                                    Value *result, char *revision)
{
    if (!blit_defs_path(path) || !archive_path_valid(path)) return "expected a project-relative .blitdefs resource";
    char *file = file_project_asset_path(root, path);
    if (!file) return "cannot locate shared definition resource";
    FileBytes bytes = {0};
    int error = ui_asset_read_local(file, DEFS_LIMIT, &bytes);
    free(file);
    if (error) {
        free(bytes.data);
        return "cannot read shared definition resource";
    }
    Value data;
    size_t offset;
    const char *failure = json_parse(heap, (Text){(const char *)bytes.data, bytes.count}, frame, site, &data, &offset);
    if (!failure && revision) ui_asset_revision_bytes(&bytes, revision);
    free(bytes.data);
    if (failure) return failure;
    failure = decode_values(heap, data, 0, result);
    if (!failure) failure = validate_resource(heap, *result);
    if (failure) ui_contract_release_value(heap, data);
    return failure;
}

const char *blit_defs_read(const char *root, Text path, Heap *heap, uint64_t frame, AllocationSite site, Value *result)
{
    return read_definitions(root, path, heap, frame, site, result, NULL);
}

const char *blit_defs_resolve(const char *root, Text path, Text id, Heap *heap, Value *result, char **resolved,
                              char *revision)
{
    // The recorded location is the normal fast path. Discovery is needed only
    // when a definition has moved; hidden directories and links are excluded.
    *resolved = NULL;
    char *existing = file_project_asset_path(root, path);
    const char *failure = read_definitions(root, path, heap, 0, (AllocationSite){0}, result, revision);
    bool exists = existing != NULL;
    free(existing);
    if (failure && exists) return failure;
    if (!failure) {
        if (text_equal(value_string_text(ui_contract_field(heap, *result, "id")), id)) {
            *resolved = path_combine("", path);
            if (!*resolved) ui_contract_release_value(heap, *result);
            return *resolved ? NULL : "out of memory retaining shared definition path";
        }
        ui_contract_release_value(heap, *result);
    }
    FileNames candidates = {0};
    const char *error = ui_workspace_definition_files(root, &candidates);
    for (size_t i = 0; i < candidates.count && !error; ++i) {
        Text candidate_path = text_from_cstr(candidates.data[i]);
        Value candidate;
        char candidate_revision[UI_ASSET_REVISION_SIZE];
        if (read_definitions(root, candidate_path, heap, 0, (AllocationSite){0}, &candidate, candidate_revision)) continue;
        if (text_equal(value_string_text(ui_contract_field(heap, candidate, "id")), id)) {
            if (*resolved) error = "duplicate shared definition resource identity";
            else {
                *resolved = path_combine("", candidate_path);
                if (!*resolved) error = "out of memory retaining shared definition path";
                else {
                    *result = candidate;
                    memcpy(revision, candidate_revision, UI_ASSET_REVISION_SIZE);
                    candidate.kind = VALUE_NIL;
                }
            }
        }
        ui_contract_release_value(heap, candidate);
    }
    file_names_destroy(&candidates);
    if (error) {
        if (*resolved) ui_contract_release_value(heap, *result);
        free(*resolved);
        *resolved = NULL;
        return error;
    }
    return *resolved ? NULL : failure ? failure : "shared definition resource identity does not match";
}

static const char *encode_values(Heap *source, Value input, Heap *output, unsigned depth, Value *result);

static const char *append_encoded(Heap *heap, Value collection, Value key, Value value)
{
    HeapStatus status = collection.kind == VALUE_DICT ? heap_dict_insert(heap, collection, key, value, TYPE_ANY, true) :
                                                        heap_array_add(heap, collection, value, true);
    if (status != HEAP_OK) ui_contract_release_value(heap, value);
    else value_release(value);
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static const char *encode_values(Heap *source, Value input, Heap *output, unsigned depth, Value *result)
{
    if (depth >= 64) return "definition value exceeds nesting limit";
    bool compound = input.kind == VALUE_DICT || input.kind == VALUE_ARRAY;
    bool native = input.kind == VALUE_COLOR || input.kind == VALUE_VEC2 || input.kind == VALUE_RECT;
    if (!compound && !native) return ui_contract_copy_data(source, input, output, 0, (AllocationSite){0}, result);
    HeapStatus status = input.kind == VALUE_ARRAY ? heap_make_array(output, TYPE_ANY, 0, 0, (AllocationSite){0}, result) :
        heap_make_dict(output, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, result);
    if (status != HEAP_OK) return heap_status_message(status);
    const char *failure = NULL;
    if (native) {
        const char *tag = input.kind == VALUE_COLOR ? "color" : input.kind == VALUE_VEC2 ? "vec2" : "rect";
        failure = append_encoded(output, *result, value_string(text_from_cstr("$type")), value_string(text_from_cstr(tag)));
        Value value;
        char color[10];
        if (!failure && input.kind == VALUE_COLOR) {
            snprintf(color, sizeof color, "#%08x", input.as.color);
            failure = ui_contract_copy_data(source, value_string(text_from_cstr(color)), output, 0, (AllocationSite){0}, &value);
        } else if (!failure) {
            status = heap_make_array(output, TYPE_ANY, 0, 0, (AllocationSite){0}, &value);
            if (status != HEAP_OK) failure = heap_status_message(status);
            double coordinates[4];
            size_t count;
            if (input.kind == VALUE_VEC2) {
                coordinates[0] = input.as.vec2.x; coordinates[1] = input.as.vec2.y; count = 2;
            } else {
                coordinates[0] = input.as.rect.x; coordinates[1] = input.as.rect.y;
                coordinates[2] = input.as.rect.width; coordinates[3] = input.as.rect.height; count = 4;
            }
            for (size_t i = 0; i < count && !failure; ++i)
                failure = append_encoded(output, value, (Value){0}, (Value){VALUE_FLOAT, {.decimal = coordinates[i]}});
            if (failure && status == HEAP_OK) heap_free(output, value);
        }
        if (!failure) failure = append_encoded(output, *result, value_string(text_from_cstr("value")), value);
    } else {
        size_t count;
        if (heap_count(source, input, &count) != HEAP_OK) failure = "invalid definition collection";
        else for (size_t i = 0; i < count && !failure; ++i) {
            HeapEntry entry;
            Value item;
            if (heap_entry(source, input, i, &entry) != HEAP_OK) failure = "invalid definition collection entry";
            else {
                failure = encode_values(source, entry.value, output, depth + 1, &item);
                if (!failure) failure = append_encoded(output, *result, entry.key, item);
            }
        }
    }
    if (failure) heap_free(output, *result);
    return failure;
}

const char *blit_defs_encode(Heap *heap, Value definitions, Value *result)
{
    const char *failure = validate_resource(heap, definitions);
    if (failure) return failure;
    Heap scratch = {0};
    Value canonical, encoded;
    failure = ui_contract_copy_data(heap, definitions, &scratch, 0, (AllocationSite){0}, &canonical);
    if (!failure) failure = ui_contract_canonicalize(&scratch, canonical, canonical);
    if (!failure) failure = encode_values(&scratch, canonical, &scratch, 0, &encoded);
    if (!failure) failure = json_encode_pretty(&scratch, encoded, DEFS_LIMIT, result);
    heap_destroy(&scratch);
    return failure;
}
