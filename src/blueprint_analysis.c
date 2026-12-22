#include "blueprint_analysis.h"
#include "archive.h"
#include "paths.h"
#include "ui_blueprint_project.h"
#include "ui_contract.h"

#include <stdlib.h>
#include <string.h>

typedef enum {
    BLUEPRINT_MUTATION_PATH, BLUEPRINT_MUTATION_PREFIX, BLUEPRINT_MUTATION_SUFFIX,
} BlueprintMutationMatch;

struct BlueprintMutation {
    Text path;
    BlueprintMutationMatch match;
    BlueprintMutation *next;
};

static Text copy_text(Arena *arena, Text text)
{
    char *copy = arena_alloc(arena, text.length + 1);
    if (copy && text.length) memcpy(copy, text.data, text.length);
    return (Text){copy, copy ? text.length : 0};
}

bool blueprint_origin_known(BlueprintOrigin origin)
{
    if (!origin.asset || origin.asset->may_change) return false;
    for (const BlueprintGuard *guard = origin.guard; guard; guard = guard->previous)
        if (*guard->assigned) return false;
    return true;
}

static bool matches_mutation(const BlueprintMutation *mutation, Text path)
{
    if (!mutation->path.length) return true;
    if (mutation->match == BLUEPRINT_MUTATION_PATH || mutation->path.length == path.length)
        return text_equal(mutation->path, path);
    if (mutation->path.length > path.length) return false;
    if (mutation->match == BLUEPRINT_MUTATION_PREFIX)
        return path.data[mutation->path.length] == '/' && !memcmp(path.data, mutation->path.data, mutation->path.length);
    size_t offset = path.length - mutation->path.length;
    return path.data[offset - 1] == '/' && !memcmp(path.data + offset, mutation->path.data, mutation->path.length);
}

static Text project_relative(const char *base, const char *path)
{
    size_t prefix = strlen(base);
    if (path[prefix] == '/') ++prefix;
    return text_from_cstr(path + prefix);
}

bool blueprint_mark_mutable(Program *program, BlueprintStorageChange change, const Source *source,
                            Span span, Diagnostic *diag)
{
    if (!program->root || program->from_image) return true;
    Text path = change.path;
    if (path.data && ((!change.prefix && !ui_blueprint_path(path)) ||
                      (change.root && !archive_path_valid(path)))) return true;
    Text relative = {0};
    BlueprintMutationMatch match = change.prefix ? BLUEPRINT_MUTATION_PREFIX : BLUEPRINT_MUTATION_PATH;
    char *normal = NULL, *base = NULL, *directory = NULL, *actual = NULL;
    if (change.root && !change.root->data) {
        relative = path;
        match = BLUEPRINT_MUTATION_SUFFIX;
    } else {
        const char *root = program->root;
        if (change.root) {
            if (path_project(root, *change.root, &directory)) goto outside;
            actual = path_real(directory, true);
            root = actual ? actual : directory;
        }
        if (path.data || change.root) {
            if (path_project(program->root, text_from_cstr("."), &base) ||
                path_project(root, path.data ? path : text_from_cstr("."), &normal)) goto outside;
            if (path_contains(base, normal)) {
                relative = project_relative(base, normal);
                if (!path.data) match = BLUEPRINT_MUTATION_PREFIX;
            } else if (path.data || !path_contains(normal, base)) {
                goto outside;
            }
        }
    }
    BlueprintMutation *mutation = arena_alloc(&program->arena, sizeof *mutation);
    if (mutation) {
        mutation->path = copy_text(&program->arena, relative.length ? relative : text_from_cstr(""));
        mutation->match = match;
    }
    free(normal);
    free(base);
    free(directory);
    free(actual);
    if (!mutation || !mutation->path.data) {
        diagnostic_set(diag, source, span, "BL0001", "cannot record the UI blueprint storage change");
        return false;
    }
    mutation->next = program->blueprint_mutations;
    program->blueprint_mutations = mutation;
    for (BlueprintAsset *asset = program->blueprint_assets; asset; asset = asset->next)
        asset->may_change |= matches_mutation(mutation, asset->path);
    return true;

outside:
    free(normal);
    free(base);
    free(directory);
    free(actual);
    return true;
}

UiKind blueprint_origin_kind(BlueprintOrigin origin)
{
    return origin.asset ? (UiKind)origin.asset->kinds[origin.node] : UI_CONTROL_COUNT;
}

const char *blueprint_contract_decode(BlueprintOrigin origin, Heap *heap, Value *result)
{
    if (!blueprint_origin_known(origin)) return "unknown blueprint origin";
    const FileBytes *bytes = ui_blueprint_metadata(&origin.asset->index, origin.node, UI_BLUEPRINT_CONTRACT);
    if (!bytes) return "blueprint has no public component contract";
    return ui_contract_decode(bytes, heap, 0, (AllocationSite){0}, result);
}

static BlueprintOrigin data_origin(Program *program, BlueprintOrigin origin, Heap *heap, Value property)
{
    if (property.kind != VALUE_DICT) return (BlueprintOrigin){0};
    UiContractType kind = ui_contract_type(heap, property);
    if (kind == UI_CONTRACT_TYPE_COUNT) return (BlueprintOrigin){0};
    origin.data_element = ui_contract_value_type(kind, false);
    origin.data_array = ui_contract_array(heap, property);
    origin.data_schema = (Text){0};
    if (kind == UI_CONTRACT_DICT || kind == UI_CONTRACT_ENUM)
        origin.data_schema = copy_text(&program->arena, value_string_text(ui_contract_field(heap, property, "definition")));
    return origin;
}

BlueprintOrigin blueprint_property_origin(Program *program, BlueprintOrigin origin, Text name)
{
    Heap heap = {0};
    Value contract;
    BlueprintOrigin result = {0};
    if (name.data && !blueprint_contract_decode(origin, &heap, &contract)) {
        Value property = ui_contract_find_name(&heap, ui_contract_field(&heap, contract, "properties"), name);
        result = data_origin(program, origin, &heap, property);
    }
    heap_destroy(&heap);
    return result;
}

BlueprintOrigin blueprint_enum_origin(Program *program, BlueprintOrigin origin, Text name, Text member)
{
    Heap heap = {0};
    Value contract;
    BlueprintOrigin result = {0};
    if (name.data && !blueprint_contract_decode(origin, &heap, &contract)) {
        Value schema = ui_contract_find_name(&heap, ui_contract_field(&heap, contract, "enums"), name);
        if (schema.kind == VALUE_DICT) {
            result = origin;
            result.data_element = TYPE_STRING;
            result.data_schema = copy_text(&program->arena, value_string_text(ui_contract_field(&heap, schema, "id")));
            Value entry = ui_contract_find_name(&heap, ui_contract_field(&heap, schema, "values"), member);
            if (entry.kind == VALUE_DICT)
                result.enum_member = copy_text(&program->arena, value_string_text(ui_contract_field(&heap, entry, "id")));
        }
    }
    heap_destroy(&heap);
    return result;
}

BlueprintOrigin blueprint_data_child(Program *program, BlueprintOrigin origin, Text name, bool numeric, Text *description)
{
    if (!blueprint_origin_known(origin)) return (BlueprintOrigin){0};
    if (origin.data_array) {
        if (!numeric) return (BlueprintOrigin){0};
        origin.data_array = false;
        return origin;
    }
    if (origin.data_element != TYPE_DICT || !name.data || !origin.data_schema.length) return (BlueprintOrigin){0};
    Heap heap = {0};
    Value contract;
    BlueprintOrigin result = {0};
    if (!blueprint_contract_decode(origin, &heap, &contract)) {
        Value schema = ui_contract_find_id(&heap, ui_contract_field(&heap, contract, "dictionaries"), origin.data_schema);
        Value field = ui_contract_find_name(&heap, ui_contract_field(&heap, schema, "fields"), name);
        if (field.kind == VALUE_DICT) {
            result = data_origin(program, origin, &heap, field);
            Value doc = ui_contract_field(&heap, field, "description");
            if (value_type(doc) == TYPE_STRING) *description = copy_text(&program->arena, value_string_text(doc));
        }
    }
    heap_destroy(&heap);
    return result;
}

static bool contract_warning(Program *program, const Source *source, Span span, const char *message, Diagnostic *diag)
{
    Diagnostic warning = {0};
    diagnostic_set(&warning, source, span, "BL3102", "%s", message);
    warning.warning = true;
    if (VECTOR_PUSH(&program->warnings, warning)) return true;
    diagnostic_set(diag, source, span, "BL0001", "cannot allocate component diagnostic");
    return false;
}

bool blueprint_snapshot_diagnose(Program *program, BlueprintOrigin origin, const Source *source, Span span, Diagnostic *diag)
{
    if (!blueprint_origin_known(origin) || (!origin.data_array && origin.data_element != TYPE_DICT)) return true;
    return contract_warning(program, source, span,
        "component property returns an owned snapshot; store it in a variable and free it after use", diag);
}

static bool contract_type_compatible(UiContractType kind, bool array, Type type)
{
    if (type == TYPE_ANY || type == TYPE_INFER) return true;
    if (array) return type_base(type) == TYPE_ARRAY;
    if (kind == UI_CONTRACT_NUMBER) return type_is_number(type);
    if (kind == UI_CONTRACT_DICT) return type_base(type) == TYPE_DICT;
    if (kind == UI_CONTRACT_IMAGE || kind == UI_CONTRACT_IMAGE_SLICE)
        return type == TYPE_NIL || type == TYPE_STRING || type_base(type) == TYPE_DICT;
    if (kind == UI_CONTRACT_RESOURCE) return type == TYPE_NIL || type == TYPE_STRING;
    return type == ui_contract_value_type(kind, false);
}

static Text enum_resource(Heap *heap, Value contract, Text definition)
{
    Value references = ui_contract_field(heap, contract, "shared");
    size_t count = 0;
    if (references.kind == VALUE_ARRAY) heap_count(heap, references, &count);
    for (size_t i = 0; i < count; ++i) {
        Value reference;
        heap_array_get(heap, references, i, &reference);
        Value ids = ui_contract_field(heap, reference, "enums");
        size_t id_count = 0;
        if (ids.kind == VALUE_ARRAY) heap_count(heap, ids, &id_count);
        for (size_t j = 0; j < id_count; ++j) {
            Value id;
            heap_array_get(heap, ids, j, &id);
            if (text_equal(value_string_text(id), definition))
                return value_string_text(ui_contract_field(heap, reference, "id"));
        }
    }
    return (Text){0};
}

static bool contract_enum_compatible(Heap *heap, Value contract, Value property, BlueprintContractCall call)
{
    if (ui_contract_type(heap, property) != UI_CONTRACT_ENUM || ui_contract_array(heap, property)) return true;
    Text definition = value_string_text(ui_contract_field(heap, property, "definition"));
    BlueprintOrigin value = call.value_origin;
    bool known = blueprint_origin_known(value) && value.data_element == TYPE_STRING &&
                 !value.data_array && value.data_schema.length;
    if (known) {
        if (!text_equal(definition, value.data_schema)) return false;
        Value source_contract;
        if (!blueprint_contract_decode(value, heap, &source_contract) &&
            !text_equal(enum_resource(heap, contract, definition),
                        enum_resource(heap, source_contract, value.data_schema))) return false;
    }
    Text member = known && value.enum_member.data ? value.enum_member : call.member;
    if (!member.data) return true;
    Value schema = ui_contract_find_id(heap, ui_contract_field(heap, contract, "enums"), definition);
    return ui_contract_find_id(heap, ui_contract_field(heap, schema, "values"), member).kind == VALUE_DICT;
}

bool blueprint_contract_diagnose(Program *program, NativeId operation, BlueprintContractCall call,
                                 const Source *source, Diagnostic *diag)
{
    if (!call.name.data || !blueprint_origin_known(call.origin)) return true;
    Heap heap = {0};
    Value contract;
    const char *failure = blueprint_contract_decode(call.origin, &heap, &contract);
    Span span = call.name_span;
    if (!failure) {
        const char *field = operation == NATIVE_UI_ENUM_VALUE ? "enums" :
                            operation == NATIVE_UI_COMPONENT_SIGNAL ? "signals" : "properties";
        Value records = ui_contract_field(&heap, contract, field);
        Value record = ui_contract_find_name(&heap, records, call.name);
        if (record.kind != VALUE_DICT) failure = operation == NATIVE_UI_ENUM_VALUE ? "unknown component enum" :
                                                operation == NATIVE_UI_COMPONENT_SIGNAL ? "unknown public component signal" :
                                                "unknown public component property";
        else if (operation == NATIVE_UI_ENUM_VALUE && call.member.data) {
            Value members = ui_contract_field(&heap, record, "values");
            if (ui_contract_find_name(&heap, members, call.member).kind != VALUE_DICT) {
                failure = "unknown component enum member";
                span = call.member_span;
            }
        } else if (operation == NATIVE_UI_SET_PROPERTY &&
                   !contract_type_compatible(ui_contract_type(&heap, record), ui_contract_array(&heap, record), call.value_type)) {
            failure = "value type is incompatible with public component property";
            span = call.value_span;
        } else if (operation == NATIVE_UI_SET_PROPERTY && !contract_enum_compatible(&heap, contract, record, call)) {
            failure = "enum value is incompatible with public component property";
            span = call.value_span;
        }
    }
    heap_destroy(&heap);
    return !failure || contract_warning(program, source, span, failure, diag);
}

static bool index_blueprint(Arena *arena, BlueprintAsset *asset, const UiBlueprint *source)
{
    UiBlueprint *index = &asset->index;
    asset->kinds = arena_alloc(arena, source->node_count);
    if (!asset->kinds) return false;
    for (uint32_t i = 0; i < source->node_count; ++i) asset->kinds[i] = (uint8_t)source->nodes[i].kind;
    index->node_count = source->node_count;
    size_t contract_count = 0;
    for (uint32_t i = 0; i < source->metadata_count; ++i)
        if (source->metadata[i].kind == UI_BLUEPRINT_CONTRACT) ++contract_count;
    if (contract_count) {
        index->metadata = arena_alloc(arena, contract_count * sizeof *index->metadata);
        index->blobs = arena_alloc(arena, contract_count * sizeof *index->blobs);
        uint32_t *mapping = arena_alloc(arena, source->blob_count * sizeof *mapping);
        if (!index->metadata || !index->blobs || !mapping) return false;
        for (uint32_t i = 0; i < source->blob_count; ++i) mapping[i] = UI_BLUEPRINT_NONE;
        for (uint32_t i = 0; i < source->metadata_count; ++i) {
            UiBlueprintMetadata entry = source->metadata[i];
            if (entry.kind != UI_BLUEPRINT_CONTRACT) continue;
            if (mapping[entry.blob] == UI_BLUEPRINT_NONE) {
                FileBytes bytes = source->blobs[entry.blob];
                uint8_t *copy = arena_alloc(arena, bytes.count);
                if (!copy) return false;
                memcpy(copy, bytes.data, bytes.count);
                uint32_t index_blob = index->blob_count++;
                index->blobs[index_blob] = (FileBytes){.data = copy, .count = bytes.count};
                mapping[entry.blob] = index_blob;
            }
            entry.blob = mapping[entry.blob];
            index->metadata[index->metadata_count++] = entry;
        }
    }
    index->ref_count = source->ref_count;
    index->name_count = source->name_count;
    index->string_count = source->ref_count + source->name_count;
    if (!index->string_count) return true;
    index->refs = arena_alloc(arena, index->string_count * sizeof *index->refs);
    index->strings = arena_alloc(arena, index->string_count * sizeof *index->strings);
    if (!index->refs || !index->strings) return false;
    index->names = index->refs + index->ref_count;
    for (uint32_t i = 0; i < index->string_count; ++i) {
        UiBlueprintReference ref = i < source->ref_count ? source->refs[i] : source->names[i - source->ref_count];
        index->strings[i] = copy_text(arena, source->strings[ref.name]);
        if (!index->strings[i].data) return false;
        ref.name = i;
        index->refs[i] = ref;
    }
    return true;
}

BlueprintOrigin blueprint_asset_origin(Program *program, Text name, const Source *source, Span span, Diagnostic *diag)
{
    if (!program->root || !name.length || !ui_blueprint_path(name) || program->from_image) return (BlueprintOrigin){0};
    char *base = NULL, *path = NULL;
    BlueprintAsset *asset = NULL;
    if (path_project(program->root, text_from_cstr("."), &base) ||
        path_project(program->root, name, &path) || !path_contains(base, path)) goto done;
    Text relative = project_relative(base, path);
    for (asset = program->blueprint_assets; asset; asset = asset->next)
        if (text_equal(asset->path, relative)) goto done;
    asset = arena_alloc(&program->arena, sizeof *asset);
    if (!asset || !(asset->path = copy_text(&program->arena, relative)).data) goto memory_error;
    asset->next = program->blueprint_assets;
    program->blueprint_assets = asset;
    for (const BlueprintMutation *effect = program->blueprint_mutations; effect; effect = effect->next)
        asset->may_change |= matches_mutation(effect, asset->path);
    char *file = file_project_asset_path(program->root, relative);
    if (file) {
        FileBytes bytes = {0};
        UiBlueprint definition = {0};
        const char *failure = ui_blueprint_read_file(file, &bytes);
        if (!failure) failure = ui_blueprint_decode(&bytes, &definition);
        bool indexed = failure || index_blueprint(&program->arena, asset, &definition);
        if (!failure && indexed) {
            asset->file = copy_text(&program->arena, text_from_cstr(file)).data;
            indexed = asset->file != NULL;
        }
        ui_blueprint_destroy(&definition);
        free(bytes.data);
        free(file);
        if (!indexed) goto memory_error;
    }
    goto done;

memory_error:
    diagnostic_set(diag, source, span, "BL0001", "cannot index UI blueprint nodes and references");
    asset = NULL;
done:
    free(base);
    free(path);
    return (BlueprintOrigin){.asset = asset && asset->file ? asset : NULL};
}
