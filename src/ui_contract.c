#include "ui_contract.h"
#include "archive.h"
#include "save.h"

#include <limits.h>
#include <math.h>
#include <string.h>

enum { CONTRACT_COUNT_LIMIT = 4096, CONTRACT_DEPTH_LIMIT = 64, CONTRACT_VALUE_LIMIT = 1048576 };

static const char *const type_names[UI_CONTRACT_TYPE_COUNT] = {
    "string", "number", "bool", "color", "vec2", "rect", "enum", "image", "image_slice", "resource", "dict",
};

Value ui_contract_field(Heap *heap, Value record, const char *name)
{
    Value value = {.kind = VALUE_NIL};
    if (record.kind == VALUE_DICT) heap_dict_get(heap, record, value_string(text_from_cstr(name)), &value);
    return value;
}

static Text contract_text(Value value)
{
    return value_type(value) == TYPE_STRING ? value_string_text(value) : (Text){0};
}

static bool text_is(Text text, const char *expected)
{
    return text_equal(text, text_from_cstr(expected));
}

static Value find_field(Heap *heap, Value records, const char *field, Text name)
{
    size_t count;
    if (records.kind == VALUE_ARRAY && heap_count(heap, records, &count) == HEAP_OK) {
        for (size_t i = 0; i < count; ++i) {
            Value item;
            if (heap_array_get(heap, records, i, &item) == HEAP_OK && item.kind == VALUE_DICT &&
                text_equal(contract_text(ui_contract_field(heap, item, field)), name)) return item;
        }
    }
    return (Value){.kind = VALUE_NIL};
}

Value ui_contract_find_name(Heap *heap, Value records, Text name)
{
    return find_field(heap, records, "name", name);
}

Value ui_contract_find_id(Heap *heap, Value records, Text id)
{
    return find_field(heap, records, "id", id);
}

UiContractType ui_contract_type(Heap *heap, Value definition)
{
    Text name = contract_text(ui_contract_field(heap, definition, "type"));
    for (unsigned i = 0; i < UI_CONTRACT_TYPE_COUNT; ++i) {
        if (text_is(name, type_names[i])) return (UiContractType)i;
    }
    return UI_CONTRACT_TYPE_COUNT;
}

bool ui_contract_array(Heap *heap, Value definition)
{
    Value array = ui_contract_field(heap, definition, "array");
    return array.kind == VALUE_BOOL && array.as.boolean;
}

Type ui_contract_value_type(UiContractType type, bool array)
{
    static const Type types[UI_CONTRACT_TYPE_COUNT] = {
        TYPE_STRING, TYPE_NUMBER, TYPE_BOOL, TYPE_COLOR, TYPE_VEC2, TYPE_RECT,
        TYPE_STRING, TYPE_ANY, TYPE_ANY, TYPE_ANY, TYPE_DICT,
    };
    return array ? TYPE_ARRAY : (unsigned)type < UI_CONTRACT_TYPE_COUNT ? types[type] : TYPE_ANY;
}

void ui_contract_release_value(Heap *heap, Value value)
{
    if (value_is_managed(value)) heap_free(heap, value);
    else value_release(value);
}

static bool valid_text(Text text)
{
    if (text.length && !text.data) return false;
    for (size_t i = 0; i < text.length;) {
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width || !text.data[i]) return false;
        i += width;
    }
    return true;
}

static const char *copy_text(Text text, Value *result)
{
    if (!valid_text(text)) return "component text must be valid UTF-8 without NUL bytes";
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, text)) {
        string_builder_destroy(&builder);
        return "out of memory copying component text";
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

static bool finite_value(Value value)
{
    switch (value.kind) {
    case VALUE_FLOAT: return isfinite(value.as.decimal);
    case VALUE_VEC2: return isfinite(value.as.vec2.x) && isfinite(value.as.vec2.y);
    case VALUE_RECT: return isfinite(value.as.rect.x) && isfinite(value.as.rect.y) &&
                            isfinite(value.as.rect.width) && isfinite(value.as.rect.height);
    default: return true;
    }
}

typedef struct {
    UiContractContext context;
    size_t remaining;
} ContractCopy;

static const char *copy_data(ContractCopy *copy, Heap *source, Value input, unsigned depth, Value *result);

static const char *count_values(Heap *source, Value value, size_t *count)
{
    HeapStatus status = heap_count(source, value, count);
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static const char *new_collection(ContractCopy *copy, bool dict, Value *result)
{
    UiContractContext ctx = copy->context;
    HeapStatus status = dict ? heap_make_dict(ctx.output_heap, TYPE_ANY, TYPE_ANY, false, ctx.frame, ctx.site, result) :
                               heap_make_array(ctx.output_heap, TYPE_ANY, 0, ctx.frame, ctx.site, result);
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static const char *append_value(ContractCopy *copy, Value collection, const Text *name, Value item)
{
    Heap *heap = copy->context.output_heap;
    HeapStatus status;
    if (name) {
        Value key;
        const char *failure = copy_text(*name, &key);
        if (failure) {
            ui_contract_release_value(heap, item);
            return failure;
        }
        status = heap_dict_insert(heap, collection, key, item, TYPE_ANY, true);
        value_release(key);
    } else status = heap_array_add(heap, collection, item, true);
    if (status != HEAP_OK) ui_contract_release_value(heap, item);
    else value_release(item);
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static const char *copy_collection(ContractCopy *copy, Heap *source, Value input, unsigned depth, Value *result)
{
    bool dict = input.kind == VALUE_DICT;
    size_t count;
    const char *failure = count_values(source, input, &count);
    if (failure) return failure;
    if (count > copy->remaining) return "component value exceeds its entry limit";
    failure = new_collection(copy, dict, result);
    if (failure) return failure;
    for (size_t i = 0; i < count && !failure; ++i) {
        HeapEntry entry;
        HeapStatus status = heap_entry(source, input, i, &entry);
        if (status != HEAP_OK) failure = heap_status_message(status);
        else if (dict && value_type(entry.key) != TYPE_STRING) failure = "component dictionary keys must be strings";
        else {
            Value item;
            failure = copy_data(copy, source, entry.value, depth + 1, &item);
            Text name = contract_text(entry.key);
            if (!failure) failure = append_value(copy, *result, dict ? &name : NULL, item);
        }
    }
    if (failure) heap_free(copy->context.output_heap, *result);
    return failure;
}

static const char *copy_data(ContractCopy *copy, Heap *source, Value input, unsigned depth, Value *result)
{
    if (depth >= CONTRACT_DEPTH_LIMIT || !copy->remaining) return "component value exceeds its nesting or entry limit";
    --copy->remaining;
    Type type = value_type(input);
    if (type == TYPE_STRING) return copy_text(value_string_text(input), result);
    if (type == TYPE_DICT || type == TYPE_ARRAY) return copy_collection(copy, source, input, depth, result);
    if (!(type == TYPE_NIL || type == TYPE_BOOL || type == TYPE_COLOR || type == TYPE_VEC2 || type == TYPE_RECT ||
          type_is_number(type)) || !finite_value(input)) return "unsupported component value";
    *result = input;
    return NULL;
}

const char *ui_contract_copy_data(Heap *source, Value input, Heap *target, uint64_t frame, AllocationSite site, Value *result)
{
    ContractCopy copy = {.context = {.output_heap = target, .frame = frame, .site = site}, .remaining = CONTRACT_VALUE_LIMIT};
    return copy_data(&copy, source, input, 0, result);
}

const char *ui_contract_encode(Heap *heap, Value input, FileBytes *result)
{
    Heap data = {0};
    Program program = {0};
    Value normalized;
    const char *failure = ui_contract_copy_data(heap, input, &data, 0, (AllocationSite){0}, &normalized);
    if (!failure) {
        failure = save_encode(&program, &data, normalized, false, result);
        ui_contract_release_value(&data, normalized);
    }
    heap_destroy(&data);
    return failure;
}

const char *ui_contract_decode(const FileBytes *bytes, Heap *heap, uint64_t frame, AllocationSite site, Value *result)
{
    Heap data = {0};
    Program program = {0};
    Value value;
    size_t offset;
    const char *failure = save_decode(&program, &data, bytes->data, bytes->count, 0, (AllocationSite){0}, &value, &offset);
    if (!failure) {
        failure = ui_contract_copy_data(&data, value, heap, frame, site, result);
        ui_contract_release_value(&data, value);
    }
    heap_destroy(&data);
    return failure;
}

static bool valid_region(Rect rect)
{
    double values[] = {rect.x, rect.y, rect.width, rect.height};
    for (size_t i = 0; i < sizeof values / sizeof *values; ++i) {
        if (!isfinite(values[i]) || values[i] != floor(values[i]) || values[i] < 0 || values[i] > INT_MAX) return false;
    }
    return rect.width > 0 && rect.height > 0;
}

const char *ui_contract_image(Heap *heap, Value value, bool needs_region, Text *path, Rect *region, bool *has_region)
{
    *path = (Text){0};
    *has_region = false;
    if (value.kind == VALUE_NIL) return NULL;
    if (value.kind == VALUE_DICT) {
        size_t count;
        const char *failure = count_values(heap, value, &count);
        if (failure) return failure;
        for (size_t i = 0; i < count; ++i) {
            HeapEntry entry;
            if (heap_entry(heap, value, i, &entry) != HEAP_OK) return "invalid component image descriptor";
            Text key = contract_text(entry.key);
            if (text_is(key, "path") && value_type(entry.value) == TYPE_STRING) *path = value_string_text(entry.value);
            else if (text_is(key, "region") && entry.value.kind == VALUE_RECT && valid_region(entry.value.as.rect)) {
                *region = entry.value.as.rect;
                *has_region = true;
            } else if (!(text_is(key, "slice") && value_type(entry.value) == TYPE_STRING && valid_text(value_string_text(entry.value))))
                return "component image descriptor requires a path and an optional whole-pixel region and slice name";
        }
    } else if (value_type(value) == TYPE_STRING) *path = value_string_text(value);
    else return "component image must be an asset path or image descriptor";
    if (!archive_path_valid(*path) || (needs_region && !*has_region)) return "invalid component image reference";
    return NULL;
}

static Value definition_schema(UiContractContext context, Value definition, UiContractType type)
{
    Text id = contract_text(ui_contract_field(context.schema_heap, definition, "definition"));
    Value schemas = ui_contract_field(context.schema_heap, context.contract, type == UI_CONTRACT_ENUM ? "enums" : "dictionaries");
    return ui_contract_find_id(context.schema_heap, schemas, id);
}

static const char *copy_property(ContractCopy *copy, Value definition, Heap *source, Value input, unsigned depth, Value *result);

static const char *copy_dictionary(ContractCopy *copy, Value schema, Heap *source, Value input, unsigned depth, Value *result)
{
    Heap *schema_heap = copy->context.schema_heap;
    Value fields = ui_contract_field(schema_heap, schema, "fields");
    size_t count, supplied;
    if (input.kind != VALUE_DICT || fields.kind != VALUE_ARRAY) return "component dictionary requires a structured value";
    const char *failure = count_values(source, input, &supplied);
    if (!failure) failure = count_values(schema_heap, fields, &count);
    if (failure) return failure;
    for (size_t i = 0; i < supplied; ++i) {
        HeapEntry entry;
        if (heap_entry(source, input, i, &entry) != HEAP_OK || value_type(entry.key) != TYPE_STRING)
            return "unknown field in structured component dictionary";
        Value by_id = ui_contract_find_id(schema_heap, fields, contract_text(entry.key));
        Value by_name = ui_contract_find_name(schema_heap, fields, contract_text(entry.key));
        if (by_id.kind != VALUE_DICT && by_name.kind != VALUE_DICT) return "unknown field in structured component dictionary";
        if (by_id.kind == VALUE_DICT && by_name.kind == VALUE_DICT && !value_equal(by_id, by_name))
            return "ambiguous field in structured component dictionary";
    }
    failure = new_collection(copy, true, result);
    if (failure) return failure;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value field, value, normalized;
        bool present;
        if (heap_array_get(schema_heap, fields, i, &field) != HEAP_OK) failure = "invalid component dictionary field";
        else {
            Value name = ui_contract_field(schema_heap, field, "name");
            Value id = ui_contract_field(schema_heap, field, "id");
            bool by_id = false;
            HeapStatus status = heap_dict_contains(source, input, name, &present);
            if (status == HEAP_OK && !value_equal(name, id)) status = heap_dict_contains(source, input, id, &by_id);
            if (status == HEAP_OK && copy->context.stable_keys && !present && !by_id) continue;
            if (status == HEAP_OK && present && by_id) failure = "duplicate authored dictionary field";
            else if (status == HEAP_OK && (present || by_id)) status = heap_dict_get(source, input, by_id ? id : name, &value);
            else if (status == HEAP_OK) value = ui_contract_field(schema_heap, field, "default");
            if (status != HEAP_OK) failure = heap_status_message(status);
            else if (!failure) failure = copy_property(copy, field, (present || by_id) ? source : schema_heap, value, depth + 1, &normalized);
            Text key = contract_text(copy->context.stable_keys ? id : name);
            if (!failure) failure = append_value(copy, *result, &key, normalized);
        }
    }
    if (failure) heap_free(copy->context.output_heap, *result);
    return failure;
}

static const char *copy_element(ContractCopy *copy, Value definition, Heap *source, Value input, unsigned depth, Value *result)
{
    if (depth >= CONTRACT_DEPTH_LIMIT || !copy->remaining) return "component value exceeds its nesting or entry limit";
    UiContractType type = ui_contract_type(copy->context.schema_heap, definition);
    Type actual = value_type(input);
    if (type == UI_CONTRACT_DICT) {
        --copy->remaining;
        Value schema = definition_schema(copy->context, definition, type);
        return schema.kind == VALUE_DICT ? copy_dictionary(copy, schema, source, input, depth, result) :
                                           "unknown component dictionary schema";
    }
    if (type == UI_CONTRACT_ENUM) {
        Value schema = definition_schema(copy->context, definition, type);
        Value members = ui_contract_field(copy->context.schema_heap, schema, "values");
        if (actual != TYPE_STRING || ui_contract_find_id(copy->context.schema_heap, members, contract_text(input)).kind != VALUE_DICT)
            return "unknown component enum value";
    } else if (type == UI_CONTRACT_IMAGE || type == UI_CONTRACT_IMAGE_SLICE) {
        Text path;
        Rect region;
        bool has_region;
        const char *failure = ui_contract_image(source, input, type == UI_CONTRACT_IMAGE_SLICE, &path, &region, &has_region);
        if (failure) return failure;
    } else if (type == UI_CONTRACT_RESOURCE) {
        if (input.kind != VALUE_NIL && (actual != TYPE_STRING || !archive_path_valid(contract_text(input))))
            return "invalid component resource reference";
    } else if (type == UI_CONTRACT_NUMBER) {
        if (!type_is_number(actual) || !finite_value(input)) return "component property requires a finite number";
    } else if (type == UI_CONTRACT_TYPE_COUNT || actual != ui_contract_value_type(type, false) || !finite_value(input))
        return "component property has an incompatible value type";
    return copy_data(copy, source, input, depth, result);
}

static const char *copy_property(ContractCopy *copy, Value definition, Heap *source, Value input, unsigned depth, Value *result)
{
    if (depth >= CONTRACT_DEPTH_LIMIT || !copy->remaining) return "component value exceeds its nesting or entry limit";
    if (!ui_contract_array(copy->context.schema_heap, definition)) return copy_element(copy, definition, source, input, depth, result);
    --copy->remaining;
    if (input.kind != VALUE_ARRAY) return "component array property requires an array";
    size_t count;
    const char *failure = count_values(source, input, &count);
    if (failure) return failure;
    if (count > copy->remaining) return "component array exceeds its entry limit";
    failure = new_collection(copy, false, result);
    if (failure) return failure;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value item, normalized;
        HeapStatus status = heap_array_get(source, input, i, &item);
        if (status != HEAP_OK) failure = heap_status_message(status);
        else failure = copy_element(copy, definition, source, item, depth + 1, &normalized);
        if (!failure) failure = append_value(copy, *result, NULL, normalized);
    }
    if (failure) heap_free(copy->context.output_heap, *result);
    return failure;
}

const char *ui_contract_copy_value(UiContractContext context, Value definition, Heap *source, Value input, Value *result)
{
    ContractCopy copy = {.context = context, .remaining = CONTRACT_VALUE_LIMIT};
    return copy_property(&copy, definition, source, input, 0, result);
}

static bool valid_identity(Text text)
{
    return text.length && text.length <= 128 && valid_text(text);
}

static const char *named_records(Heap *heap, Value records, bool optional)
{
    if (optional && records.kind == VALUE_NIL) return NULL;
    size_t count;
    if (records.kind != VALUE_ARRAY || heap_count(heap, records, &count) != HEAP_OK || count > CONTRACT_COUNT_LIMIT)
        return "invalid component definition list";
    for (size_t i = 0; i < count; ++i) {
        Value item;
        if (heap_array_get(heap, records, i, &item) != HEAP_OK || item.kind != VALUE_DICT)
            return "component definition requires a record";
        Text name = contract_text(ui_contract_field(heap, item, "name"));
        Text id = contract_text(ui_contract_field(heap, item, "id"));
        Value description = ui_contract_field(heap, item, "description");
        if (!name.length || name.length > 128 || !source_identifier(name) || !valid_identity(id) ||
            (description.kind != VALUE_NIL && (value_type(description) != TYPE_STRING || !valid_text(contract_text(description)))))
            return "invalid component definition name, identity or description";
        for (size_t j = 0; j < i; ++j) {
            Value prior;
            if (heap_array_get(heap, records, j, &prior) != HEAP_OK) return "invalid component definition record";
            if (text_equal(contract_text(ui_contract_field(heap, prior, "name")), name) ||
                text_equal(contract_text(ui_contract_field(heap, prior, "id")), id))
                return "duplicate component definition name or identity";
        }
    }
    return NULL;
}

static const char *validate_properties(UiContractContext context, Value properties, bool defaults, StringBuilder *detail)
{
    Heap *heap = context.schema_heap;
    const char *failure = named_records(heap, properties, true);
    if (failure || properties.kind == VALUE_NIL) return failure;
    size_t count;
    heap_count(heap, properties, &count);
    for (size_t i = 0; i < count && !failure; ++i) {
        Value property;
        heap_array_get(heap, properties, i, &property);
        UiContractType type = ui_contract_type(heap, property);
        Value array = ui_contract_field(heap, property, "array");
        if (type == UI_CONTRACT_TYPE_COUNT || (array.kind != VALUE_NIL && array.kind != VALUE_BOOL))
            failure = "invalid component property type";
        else if ((type == UI_CONTRACT_DICT || type == UI_CONTRACT_ENUM) && definition_schema(context, property, type).kind != VALUE_DICT)
            failure = "unknown component property definition";
        else if (defaults) {
            bool present;
            HeapStatus status = heap_dict_contains(heap, property, value_string(text_from_cstr("default")), &present);
            if (status != HEAP_OK || !present) failure = "component property needs a default value";
            else {
                Value value;
                failure = ui_contract_copy_value(context, property, heap, ui_contract_field(heap, property, "default"), &value);
                if (!failure) ui_contract_release_value(context.output_heap, value);
            }
        }
        if (failure && detail) string_builder_append(detail, contract_text(ui_contract_field(heap, property, "name")));
    }
    return failure;
}

const char *ui_contract_validate(Heap *heap, Value contract, StringBuilder *detail)
{
    if (contract.kind != VALUE_DICT) return "blueprint contract requires a dictionary";
    Heap scratch = {0};
    UiContractContext context = {.schema_heap = heap, .contract = contract, .output_heap = &scratch};
    Value enums = ui_contract_field(heap, contract, "enums"), dictionaries = ui_contract_field(heap, contract, "dictionaries");
    Value signals = ui_contract_field(heap, contract, "signals");
    const char *failure = named_records(heap, enums, true);
    if (!failure) failure = named_records(heap, dictionaries, true);
    if (!failure) failure = named_records(heap, signals, true);
    size_t count = 0;
    if (!failure && enums.kind == VALUE_ARRAY) {
        heap_count(heap, enums, &count);
        for (size_t i = 0; i < count && !failure; ++i) {
            Value schema;
            heap_array_get(heap, enums, i, &schema);
            Value members = ui_contract_field(heap, schema, "values");
            failure = named_records(heap, members, false);
            size_t member_count = 0;
            if (!failure) heap_count(heap, members, &member_count);
            for (size_t j = 0; !failure && j < member_count; ++j) {
                Value member;
                heap_array_get(heap, members, j, &member);
                Text path;
                Rect region;
                bool has_region;
                failure = ui_contract_image(heap, ui_contract_field(heap, member, "image"), false, &path, &region, &has_region);
            }
        }
    }
    if (!failure && dictionaries.kind == VALUE_ARRAY) {
        heap_count(heap, dictionaries, &count);
        for (size_t i = 0; i < count && !failure; ++i) {
            Value schema;
            heap_array_get(heap, dictionaries, i, &schema);
            if (ui_contract_find_id(heap, enums, contract_text(ui_contract_field(heap, schema, "id"))).kind == VALUE_DICT ||
                ui_contract_find_name(heap, enums, contract_text(ui_contract_field(heap, schema, "name"))).kind == VALUE_DICT)
                failure = "duplicate shared enum or dictionary identity or name";
            else if (ui_contract_field(heap, schema, "fields").kind != VALUE_ARRAY)
                failure = "dictionary schema requires a field array";
            else failure = validate_properties(context, ui_contract_field(heap, schema, "fields"), true, detail);
        }
    }
    if (!failure && signals.kind == VALUE_ARRAY) {
        heap_count(heap, signals, &count);
        for (size_t i = 0; i < count && !failure; ++i) {
            Value signal;
            heap_array_get(heap, signals, i, &signal);
            failure = validate_properties(context, ui_contract_field(heap, signal, "parameters"), false, detail);
        }
    }
    if (!failure) failure = validate_properties(context, ui_contract_field(heap, contract, "properties"), true, detail);
    heap_destroy(&scratch);
    return failure;
}

static const char *visit_value(UiContractContext context, Value definition, Heap *source, Value value, bool element,
                               UiContractResourceVisit visit, void *user, unsigned depth)
{
    if (depth >= CONTRACT_DEPTH_LIMIT) return "component resource reference exceeds its nesting limit";
    if (!element && ui_contract_array(context.schema_heap, definition)) {
        size_t count;
        const char *failure = count_values(source, value, &count);
        if (failure) return failure;
        for (size_t i = 0; i < count && !failure; ++i) {
            Value item;
            HeapStatus status = heap_array_get(source, value, i, &item);
            failure = status == HEAP_OK ? visit_value(context, definition, source, item, true, visit, user, depth + 1) :
                                          heap_status_message(status);
        }
        return failure;
    }
    UiContractType type = ui_contract_type(context.schema_heap, definition);
    if (type == UI_CONTRACT_IMAGE || type == UI_CONTRACT_IMAGE_SLICE) {
        Text path;
        Rect region = {0};
        bool has_region;
        const char *failure = ui_contract_image(source, value, type == UI_CONTRACT_IMAGE_SLICE, &path, &region, &has_region);
        if (!failure && path.length) failure = visit(user, true, path, region, has_region);
        return failure;
    }
    if (type == UI_CONTRACT_RESOURCE && value.kind != VALUE_NIL)
        return visit(user, false, contract_text(value), (Rect){0}, false);
    if (type == UI_CONTRACT_DICT) {
        Heap *schema = context.schema_heap;
        Value fields = ui_contract_field(schema, definition_schema(context, definition, type), "fields");
        size_t count;
        const char *failure = count_values(schema, fields, &count);
        if (failure) return failure;
        for (size_t i = 0; i < count && !failure; ++i) {
            Value field, item;
            bool present;
            if (heap_array_get(schema, fields, i, &field) != HEAP_OK) return "invalid component dictionary schema";
            Value key = ui_contract_field(schema, field, "name");
            HeapStatus status = heap_dict_contains(source, value, key, &present);
            if (!status && !present) {
                key = ui_contract_field(schema, field, "id");
                status = heap_dict_contains(source, value, key, &present);
            }
            if (!status && present) status = heap_dict_get(source, value, key, &item);
            else if (!status) item = ui_contract_field(schema, field, "default");
            failure = status ? heap_status_message(status) : visit_value(context, field, present ? source : schema, item,
                                                                        false, visit, user, depth + 1);
        }
        return failure;
    }
    return NULL;
}

const char *ui_contract_visit_value(UiContractContext context, Value definition, Heap *source, Value value,
                                   UiContractResourceVisit visit, void *user)
{
    return visit_value(context, definition, source, value, false, visit, user, 0);
}

static const char *visit_defaults(UiContractContext ctx, Value properties, UiContractResourceVisit visit, void *user)
{
    if (properties.kind == VALUE_NIL) return NULL;
    size_t count;
    const char *failure = count_values(ctx.schema_heap, properties, &count);
    if (failure) return failure;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value property;
        if (heap_array_get(ctx.schema_heap, properties, i, &property) != HEAP_OK) return "invalid component property definition";
        failure = ui_contract_visit_value(ctx, property, ctx.schema_heap, ui_contract_field(ctx.schema_heap, property, "default"), visit, user);
    }
    return failure;
}

const char *ui_contract_visit_resources(Heap *heap, Value contract, UiContractResourceVisit visit, void *user)
{
    UiContractContext ctx = {.schema_heap = heap, .contract = contract};
    Value enums = ui_contract_field(heap, contract, "enums"), dictionaries = ui_contract_field(heap, contract, "dictionaries");
    const char *failure = NULL;
    size_t count = 0;
    if (enums.kind == VALUE_ARRAY) failure = count_values(heap, enums, &count);
    for (size_t i = 0; i < count && !failure; ++i) {
        Value schema;
        if (heap_array_get(heap, enums, i, &schema) != HEAP_OK) return "invalid component enum definition";
        Value values = ui_contract_field(heap, schema, "values");
        size_t members;
        failure = count_values(heap, values, &members);
        for (size_t j = 0; !failure && j < members; ++j) {
            Value member;
            if (heap_array_get(heap, values, j, &member) != HEAP_OK) return "invalid component enum value";
            Text path;
            Rect region = {0};
            bool has_region;
            failure = ui_contract_image(heap, ui_contract_field(heap, member, "image"), false, &path, &region, &has_region);
            if (!failure && path.length) failure = visit(user, true, path, region, has_region);
        }
    }
    count = 0;
    if (!failure && dictionaries.kind == VALUE_ARRAY) failure = count_values(heap, dictionaries, &count);
    for (size_t i = 0; i < count && !failure; ++i) {
        Value schema;
        if (heap_array_get(heap, dictionaries, i, &schema) != HEAP_OK) return "invalid component dictionary definition";
        failure = visit_defaults(ctx, ui_contract_field(heap, schema, "fields"), visit, user);
    }
    return failure ? failure : visit_defaults(ctx, ui_contract_field(heap, contract, "properties"), visit, user);
}

static const char *canonical_defaults(Heap *heap, Value record, UiContractContext context, const char *field)
{
    Value definitions = ui_contract_field(heap, record, field);
    if (definitions.kind == VALUE_NIL) return NULL;
    size_t count;
    if (heap_count(heap, definitions, &count) != HEAP_OK) return "invalid component definitions";
    for (size_t i = 0; i < count; ++i) {
        Value property;
        heap_array_get(heap, definitions, i, &property);
        Value value;
        const char *error = ui_contract_copy_value(context, property, heap, ui_contract_field(heap, property, "default"), &value);
        if (error) return error;
        HeapStatus status = heap_dict_set(heap, property, value_string(text_from_cstr("default")), value, TYPE_ANY);
        if (status != HEAP_OK) ui_contract_release_value(heap, value);
        else value_release(value);
        if (status != HEAP_OK) return heap_status_message(status);
    }
    return NULL;
}

const char *ui_contract_canonicalize(Heap *heap, Value source, Value merged)
{
    UiContractContext context = {.schema_heap = heap, .contract = merged, .output_heap = heap, .stable_keys = true};
    const char *failure = canonical_defaults(heap, source, context, "properties");
    Value dictionaries = ui_contract_field(heap, source, "dictionaries");
    size_t count = 0;
    if (dictionaries.kind == VALUE_ARRAY) heap_count(heap, dictionaries, &count);
    for (size_t i = 0; i < count && !failure; ++i) {
        Value schema;
        heap_array_get(heap, dictionaries, i, &schema);
        failure = canonical_defaults(heap, schema, context, "fields");
    }
    return failure;
}
