#include "input_config.h"
#include "json.h"

enum { INPUT_CONFIG_VERSION = 1 };

static HeapStatus put_field(Heap *heap, Value object, const char *name, Value value)
{
    Value key = value_string(text_from_cstr(name));
    return heap_dict_insert(heap, object, key, value, TYPE_ANY, true);
}

static Value field(Heap *heap, Value object, const char *name)
{
    Value result = {.kind = VALUE_NIL};
    heap_dict_get(heap, object, value_string(text_from_cstr(name)), &result);
    return result;
}

static HeapStatus add_binding(Heap *heap, Value actions, InputBinding binding, uint64_t frame, AllocationSite site)
{
    Value row, controls;
    HeapStatus status = heap_make_dict(heap, TYPE_STRING, TYPE_ANY, false, frame, site, &row);
    if (status != HEAP_OK) {
        return status;
    }
    status = heap_make_array(heap, TYPE_STRING, 0, frame, site, &controls);
    if (status != HEAP_OK) {
        heap_free(heap, row);
        return status;
    }
    status = put_field(heap, row, "bindings", controls);
    if (status != HEAP_OK) {
        heap_free(heap, controls);
        heap_free(heap, row);
        return status;
    }
    const struct {
        const char *key;
        Value value;
    } fields[] = {
        {"action", value_string(binding.key.action)},
        {"context", value_string(binding.key.context)},
        {"player", value_integer(binding.key.player)},
        {"threshold", {VALUE_FLOAT, {.decimal = binding.threshold}}},
        {"deadzone", {VALUE_FLOAT, {.decimal = binding.deadzone}}},
    };
    for (size_t i = 0; status == HEAP_OK && i < sizeof fields / sizeof *fields; ++i) {
        status = put_field(heap, row, fields[i].key, fields[i].value);
    }
    if (status == HEAP_OK) {
        status = heap_array_reserve(heap, controls, binding.count);
    }
    for (size_t i = 0; status == HEAP_OK && i < binding.count; ++i) {
        status = heap_array_add(heap, controls, value_string(binding.controls[i]), false);
    }
    if (status == HEAP_OK) {
        status = heap_array_add(heap, actions, row, true);
    }
    if (status != HEAP_OK) {
        heap_free(heap, row);
    }
    return status;
}

const char *input_config_encode(const Input *input, Heap *heap, uint64_t frame, AllocationSite site, Value *result)
{
    Value document, actions;
    HeapStatus status = heap_make_dict(heap, TYPE_STRING, TYPE_ANY, false, frame, site, &document);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    status = heap_make_array(heap, TYPE_DICT, 0, frame, site, &actions);
    if (status == HEAP_OK) {
        status = put_field(heap, document, "actions", actions);
        if (status != HEAP_OK) {
            heap_free(heap, actions);
        }
    }
    if (status == HEAP_OK) {
        status = put_field(heap, document, "version", value_integer(INPUT_CONFIG_VERSION));
    }
    size_t count = input_binding_count(input);
    if (status == HEAP_OK) {
        status = heap_array_reserve(heap, actions, count);
    }
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        status = add_binding(heap, actions, input_binding_at(input, i), frame, site);
    }
    const char *failure = status == HEAP_OK ? json_encode_limit(heap, document, INPUT_CONFIG_LIMIT, result) :
                                            heap_status_message(status);
    heap_free(heap, document);
    return failure;
}

static const char *read_binding(InputProfile *profile, Heap *heap, Value row)
{
    if (row.kind != VALUE_DICT) {
        return "input profile actions must be objects";
    }
    Value action = field(heap, row, "action");
    Value context = field(heap, row, "context");
    Value labels = field(heap, row, "bindings");
    Value threshold, deadzone;
    int64_t player;
    size_t count;
    if (value_type(action) != TYPE_STRING || value_type(context) != TYPE_STRING ||
        !value_as_integer(field(heap, row, "player"), &player) ||
        value_coerce(field(heap, row, "threshold"), TYPE_FLOAT, &threshold) ||
        value_coerce(field(heap, row, "deadzone"), TYPE_FLOAT, &deadzone) ||
        labels.kind != VALUE_ARRAY || heap_count(heap, labels, &count) != HEAP_OK ||
        !count || count > INPUT_BINDING_LIMIT) {
        return "input profile needs action, context, player, threshold, deadzone and 1..32 bindings";
    }
    Text controls[INPUT_BINDING_LIMIT];
    for (size_t i = 0; i < count; ++i) {
        Value label;
        if (heap_array_get(heap, labels, i, &label) != HEAP_OK || value_type(label) != TYPE_STRING) {
            return "input profile bindings must be strings";
        }
        controls[i] = value_string_text(label);
    }
    InputActionKey key = {value_string_text(action), value_string_text(context), player};
    InputBinding binding = {key, controls, count, threshold.as.decimal, deadzone.as.decimal};
    return input_profile_bind(profile, binding);
}

const char *input_config_apply(Input *input, Heap *heap, Value document)
{
    int64_t version;
    if (document.kind != VALUE_DICT || !value_as_integer(field(heap, document, "version"), &version) ||
        version != INPUT_CONFIG_VERSION) {
        return "expected a version 1 input binding profile";
    }
    Value actions = field(heap, document, "actions");
    size_t count;
    if (actions.kind != VALUE_ARRAY || heap_count(heap, actions, &count) != HEAP_OK || count > INPUT_ACTION_LIMIT) {
        return "input profile needs an actions array with at most 512 entries";
    }
    InputProfile *profile;
    const char *failure = input_profile_prepare(input, &profile);
    if (failure) {
        return failure;
    }
    for (size_t i = 0; !failure && i < count; ++i) {
        Value row;
        HeapStatus status = heap_array_get(heap, actions, i, &row);
        failure = status == HEAP_OK ? read_binding(profile, heap, row) : heap_status_message(status);
    }
    if (!failure) {
        failure = input_profile_apply(input, profile);
    }
    input_profile_destroy(profile);
    return failure;
}
