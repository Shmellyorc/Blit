#include "ui_blueprint_author.h"
#include "archive.h"
#include "ui_asset.h"
#include "ui_contract.h"
#include "blit_defs.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define AUTHOR_TABLE(type) struct { type *data; size_t count, capacity; }

const char *ui_blueprint_author_instance(UiAssets assets, UiBlueprintInstanceContext context, Text path,
                                         const FileBytes *compiled, bool authoring, Value *preview,
                                         char issue[UI_BLUEPRINT_ERROR_BYTES])
{
    UiPreparedBlueprint *prepared;
    const char *failure = compiled ? ui_blueprint_prepare_draft(assets, compiled, authoring, &prepared, issue) :
                                     ui_blueprint_prepare(assets, path, &prepared, issue);
    if (!failure) {
        Value node;
        failure = ui_blueprint_instantiate(prepared, context, &node, issue);
        if (!failure && preview) *preview = node;
        else if (!failure) heap_free(context.heap, node);
        ui_blueprint_release(prepared);
    }
    return failure;
}

typedef struct {
    UiBlueprint definition;
    uint32_t *strings, *resources, *patches;
} LinkedBlueprint;

typedef struct {
    Heap *heap;
    Heap indices;
    Value string_index, link_index;
    Arena storage;
    const char *root;
    Text path;
    bool authoring, tried_snapshot, requires_v3;
    uint32_t snapshot_next;
    Text source;
    LinkedBlueprint snapshot;
    UiBlueprintLookup lookup;
    void *lookup_context;
    StringBuilder *detail;
    const char *error;
    size_t string_bytes, storage_bytes;
    AUTHOR_TABLE(Text) strings;
    AUTHOR_TABLE(UiBlueprintResource) resources;
    AUTHOR_TABLE(UiBlueprintPatch) patches;
    AUTHOR_TABLE(UiBlueprintNode) nodes;
    AUTHOR_TABLE(UiBlueprintProperty) properties;
    AUTHOR_TABLE(UiBlueprintReference) refs;
    AUTHOR_TABLE(UiBlueprintComponent) components;
    AUTHOR_TABLE(LinkedBlueprint) links;
    AUTHOR_TABLE(FileBytes) blobs;
    AUTHOR_TABLE(UiBlueprintMetadata) metadata;
} BlueprintAuthor;

static bool author_error(BlueprintAuthor *author, const char *message)
{
    if (!author->error) author->error = message;
    return false;
}

static bool checked_heap(BlueprintAuthor *author, HeapStatus status)
{
    return status == HEAP_OK || author_error(author, heap_status_message(status));
}

static void *author_storage(BlueprintAuthor *author, size_t size)
{
    if (size > UI_BLUEPRINT_STORAGE_LIMIT - author->storage_bytes) {
        author_error(author, "UI blueprint exceeds its authoring storage limit");
        return NULL;
    }
    void *result = arena_alloc(&author->storage, size);
    if (result) author->storage_bytes += size;
    return result;
}

static bool string_field(BlueprintAuthor *author, Value value, Text *text, const char *message)
{
    if (value_type(value) != TYPE_STRING) return author_error(author, message);
    *text = value_string_text(value);
    return true;
}

static bool same_key(Text text, const char *key)
{
    return text_equal(text, text_from_cstr(key));
}

static bool intern_string(BlueprintAuthor *author, Text text, uint32_t *result)
{
    Value key = value_string(text), found;
    if (!checked_heap(author, heap_dict_get(&author->indices, author->string_index, key, &found))) return false;
    if (found.kind == VALUE_INT) {
        *result = (uint32_t)found.as.integer;
        return true;
    }
    if (author->strings.count >= UI_BLUEPRINT_STRING_LIMIT || text.length > 65536 ||
        text.length > UI_BLUEPRINT_SIZE_LIMIT - author->string_bytes)
        return author_error(author, "UI blueprint exceeds its authored string limits");
    char *copy = author_storage(author, text.length + 1);
    if (!copy) return author_error(author, "out of memory interning UI blueprint string");
    if (text.length) memcpy(copy, text.data, text.length);
    Text retained = {copy, text.length};
    Value index = {.kind = VALUE_INT, .as.integer = (int64_t)author->strings.count};
    *result = (uint32_t)index.as.integer;
    author->string_bytes += text.length;
    if (!VECTOR_PUSH(&author->strings, retained)) return author_error(author, "out of memory indexing UI blueprint strings");
    return checked_heap(author, heap_dict_set(&author->indices, author->string_index, value_string(retained), index, TYPE_INT));
}

static bool intern_asset(BlueprintAuthor *author, Text text, uint32_t *result)
{
    return (archive_path_valid(text) || author_error(author, "blueprint asset paths must be project-relative")) &&
           intern_string(author, text, result);
}

static bool array_count(BlueprintAuthor *author, Value value, size_t limit, size_t *count)
{
    if (value.kind != VALUE_ARRAY) return author_error(author, "blueprint field requires an array");
    return checked_heap(author, heap_count(author->heap, value, count)) &&
           (*count <= limit || author_error(author, "blueprint array exceeds its entry limit"));
}

static bool each_field(BlueprintAuthor *author, Value dictionary, HeapEntry *entry, size_t index)
{
    return checked_heap(author, heap_entry(author->heap, dictionary, index, entry)) &&
           (value_type(entry->key) == TYPE_STRING || author_error(author, "blueprint field names must be strings"));
}

static bool table_size(BlueprintAuthor *author, Value dictionary, size_t *size)
{
    return (dictionary.kind == VALUE_DICT || author_error(author, "blueprint record requires a dictionary")) &&
           checked_heap(author, heap_count(author->heap, dictionary, size));
}

static bool resource_record(BlueprintAuthor *author, UiBlueprintResource resource, uint32_t *result)
{
    for (size_t i = 0; i < author->resources.count; ++i) {
        UiBlueprintResource old = author->resources.data[i];
        if (old.kind == resource.kind && old.path == resource.path && old.has_region == resource.has_region &&
            (!old.has_region || (old.region.x == resource.region.x && old.region.y == resource.region.y &&
                                 old.region.width == resource.region.width && old.region.height == resource.region.height))) {
            *result = (uint32_t)i;
            return true;
        }
    }
    if (author->resources.count >= UI_BLUEPRINT_STRING_LIMIT)
        return author_error(author, "UI blueprint exceeds its resource limit");
    if (!author->authoring) {
        Text path = author->strings.data[resource.path];
        char *file = file_project_asset_path(author->root, path);
        if (!file) {
            string_builder_append(author->detail, path);
            return author_error(author, "cannot resolve UI blueprint resource");
        }
        free(file);
    }
    *result = (uint32_t)author->resources.count;
    return VECTOR_PUSH(&author->resources, resource) || author_error(author, "out of memory storing blueprint resource");
}

static const char *contract_resource(void *context, bool image, Text path, Rect region, bool has_region)
{
    BlueprintAuthor *author = context;
    UiBlueprintResource resource = {.kind = image ? UI_BLUEPRINT_IMAGE : UI_BLUEPRINT_FILE,
                                    .region = region, .has_region = has_region};
    uint32_t index;
    if (!intern_asset(author, path, &resource.path) || !resource_record(author, resource, &index))
        return author->error;
    return NULL;
}

static bool append_metadata(BlueprintAuthor *author, uint32_t node, UiBlueprintMetadataKind kind, FileBytes bytes)
{
    uint32_t blob = 0;
    for (; blob < author->blobs.count; ++blob) {
        FileBytes existing = author->blobs.data[blob];
        if (existing.count == bytes.count && !memcmp(existing.data, bytes.data, bytes.count)) break;
    }
    if (blob == author->blobs.count) {
        uint8_t *data = author_storage(author, bytes.count);
        if (!data) return author_error(author, "out of memory copying component metadata");
        memcpy(data, bytes.data, bytes.count);
        if (!VECTOR_PUSH(&author->blobs, ((FileBytes){.data = data, .count = bytes.count})))
            return author_error(author, "out of memory storing component metadata");
    }
    author->requires_v3 = true;
    return VECTOR_PUSH(&author->metadata, ((UiBlueprintMetadata){.node = node, .blob = blob, .kind = kind})) ||
           author_error(author, "out of memory indexing component metadata");
}

static bool append_metadata_heap(BlueprintAuthor *author, Heap *heap, uint32_t node, UiBlueprintMetadataKind kind, Value value)
{
    if (value.kind == VALUE_NIL) return true;
    FileBytes bytes = {0};
    const char *error = ui_contract_encode(heap, value, &bytes);
    bool success = error ? author_error(author, error) : append_metadata(author, node, kind, bytes);
    free(bytes.data);
    return success;
}

static bool append_metadata_value(BlueprintAuthor *author, uint32_t node, UiBlueprintMetadataKind kind, Value value)
{
    return append_metadata_heap(author, author->heap, node, kind, value);
}

static const char *merge_schemas(Heap *heap, Value contract, Value resource, const char *field)
{
    Value from = ui_contract_field(heap, resource, field);
    if (from.kind == VALUE_NIL) return NULL;
    Value into = ui_contract_field(heap, contract, field);
    HeapStatus status = HEAP_OK;
    if (into.kind == VALUE_NIL) {
        status = heap_make_array(heap, TYPE_ANY, 0, 0, (AllocationSite){0}, &into);
        if (!status) status = heap_dict_set(heap, contract, value_string(text_from_cstr(field)), into, TYPE_ANY);
    }
    if (status != HEAP_OK) return heap_status_message(status);
    size_t count;
    if (from.kind != VALUE_ARRAY || into.kind != VALUE_ARRAY || heap_count(heap, from, &count) != HEAP_OK)
        return "invalid shared schema list";
    for (size_t i = 0; i < count; ++i) {
        Value entry, copy;
        status = heap_array_get(heap, from, i, &entry);
        if (status != HEAP_OK) return heap_status_message(status);
        const char *failure = ui_contract_copy_data(heap, entry, heap, 0, (AllocationSite){0}, &copy);
        if (failure) return failure;
        status = heap_array_add(heap, into, copy, true);
        if (status != HEAP_OK) {
            ui_contract_release_value(heap, copy);
            return heap_status_message(status);
        }
        value_release(copy);
    }
    return NULL;
}

static const char *save_schema_ids(Heap *heap, Value resource, Value reference, const char *field)
{
    Value from = ui_contract_field(heap, resource, field), ids;
    size_t count = 0;
    if (from.kind == VALUE_ARRAY) heap_count(heap, from, &count);
    HeapStatus status = heap_make_array(heap, TYPE_ANY, 0, 0, (AllocationSite){0}, &ids);
    if (status != HEAP_OK) return heap_status_message(status);
    for (size_t i = 0; i < count && status == HEAP_OK; ++i) {
        Value schema;
        status = heap_array_get(heap, from, i, &schema);
        if (status == HEAP_OK) status = heap_array_add(heap, ids, ui_contract_field(heap, schema, "id"), false);
    }
    if (status == HEAP_OK) status = heap_dict_set(heap, reference, value_string(text_from_cstr(field)), ids, TYPE_ANY);
    if (status != HEAP_OK) heap_free(heap, ids);
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static const char *restore_schema_ids(Heap *heap, Value saved, Value reference, Value resource, const char *field)
{
    Value ids = ui_contract_field(heap, reference, field), schemas = ui_contract_field(heap, saved, field), result;
    size_t count;
    if (ids.kind != VALUE_ARRAY || heap_count(heap, ids, &count) != HEAP_OK) return "shared definition snapshot is unavailable";
    HeapStatus status = heap_make_array(heap, TYPE_ANY, 0, 0, (AllocationSite){0}, &result);
    if (status != HEAP_OK) return heap_status_message(status);
    const char *failure = NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value id, schema, copy;
        heap_array_get(heap, ids, i, &id);
        schema = ui_contract_find_id(heap, schemas, value_string_text(id));
        if (schema.kind != VALUE_DICT) failure = "shared definition snapshot is incomplete";
        else {
            failure = ui_contract_copy_data(heap, schema, heap, 0, (AllocationSite){0}, &copy);
            if (!failure) {
                status = heap_array_add(heap, result, copy, true);
                if (status != HEAP_OK) {
                    failure = heap_status_message(status);
                    ui_contract_release_value(heap, copy);
                } else value_release(copy);
            }
        }
    }
    if (!failure) {
        status = heap_dict_set(heap, resource, value_string(text_from_cstr(field)), result, TYPE_ANY);
        if (status != HEAP_OK) failure = heap_status_message(status);
    }
    if (failure) heap_free(heap, result);
    return failure;
}

static bool recover_shared_resource(BlueprintAuthor *author, Heap *heap, uint32_t node, Value id, Value *resource,
                                     char revision[UI_ASSET_REVISION_SIZE])
{
    UiBlueprint saved = {0};
    if (ui_blueprint_read_project(author->root, author->source, &saved)) return false;
    const FileBytes *bytes = ui_blueprint_metadata(&saved, node, UI_BLUEPRINT_CONTRACT);
    Value contract;
    const char *failure = bytes ? ui_contract_decode(bytes, heap, 0, (AllocationSite){0}, &contract) :
                                  "shared definition snapshot is unavailable";
    ui_blueprint_destroy(&saved);
    if (failure) return false;
    Value reference = ui_contract_find_id(heap, ui_contract_field(heap, contract, "shared"), value_string_text(id));
    if (reference.kind != VALUE_DICT) return false;
    Value recorded = ui_contract_field(heap, reference, "revision");
    Text text = value_type(recorded) == TYPE_STRING ? value_string_text(recorded) : (Text){0};
    if (text.length == UI_ASSET_REVISION_SIZE - 1) {
        memcpy(revision, text.data, text.length);
        revision[text.length] = 0;
    } else revision[0] = 0;
    HeapStatus status = heap_make_dict(heap, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, resource);
    if (status != HEAP_OK) return false;
    failure = restore_schema_ids(heap, contract, reference, *resource, "enums");
    if (!failure) failure = restore_schema_ids(heap, contract, reference, *resource, "dictionaries");
    if (failure) heap_free(heap, *resource);
    return !failure;
}

static const char *merge_shared_contract(BlueprintAuthor *author, Heap *heap, uint32_t node, Value source, Value merged)
{
    Value refs = ui_contract_field(heap, source, "shared");
    if (refs.kind == VALUE_NIL) return NULL;
    size_t count;
    if (refs.kind != VALUE_ARRAY || heap_count(heap, refs, &count) != HEAP_OK || count > 4096)
        return "invalid shared definition references";
    Value seen;
    HeapStatus status = heap_make_dict(heap, TYPE_STRING, TYPE_ANY, false, 0, (AllocationSite){0}, &seen);
    if (status != HEAP_OK) return heap_status_message(status);
    const char *failure = NULL;
    Value compiled_refs = ui_contract_field(heap, merged, "shared");
    for (size_t i = 0; i < count && !failure; ++i) {
        Value ref, compiled_ref;
        heap_array_get(heap, refs, i, &ref);
        heap_array_get(heap, compiled_refs, i, &compiled_ref);
        Value path = ui_contract_field(heap, ref, "path"), id = ui_contract_field(heap, ref, "id");
        bool present;
        if (value_type(path) != TYPE_STRING || value_type(id) != TYPE_STRING ||
            !blit_defs_path(value_string_text(path)) || !archive_path_valid(value_string_text(path)) || !value_string_text(id).length) {
            failure = "invalid shared definition reference";
            break;
        }
        status = heap_dict_contains(heap, seen, id, &present);
        if (status != HEAP_OK || present) {
            failure = status != HEAP_OK ? heap_status_message(status) : "duplicate shared resource identity in contract";
            break;
        }
        status = heap_dict_set(heap, seen, id, value_bool(true), TYPE_ANY);
        if (status != HEAP_OK) {
            failure = heap_status_message(status);
            break;
        }
        Value resource;
        char *resolved = NULL;
        char revision[UI_ASSET_REVISION_SIZE] = {0};
        failure = blit_defs_resolve(author->root, value_string_text(path), value_string_text(id), heap, &resource, &resolved, revision);
        if (failure && author->authoring && recover_shared_resource(author, heap, node, id, &resource, revision)) {
            resolved = path_combine("", value_string_text(path));
            if (resolved) failure = NULL;
        }
        if (failure) {
            string_builder_append(author->detail, value_string_text(path));
            break;
        }
        Text resolved_path = text_from_cstr(resolved);
        UiBlueprintResource record = {.kind = UI_BLUEPRINT_DEFINITIONS};
        uint32_t index;
        if (!intern_asset(author, resolved_path, &record.path) || !resource_record(author, record, &index))
            failure = author->error;
        if (!failure && !text_equal(value_string_text(path), resolved_path)) {
            Value replacement;
            failure = ui_contract_copy_data(heap, value_string(resolved_path), heap, 0, (AllocationSite){0}, &replacement);
            if (!failure) {
                status = heap_dict_set(heap, ref, value_string(text_from_cstr("path")), replacement, TYPE_ANY);
                if (status == HEAP_OK) status = heap_dict_set(heap, compiled_ref, value_string(text_from_cstr("path")), replacement, TYPE_ANY);
                value_release(replacement);
                if (status != HEAP_OK) failure = heap_status_message(status);
            }
        }
        if (!failure) {
            Value digest;
            failure = ui_contract_copy_data(heap, value_string(text_from_cstr(revision)), heap, 0, (AllocationSite){0}, &digest);
            if (!failure) {
                status = heap_dict_set(heap, compiled_ref, value_string(text_from_cstr("revision")), digest, TYPE_ANY);
                value_release(digest);
                if (status != HEAP_OK) failure = heap_status_message(status);
            }
        }
        if (!failure) failure = save_schema_ids(heap, resource, compiled_ref, "enums");
        if (!failure) failure = save_schema_ids(heap, resource, compiled_ref, "dictionaries");
        if (!failure) failure = merge_schemas(heap, merged, resource, "enums");
        if (!failure) failure = merge_schemas(heap, merged, resource, "dictionaries");
        ui_contract_release_value(heap, resource);
        free(resolved);
    }
    heap_free(heap, seen);
    return failure;
}

static bool append_contract(BlueprintAuthor *author, uint32_t node, Value contract)
{
    if (contract.kind == VALUE_NIL) return true;
    Heap heap = {0};
    Value source, merged;
    const char *error = ui_contract_copy_data(author->heap, contract, &heap, 0, (AllocationSite){0}, &source);
    if (!error) error = ui_contract_copy_data(&heap, source, &heap, 0, (AllocationSite){0}, &merged);
    if (!error) error = merge_shared_contract(author, &heap, node, source, merged);
    if (!error) error = ui_contract_validate(&heap, merged, author->detail);
    if (!error) error = ui_contract_canonicalize(&heap, source, merged);
    if (!error) error = ui_contract_canonicalize(&heap, merged, merged);
    if (!error) error = ui_contract_visit_resources(&heap, merged, contract_resource, author);
    bool ok = error ? author_error(author, error) : append_metadata_heap(author, &heap, node, UI_BLUEPRINT_CONTRACT, merged);
    if (ok && ui_contract_field(&heap, source, "shared").kind != VALUE_NIL)
        ok = append_metadata_heap(author, &heap, node, UI_BLUEPRINT_CONTRACT_SOURCE, source);
    heap_destroy(&heap);
    return ok;
}

static bool append_overrides(BlueprintAuthor *author, const UiBlueprint *definition, uint32_t scope, uint32_t node, Value overrides)
{
    if (overrides.kind == VALUE_NIL) return true;
    size_t count;
    if (!table_size(author, overrides, &count)) return false;
    if (!count) return append_metadata_value(author, node, UI_BLUEPRINT_OVERRIDES, overrides);
    const FileBytes *bytes = ui_blueprint_metadata(definition, scope, UI_BLUEPRINT_CONTRACT);
    if (!bytes) return author_error(author, "component has no public properties to override");
    Heap schema = {0}, scratch = {0};
    Value contract;
    const char *error = ui_contract_decode(bytes, &schema, 0, (AllocationSite){0}, &contract);
    Value canonical;
    if (!error) {
        HeapStatus status = heap_make_dict(&scratch, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &canonical);
        if (status != HEAP_OK) error = heap_status_message(status);
    }
    if (!error) {
        UiContractContext context = {.schema_heap = &schema, .contract = contract, .output_heap = &scratch, .stable_keys = true};
        Value properties = ui_contract_field(&schema, contract, "properties");
        for (size_t i = 0; i < count && !error; ++i) {
            HeapEntry entry;
            if (!each_field(author, overrides, &entry, i)) break;
            Value property = ui_contract_find_id(&schema, properties, value_string_text(entry.key));
            if (property.kind != VALUE_DICT) error = "component override references a removed property";
            else {
                Value normalized;
                error = ui_contract_copy_value(context, property, author->heap, entry.value, &normalized);
                if (!error) {
                    error = ui_contract_visit_value(context, property, &scratch, normalized, contract_resource, author);
                    if (!error) {
                        HeapStatus status = heap_dict_set(&scratch, canonical, entry.key, normalized, TYPE_ANY);
                        if (status != HEAP_OK) error = heap_status_message(status);
                    }
                    if (error) ui_contract_release_value(&scratch, normalized);
                    else value_release(normalized);
                }
            }
            if (error) string_builder_append(author->detail, value_string_text(entry.key));
        }
    }
    bool ok = error ? author_error(author, error) :
              !author->error && append_metadata_heap(author, &scratch, node, UI_BLUEPRINT_OVERRIDES, canonical);
    heap_destroy(&scratch);
    heap_destroy(&schema);
    return ok;
}

static bool read_resource(BlueprintAuthor *author, Value value, UiBlueprintResourceKind kind, uint32_t *result)
{
    UiBlueprintResource resource = {.kind = kind};
    Value path = value;
    if (kind == UI_BLUEPRINT_IMAGE && value.kind == VALUE_DICT) {
        size_t count;
        path = (Value){.kind = VALUE_NIL};
        if (!table_size(author, value, &count)) return false;
        for (size_t i = 0; i < count; ++i) {
            HeapEntry entry;
            if (!each_field(author, value, &entry, i)) return false;
            Text name = value_string_text(entry.key);
            if (same_key(name, "path")) path = entry.value;
            else if (same_key(name, "region") && entry.value.kind == VALUE_RECT) {
                resource.has_region = true;
                resource.region = entry.value.as.rect;
            } else if (!(same_key(name, "slice") && value_type(entry.value) == TYPE_STRING))
                return author_error(author, "image descriptor requires path and an optional rect region");
        }
    }
    Text location;
    return string_field(author, path, &location, "blueprint resource requires an asset path") &&
           intern_asset(author, location, &resource.path) && resource_record(author, resource, result);
}

static bool patch_record(BlueprintAuthor *author, UiBlueprintPatch patch, uint32_t *result)
{
    for (size_t i = 0; i < author->patches.count; ++i) {
        UiBlueprintPatch *old = &author->patches.data[i];
        if (old->image == patch.image && old->patch.mode == patch.patch.mode && old->patch.edges == patch.patch.edges &&
            old->patch.center == patch.patch.center &&
            memcmp(old->patch.source, patch.patch.source, sizeof old->patch.source) == 0 &&
            memcmp(old->patch.borders, patch.patch.borders, sizeof old->patch.borders) == 0) {
            *result = (uint32_t)i;
            return true;
        }
    }
    if (author->patches.count >= UI_BLUEPRINT_STRING_LIMIT)
        return author_error(author, "UI blueprint exceeds its ninepatch limit");
    *result = (uint32_t)author->patches.count;
    return VECTOR_PUSH(&author->patches, patch) || author_error(author, "out of memory storing blueprint ninepatch");
}

static bool read_patch(BlueprintAuthor *author, Value value, uint32_t *result)
{
    size_t count;
    if (!table_size(author, value, &count)) return false;
    Value image = {.kind = VALUE_NIL}, patch = {.kind = VALUE_NIL};
    for (size_t i = 0; i < count; ++i) {
        HeapEntry entry;
        if (!each_field(author, value, &entry, i)) return false;
        Text name = value_string_text(entry.key);
        if (same_key(name, "image")) image = entry.value;
        else if (same_key(name, "value")) patch = entry.value;
        else return author_error(author, "blueprint ninepatch descriptor requires image and value");
    }
    if (patch.kind != VALUE_NINEPATCH) return author_error(author, "blueprint patch value must be a native ninepatch");
    UiBlueprintPatch record = {.patch = patch.as.ninepatch};
    return read_resource(author, image, UI_BLUEPRINT_IMAGE, &record.image) && patch_record(author, record, result);
}

static bool read_items(BlueprintAuthor *author, Value list, UiBlueprintProperty *property)
{
    size_t count;
    if (!array_count(author, list, UI_ITEM_LIMIT, &count)) return false;
    property->as.list.count = (uint32_t)count;
    if (!count) return true;
    UiBlueprintItem *items = author_storage(author, count * sizeof *items);
    int64_t *parents = author_storage(author, count * sizeof *parents);
    if (!items || !parents) return author_error(author, "out of memory storing blueprint items");
    property->as.list.items = items;
    Value index;
    if (!checked_heap(author, heap_make_dict(&author->indices, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &index)))
        return false;
    bool ok = true;
    for (size_t i = 0; i < count && ok; ++i) {
        Value value;
        size_t fields;
        if (!checked_heap(author, heap_array_get(author->heap, list, i, &value)) || !table_size(author, value, &fields)) {
            ok = false;
            break;
        }
        UiBlueprintItem item = {.id = -1, .text = UI_BLUEPRINT_NONE, .parent = UI_BLUEPRINT_NONE};
        parents[i] = -1;
        for (size_t field = 0; field < fields && ok; ++field) {
            HeapEntry entry;
            if (!each_field(author, value, &entry, field)) {
                ok = false;
                break;
            }
            Text name = value_string_text(entry.key);
            if (same_key(name, "id")) {
                ok = value_as_integer(entry.value, &item.id) || author_error(author, "blueprint item ID must be an integer");
            } else if (same_key(name, "text")) {
                Text caption;
                ok = string_field(author, entry.value, &caption, "blueprint item text must be a string") &&
                     intern_string(author, caption, &item.text);
            } else if (same_key(name, "parent")) {
                if (entry.value.kind == VALUE_NIL) continue;
                ok = (value_as_integer(entry.value, &parents[i]) && parents[i] >= 0) ||
                     author_error(author, "blueprint item parent must be a nonnegative integer ID");
            } else if (same_key(name, "disabled") && entry.value.kind == VALUE_BOOL) item.disabled = entry.value.as.boolean;
            else if (same_key(name, "expanded") && entry.value.kind == VALUE_BOOL) item.expanded = entry.value.as.boolean;
            else ok = author_error(author, "unknown or invalid blueprint item field");
        }
        if (!ok) break;
        Value seen;
        Value id = value_integer(item.id);
        Value position = {.kind = VALUE_INT, .as.integer = (int64_t)i};
        ok = ((item.id >= 0 && item.text != UI_BLUEPRINT_NONE) ||
              author_error(author, "blueprint items require a nonnegative ID and text")) &&
             checked_heap(author, heap_dict_get(&author->indices, index, id, &seen)) &&
             (seen.kind == VALUE_NIL || author_error(author, "blueprint items require unique IDs")) &&
             checked_heap(author, heap_dict_set(&author->indices, index, id, position, TYPE_INT));
        items[i] = item;
    }
    for (size_t i = 0; i < count && ok; ++i) {
        if (parents[i] < 0) continue;
        Value position;
        ok = checked_heap(author, heap_dict_get(&author->indices, index, value_integer(parents[i]), &position)) &&
             (position.kind == VALUE_INT || author_error(author, "blueprint item parent ID does not exist"));
        if (ok) items[i].parent = (uint32_t)position.as.integer;
    }
    heap_free(&author->indices, index);
    return ok;
}

static bool read_choices(BlueprintAuthor *author, Value list, UiBlueprintProperty *property)
{
    size_t count;
    if (!array_count(author, list, UI_CHOICE_LIMIT, &count)) return false;
    property->as.list.count = (uint32_t)count;
    if (!count) return true;
    uint32_t *choices = author_storage(author, count * sizeof *choices);
    if (!choices) return author_error(author, "out of memory storing blueprint choices");
    property->as.list.choices = choices;
    for (size_t i = 0; i < count; ++i) {
        Value value;
        Text text;
        if (!checked_heap(author, heap_array_get(author->heap, list, i, &value)) ||
            !string_field(author, value, &text, "blueprint choice must be a string") || !intern_string(author, text, &choices[i]))
            return false;
    }
    return true;
}

static bool read_text_run(BlueprintAuthor *author, Value value, UiBlueprintTextRun *run, size_t *bytes)
{
    Value chunk = value;
    if (value.kind == VALUE_DICT) {
        size_t fields;
        if (!checked_heap(author, heap_count(author->heap, value, &fields))) return false;
        chunk.kind = VALUE_NIL;
        for (size_t i = 0; i < fields; ++i) {
            HeapEntry entry;
            if (!each_field(author, value, &entry, i)) return false;
            Text name = value_string_text(entry.key);
            if (same_key(name, "text")) chunk = entry.value;
            else if (same_key(name, "color") && entry.value.kind == VALUE_COLOR) {
                run->colored = true;
                run->color = entry.value.as.color;
            } else if (!same_key(name, "color") || entry.value.kind != VALUE_NIL) {
                return author_error(author, "invalid blueprint text run field");
            }
        }
    }
    Text text;
    if (!string_field(author, chunk, &text, "blueprint text runs require strings or dictionaries with text"))
        return false;
    if (text.length > (size_t)ui_property_specs[UI_PROP_TEXT].maximum - *bytes)
        return author_error(author, "UI blueprint label text exceeds 65536 bytes");
    *bytes += text.length;
    return intern_string(author, text, &run->text);
}

static bool read_text_runs(BlueprintAuthor *author, Value list, UiBlueprintProperty *property)
{
    size_t count;
    if (!array_count(author, list, UI_TEXT_RUN_LIMIT, &count)) return false;
    property->as.list.count = (uint32_t)count;
    if (!count) return true;
    UiBlueprintTextRun *runs = author_storage(author, count * sizeof *runs);
    if (!runs) return author_error(author, "out of memory storing blueprint text runs");
    property->as.list.runs = runs;
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        Value value;
        runs[i] = (UiBlueprintTextRun){0};
        if (!checked_heap(author, heap_array_get(author->heap, list, i, &value)) ||
            !read_text_run(author, value, &runs[i], &bytes)) return false;
    }
    return true;
}

static bool read_animation_frame(BlueprintAuthor *author, Value value, UiBlueprintAnimationFrame *frame)
{
    Value image = ui_contract_field(author->heap, value, "image");
    Value duration = ui_contract_field(author->heap, value, "duration");
    Value slice = ui_contract_field(author->heap, value, "slice");
    if (value.kind != VALUE_DICT || image.kind == VALUE_NIL)
        return author_error(author, "AnimatedImage frames require an image asset descriptor");
    *frame = (UiBlueprintAnimationFrame){.slice = UI_BLUEPRINT_NONE};
    if (!read_resource(author, image, UI_BLUEPRINT_IMAGE, &frame->image)) return false;
    if (slice.kind == VALUE_NIL) slice = ui_contract_field(author->heap, image, "slice");
    if (slice.kind != VALUE_NIL) {
        Text name;
        if (!string_field(author, slice, &name, "AnimatedImage slice name must be a string") ||
            !intern_string(author, name, &frame->slice)) return false;
    }
    if (duration.kind != VALUE_NIL) {
        Value number;
        if (value_coerce(duration, TYPE_FLOAT, &number) || !(number.as.decimal > 0))
            return author_error(author, "AnimatedImage frame duration must be positive seconds");
        frame->duration = number.as.decimal;
    }
    return true;
}

static bool read_animations(BlueprintAuthor *author, Value list, UiBlueprintProperty *property)
{
    size_t count;
    if (!array_count(author, list, ANIMATION_CLIP_LIMIT, &count)) return false;
    if (!count) return author_error(author, "AnimatedImage requires at least one named animation");
    UiBlueprintAnimation *clips = author_storage(author, count * sizeof *clips);
    if (!clips) return author_error(author, "out of memory storing AnimatedImage animations");
    property->as.list.count = (uint32_t)count;
    property->as.list.animations = clips;
    for (size_t i = 0; i < count; ++i) {
        Value entry;
        if (!checked_heap(author, heap_array_get(author->heap, list, i, &entry))) return false;
        Text name;
        Value fps = ui_contract_field(author->heap, entry, "fps"), loop = ui_contract_field(author->heap, entry, "loop");
        Value frames = ui_contract_field(author->heap, entry, "frames");
        if (entry.kind != VALUE_DICT) return author_error(author, "AnimatedImage animation must be a record");
        if (!string_field(author, ui_contract_field(author->heap, entry, "name"), &name, "animation requires a name"))
            return false;
        clips[i] = (UiBlueprintAnimation){.fps = 8, .loop = true};
        if (!intern_string(author, name, &clips[i].name)) return false;
        if (fps.kind != VALUE_NIL) {
            Value number;
            if (value_coerce(fps, TYPE_FLOAT, &number)) return author_error(author, "animation FPS must be a number");
            clips[i].fps = number.as.decimal;
        }
        if (loop.kind != VALUE_NIL) {
            if (loop.kind != VALUE_BOOL) return author_error(author, "animation loop must be a boolean");
            clips[i].loop = loop.as.boolean;
        }
        size_t frame_count = 0;
        if (frames.kind != VALUE_NIL && !array_count(author, frames, ANIMATION_FRAME_LIMIT, &frame_count)) return false;
        clips[i].count = (uint32_t)frame_count;
        if (frame_count) {
            clips[i].frames = author_storage(author, frame_count * sizeof *clips[i].frames);
            if (!clips[i].frames) return author_error(author, "out of memory storing AnimatedImage frames");
        }
        for (size_t j = 0; j < frame_count; ++j) {
            Value frame;
            if (!checked_heap(author, heap_array_get(author->heap, frames, j, &frame)) ||
                !read_animation_frame(author, frame, clips[i].frames + j)) return false;
        }
    }
    return true;
}

static bool authored_property(BlueprintAuthor *author, Value value, UiBlueprintProperty *property)
{
    switch (ui_property_specs[property->id].type) {
    case TYPE_STRING: {
        Text text;
        return string_field(author, value, &text, "blueprint property must be a string") &&
               intern_string(author, text, &property->as.index);
    }
    case TYPE_IMAGE: return read_resource(author, value, UI_BLUEPRINT_IMAGE, &property->as.index);
    case TYPE_FONT: return read_resource(author, value, UI_BLUEPRINT_FONT, &property->as.index);
    case TYPE_UI_THEME: return read_resource(author, value, UI_BLUEPRINT_THEME, &property->as.index);
    case TYPE_NINEPATCH: return read_patch(author, value, &property->as.index);
    case TYPE_ARRAY:
        if (property->id == UI_PROP_ITEMS) return read_items(author, value, property);
        if (property->id == UI_PROP_TEXT_RUNS) return read_text_runs(author, value, property);
        if (property->id == UI_PROP_ANIMATIONS) return read_animations(author, value, property);
        return read_choices(author, value, property);
    case TYPE_RECT: {
        UiInsets insets;
        if (!ui_read_insets(value, &insets)) return author_error(author, "blueprint insets require a number, vec2 or rect");
        property->as.value = (Value){.kind = VALUE_RECT, .as.rect = {insets.left, insets.top, insets.right, insets.bottom}};
        return true;
    }
    default: {
        const char *error = value_coerce(value, ui_property_specs[property->id].type, &property->as.value);
        return !error || author_error(author, error);
    }
    }
}

static bool push_property(BlueprintAuthor *author, UiBlueprintProperty property)
{
    return (author->properties.count < UI_BLUEPRINT_PROPERTY_LIMIT ||
            author_error(author, "UI blueprint exceeds its property limit")) &&
           (VECTOR_PUSH(&author->properties, property) || author_error(author, "out of memory storing blueprint property"));
}

static bool read_properties(BlueprintAuthor *author, UiBlueprintNode *node, Value dictionary)
{
    if (dictionary.kind == VALUE_NIL) return true;
    size_t count;
    if (!table_size(author, dictionary, &count)) return false;
    Value values[UI_PROPERTY_COUNT] = {0};
    for (size_t i = 0; i < count; ++i) {
        HeapEntry entry;
        if (!each_field(author, dictionary, &entry, i)) return false;
        Text name = value_string_text(entry.key);
        UiPropertyId id = ui_property_lookup(name);
        if (!ui_property_applies(node->kind, id) || ui_property_specs[id].runtime_only) {
            string_builder_append(author->detail, name);
            return author_error(author, "property cannot be authored for this UI control");
        }
        values[id] = entry.value;
    }
    uint32_t choices = 0;
    for (UiPropertyId id = 0; id < UI_PROPERTY_COUNT; ++id) {
        if (values[id].kind == VALUE_VOID) continue;
        UiBlueprintProperty property = {.id = id};
        if (!authored_property(author, values[id], &property) || !push_property(author, property)) {
            if (!author->detail->string) string_builder_append(author->detail, ui_property_specs[id].name);
            return false;
        }
        if (id == UI_PROP_CHOICES) choices = property.as.list.count;
        if ((id >= UI_PROP_RANGE_MINIMUM && id <= UI_PROP_RANGE_STEP) || id == UI_PROP_SELECTED)
            values[id] = property.as.value;
        ++node->property_count;
    }
    const char *error = NULL;
    if (ui_range_kind(node->kind)) {
        double minimum = values[UI_PROP_RANGE_MINIMUM].kind == VALUE_VOID ? 0 : values[UI_PROP_RANGE_MINIMUM].as.decimal;
        double maximum = values[UI_PROP_RANGE_MAXIMUM].kind == VALUE_VOID ? 1 : values[UI_PROP_RANGE_MAXIMUM].as.decimal;
        UiRange range = ui_default_range(node->kind, minimum, maximum);
        if (values[UI_PROP_RANGE_VALUE].kind != VALUE_VOID) range.value = values[UI_PROP_RANGE_VALUE].as.decimal;
        if (values[UI_PROP_RANGE_STEP].kind != VALUE_VOID) range.step = values[UI_PROP_RANGE_STEP].as.decimal;
        error = ui_validate_range(range);
    } else if (values[UI_PROP_CHOICES].kind != VALUE_VOID || values[UI_PROP_SELECTED].kind != VALUE_VOID ||
               (values[UI_PROP_DROPDOWN].kind == VALUE_BOOL && values[UI_PROP_DROPDOWN].as.boolean)) {
        int64_t selected = node->kind == UI_MENUBUTTON ? -1 :
                           values[UI_PROP_SELECTED].kind == VALUE_VOID ? 0 : values[UI_PROP_SELECTED].as.integer;
        error = ui_validate_choices(node->kind, choices, selected);
    }
    if (error) return author_error(author, error);
    return true;
}

static bool push_node(BlueprintAuthor *author, UiBlueprintNode node)
{
    return (author->nodes.count < UI_BLUEPRINT_NODE_LIMIT ||
            author_error(author, "UI blueprint exceeds its node limit")) &&
           (VECTOR_PUSH(&author->nodes, node) || author_error(author, "out of memory storing blueprint control"));
}

static bool push_reference(BlueprintAuthor *author, UiBlueprintReference reference)
{
    return (author->refs.count < UI_BLUEPRINT_NODE_LIMIT ||
            author_error(author, "UI blueprint exceeds its reference limit")) &&
           (VECTOR_PUSH(&author->refs, reference) || author_error(author, "out of memory storing blueprint reference"));
}

static bool read_references(BlueprintAuthor *author, Value refs, uint32_t node, uint32_t scope)
{
    if (refs.kind == VALUE_NIL) return true;
    size_t count;
    if (!array_count(author, refs, UI_BLUEPRINT_NODE_LIMIT, &count)) return false;
    for (size_t i = 0; i < count; ++i) {
        Value value;
        Text name;
        UiBlueprintReference reference = {.node = node, .scope = scope};
        if (!checked_heap(author, heap_array_get(author->heap, refs, i, &value)) ||
            !string_field(author, value, &name, "blueprint reference name must be a string") ||
            !intern_string(author, name, &reference.name) || !push_reference(author, reference)) return false;
    }
    return true;
}

static bool remap_link(BlueprintAuthor *author, LinkedBlueprint *link, bool lazy)
{
    const UiBlueprint *def = &link->definition;
    link->strings = def->string_count ? author_storage(author, def->string_count * sizeof *link->strings) : NULL;
    link->resources = def->resource_count ? author_storage(author, def->resource_count * sizeof *link->resources) : NULL;
    link->patches = def->patch_count ? author_storage(author, def->patch_count * sizeof *link->patches) : NULL;
    if ((def->string_count && !link->strings) || (def->resource_count && !link->resources) ||
        (def->patch_count && !link->patches)) return author_error(author, "out of memory indexing linked blueprint data");
    for (uint32_t i = 0; i < def->string_count; ++i) {
        if (!intern_string(author, def->strings[i], &link->strings[i])) return false;
    }
    for (uint32_t i = 0; i < def->resource_count; ++i) {
        link->resources[i] = UI_BLUEPRINT_NONE;
        if (lazy) continue;
        UiBlueprintResource resource = def->resources[i];
        resource.path = link->strings[resource.path];
        if (!resource_record(author, resource, &link->resources[i])) return false;
    }
    for (uint32_t i = 0; i < def->patch_count; ++i) {
        link->patches[i] = UI_BLUEPRINT_NONE;
        if (lazy) continue;
        UiBlueprintPatch patch = def->patches[i];
        patch.image = link->resources[patch.image];
        if (!patch_record(author, patch, &link->patches[i])) return false;
    }
    return true;
}

static const LinkedBlueprint *linked_blueprint(BlueprintAuthor *author, uint32_t path)
{
    Value key = value_integer(path), found;
    if (!checked_heap(author, heap_dict_get(&author->indices, author->link_index, key, &found))) return NULL;
    if (found.kind == VALUE_INT) return &author->links.data[found.as.integer];
    LinkedBlueprint link = {0};
    Text name = author->strings.data[path];
    if (text_equal(name, author->path)) {
        string_builder_append(author->detail, name);
        string_builder_append(author->detail, text_from_cstr(" -> "));
        string_builder_append(author->detail, name);
        author_error(author, "circular UI blueprint dependency");
        return NULL;
    }
    const char *error = author->lookup ? author->lookup(author->lookup_context, name, &link.definition) :
                                       ui_blueprint_read_project(author->root, name, &link.definition);
    if (error) {
        if (author->authoring) return NULL;
        string_builder_append(author->detail, name);
        author_error(author, error);
        return NULL;
    }
    Value position = {.kind = VALUE_INT, .as.integer = (int64_t)author->links.count};
    if (!remap_link(author, &link, false)) {
        ui_blueprint_destroy(&link.definition);
        return NULL;
    }
    if (!VECTOR_PUSH(&author->links, link)) {
        ui_blueprint_destroy(&link.definition);
        author_error(author, "out of memory retaining linked blueprint");
        return NULL;
    }
    if (!checked_heap(author, heap_dict_set(&author->indices, author->link_index, key, position, TYPE_INT))) return NULL;
    return &author->links.data[position.as.integer];
}

static void remap_property_strings(UiBlueprintProperty *property, const uint32_t *mapping)
{
    Type type = ui_property_specs[property->id].type;
    if (type == TYPE_STRING) property->as.index = mapping[property->as.index];
    else if (type == TYPE_ARRAY && property->id == UI_PROP_CHOICES) {
        for (uint32_t i = 0; i < property->as.list.count; ++i)
            property->as.list.choices[i] = mapping[property->as.list.choices[i]];
    } else if (type == TYPE_ARRAY && property->id == UI_PROP_ITEMS) {
        for (uint32_t i = 0; i < property->as.list.count; ++i)
            property->as.list.items[i].text = mapping[property->as.list.items[i].text];
    } else if (type == TYPE_ARRAY && property->id == UI_PROP_TEXT_RUNS) {
        for (uint32_t i = 0; i < property->as.list.count; ++i)
            property->as.list.runs[i].text = mapping[property->as.list.runs[i].text];
    } else if (type == TYPE_ARRAY && property->id == UI_PROP_ANIMATIONS) {
        for (uint32_t i = 0; i < property->as.list.count; ++i) {
            UiBlueprintAnimation *clip = property->as.list.animations + i;
            clip->name = mapping[clip->name];
            for (uint32_t j = 0; j < clip->count; ++j)
                if (clip->frames[j].slice != UI_BLUEPRINT_NONE)
                    clip->frames[j].slice = mapping[clip->frames[j].slice];
        }
    }
}

static bool map_link_resource(BlueprintAuthor *author, const LinkedBlueprint *link, uint32_t index)
{
    if (link->resources[index] != UI_BLUEPRINT_NONE) return true;
    UiBlueprintResource resource = link->definition.resources[index];
    resource.path = link->strings[resource.path];
    return resource_record(author, resource, &link->resources[index]);
}

static bool copy_linked_property(BlueprintAuthor *author, const LinkedBlueprint *link, UiBlueprintProperty property)
{
    Type type = ui_property_specs[property.id].type;
    if (type == TYPE_IMAGE || type == TYPE_FONT || type == TYPE_UI_THEME) {
        if (!map_link_resource(author, link, property.as.index)) return false;
        property.as.index = link->resources[property.as.index];
    } else if (type == TYPE_NINEPATCH) {
        uint32_t index = property.as.index;
        if (link->patches[index] == UI_BLUEPRINT_NONE) {
            UiBlueprintPatch patch = link->definition.patches[index];
            if (!map_link_resource(author, link, patch.image)) return false;
            patch.image = link->resources[patch.image];
            if (!patch_record(author, patch, &link->patches[index])) return false;
        }
        property.as.index = link->patches[index];
    }
    else if (type == TYPE_ARRAY && property.as.list.count) {
        size_t count = property.as.list.count;
        if (property.id == UI_PROP_CHOICES) {
            uint32_t *choices = author_storage(author, count * sizeof *choices);
            if (!choices) return author_error(author, "out of memory copying linked blueprint choices");
            memcpy(choices, property.as.list.choices, count * sizeof *choices);
            property.as.list.choices = choices;
        } else if (property.id == UI_PROP_ITEMS) {
            UiBlueprintItem *items = author_storage(author, count * sizeof *items);
            if (!items) return author_error(author, "out of memory copying linked blueprint items");
            memcpy(items, property.as.list.items, count * sizeof *items);
            property.as.list.items = items;
        } else if (property.id == UI_PROP_ANIMATIONS) {
            UiBlueprintAnimation *clips = author_storage(author, count * sizeof *clips);
            if (!clips) return author_error(author, "out of memory copying linked animations");
            memcpy(clips, property.as.list.animations, count * sizeof *clips);
            property.as.list.animations = clips;
            for (size_t i = 0; i < count; ++i) {
                UiBlueprintAnimation *clip = clips + i;
                if (!clip->count) continue;
                UiBlueprintAnimationFrame *frames = author_storage(author, clip->count * sizeof *frames);
                if (!frames) return author_error(author, "out of memory copying linked animation frames");
                memcpy(frames, clip->frames, clip->count * sizeof *frames);
                clip->frames = frames;
                for (uint32_t j = 0; j < clip->count; ++j) {
                    if (!map_link_resource(author, link, frames[j].image)) return false;
                    frames[j].image = link->resources[frames[j].image];
                }
            }
        } else {
            UiBlueprintTextRun *runs = author_storage(author, count * sizeof *runs);
            if (!runs) return author_error(author, "out of memory copying linked blueprint text runs");
            memcpy(runs, property.as.list.runs, count * sizeof *runs);
            property.as.list.runs = runs;
        }
    }
    remap_property_strings(&property, link->strings);
    return push_property(author, property);
}

static bool linked_control_properties(BlueprintAuthor *author, uint32_t node, UiKind kind, Value dictionary,
                                      UiBlueprintProperty fields[UI_PROPERTY_COUNT], bool chosen[UI_PROPERTY_COUNT])
{
    if (dictionary.kind == VALUE_NIL) return true;
    size_t count;
    if (!table_size(author, dictionary, &count)) return false;
    Heap names = {0};
    Value array;
    HeapStatus status = heap_make_array(&names, TYPE_STRING, 0, 0, (AllocationSite){0}, &array);
    bool ok = checked_heap(author, status);
    size_t styles = 0;
    for (size_t i = 0; i < count && ok; ++i) {
        HeapEntry entry;
        if (!each_field(author, dictionary, &entry, i)) { ok = false; break; }
        UiPropertyId id = ui_property_lookup(value_string_text(entry.key));
        if (!ui_property_link_override(id) || !ui_property_applies(kind, id)) {
            string_builder_append(author->detail, value_string_text(entry.key));
            ok = author_error(author, "property cannot be overridden on this linked control");
            break;
        }
        fields[id].id = id;
        ok = authored_property(author, entry.value, &fields[id]);
        chosen[id] = ok;
        if (ok && id != UI_PROP_NAME) {
            ok = checked_heap(author, heap_array_add(&names, array, entry.key, false));
            ++styles;
        }
    }
    if (ok && styles) ok = append_metadata_heap(author, &names, node, UI_BLUEPRINT_CONTROL_OVERRIDES, array);
    heap_destroy(&names);
    return ok;
}

static bool append_link_contract(BlueprintAuthor *author, uint32_t start,
                                 FileBytes bytes, bool root_alias, Value overrides)
{
    if (!root_alias || overrides.kind == VALUE_NIL) return append_metadata(author, start, UI_BLUEPRINT_CONTRACT, bytes);
    Heap heap = {0};
    Value contract = {.kind = VALUE_NIL};
    const char *failure = ui_contract_decode(&bytes, &heap, 0, (AllocationSite){0}, &contract);
    UiContractContext context = {.schema_heap = &heap, .contract = contract, .output_heap = &heap, .stable_keys = true};
    size_t count;
    if (!failure && heap_count(author->heap, overrides, &count) != HEAP_OK) failure = "invalid root component overrides";
    for (size_t i = 0; !failure && i < count; ++i) {
        HeapEntry entry;
        if (heap_entry(author->heap, overrides, i, &entry) != HEAP_OK) {
            failure = "invalid root component override";
            break;
        }
        Value property = ui_contract_find_id(&heap, ui_contract_field(&heap, contract, "properties"), value_string_text(entry.key));
        Value value;
        failure = ui_contract_copy_value(context, property, author->heap, entry.value, &value);
        if (!failure) {
            HeapStatus status = heap_dict_set(&heap, property, value_string(text_from_cstr("default")), value, TYPE_ANY);
            if (status != HEAP_OK) {
                failure = heap_status_message(status);
                ui_contract_release_value(&heap, value);
            } else value_release(value);
        }
    }
    bool ok = failure ? author_error(author, failure) : append_metadata_heap(author, &heap, start, UI_BLUEPRINT_CONTRACT, contract);
    heap_destroy(&heap);
    return ok;
}

static bool append_component(BlueprintAuthor *author, Text path, Text name,
                             uint32_t parent, UiBlueprintRelation relation, Value root_properties, Value overrides, Value bindings)
{
    if (!ui_blueprint_path(path)) return author_error(author, "expected a project-relative .ui component");
    uint32_t string;
    if (!intern_asset(author, path, &string)) return false;
    UiBlueprintProperty root_fields[UI_PROPERTY_COUNT] = {0};
    bool chosen[UI_PROPERTY_COUNT] = {0};
    const LinkedBlueprint *link = linked_blueprint(author, string);
    uint32_t first = 0, end = link ? link->definition.node_count : 0;
    if (!link && author->authoring && !author->error) {
        // The containing document already stores this component's expanded controls.
        // This is a snapshot, not an override or a conversion to ordinary controls.
        LinkedBlueprint *snapshot = &author->snapshot;
        if (!author->tried_snapshot) {
            author->tried_snapshot = true;
            if (!ui_blueprint_read_project(author->root, author->source, &snapshot->definition) &&
                !remap_link(author, snapshot, true)) return false;
        }
        const UiBlueprint *saved = &snapshot->definition;
        uint32_t start = author->snapshot_next < saved->component_count ? author->snapshot_next : 0;
        for (uint32_t i = start; i < saved->component_count;) {
            uint32_t next = ui_blueprint_next_component(saved, i);
            UiBlueprintComponent cached = saved->components[i];
            if (text_equal(saved->strings[cached.path], path) && saved->nodes[cached.node].relation == relation) {
                author->snapshot_next = next;
                first = cached.node;
                end = first + 1;
                while (end < saved->node_count && saved->nodes[end].parent >= first) ++end;
                link = snapshot;
                break;
            }
            i = next < saved->component_count ? next : 0;
            if (i == start) break;
        }
    }
    if (!link) {
        if (!author->authoring || author->error) return false;
        // Nothing in the source document records layout for this instance.
        // Keep its link and relation; the editor labels the temporary control.
        uint32_t start = (uint32_t)author->nodes.count;
        UiKind kind = relation == UI_BLUEPRINT_TOOLTIP ? UI_TOOLTIP : UI_PANEL;
        if (!VECTOR_PUSH(&author->components, ((UiBlueprintComponent){.node = start, .path = string, .name_overridden = name.data != NULL})))
            return author_error(author, "out of memory recording unavailable component");
        UiBlueprintNode node = {.kind = kind, .relation = relation, .parent = parent,
                                .first_property = (uint32_t)author->properties.count};
        if (!linked_control_properties(author, start, kind, root_properties, root_fields, chosen)) return false;
        for (UiPropertyId id = 0; id < UI_PROPERTY_COUNT; ++id) {
            if (chosen[id]) {
                if (!push_property(author, root_fields[id])) return false;
                ++node.property_count;
            }
        }
        return push_node(author, node) &&
               append_metadata_value(author, start, UI_BLUEPRINT_OVERRIDES, overrides) &&
               append_metadata_value(author, start, UI_BLUEPRINT_LINK_BINDINGS, bindings);
    }
    uint32_t start = (uint32_t)author->nodes.count;
    const UiBlueprint *def = &link->definition;
    if (end - first > UI_BLUEPRINT_NODE_LIMIT - start)
        return author_error(author, "linked blueprint exceeds the remaining node limit");
    if (!append_overrides(author, def, first, start, overrides) ||
        !linked_control_properties(author, start, def->nodes[first].kind, root_properties, root_fields, chosen)) return false;
    UiBlueprintComponent component = {.node = start, .path = string, .name_overridden = name.data != NULL};
    if (def->version >= 3) author->requires_v3 = true;
    if (!component.name_overridden) {
        const UiBlueprintNode *root = &def->nodes[first];
        for (uint32_t j = 0; j < root->property_count; ++j) {
            if (def->properties[root->first_property + j].id == UI_PROP_NAME) author->requires_v3 = true;
        }
    }
    if (!VECTOR_PUSH(&author->components, component)) return author_error(author, "out of memory recording blueprint component");
    for (uint32_t i = 0; i < def->component_count; ++i) {
        UiBlueprintComponent child = def->components[i];
        if (child.node <= first || child.node >= end) continue;
        child.node = child.node - first + start;
        child.path = link->strings[child.path];
        if (!VECTOR_PUSH(&author->components, child))
            return author_error(author, "out of memory recording nested blueprint component");
    }

    for (uint32_t i = first; i < end; ++i) {
        UiBlueprintNode node = def->nodes[i];
        uint32_t property_start = node.first_property;
        node.parent = i != first ? node.parent - first + start : parent;
        if (i == first) node.relation = relation;
        node.first_property = (uint32_t)author->properties.count;
        uint32_t j = 0;
        if (i == first) {
            for (UiPropertyId id = 0; id < UI_PROPERTY_COUNT; ++id) {
                bool inherited = j < node.property_count && def->properties[property_start + j].id == id;
                if (chosen[id]) {
                    if (!push_property(author, root_fields[id])) return false;
                } else if (inherited && !copy_linked_property(author, link, def->properties[property_start + j])) return false;
                if (inherited) ++j;
            }
        } else for (; j < node.property_count; ++j) {
            if (!copy_linked_property(author, link, def->properties[property_start + j])) return false;
        }
        node.property_count = (uint32_t)author->properties.count - node.first_property;
        if (!push_node(author, node)) return false;
    }
    for (uint32_t i = 0; i < def->ref_count; ++i) {
        UiBlueprintReference ref = def->refs[i];
        if (link == &author->snapshot && (!ref.inherited || ref.node < first || ref.node >= end ||
                                           ref.scope < first || ref.scope >= end)) continue;
        ref.name = link->strings[ref.name];
        ref.node = ref.node - first + start;
        ref.scope = ref.scope - first + start;
        ref.inherited = true;
        if (!push_reference(author, ref)) return false;
    }
    if (def->metadata_count && link == &author->snapshot) {
        for (uint32_t i = 0; i < def->resource_count; ++i)
            if (!map_link_resource(author, link, i)) return false;
    }
    for (uint32_t i = 0; i < def->metadata_count; ++i) {
        UiBlueprintMetadata entry = def->metadata[i];
        if (entry.node < first || entry.node >= end) continue;
        if (entry.node == first) {
            if (entry.kind == UI_BLUEPRINT_OVERRIDES || entry.kind == UI_BLUEPRINT_LINK_BINDINGS ||
                entry.kind == UI_BLUEPRINT_CONTROL_OVERRIDES) continue;
            if (entry.kind == UI_BLUEPRINT_CONTRACT) {
                if (!append_link_contract(author, start, def->blobs[entry.blob], parent == UI_BLUEPRINT_NONE, overrides)) return false;
                continue;
            }
        }
        if (!append_metadata(author, entry.node - first + start, entry.kind, def->blobs[entry.blob])) return false;
    }
    return append_metadata_value(author, start, UI_BLUEPRINT_LINK_BINDINGS, bindings);
}

static bool linked_name(BlueprintAuthor *author, Value properties, Text *name)
{
    if (properties.kind == VALUE_NIL) return true;
    size_t count;
    if (!table_size(author, properties, &count)) return false;
    for (size_t i = 0; i < count; ++i) {
        HeapEntry entry;
        if (!each_field(author, properties, &entry, i)) return false;
        if (same_key(value_string_text(entry.key), "name")) {
            if (!string_field(author, entry.value, name, "blueprint instance name must be a string")) return false;
            if (!name->data) name->data = "";
        }
    }
    return true;
}

typedef struct {
    Value control, properties, refs, children, tooltip, item_template, component;
    Value contract, bindings, overrides;
} AuthoredNode;

static bool node_fields(BlueprintAuthor *author, Value record, AuthoredNode *fields)
{
    size_t count;
    if (!table_size(author, record, &count)) return false;
    *fields = (AuthoredNode){
        .control.kind = VALUE_NIL, .properties.kind = VALUE_NIL, .refs.kind = VALUE_NIL,
        .contract.kind = VALUE_NIL, .bindings.kind = VALUE_NIL, .overrides.kind = VALUE_NIL,
        .children.kind = VALUE_NIL, .tooltip.kind = VALUE_NIL, .item_template.kind = VALUE_NIL, .component.kind = VALUE_NIL,
    };
    for (size_t i = 0; i < count; ++i) {
        HeapEntry entry;
        if (!each_field(author, record, &entry, i)) return false;
        Text name = value_string_text(entry.key);
        if (same_key(name, "control")) fields->control = entry.value;
        else if (same_key(name, "properties")) fields->properties = entry.value;
        else if (same_key(name, "refs")) fields->refs = entry.value;
        else if (same_key(name, "children")) fields->children = entry.value;
        else if (same_key(name, "tooltip")) fields->tooltip = entry.value;
        else if (same_key(name, "item_template")) fields->item_template = entry.value;
        else if (same_key(name, "component")) fields->component = entry.value;
        else if (same_key(name, "contract")) fields->contract = entry.value;
        else if (same_key(name, "bindings")) fields->bindings = entry.value;
        else if (same_key(name, "overrides")) fields->overrides = entry.value;
        else {
            string_builder_append(author->detail, name);
            return author_error(author, "unknown blueprint node field");
        }
    }
    return true;
}

static bool compile_node(BlueprintAuthor *author, Value record, uint32_t parent, UiBlueprintRelation relation,
                         uint32_t scope, unsigned depth)
{
    if (depth >= UI_DEPTH_LIMIT) return author_error(author, "UI blueprint exceeds its control depth limit");
    uint32_t index = (uint32_t)author->nodes.count;
    if (relation == UI_BLUEPRINT_ITEM_TEMPLATE) scope = index;
    AuthoredNode fields;
    if (!node_fields(author, record, &fields) || !read_references(author, fields.refs, index, scope)) return false;
    if (fields.component.kind != VALUE_NIL) {
        if (fields.control.kind != VALUE_NIL || fields.children.kind != VALUE_NIL ||
            fields.tooltip.kind != VALUE_NIL || fields.item_template.kind != VALUE_NIL || fields.contract.kind != VALUE_NIL)
            return author_error(author, "linked blueprint instances use component, name and legacy references");
        Text path, name = {0};
        return string_field(author, fields.component, &path, "blueprint component must be a .ui asset path") &&
               linked_name(author, fields.properties, &name) && append_component(author, path, name, parent, relation,
                            fields.properties, fields.overrides, fields.bindings);
    }
    if (value_type(fields.control) != TYPE_UI_CONTROL || fields.control.as.enumeration.integer < 0 ||
        fields.control.as.enumeration.integer >= UI_CONTROL_COUNT || fields.control.as.enumeration.integer == UI_ALL)
        return author_error(author, "blueprint node requires a concrete ui.control value");
    UiBlueprintNode node = {
        .kind = (UiKind)fields.control.as.enumeration.integer, .relation = relation,
        .parent = parent, .first_property = (uint32_t)author->properties.count,
    };
    if (fields.overrides.kind != VALUE_NIL) return author_error(author, "only linked components can have public property overrides");
    if (fields.contract.kind != VALUE_NIL && index != scope)
        return author_error(author, "public properties belong to blueprint or item template roots");
    if (!read_properties(author, &node, fields.properties) || !push_node(author, node) ||
        !append_contract(author, index, fields.contract) ||
        !append_metadata_value(author, index, UI_BLUEPRINT_BINDINGS, fields.bindings)) return false;
    if (fields.children.kind != VALUE_NIL) {
        size_t count;
        if (!array_count(author, fields.children, UI_CHILD_LIMIT, &count)) return false;
        for (size_t i = 0; i < count; ++i) {
            Value child;
            if (!checked_heap(author, heap_array_get(author->heap, fields.children, i, &child)) ||
                !compile_node(author, child, index, UI_BLUEPRINT_CHILD, scope, depth + 1)) return false;
        }
    }
    if (fields.tooltip.kind != VALUE_NIL &&
        !compile_node(author, fields.tooltip, index, UI_BLUEPRINT_TOOLTIP, scope, depth + 1)) return false;
    return fields.item_template.kind == VALUE_NIL ||
           compile_node(author, fields.item_template, index, UI_BLUEPRINT_ITEM_TEMPLATE, scope, depth + 1);
}

typedef struct {
    Text text;
    uint32_t index;
} SortedString;

static int order_strings(const void *left, const void *right)
{
    const SortedString *a = left, *b = right;
    size_t count = a->text.length < b->text.length ? a->text.length : b->text.length;
    int order = count ? memcmp(a->text.data, b->text.data, count) : 0;
    return order ? order : (a->text.length > b->text.length) - (a->text.length < b->text.length);
}

static int order_references(const void *left, const void *right)
{
    const UiBlueprintReference *a = left, *b = right;
    if (a->scope != b->scope) return a->scope < b->scope ? -1 : 1;
    return (a->name > b->name) - (a->name < b->name);
}

static int order_metadata(const void *left, const void *right)
{
    const UiBlueprintMetadata *a = left, *b = right;
    if (a->node != b->node) return a->node < b->node ? -1 : 1;
    return (a->kind > b->kind) - (a->kind < b->kind);
}

static bool normalize_strings(BlueprintAuthor *author)
{
    if (author->metadata.count)
        qsort(author->metadata.data, author->metadata.count, sizeof *author->metadata.data, order_metadata);
    if (!author->strings.count) return true;
    size_t count = author->strings.count;
    SortedString *sorted = author_storage(author, count * sizeof *sorted);
    uint32_t *mapping = author_storage(author, count * sizeof *mapping);
    if (!sorted || !mapping) return author_error(author, "out of memory sorting blueprint strings");
    for (uint32_t i = 0; i < count; ++i) sorted[i] = (SortedString){author->strings.data[i], i};
    qsort(sorted, count, sizeof *sorted, order_strings);
    for (uint32_t i = 0; i < count; ++i) {
        mapping[sorted[i].index] = i;
        author->strings.data[i] = sorted[i].text;
    }
    for (size_t i = 0; i < author->resources.count; ++i)
        author->resources.data[i].path = mapping[author->resources.data[i].path];
    for (size_t i = 0; i < author->components.count; ++i)
        author->components.data[i].path = mapping[author->components.data[i].path];
    for (size_t i = 0; i < author->properties.count; ++i)
        remap_property_strings(&author->properties.data[i], mapping);
    for (size_t i = 0; i < author->refs.count; ++i)
        author->refs.data[i].name = mapping[author->refs.data[i].name];
    if (author->refs.count) qsort(author->refs.data, author->refs.count, sizeof *author->refs.data, order_references);
    return true;
}

static void destroy_author(BlueprintAuthor *author)
{
    for (size_t i = 0; i < author->links.count; ++i) ui_blueprint_destroy(&author->links.data[i].definition);
    free(author->links.data);
    free(author->strings.data);
    free(author->resources.data);
    free(author->patches.data);
    free(author->nodes.data);
    free(author->properties.data);
    free(author->refs.data);
    free(author->components.data);
    free(author->metadata.data);
    free(author->blobs.data);
    heap_destroy(&author->indices);
    arena_destroy(&author->storage);
}

static const char *compile_tree(Heap *heap, Value tree, const char *root, Text path, UiBlueprintLookup lookup,
                                void *context, Text source, FileBytes *compiled, StringBuilder *detail)
{
    if (!archive_path_valid(path) || !ui_blueprint_path(path)) return "expected a project-relative .ui asset path";
    BlueprintAuthor author = {.heap = heap, .root = root, .path = path, .detail = detail,
                              .lookup = lookup, .lookup_context = context, .authoring = source.length != 0, .source = source};
    const char *error = NULL;
    bool ready = checked_heap(&author, heap_make_dict(&author.indices, TYPE_ANY, TYPE_ANY, false, 0,
                                                     (AllocationSite){0}, &author.string_index)) &&
                 checked_heap(&author, heap_make_dict(&author.indices, TYPE_ANY, TYPE_ANY, false, 0,
                                                     (AllocationSite){0}, &author.link_index)) &&
                 compile_node(&author, tree, UI_BLUEPRINT_NONE, UI_BLUEPRINT_CHILD, 0, 0) &&
                 normalize_strings(&author);
    if (ready) {
        UiBlueprint definition = {
            .version = author.requires_v3 ? 3 : 2,
            .strings = author.strings.data, .string_count = (uint32_t)author.strings.count,
            .resources = author.resources.data, .resource_count = (uint32_t)author.resources.count,
            .patches = author.patches.data, .patch_count = (uint32_t)author.patches.count,
            .nodes = author.nodes.data, .node_count = (uint32_t)author.nodes.count,
            .properties = author.properties.data, .property_count = (uint32_t)author.properties.count,
            .refs = author.refs.data, .ref_count = (uint32_t)author.refs.count,
            .components = author.components.data, .component_count = (uint32_t)author.components.count,
            .metadata = author.metadata.data, .metadata_count = (uint32_t)author.metadata.count,
            .blobs = author.blobs.data, .blob_count = (uint32_t)author.blobs.count,
        };
        if (author.authoring) {
            error = ui_blueprint_check_structure(root, path, &definition, detail);
        } else if (lookup) {
            // Workspace rebuilds have already qualified the authoring graph.
            error = ui_blueprint_check_resources(root, &definition, detail);
        } else {
            error = ui_blueprint_check_asset(root, path, &definition, detail);
        }
        if (!error) error = ui_blueprint_encode(&definition, compiled);
        if (!error && definition.metadata_count) {
            error = ui_blueprint_validate_contract_data(compiled, author.authoring);
            if (error) {
                free(compiled->data);
                *compiled = (FileBytes){0};
            }
        }
    } else error = author.error;
    ui_blueprint_destroy(&author.snapshot.definition);
    destroy_author(&author);
    return error;
}

const char *ui_blueprint_compile_tree(Heap *heap, Value tree, const char *root, Text path,
                                      FileBytes *compiled, StringBuilder *detail)
{
    return compile_tree(heap, tree, root, path, NULL, NULL, (Text){0}, compiled, detail);
}

const char *ui_blueprint_compile_draft(Heap *heap, Value tree, const char *root, Text path, Text source,
                                       FileBytes *compiled, StringBuilder *detail)
{
    return compile_tree(heap, tree, root, path, NULL, NULL, source.length ? source : path, compiled, detail);
}

typedef struct {
    Heap *heap;
    uint64_t frame;
    AllocationSite site;
    const UiBlueprint *definition;
    uint32_t node, component;
    const uint32_t *first_ref, *next_ref;
    HeapStatus status;
    const char *error;
} BlueprintReader;

static bool make_document_dict(BlueprintReader *reader, Value *value)
{
    reader->status = heap_make_dict(reader->heap, TYPE_ANY, TYPE_ANY, false, reader->frame, reader->site, value);
    return reader->status == HEAP_OK;
}

static bool make_document_array(BlueprintReader *reader, Value *value)
{
    reader->status = heap_make_array(reader->heap, TYPE_ANY, 0, reader->frame, reader->site, value);
    return reader->status == HEAP_OK;
}

static bool put_field(BlueprintReader *reader, Value collection, const char *key, Value value)
{
    reader->status = key ? heap_dict_insert(reader->heap, collection, value_string(text_from_cstr(key)), value, TYPE_ANY, true) :
                           heap_array_add(reader->heap, collection, value, true);
    if (reader->status != HEAP_OK && value_is_managed(value)) heap_free(reader->heap, value);
    value_release(value);
    return reader->status == HEAP_OK;
}

static bool put_text(BlueprintReader *reader, Value collection, const char *key, uint32_t index)
{
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, reader->definition->strings[index])) {
        reader->status = HEAP_NO_MEMORY;
        string_builder_destroy(&builder);
        return false;
    }
    return put_field(reader, collection, key, string_builder_finish(&builder));
}

static bool document_resource(BlueprintReader *reader, Value properties, const char *name, uint32_t index)
{
    UiBlueprintResource resource = reader->definition->resources[index];
    if (!resource.has_region) return put_text(reader, properties, name, resource.path);
    Value value;
    if (!make_document_dict(reader, &value)) return false;
    if (!put_text(reader, value, "path", resource.path) ||
        !put_field(reader, value, "region", (Value){.kind = VALUE_RECT, .as.rect = resource.region})) {
        heap_free(reader->heap, value);
        return false;
    }
    return put_field(reader, properties, name, value);
}

static bool document_patch(BlueprintReader *reader, Value properties, const char *name, uint32_t index)
{
    UiBlueprintPatch patch = reader->definition->patches[index];
    Value value;
    if (!make_document_dict(reader, &value)) return false;
    if (!document_resource(reader, value, "image", patch.image) ||
        !put_field(reader, value, "value", (Value){.kind = VALUE_NINEPATCH, .as.ninepatch = patch.patch})) {
        heap_free(reader->heap, value);
        return false;
    }
    return put_field(reader, properties, name, value);
}

static bool document_item(BlueprintReader *reader, Value array, const UiBlueprintItem *items, uint32_t index)
{
    const UiBlueprintItem *item = &items[index];
    Value value;
    if (!make_document_dict(reader, &value)) return false;
    if (!put_field(reader, value, "id", value_integer(item->id)) || !put_text(reader, value, "text", item->text) ||
        (item->disabled && !put_field(reader, value, "disabled", value_bool(true))) ||
        (item->expanded && !put_field(reader, value, "expanded", value_bool(true))) ||
        (item->parent != UI_BLUEPRINT_NONE && !put_field(reader, value, "parent", value_integer(items[item->parent].id)))) {
        heap_free(reader->heap, value);
        return false;
    }
    return put_field(reader, array, NULL, value);
}

static bool document_text_run(BlueprintReader *reader, Value array, UiBlueprintTextRun run)
{
    if (!run.colored) return put_text(reader, array, NULL, run.text);
    Value record;
    if (!make_document_dict(reader, &record)) return false;
    Value color = {.kind = VALUE_COLOR, .as.color = run.color};
    if (!put_text(reader, record, "text", run.text) || !put_field(reader, record, "color", color)) {
        heap_free(reader->heap, record);
        return false;
    }
    return put_field(reader, array, NULL, record);
}

static bool document_animation(BlueprintReader *reader, Value array, const UiBlueprintAnimation *clip)
{
    Value record, frames;
    if (!make_document_dict(reader, &record)) return false;
    if (!put_text(reader, record, "name", clip->name) ||
        !put_field(reader, record, "fps", (Value){.kind = VALUE_FLOAT, .as.decimal = clip->fps}) ||
        !put_field(reader, record, "loop", value_bool(clip->loop)) || !make_document_array(reader, &frames)) {
        heap_free(reader->heap, record);
        return false;
    }
    for (uint32_t i = 0; i < clip->count; ++i) {
        const UiBlueprintAnimationFrame *frame = clip->frames + i;
        Value entry;
        if (!make_document_dict(reader, &entry)) {
            heap_free(reader->heap, frames);
            heap_free(reader->heap, record);
            return false;
        }
        if (!document_resource(reader, entry, "image", frame->image) ||
            (frame->duration && !put_field(reader, entry, "duration", (Value){.kind = VALUE_FLOAT, .as.decimal = frame->duration})) ||
            (frame->slice != UI_BLUEPRINT_NONE && !put_text(reader, entry, "slice", frame->slice))) {
            heap_free(reader->heap, entry);
            heap_free(reader->heap, frames);
            heap_free(reader->heap, record);
            return false;
        }
        if (!put_field(reader, frames, NULL, entry)) {
            heap_free(reader->heap, frames);
            heap_free(reader->heap, record);
            return false;
        }
    }
    if (!put_field(reader, record, "frames", frames)) {
        heap_free(reader->heap, record);
        return false;
    }
    return put_field(reader, array, NULL, record);
}

static bool document_property_list(BlueprintReader *reader, Value properties, const UiBlueprintProperty *property, const char *name)
{
    Value array;
    if (!make_document_array(reader, &array)) return false;
    for (uint32_t i = 0; i < property->as.list.count; ++i) {
        bool ok;
        if (property->id == UI_PROP_ITEMS) ok = document_item(reader, array, property->as.list.items, i);
        else if (property->id == UI_PROP_TEXT_RUNS) ok = document_text_run(reader, array, property->as.list.runs[i]);
        else if (property->id == UI_PROP_ANIMATIONS) ok = document_animation(reader, array, property->as.list.animations + i);
        else ok = put_text(reader, array, NULL, property->as.list.choices[i]);
        if (!ok) {
            heap_free(reader->heap, array);
            return false;
        }
    }
    return put_field(reader, properties, name, array);
}

static bool document_properties(BlueprintReader *reader, Value owner, UiBlueprintNode node, const bool *chosen)
{
    if (!node.property_count) return true;
    Value properties;
    if (!make_document_dict(reader, &properties)) return false;
    for (uint32_t i = 0; i < node.property_count; ++i) {
        const UiBlueprintProperty *property = &reader->definition->properties[node.first_property + i];
        if (chosen && !chosen[property->id]) continue;
        const UiPropertySpec *spec = &ui_property_specs[property->id];
        const char *name = spec->name.data;
        bool ok;
        switch (spec->type) {
        case TYPE_STRING: ok = put_text(reader, properties, name, property->as.index); break;
        case TYPE_IMAGE: case TYPE_FONT: case TYPE_UI_THEME:
            ok = document_resource(reader, properties, name, property->as.index);
            break;
        case TYPE_NINEPATCH: ok = document_patch(reader, properties, name, property->as.index); break;
        case TYPE_ARRAY: ok = document_property_list(reader, properties, property, name); break;
        default: ok = put_field(reader, properties, name, property->as.value); break;
        }
        if (!ok) {
            heap_free(reader->heap, properties);
            return false;
        }
    }
    size_t count;
    if (chosen && heap_count(reader->heap, properties, &count) == HEAP_OK && !count) {
        heap_free(reader->heap, properties);
        return true;
    }
    return put_field(reader, owner, "properties", properties);
}

const char *ui_blueprint_root_properties(Heap *heap, uint64_t frame, AllocationSite site,
                                         const UiBlueprint *definition, Value *result)
{
    BlueprintReader reader = {.heap = heap, .frame = frame, .site = site, .definition = definition};
    Value owner;
    if (!make_document_dict(&reader, &owner)) return heap_status_message(reader.status);
    bool success = document_properties(&reader, owner, definition->nodes[0], NULL);
    if (success) {
        reader.status = heap_dict_remove(heap, owner, value_string(text_from_cstr("properties")), frame, result);
        success = reader.status == HEAP_OK;
        if (success && result->kind == VALUE_NIL) success = make_document_dict(&reader, result);
    }
    heap_free(heap, owner);
    return success ? NULL : heap_status_message(reader.status);
}

static bool document_references(BlueprintReader *reader, Value owner, uint32_t node)
{
    if (reader->first_ref[node] == UI_BLUEPRINT_NONE) return true;
    Value refs;
    if (!make_document_array(reader, &refs)) return false;
    for (uint32_t ref = reader->first_ref[node]; ref != UI_BLUEPRINT_NONE; ref = reader->next_ref[ref]) {
        if (!put_text(reader, refs, NULL, reader->definition->refs[ref].name)) {
            heap_free(reader->heap, refs);
            return false;
        }
    }
    return put_field(reader, owner, "refs", refs);
}

static bool decode_document_node(BlueprintReader *reader, Value *result);

static bool document_children(BlueprintReader *reader, Value owner, uint32_t index)
{
    const UiBlueprint *def = reader->definition;
    Value children = {.kind = VALUE_NIL};
    bool ok = true;
    while (reader->node < def->node_count && def->nodes[reader->node].parent == index) {
        UiBlueprintRelation relation = def->nodes[reader->node].relation;
        const char *name = relation == UI_BLUEPRINT_TOOLTIP ? "tooltip" :
                           relation == UI_BLUEPRINT_ITEM_TEMPLATE ? "item_template" : NULL;
        if (!name && children.kind == VALUE_NIL && !make_document_array(reader, &children)) {
            ok = false;
            break;
        }
        Value child;
        if (!decode_document_node(reader, &child) || !put_field(reader, name ? owner : children, name, child)) {
            ok = false;
            break;
        }
    }
    if (children.kind == VALUE_ARRAY) {
        if (ok) return put_field(reader, owner, "children", children);
        heap_free(reader->heap, children);
    }
    return ok;
}

static bool document_metadata(BlueprintReader *reader, Value owner, uint32_t index,
                              UiBlueprintMetadataKind kind, const char *field)
{
    const FileBytes *bytes = ui_blueprint_metadata(reader->definition, index, kind);
    if (!bytes) return true;
    Value value;
    reader->error = ui_contract_decode(bytes, reader->heap, reader->frame, reader->site, &value);
    return !reader->error && put_field(reader, owner, field, value);
}

static bool decode_document_node(BlueprintReader *reader, Value *result)
{
    const UiBlueprint *def = reader->definition;
    uint32_t index = reader->node++;
    Value value;
    if (!make_document_dict(reader, &value)) return false;
    while (reader->component < def->component_count && def->components[reader->component].node < index) ++reader->component;
    bool ok = document_references(reader, value, index);
    if (ok && reader->component < def->component_count && def->components[reader->component].node == index) {
        const UiBlueprintComponent *component = &def->components[reader->component++];
        ok = put_text(reader, value, "component", component->path) &&
             document_metadata(reader, value, index, UI_BLUEPRINT_OVERRIDES, "overrides") &&
             document_metadata(reader, value, index, UI_BLUEPRINT_LINK_BINDINGS, "bindings");
        bool chosen[UI_PROPERTY_COUNT] = {0};
        chosen[UI_PROP_NAME] = component->name_overridden;
        const FileBytes *styles = ui_blueprint_metadata(def, index, UI_BLUEPRINT_CONTROL_OVERRIDES);
        if (ok && styles) {
            Heap heap = {0};
            Value fields;
            reader->error = ui_contract_decode(styles, &heap, 0, (AllocationSite){0}, &fields);
            size_t count = 0;
            if (!reader->error && (fields.kind != VALUE_ARRAY || heap_count(&heap, fields, &count) != HEAP_OK))
                reader->error = "invalid linked control overrides";
            for (size_t i = 0; !reader->error && i < count; ++i) {
                Value field;
                heap_array_get(&heap, fields, i, &field);
                UiPropertyId id = value_type(field) == TYPE_STRING ? ui_property_lookup(value_string_text(field)) : UI_PROPERTY_COUNT;
                if (!ui_property_link_override(id)) reader->error = "invalid linked control override";
                else chosen[id] = true;
            }
            ok = !reader->error;
            heap_destroy(&heap);
        }
        if (ok) ok = document_properties(reader, value, def->nodes[index], chosen);
        while (reader->node < def->node_count && def->nodes[reader->node].parent >= index) ++reader->node;
    } else if (ok) {
        UiBlueprintNode node = def->nodes[index];
        Value control = {.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_CONTROL, node.kind}};
        ok = put_field(reader, value, "control", control) && document_properties(reader, value, node, NULL) &&
             document_metadata(reader, value, index,
                 ui_blueprint_metadata(def, index, UI_BLUEPRINT_CONTRACT_SOURCE) ? UI_BLUEPRINT_CONTRACT_SOURCE : UI_BLUEPRINT_CONTRACT,
                 "contract") &&
             document_metadata(reader, value, index, UI_BLUEPRINT_BINDINGS, "bindings") &&
             document_children(reader, value, index);
    }
    if (ok) *result = value;
    else heap_free(reader->heap, value);
    return ok;
}

static const char *open_tree(Heap *heap, uint64_t frame, AllocationSite site, const UiBlueprint *definition, Value *tree)
{
    const char *error = NULL;
    uint32_t *first = malloc(definition->node_count * sizeof *first);
    uint32_t *next = definition->ref_count ? malloc(definition->ref_count * sizeof *next) : NULL;
    if (!first || (definition->ref_count && !next)) error = "out of memory reading blueprint reference names";
    if (!error) {
        for (uint32_t i = 0; i < definition->node_count; ++i) first[i] = UI_BLUEPRINT_NONE;
        for (uint32_t i = definition->ref_count; i-- > 0;) {
            const UiBlueprintReference *ref = &definition->refs[i];
            if (ref->inherited) continue;
            next[i] = first[ref->node];
            first[ref->node] = i;
        }
        BlueprintReader reader = {.heap = heap, .frame = frame, .site = site, .definition = definition,
                                  .first_ref = first, .next_ref = next};
        if (!decode_document_node(&reader, tree)) error = reader.error ? reader.error : heap_status_message(reader.status);
    }
    free(next);
    free(first);
    return error;
}

const char *ui_blueprint_open_tree(Heap *heap, uint64_t frame, AllocationSite site, const char *root,
                                   Text path, Value *tree)
{
    UiBlueprint definition = {0};
    const char *error = ui_blueprint_read_project(root, path, &definition);
    if (!error) error = open_tree(heap, frame, site, &definition, tree);
    ui_blueprint_destroy(&definition);
    return error;
}

const char *ui_blueprint_recompile(const char *root, Text path, const FileBytes *original,
                                   UiBlueprintLookup lookup, void *context, FileBytes *compiled,
                                   StringBuilder *detail)
{
    UiBlueprint definition = {0};
    const char *error = ui_blueprint_decode(original, &definition);
    Heap heap = {0};
    Value tree;
    if (!error) error = open_tree(&heap, 0, (AllocationSite){0}, &definition, &tree);
    ui_blueprint_destroy(&definition);
    if (!error) error = compile_tree(&heap, tree, root, path, lookup, context, (Text){0}, compiled, detail);
    heap_destroy(&heap);
    return error;
}
