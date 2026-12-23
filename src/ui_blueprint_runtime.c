#include "ui_blueprint_runtime.h"
#include "game_clock.h"
#include "paths.h"
#include "ui_file_dialog.h"
#include "ui_internal.h"
#include "ui_contract.h"
#include "blit_signal.h"
#include "ui_theme_asset.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef union {
    Image *image;
    Font *font;
    UiThemeResource *theme;
} BlueprintResource;

typedef struct {
    Text text;
    size_t count;
    TextColorRun colors[];
} PreparedText;

typedef struct {
    uint64_t tooltip_delay;
    UiCollection *collection;
    AnimationDef *animation;
    union {
        const char *file_location;
        const PreparedText *styled_text;
    };
} PreparedNode;

typedef enum { BIND_IDENTITY, BIND_NUMBER_TEXT, BIND_ENUM_IMAGE } BindingConversion;

typedef struct {
    Value path, source, destination;
    Value terminal;
    uint32_t scope, target, next;
    UiPropertyId property;
    BindingConversion conversion;
    bool linked;
} PreparedBinding;

typedef struct {
    PreparedBinding path;
    uint32_t event_argument;
} PreparedSignalArgument;

typedef struct {
    SignalInfo info;
    Value record;
    uint32_t node;
    UiEvent event;
    PreparedSignalArgument *arguments;
} PreparedPublicSignal;

typedef struct {
    Value contract, overrides;
    PreparedPublicSignal *signals;
    uint32_t signal_count;
    uint32_t first_binding;
} PreparedContract;

struct UiPreparedBlueprint {
    UiBlueprint definition;
    BlueprintResource *resources;
    PreparedNode *nodes;
    size_t references;
    bool authoring;
    Image *error_image;
    Heap metadata_heap;
    Value *metadata;
    PreparedContract *contracts;
    PreparedBinding *bindings;
    size_t binding_count, binding_capacity;
    char *asset_root;
};

struct UiBlueprintRefs {
    UiPreparedBlueprint *prepared;
    uint32_t scope, first, first_name, ref_count;
    ObjectHandle handles[];
};

struct UiComponentInstance {
    UiPreparedBlueprint *prepared;
    uint32_t scope;
    Value values;
    ObjectHandle *signals;
    ObjectHandle targets[];
};

void ui_component_destroy(UiComponentInstance *instance)
{
    if (!instance) return;
    ui_blueprint_release(instance->prepared);
    free(instance->signals);
    free(instance);
}

static UiComponentInstance *component_instance(const UiNode *node)
{
    return node && node->node_overrides ? node->node_overrides->component_instance : NULL;
}

static Value contract_definition(UiPreparedBlueprint *prepared, uint32_t scope)
{
    return prepared->contracts[scope].contract;
}

static Value contract_properties(UiPreparedBlueprint *prepared, uint32_t scope)
{
    return ui_contract_field(&prepared->metadata_heap, contract_definition(prepared, scope), "properties");
}

static Value schema_for(Heap *heap, Value contract, Value property, const char *kind)
{
    return ui_contract_find_id(heap, ui_contract_field(heap, contract, kind),
                               value_string_text(ui_contract_field(heap, property, "definition")));
}

static bool binding_text(Value value, const char *text)
{
    return value_type(value) == TYPE_STRING && text_equal(value_string_text(value), text_from_cstr(text));
}

static const char *binding_path(Heap *heap, Value contract, Value path, PreparedBinding *plan, bool *array)
{
    size_t count;
    if (path.kind != VALUE_ARRAY || heap_count(heap, path, &count) != HEAP_OK || !count || count > 64)
        return "binding requires a nonempty structured property reference";
    Value key;
    heap_array_get(heap, path, 0, &key);
    if (value_type(key) != TYPE_STRING) return "binding must start at a public property identity";
    Value definition = ui_contract_find_id(heap, ui_contract_field(heap, contract, "properties"), value_string_text(key));
    if (definition.kind != VALUE_DICT) return "binding references a removed public property";
    plan->source = definition;
    *array = ui_contract_array(heap, definition);
    for (size_t i = 1; i < count; ++i) {
        heap_array_get(heap, path, i, &key);
        if (*array) {
            int64_t index;
            if (!value_as_integer(key, &index) || index < 0 || (uint64_t)index > SIZE_MAX)
                return "binding array reference requires a nonnegative integer index";
            *array = false;
        } else {
            if (ui_contract_type(heap, definition) != UI_CONTRACT_DICT || value_type(key) != TYPE_STRING)
                return "binding path requires a dictionary field or array index";
            Value schema = schema_for(heap, contract, definition, "dictionaries");
            definition = ui_contract_find_id(heap, ui_contract_field(heap, schema, "fields"), value_string_text(key));
            if (definition.kind != VALUE_DICT) return "binding references a removed dictionary field";
            *array = ui_contract_array(heap, definition);
        }
    }
    plan->path = path;
    plan->terminal = definition;
    return NULL;
}

static bool supported_binding(UiPropertyId property)
{
    if (property <= UI_PROP_STYLE_LAST) return true;
    switch (property) {
    case UI_PROP_TEXT: case UI_PROP_TITLE: case UI_PROP_TINT: case UI_PROP_BACKGROUND:
    case UI_PROP_IMAGE: case UI_PROP_HOVER_IMAGE: case UI_PROP_PRESSED_IMAGE:
    case UI_PROP_DISABLED_IMAGE: case UI_PROP_FOCUSED_IMAGE:
    case UI_PROP_RANGE_VALUE: case UI_PROP_CHECKED: case UI_PROP_COLOR:
    case UI_PROP_EXPANDED: case UI_PROP_RESIZABLE: case UI_PROP_TEXT_WRAP:
    case UI_PROP_LETTER_SPACING: case UI_PROP_LINE_SPACING: case UI_PROP_VARIATION:
    case UI_PROP_ANIMATION: case UI_PROP_AUTOPLAY: case UI_PROP_ANIMATION_SPEED:
        return true;
    default: return false;
    }
}

static bool compatible_binding(Heap *heap, const PreparedBinding *plan, bool array)
{
    UiContractType type = ui_contract_type(heap, plan->terminal);
    Type source = ui_contract_value_type(type, array);
    if (plan->linked) {
        if (plan->conversion != BIND_IDENTITY || array != ui_contract_array(heap, plan->destination) ||
            type != ui_contract_type(heap, plan->destination)) return false;
        if (type == UI_CONTRACT_DICT || type == UI_CONTRACT_ENUM)
            return text_equal(value_string_text(ui_contract_field(heap, plan->terminal, "definition")),
                              value_string_text(ui_contract_field(heap, plan->destination, "definition")));
        return true;
    }
    if (array) return false;
    Type target = ui_property_specs[plan->property].type;
    if (plan->conversion == BIND_NUMBER_TEXT) return type == UI_CONTRACT_NUMBER && target == TYPE_STRING;
    if (plan->conversion == BIND_ENUM_IMAGE) return type == UI_CONTRACT_ENUM && target == TYPE_IMAGE;
    if (target == TYPE_IMAGE) return type == UI_CONTRACT_IMAGE || type == UI_CONTRACT_IMAGE_SLICE;
    if (type == UI_CONTRACT_ENUM || type == UI_CONTRACT_RESOURCE || type == UI_CONTRACT_IMAGE ||
        type == UI_CONTRACT_IMAGE_SLICE) return false;
    return target == source || (type == UI_CONTRACT_NUMBER && type_is_number(target));
}

static const char *prepare_binding_list(UiPreparedBlueprint *prepared, uint32_t scope, uint32_t node, bool linked, Value list)
{
    Heap *heap = &prepared->metadata_heap;
    Value contract = contract_definition(prepared, scope);
    size_t count;
    if (contract.kind != VALUE_DICT || list.kind != VALUE_ARRAY || heap_count(heap, list, &count) != HEAP_OK)
        return "binding requires a blueprint contract and an array of references";
    for (size_t i = 0; i < count; ++i) {
        Value binding;
        if (heap_array_get(heap, list, i, &binding) != HEAP_OK || binding.kind != VALUE_DICT)
            return "invalid component binding";
        PreparedBinding plan = {.scope = scope, .target = node, .linked = linked};
        Value target = ui_contract_field(heap, binding, "property");
        if (value_type(target) != TYPE_STRING) return "binding requires a target property";
        if (linked) {
            plan.destination = ui_contract_find_id(heap, contract_properties(prepared, node), value_string_text(target));
            if (scope == node || plan.destination.kind != VALUE_DICT) return "binding references invalid child component property";
        } else {
            plan.property = ui_property_lookup(value_string_text(target));
            if (!ui_property_applies(prepared->definition.nodes[node].kind, plan.property) ||
                !supported_binding(plan.property)) return "control property does not support binding";
        }
        Value conversion = ui_contract_field(heap, binding, "conversion");
        if (conversion.kind == VALUE_NIL || binding_text(conversion, "identity")) plan.conversion = BIND_IDENTITY;
        else if (binding_text(conversion, "number_text")) plan.conversion = BIND_NUMBER_TEXT;
        else if (binding_text(conversion, "enum_image")) plan.conversion = BIND_ENUM_IMAGE;
        else return "unknown component binding conversion";
        bool array;
        const char *failure = binding_path(heap, contract, ui_contract_field(heap, binding, "path"), &plan, &array);
        if (failure) return failure;
        if (!compatible_binding(heap, &plan, array)) return "incompatible component binding types";
        PreparedContract *owner = &prepared->contracts[scope];
        for (uint32_t previous = owner->first_binding; previous != UI_BLUEPRINT_NONE; previous = prepared->bindings[previous].next) {
            const PreparedBinding *other = &prepared->bindings[previous];
            if (other->target == node && other->linked == linked &&
                (linked ? value_equal(other->destination, plan.destination) : other->property == plan.property))
                return "duplicate binding target";
        }
        plan.next = owner->first_binding;
        owner->first_binding = (uint32_t)prepared->binding_count;
        if (!reserve(&prepared->bindings, &prepared->binding_capacity, prepared->binding_count + 1, sizeof *prepared->bindings))
            return "out of memory preparing component bindings";
        prepared->bindings[prepared->binding_count++] = plan;
    }
    return NULL;
}

static const char *prepare_public_signals(UiPreparedBlueprint *prepared, uint32_t scope, const uint32_t *scopes)
{
    PreparedContract *plan = &prepared->contracts[scope];
    Heap *heap = &prepared->metadata_heap;
    Value records = ui_contract_field(heap, plan->contract, "signals");
    size_t count;
    if (records.kind == VALUE_NIL) return NULL;
    if (heap_count(heap, records, &count) != HEAP_OK) return "invalid public signal definitions";
    if (!count) return NULL;
    plan->signals = arena_alloc(&prepared->definition.storage, count * sizeof *plan->signals);
    if (!plan->signals) return "out of memory preparing component signals";
    memset(plan->signals, 0, count * sizeof *plan->signals);
    plan->signal_count = (uint32_t)count;
    for (size_t i = 0; i < count; ++i) {
        PreparedPublicSignal *signal = &plan->signals[i];
        heap_array_get(heap, records, i, &signal->record);
        signal->info.name = value_string_text(ui_contract_field(heap, signal->record, "name"));
        signal->node = UI_BLUEPRINT_NONE;
        Value parameters = ui_contract_field(heap, signal->record, "parameters");
        size_t parameter_count = 0;
        if (parameters.kind == VALUE_ARRAY) heap_count(heap, parameters, &parameter_count);
        if (parameter_count > 64) return "component signal exceeds its parameter limit";
        ParameterInfo *info = parameter_count ? arena_alloc(&prepared->definition.storage, parameter_count * sizeof *info) : NULL;
        if (parameter_count && !info) return "out of memory preparing signal parameter types";
        signal->info.parameters = info;
        signal->info.count = (uint32_t)parameter_count;
        for (size_t j = 0; j < parameter_count; ++j) {
            Value property;
            heap_array_get(heap, parameters, j, &property);
            info[j] = (ParameterInfo){.name = value_string_text(ui_contract_field(heap, property, "name")),
                .type = ui_contract_value_type(ui_contract_type(heap, property), ui_contract_array(heap, property))};
        }
        Value forward = ui_contract_field(heap, signal->record, "forward");
        if (forward.kind == VALUE_NIL) continue;
        if (forward.kind != VALUE_DICT) return "invalid component signal forwarding";
        Value source = ui_contract_field(heap, forward, "node"), event = ui_contract_field(heap, forward, "event");
        if (value_type(source) != TYPE_STRING || value_type(event) != TYPE_STRING ||
            !ui_event(value_string_text(event), &signal->event)) return "invalid component forwarding source";
        bool ambiguous = false;
        const UiBlueprintReference *named = ui_blueprint_named_node(&prepared->definition, scope, value_string_text(source), &ambiguous);
        if (!named) named = ui_blueprint_reference(&prepared->definition, scope, value_string_text(source));
        if (!named || ambiguous || scopes[named->node] != scope) return "component signal forwarding requires an unambiguous internal control";
        signal->node = named->node;
        const SignalInfo *event_info = ui_event_definition(prepared->definition.nodes[signal->node].kind, signal->event);
        if (!event_info) return "component forwarding source does not expose that signal";
        Value arguments = ui_contract_field(heap, forward, "arguments");
        size_t argument_count = 0;
        if (arguments.kind != VALUE_NIL &&
            (arguments.kind != VALUE_ARRAY || heap_count(heap, arguments, &argument_count) != HEAP_OK))
            return "invalid signal argument bindings";
        if (argument_count != parameter_count) return "signal forwarding needs one binding per public parameter";
        if (!parameter_count) continue;
        signal->arguments = arena_alloc(&prepared->definition.storage, parameter_count * sizeof *signal->arguments);
        if (!signal->arguments) return "out of memory preparing signal forwarding";
        memset(signal->arguments, 0, parameter_count * sizeof *signal->arguments);
        bool identified = false;
        for (size_t j = 0; j < parameter_count; ++j) {
            Value argument;
            heap_array_get(heap, arguments, j, &argument);
            identified |= ui_contract_field(heap, argument, "parameter").kind != VALUE_NIL;
        }
        for (size_t j = 0; j < parameter_count; ++j) {
            Value argument = {.kind = VALUE_NIL}, parameter;
            heap_array_get(heap, parameters, j, &parameter);
            if (identified) {
                Value id = ui_contract_field(heap, parameter, "id");
                for (size_t k = 0; k < argument_count; ++k) {
                    Value candidate;
                    heap_array_get(heap, arguments, k, &candidate);
                    if (!value_equal(ui_contract_field(heap, candidate, "parameter"), id)) continue;
                    if (argument.kind != VALUE_NIL) return "duplicate forwarded signal parameter identity";
                    argument = candidate;
                }
                if (argument.kind != VALUE_DICT) return "missing forwarded signal parameter identity";
            } else heap_array_get(heap, arguments, j, &argument);
            PreparedSignalArgument *binding = &signal->arguments[j];
            binding->event_argument = UI_BLUEPRINT_NONE;
            Value event_arg = ui_contract_field(heap, argument, "event_argument");
            if (event_arg.kind != VALUE_NIL) {
                int64_t index;
                if (!value_as_integer(event_arg, &index) || index < 0 || index >= event_info->count)
                    return "invalid forwarded event argument";
                Type from = event_info->parameters[index].type, to = info[j].type;
                if (from != to && !(type_is_number(from) && to == TYPE_NUMBER))
                    return "incompatible forwarded event argument";
                binding->event_argument = (uint32_t)index;
            } else {
                binding->path.linked = true;
                binding->path.destination = parameter;
                bool array;
                const char *failure = binding_path(heap, plan->contract, ui_contract_field(heap, argument, "path"), &binding->path, &array);
                if (failure) return failure;
                if (!compatible_binding(heap, &binding->path, array)) return "incompatible public signal argument binding";
            }
        }
    }
    return NULL;
}

static const char *prepare_contracts(UiPreparedBlueprint *prepared)
{
    const UiBlueprint *def = &prepared->definition;
    if (!def->metadata_count) return NULL;
    prepared->metadata = calloc(def->blob_count, sizeof *prepared->metadata);
    prepared->contracts = calloc(def->node_count, sizeof *prepared->contracts);
    uint32_t *scopes = calloc(def->node_count, sizeof *scopes);
    bool *validated = calloc(def->blob_count, sizeof *validated);
    if (!prepared->metadata || !prepared->contracts || !scopes || !validated) {
        free(scopes);
        free(validated);
        return "out of memory preparing blueprint contracts";
    }
    const char *failure = NULL;
    Heap *heap = &prepared->metadata_heap;
    for (uint32_t i = 0; i < def->metadata_count && !failure; ++i) {
        UiBlueprintMetadata entry = def->metadata[i];
        if (entry.kind == UI_BLUEPRINT_CONTRACT_SOURCE || entry.kind == UI_BLUEPRINT_CONTROL_OVERRIDES ||
            prepared->metadata[entry.blob].kind != VALUE_VOID) continue;
        failure = ui_contract_decode(&def->blobs[entry.blob], heap, 0, (AllocationSite){0}, &prepared->metadata[entry.blob]);
    }
    for (uint32_t i = 0; i < def->node_count; ++i) {
        prepared->contracts[i].first_binding = UI_BLUEPRINT_NONE;
        prepared->contracts[i].contract.kind = VALUE_NIL;
        prepared->contracts[i].overrides.kind = VALUE_NIL;
    }
    uint32_t component = 0;
    for (uint32_t i = 0; i < def->node_count; ++i) {
        bool linked = component < def->component_count && def->components[component].node == i;
        if (linked) ++component;
        scopes[i] = i == 0 || linked || def->nodes[i].relation == UI_BLUEPRINT_ITEM_TEMPLATE ? i : scopes[def->nodes[i].parent];
    }
    for (uint32_t i = 0; i < def->metadata_count && !failure; ++i) {
        UiBlueprintMetadata entry = def->metadata[i];
        Value value = prepared->metadata[entry.blob];
        if (entry.kind == UI_BLUEPRINT_CONTRACT) {
            if (scopes[entry.node] != entry.node) failure = "component contract must belong to a scope root";
            else {
                if (!validated[entry.blob]) {
                    failure = ui_contract_validate(heap, value, NULL);
                    validated[entry.blob] = !failure;
                }
                prepared->contracts[entry.node].contract = value;
            }
        } else if (entry.kind == UI_BLUEPRINT_OVERRIDES) {
            if (scopes[entry.node] != entry.node || value.kind != VALUE_DICT) failure = "invalid component overrides";
            else prepared->contracts[entry.node].overrides = value;
        }
    }
    for (uint32_t i = 0; i < def->metadata_count && !failure; ++i) {
        UiBlueprintMetadata entry = def->metadata[i];
        if (entry.kind != UI_BLUEPRINT_BINDINGS && entry.kind != UI_BLUEPRINT_LINK_BINDINGS) continue;
        bool linked = entry.kind == UI_BLUEPRINT_LINK_BINDINGS;
        if (linked && prepared->authoring && prepared->contracts[entry.node].contract.kind == VALUE_NIL) continue;
        if (linked && (!entry.node || scopes[entry.node] != entry.node)) {
            failure = "child binding must target a nested component";
            break;
        }
        uint32_t scope = linked ? scopes[def->nodes[entry.node].parent] : scopes[entry.node];
        failure = prepare_binding_list(prepared, scope, entry.node, linked, prepared->metadata[entry.blob]);
    }
    for (uint32_t i = 0; i < def->node_count && !failure; ++i) {
        if (prepared->contracts[i].contract.kind == VALUE_DICT) failure = prepare_public_signals(prepared, i, scopes);
    }
    free(scopes);
    free(validated);
    return failure;
}

const char *ui_blueprint_validate_contract_data(const FileBytes *bytes, bool authoring)
{
    UiPreparedBlueprint *prepared = calloc(1, sizeof *prepared);
    if (!prepared) return "out of memory checking blueprint contracts";
    prepared->references = 1;
    prepared->authoring = authoring;
    const char *failure = ui_blueprint_decode_runtime(bytes, &prepared->definition);
    if (!failure) failure = prepare_contracts(prepared);
    ui_blueprint_release(prepared);
    return failure;
}

static bool exact_pixel(double value)
{
    return value >= 0 && value <= INT_MAX && value == floor(value);
}

static const char *prepare_image(const Image *image, const UiBlueprintResource *record, Image **result)
{
    if (!record->has_region) return image_clone(image, result);
    Rect box = record->region;
    if (!exact_pixel(box.x) || !exact_pixel(box.y) || !exact_pixel(box.width) || !exact_pixel(box.height))
        return "image region must have whole-pixel coordinates";
    return image_slice(image, (int)box.x, (int)box.y, (int)box.width, (int)box.height, result);
}

static const char *prepare_resources(UiPreparedBlueprint *prepared, UiAssets assets, const char *asset_root,
                                      char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    const UiBlueprint *def = &prepared->definition;
    if (!def->resource_count) return NULL;
    prepared->resources = calloc(def->resource_count, sizeof *prepared->resources);
    UiThemeResource **themes = calloc(def->string_count, sizeof *themes);
    if (!prepared->resources || !themes) {
        free(themes);
        return "out of memory preparing UI blueprint resources";
    }
    const char *failure = NULL;
    UiMediaCache cache = {.assets = assets};
    char theme_detail[UI_THEME_ASSET_ERROR_BYTES];
    for (uint32_t i = 0; i < def->resource_count && !failure; ++i) {
        const UiBlueprintResource *record = &def->resources[i];
        BlueprintResource *target = &prepared->resources[i];
        Text path = def->strings[record->path];
        if (prepared->authoring) {
            char *file = file_project_asset_path(asset_root, path);
            if (!file) continue;
            free(file);
        }
        switch (record->kind) {
        case UI_BLUEPRINT_IMAGE: {
            const Image *image;
            failure = ui_media_image(&cache, asset_root, path, &image);
            if (!failure) failure = prepare_image(image, record, &target->image);
            break;
        }
        case UI_BLUEPRINT_FONT: {
            const Font *font;
            failure = ui_media_font(&cache, asset_root, path, &font);
            if (!failure) failure = font_clone(font, &target->font);
            break;
        }
        case UI_BLUEPRINT_THEME:
            if (!themes[record->path])
                failure = ui_theme_load_cached_mode(&cache, asset_root, path, prepared->authoring,
                                                    &themes[record->path], theme_detail);
            if (!failure && themes[record->path]) {
                target->theme = themes[record->path];
                ui_theme_retain(target->theme);
            }
            break;
        case UI_BLUEPRINT_FILE: case UI_BLUEPRINT_DEFINITIONS: {
            char *file = NULL;
            failure = path_project(asset_root, path, &file);
            FileInfo info;
            if (!failure && (vfs_info(assets.vfs, file, &info) || info.kind != FILE_REGULAR))
                failure = "cannot resolve UI blueprint resource";
            free(file);
            break;
        }
        }
        if (failure && prepared->authoring) failure = NULL;
        if (failure) {
            snprintf(detail, UI_BLUEPRINT_ERROR_BYTES, "%.*s: %s", (int)path.length, path.data, failure);
            failure = detail;
        }
    }
    for (uint32_t i = 0; i < def->string_count; ++i) ui_theme_release(themes[i]);
    ui_media_destroy(&cache);
    free(themes);
    if (!failure && !prepared->authoring) {
        for (uint32_t i = 0; i < def->patch_count; ++i) {
            const UiBlueprintPatch *patch = &def->patches[i];
            ImageView image = image_view(prepared->resources[patch->image].image);
            const uint16_t *r = patch->patch.source;
            if (r[0] + r[2] <= image.width && r[1] + r[3] <= image.height) continue;
            Text path = def->strings[def->resources[patch->image].path];
            snprintf(detail, UI_BLUEPRINT_ERROR_BYTES, "%.*s: UI skin ninepatch lies outside the image",
                     (int)path.length, path.data);
            return detail;
        }
    }
    if (!failure && prepared->authoring) {
        for (uint32_t i = 0; i < def->resource_count; ++i) {
            if (def->resources[i].kind == UI_BLUEPRINT_IMAGE && !prepared->resources[i].image)
                return ui_asset_error_image(&prepared->error_image);
        }
        for (uint32_t i = 0; i < def->patch_count; ++i) {
            const UiBlueprintPatch *patch = &def->patches[i];
            const Image *source = prepared->resources[patch->image].image;
            ImageView image = source ? image_view(source) : (ImageView){0};
            const uint16_t *r = patch->patch.source;
            if (r[0] + r[2] > image.width || r[1] + r[3] > image.height)
                return ui_asset_error_image(&prepared->error_image);
        }
    }
    return failure;
}

static const char *prepare_text(UiBlueprint *def, const UiBlueprintProperty *property, PreparedNode *plan)
{
    size_t count = property->as.list.count;
    if (!count) return NULL;
    const UiBlueprintTextRun *runs = property->as.list.runs;
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) bytes += def->strings[runs[i].text].length;
    size_t storage = sizeof(PreparedText) + count * sizeof(TextColorRun);
    PreparedText *prepared = arena_alloc(&def->storage, storage + bytes);
    if (!prepared) return "out of memory preparing UI blueprint text";
    char *text = (char *)prepared + storage;
    prepared->text = (Text){text, bytes};
    prepared->count = 0;
    TextColorCursor cursor = {.last.inherited = true};
    for (size_t i = 0; i < count; ++i) {
        Text chunk = def->strings[runs[i].text];
        TextColorRun style = {.color = runs[i].color, .inherited = !runs[i].colored};
        bool changed;
        if (!text_color_run(&cursor, chunk, &style, &changed)) return "invalid UTF-8 preparing UI blueprint text";
        if (changed) prepared->colors[prepared->count++] = style;
        memcpy(text, chunk.data, chunk.length);
        text += chunk.length;
    }
    plan->styled_text = prepared;
    return NULL;
}

static const char *prepare_item_captions(const UiBlueprint *def, Text **labels, UiItemCaptions **captions)
{
    size_t bytes = 0;
    for (uint32_t i = 0; i < def->property_count; ++i) {
        const UiBlueprintProperty *property = &def->properties[i];
        if (property->id != UI_PROP_ITEMS || !property->as.list.count) continue;
        if (!*labels) {
            *labels = calloc(def->string_count, sizeof **labels);
            if (!*labels) return "out of memory indexing UI blueprint item captions";
        }
        for (uint32_t j = 0; j < property->as.list.count; ++j) {
            uint32_t text = property->as.list.items[j].text;
            if ((*labels)[text].data) continue;
            (*labels)[text] = def->strings[text];
            bytes += def->strings[text].length;
        }
    }
    if (!*labels) return NULL;
    // Each decoded string contributes at most once, bounded by the binary string section.
    UiItemCaptions *data = malloc(sizeof *data + bytes);
    if (!data) return "out of memory preparing UI blueprint item captions";
    data->references = 1;
    char *write = data->bytes;
    for (uint32_t i = 0; i < def->string_count; ++i) {
        Text *label = &(*labels)[i];
        if (label->length) {
            memcpy(write, label->data, label->length);
            label->data = write;
            write += label->length;
        } else label->data = NULL;
    }
    *captions = data;
    return NULL;
}

static const char *describe_node_failure(const UiBlueprint *def, uint32_t index, const char *failure,
                                         char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    Text kind = ui_control_names[def->nodes[index].kind];
    snprintf(detail, UI_BLUEPRINT_ERROR_BYTES, "node %u (%.*s): %s", index, (int)kind.length, kind.data, failure);
    return detail;
}

static const char *prepare_animation(UiPreparedBlueprint *prepared, const UiBlueprintProperty *property,
                                      AnimationDef **result)
{
    AnimationDef *definition;
    const char *failure = animation_sequence(&definition);
    if (failure) return failure;
    if (property && property->as.list.count) {
        const UiBlueprintAnimation *clips = property->as.list.animations;
        Text first = prepared->definition.strings[clips[0].name];
        failure = animation_rename_clip(definition, text_from_cstr("default"), first);
        for (uint32_t i = 0; !failure && i < property->as.list.count; ++i) {
            const UiBlueprintAnimation *clip = clips + i;
            AnimationImageSpec *frames = clip->count ? calloc(clip->count, sizeof *frames) : NULL;
            if (clip->count && !frames) {
                failure = "out of memory preparing AnimatedImage frames";
                break;
            }
            for (uint32_t j = 0; j < clip->count; ++j) {
                const UiBlueprintAnimationFrame *frame = clip->frames + j;
                const Image *image = prepared->resources[frame->image].image;
                frames[j] = (AnimationImageSpec){.image = image ? image : prepared->error_image,
                                                 .duration = frame->duration};
            }
            failure = animation_set_clip(definition, prepared->definition.strings[clip->name],
                                         frames, clip->count, clip->fps, clip->loop, NULL);
            free(frames);
        }
    }
    if (failure) animation_release(definition);
    else *result = definition;
    return failure;
}

static const char *prepare_node_plans(UiPreparedBlueprint *prepared, const char *project_root, const Text *labels,
                                      UiItemCaptions *captions, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiBlueprint *def = &prepared->definition;
    prepared->nodes = calloc(def->node_count, sizeof *prepared->nodes);
    if (!prepared->nodes) return "out of memory preparing UI blueprint nodes";
    for (uint32_t i = 0; i < def->node_count; ++i) {
        const UiBlueprintNode *node = &def->nodes[i];
        PreparedNode *plan = &prepared->nodes[i];
        bool tooltip = def->topology[i].tooltip;
        if (!node->property_count && !tooltip && node->kind != UI_FILEDIALOG && node->kind != UI_ANIMATEDIMAGE) continue;
        Value delay = tooltip ? ui_property_default(node->kind, UI_PROP_TOOLTIP_DELAY) : (Value){0};
        Text location = text_from_cstr(".");
        const UiBlueprintProperty *items = NULL, *item_size = NULL, *multiple = NULL, *virtualized = NULL;
        for (uint32_t j = 0; j < node->property_count; ++j) {
            const UiBlueprintProperty *property = &def->properties[node->first_property + j];
            if (property->id == UI_PROP_TOOLTIP_DELAY) {
                delay = property->as.value;
                tooltip = true;
            }
            if (property->id == UI_PROP_LOCATION) location = def->strings[property->as.index];
            if (property->id == UI_PROP_TEXT_RUNS) {
                const char *failure = prepare_text(def, property, plan);
                if (failure) return failure;
            }
            if (property->id == UI_PROP_ITEMS) items = property;
            if (property->id == UI_PROP_ITEM_SIZE) item_size = property;
            if (property->id == UI_PROP_MULTIPLE) multiple = property;
            if (property->id == UI_PROP_VIRTUALIZED) virtualized = property;
        }
        if (items && items->as.list.count) {
            Vec2 size = (item_size ? item_size->as.value : ui_property_default(node->kind, UI_PROP_ITEM_SIZE)).as.vec2;
            bool multiselect = (multiple ? multiple->as.value : ui_property_default(node->kind, UI_PROP_MULTIPLE)).as.boolean;
            bool recycle = !virtualized || virtualized->as.value.as.boolean;
            const char *failure = ui_prepare_items(node->kind, items->as.list.items, items->as.list.count,
                                                    labels, captions, size, multiselect, recycle, &plan->collection);
            if (failure) return describe_node_failure(def, i, failure, detail);
        }
        if (tooltip && !game_clock_duration(delay.as.decimal, &plan->tooltip_delay))
            return "tooltip delay must be finite, nonnegative and representable";
        if (node->kind == UI_FILEDIALOG) {
            char *path;
            const char *failure = ui_prepare_file_dialog_location(project_root, location, &path);
            if (failure) return failure;
            size_t size = strlen(path) + 1;
            char *copy = arena_alloc(&def->storage, size);
            if (copy) memcpy(copy, path, size);
            free(path);
            if (!copy) return "out of memory preparing the file dialog location";
            plan->file_location = copy;
        }
    }
    return NULL;
}

static const char *prepare_nodes(UiPreparedBlueprint *prepared, const char *project_root,
                                 char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    Text *labels = NULL;
    UiItemCaptions *captions = NULL;
    const char *failure = prepare_item_captions(&prepared->definition, &labels, &captions);
    if (!failure) failure = prepare_node_plans(prepared, project_root, labels, captions, detail);
    free(labels);
    ui_release_item_captions(captions);
    return failure;
}

static const char *prepare_animation_nodes(UiPreparedBlueprint *prepared, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiBlueprint *def = &prepared->definition;
    if (def->version < 4) return NULL;
    for (uint32_t i = 0; i < def->node_count; ++i) {
        const UiBlueprintNode *node = def->nodes + i;
        if (node->kind != UI_ANIMATEDIMAGE) continue;
        const UiBlueprintProperty *animations = NULL;
        for (uint32_t j = 0; j < node->property_count; ++j) {
            const UiBlueprintProperty *property = def->properties + node->first_property + j;
            if (property->id == UI_PROP_ANIMATIONS) animations = property;
        }
        const char *failure = prepare_animation(prepared, animations, &prepared->nodes[i].animation);
        if (failure) return describe_node_failure(def, i, failure, detail);
    }
    return NULL;
}

static const char *finish_preparation(UiPreparedBlueprint *prepared, UiAssets assets, const char *asset_root,
                                       const char *failure, UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    prepared->references = 1;
    if (!failure && prepared->definition.metadata_count) {
        const char *root = asset_root ? asset_root : assets.vfs->root;
        prepared->asset_root = malloc(strlen(root) + 1);
        if (prepared->asset_root) strcpy(prepared->asset_root, root);
        if (!prepared->asset_root) failure = "out of memory retaining component asset root";
    }
    if (!failure) failure = prepare_contracts(prepared);
    if (!failure) failure = prepare_nodes(prepared, assets.vfs->root, detail);
    if (!failure) failure = prepare_resources(prepared, assets, asset_root ? asset_root : assets.vfs->root, detail);
    if (!failure) failure = prepare_animation_nodes(prepared, detail);
    if (failure) {
        ui_blueprint_release(prepared);
        return failure;
    }
    *result = prepared;
    return NULL;
}

const char *ui_blueprint_prepare(UiAssets assets, Text path, UiPreparedBlueprint **result,
                                 char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiPreparedBlueprint *prepared = calloc(1, sizeof *prepared);
    if (!prepared) return "out of memory preparing UI blueprint";
    char *asset_root = NULL;
    FileBytes bytes = {0};
    const char *failure = ui_asset_read_definition(assets.vfs, assets.vfs->root, path, UI_BLUEPRINT_SIZE_LIMIT, &bytes, &asset_root);
    if (!failure) failure = ui_blueprint_decode_runtime(&bytes, &prepared->definition);
    free(bytes.data);
    failure = finish_preparation(prepared, assets, asset_root, failure, result, detail);
    free(asset_root);
    return failure;
}

const char *ui_blueprint_prepare_bytes(UiAssets assets, const FileBytes *bytes,
                                       UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    return ui_blueprint_prepare_draft(assets, bytes, false, result, detail);
}

const char *ui_blueprint_prepare_draft(UiAssets assets, const FileBytes *bytes, bool authoring,
                                       UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiPreparedBlueprint *prepared = calloc(1, sizeof *prepared);
    if (!prepared) return "out of memory preparing UI blueprint";
    prepared->authoring = authoring;
    const char *failure = ui_blueprint_decode_runtime(bytes, &prepared->definition);
    return finish_preparation(prepared, assets, NULL, failure, result, detail);
}

void ui_blueprint_release(UiPreparedBlueprint *prepared)
{
    if (!prepared || --prepared->references) return;
    for (uint32_t i = 0; prepared->resources && i < prepared->definition.resource_count; ++i) {
        BlueprintResource resource = prepared->resources[i];
        switch (prepared->definition.resources[i].kind) {
        case UI_BLUEPRINT_IMAGE: image_destroy(resource.image); break;
        case UI_BLUEPRINT_FONT: font_destroy(resource.font); break;
        case UI_BLUEPRINT_THEME: ui_theme_release(resource.theme); break;
        case UI_BLUEPRINT_FILE: case UI_BLUEPRINT_DEFINITIONS: break;
        }
    }
    free(prepared->resources);
    image_destroy(prepared->error_image);
    for (uint32_t i = 0; prepared->nodes && i < prepared->definition.node_count; ++i) {
        ui_free_collection(prepared->nodes[i].collection);
        animation_release(prepared->nodes[i].animation);
    }
    free(prepared->nodes);
    free(prepared->metadata);
    free(prepared->contracts);
    free(prepared->bindings);
    free(prepared->asset_root);
    heap_destroy(&prepared->metadata_heap);
    ui_blueprint_destroy(&prepared->definition);
    free(prepared);
}

void ui_blueprint_retain(UiPreparedBlueprint *prepared)
{
    if (prepared) ++prepared->references;
}

void ui_blueprint_free_refs(UiBlueprintRefs *refs)
{
    if (!refs) return;
    ui_blueprint_release(refs->prepared);
    free(refs);
}

bool ui_blueprint_node_ref(const UiNode *node, Text name, ObjectHandle *handle)
{
    const UiBlueprintRefs *refs = node->node_overrides ? node->node_overrides->blueprint_refs : NULL;
    if (!refs) return false;
    const UiBlueprint *def = &refs->prepared->definition;
    const UiBlueprintReference *ref = ui_blueprint_reference(def, refs->scope, name);
    if (!ref) return false;
    *handle = refs->handles[ref - def->refs - refs->first];
    return true;
}

bool ui_blueprint_node_named(const UiNode *node, Text name, ObjectHandle *handle, bool *ambiguous)
{
    *ambiguous = false;
    const UiBlueprintRefs *refs = node->node_overrides ? node->node_overrides->blueprint_refs : NULL;
    if (!refs) return false;
    const UiBlueprint *def = &refs->prepared->definition;
    const UiBlueprintReference *named = ui_blueprint_named_node(def, refs->scope, name, ambiguous);
    if (!named) return false;
    *handle = refs->handles[refs->ref_count + (named - def->names) - refs->first_name];
    return true;
}

typedef struct {
    UiPreparedBlueprint *prepared;
    const UiBlueprintNode *node;
    const PreparedNode *plan;
    bool item_template;
    const UiBlueprintProperty *by_id[UI_PROPERTY_COUNT];
} NodeProperties;

static Value property_value(const NodeProperties *properties, UiPropertyId id)
{
    const UiBlueprintProperty *property = properties->by_id[id];
    return property ? property->as.value : ui_property_default(properties->node->kind, id);
}

static Text property_text(const NodeProperties *properties, UiPropertyId id, Text fallback)
{
    const UiBlueprintProperty *property = properties->by_id[id];
    return property ? properties->prepared->definition.strings[property->as.index] : fallback;
}

static const char *node_layout(const NodeProperties *properties, UiStyle *style, UiLayoutOptions *layout, unsigned *fields)
{
    UiKind kind = properties->node->kind;
    *style = ui_default_style(kind);
    *layout = ui_default_layout_options();
    *fields = 0;
    if (properties->by_id[UI_PROP_RANGE_AXIS]) {
        bool vertical = property_value(properties, UI_PROP_RANGE_AXIS).as.enumeration.integer == UI_AXIS_VERTICAL;
        if (ui_range_kind(kind)) {
            double along = fmax(style->minimum.x, style->minimum.y);
            double across = fmin(style->minimum.x, style->minimum.y);
            style->minimum = vertical ? (Vec2){across, along} : (Vec2){along, across};
        } else if (kind == UI_SEPARATOR && vertical) {
            style->horizontal = UI_START;
            style->vertical = UI_STRETCH;
        }
    }
    for (unsigned i = 0; i <= UI_PROP_STYLE_LAST; ++i) {
        const UiBlueprintProperty *property = properties->by_id[i];
        if (!property) continue;
        const char *failure = ui_style_property(kind, property->id, property->as.value, style, layout, fields);
        if (failure) return failure;
    }
    if (properties->by_id[UI_PROP_LAYOUT_AXIS])
        layout->axis = (UiAxis)property_value(properties, UI_PROP_LAYOUT_AXIS).as.enumeration.integer;
    if (properties->by_id[UI_PROP_RATIO]) layout->ratio = property_value(properties, UI_PROP_RATIO).as.decimal;
    if (properties->by_id[UI_PROP_SPLIT]) layout->split = property_value(properties, UI_PROP_SPLIT).as.decimal;
    return NULL;
}

static const char *apply_typography(const NodeProperties *properties, UiNode *node)
{
    const UiBlueprintProperty *font = properties->by_id[UI_PROP_FONT];
    const char *failure = font ? ui_set_font(node, properties->prepared->resources[font->as.index].font) : NULL;
    if (failure) return failure;
    bool has_align = properties->by_id[UI_PROP_TEXT_ALIGN] != NULL;
    if (has_align || properties->by_id[UI_PROP_TEXT_WRAP] || properties->by_id[UI_PROP_LETTER_SPACING] ||
        properties->by_id[UI_PROP_LINE_SPACING] || properties->by_id[UI_PROP_DIRECTION]) {
        TextLayoutOptions options = ui_text_style(node);
        unsigned fields = 0;
        if (has_align) {
            options.align = (TextAlign)property_value(properties, UI_PROP_TEXT_ALIGN).as.enumeration.integer;
            fields |= UI_TEXT_ALIGN;
        }
        if (properties->by_id[UI_PROP_TEXT_WRAP]) {
            options.wrap = property_value(properties, UI_PROP_TEXT_WRAP).as.decimal;
            fields |= UI_TEXT_WRAP;
        }
        if (properties->by_id[UI_PROP_LETTER_SPACING]) {
            options.spacing = property_value(properties, UI_PROP_LETTER_SPACING).as.decimal;
            fields |= UI_TEXT_SPACING;
        }
        if (properties->by_id[UI_PROP_LINE_SPACING]) {
            options.line_spacing = property_value(properties, UI_PROP_LINE_SPACING).as.decimal;
            fields |= UI_TEXT_LINE_SPACING;
        }
        if (properties->by_id[UI_PROP_DIRECTION]) {
            options.direction = (TextDirection)property_value(properties, UI_PROP_DIRECTION).as.enumeration.integer;
            fields |= UI_TEXT_DIRECTION;
        }
        ui_set_text_layout(node, options, fields);
    }
    return NULL;
}

static const char *apply_appearance(const NodeProperties *properties, UiNode *node)
{
    const UiPreparedBlueprint *prepared = properties->prepared;
    const UiBlueprintProperty *theme = properties->by_id[UI_PROP_THEME];
    if (theme) ui_set_theme_resource(node, prepared->resources[theme->as.index].theme);
    const UiBlueprintProperty *variation = properties->by_id[UI_PROP_VARIATION];
    if (variation) {
        const char *failure = ui_set_variation(node, prepared->definition.strings[variation->as.index]);
        if (failure) return failure;
    }
    const UiBlueprintProperty *tint = properties->by_id[UI_PROP_TINT], *background = properties->by_id[UI_PROP_BACKGROUND];
    if (tint || background)
        ui_set_paint(node, tint ? &tint->as.value.as.color : NULL, background ? &background->as.value.as.color : NULL);
    static const UiPropertyId images[UI_SKIN_COUNT] = {
        UI_PROP_IMAGE, UI_PROP_HOVER_IMAGE, UI_PROP_PRESSED_IMAGE, UI_PROP_DISABLED_IMAGE, UI_PROP_FOCUSED_IMAGE,
    };
    UiSkinSpec skin = {0};
    bool has_skin = false;
    bool error_normal = false;
    for (size_t i = 0; i < UI_SKIN_COUNT; ++i) {
        const UiBlueprintProperty *image = properties->by_id[images[i]];
        if (!image) continue;
        skin.images[i] = prepared->resources[image->as.index].image;
        if (!skin.images[i] && prepared->error_image) {
            skin.images[i] = prepared->error_image;
            if (i == UI_NORMAL) error_normal = true;
        }
        has_skin = true;
    }
    const UiBlueprintProperty *patch = properties->by_id[UI_PROP_PATCH];
    if (patch) {
        const UiBlueprintPatch *record = &prepared->definition.patches[patch->as.index];
        skin.patch = &record->patch;
        skin.images[UI_NORMAL] = prepared->resources[record->image].image;
        if (prepared->error_image) {
            ImageView image = skin.images[UI_NORMAL] ? image_view(skin.images[UI_NORMAL]) : (ImageView){0};
            const uint16_t *r = record->patch.source;
            if (!skin.images[UI_NORMAL] || r[0] + r[2] > image.width || r[1] + r[3] > image.height) {
                skin.patch = NULL;
                skin.images[UI_NORMAL] = prepared->error_image;
                error_normal = true;
            }
        }
        has_skin = true;
    }
    const char *failure = has_skin ? ui_set_skin(node, &skin) : NULL;
    if (!failure && error_normal && node->kind != UI_NINEPATCH) failure = ui_set_image_mode(node, UI_IMAGE_STRETCH);
    else if (!failure && properties->by_id[UI_PROP_IMAGE_MODE])
        failure = ui_set_image_mode(node, (UiImageMode)property_value(properties, UI_PROP_IMAGE_MODE).as.enumeration.integer);
    return failure ? failure : apply_typography(properties, node);
}

static const char *apply_range(const NodeProperties *properties, UiNode *node)
{
    UiKind kind = properties->node->kind;
    const char *failure = NULL;
    if (ui_range_kind(kind)) {
        double minimum = properties->by_id[UI_PROP_RANGE_MINIMUM] ? property_value(properties, UI_PROP_RANGE_MINIMUM).as.decimal : 0;
        double maximum = properties->by_id[UI_PROP_RANGE_MAXIMUM] ? property_value(properties, UI_PROP_RANGE_MAXIMUM).as.decimal : 1;
        UiRange range = ui_default_range(kind, minimum, maximum);
        if (properties->by_id[UI_PROP_RANGE_VALUE]) range.value = property_value(properties, UI_PROP_RANGE_VALUE).as.decimal;
        if (properties->by_id[UI_PROP_RANGE_STEP]) range.step = property_value(properties, UI_PROP_RANGE_STEP).as.decimal;
        failure = ui_set_range(node, range);
    }
    if (!failure && (properties->by_id[UI_PROP_RANGE_AXIS] || properties->by_id[UI_PROP_RANGE_REVERSED] ||
                     properties->by_id[UI_PROP_PAGE_SIZE] || properties->by_id[UI_PROP_SCROLLBAR_ARROWS])) {
        UiRangeStyle style = ui_range_style(node);
        if (properties->by_id[UI_PROP_RANGE_AXIS])
            style.axis = (UiAxis)property_value(properties, UI_PROP_RANGE_AXIS).as.enumeration.integer;
        if (properties->by_id[UI_PROP_RANGE_REVERSED]) style.reversed = property_value(properties, UI_PROP_RANGE_REVERSED).as.boolean;
        if (properties->by_id[UI_PROP_PAGE_SIZE]) style.page = property_value(properties, UI_PROP_PAGE_SIZE).as.decimal;
        if (properties->by_id[UI_PROP_SCROLLBAR_ARROWS])
            style.arrows = property_value(properties, UI_PROP_SCROLLBAR_ARROWS).as.boolean;
        failure = ui_set_range_style(node, style);
    }
    return failure;
}

static const char *apply_choices(const NodeProperties *properties, UiNode *node)
{
    const UiBlueprintProperty *choices = properties->by_id[UI_PROP_CHOICES];
    bool dropdown = property_value(properties, UI_PROP_DROPDOWN).as.boolean;
    if (!choices) return properties->by_id[UI_PROP_SELECTED] || dropdown ? "selection and dropdown require choices" : NULL;
    size_t count = choices->as.list.count;
    Text captions[UI_CHOICE_LIMIT];
    for (size_t i = 0; i < count; ++i)
        captions[i] = properties->prepared->definition.strings[choices->as.list.choices[i]];
    int64_t selected = -1;
    if (properties->node->kind != UI_MENUBUTTON &&
        !value_as_integer(property_value(properties, UI_PROP_SELECTED), &selected))
        return "invalid UI selection";
    const char *failure = ui_set_options(node, captions, count, selected);
    if (!failure && dropdown) failure = ui_enable_dropdown(node);
    return failure;
}

static const char *apply_items(const NodeProperties *properties, UiNode *node)
{
    const PreparedNode *plan = properties->plan;
    if (plan->collection) return ui_set_prepared_items(node, plan->collection);
    if (!properties->item_template && !properties->by_id[UI_PROP_ITEMS] &&
        !properties->by_id[UI_PROP_ITEM_SIZE] && !properties->by_id[UI_PROP_MULTIPLE] &&
        !properties->by_id[UI_PROP_VIRTUALIZED]) return NULL;
    return ui_set_items_mode(node, NULL, 0, property_value(properties, UI_PROP_ITEM_SIZE).as.vec2,
                             property_value(properties, UI_PROP_MULTIPLE).as.boolean,
                             property_value(properties, UI_PROP_VIRTUALIZED).as.boolean);
}

static const char *apply_behavior(const NodeProperties *properties, UiNode *node)
{
    const char *failure = apply_range(properties, node);
    if (!failure && (properties->by_id[UI_PROP_TOGGLE_GROUP] || properties->by_id[UI_PROP_TOGGLE])) {
        bool enabled = ui_boolean_kind(properties->node->kind) || property_value(properties, UI_PROP_TOGGLE).as.boolean;
        failure = ui_configure_toggle(node, enabled, property_text(properties, UI_PROP_TOGGLE_GROUP, (Text){0}));
    }
    if (!failure && properties->by_id[UI_PROP_CHECKED])
        failure = ui_set_checked(node, property_value(properties, UI_PROP_CHECKED).as.boolean);
    if (!failure && properties->by_id[UI_PROP_COLOR])
        failure = ui_set_color(node, property_value(properties, UI_PROP_COLOR).as.color);
    if (!failure) failure = apply_choices(properties, node);
    if (!failure) failure = apply_items(properties, node);
    if (!failure && (properties->by_id[UI_PROP_MODAL] || properties->by_id[UI_PROP_DISMISS_OUTSIDE])) {
        bool modal = properties->by_id[UI_PROP_MODAL] ? property_value(properties, UI_PROP_MODAL).as.boolean : ui_overlay_modal(node);
        bool dismiss = properties->by_id[UI_PROP_DISMISS_OUTSIDE] ?
                       property_value(properties, UI_PROP_DISMISS_OUTSIDE).as.boolean : ui_overlay_dismiss_outside(node);
        failure = ui_configure_overlay(node, modal, dismiss);
    }
    if (!failure && properties->by_id[UI_PROP_RESIZABLE])
        ui_set_window_resizable(node, property_value(properties, UI_PROP_RESIZABLE).as.boolean);
    if (!failure && properties->by_id[UI_PROP_EXPANDED])
        ui_set_expanded(node, property_value(properties, UI_PROP_EXPANDED).as.boolean);
    if (!failure && properties->by_id[UI_PROP_STRETCH] && property_value(properties, UI_PROP_STRETCH).as.boolean) {
        if (!ui_make_node_overrides(node)) failure = "out of memory configuring canvas stretch";
        else node->node_overrides->authored_canvas_stretch = true;
    }
    return failure;
}

static const char *make_node(const NodeProperties *properties, UiBlueprintInstanceContext context, Value *handle)
{
    UiKind kind = properties->node->kind;
    UiStyle style;
    UiLayoutOptions layout;
    unsigned fields;
    const char *failure = node_layout(properties, &style, &layout, &fields);
    if (failure) return failure;

    UiNode *node;
    bool managed = kind == UI_FILEDIALOG;
    Text name = property_text(properties, UI_PROP_NAME, (Text){0});
    bool directories = property_value(properties, UI_PROP_DIRECTORIES).as.boolean;
    Text caption = property_text(properties, UI_PROP_TEXT, ui_default_title(kind, name, directories));
    caption = property_text(properties, UI_PROP_TITLE, caption);
    const PreparedText *styled = kind == UI_LABEL ? properties->plan->styled_text : NULL;
    if (styled) caption = styled->text;
    if (kind == UI_FILEDIALOG) {
        UiFileDialogOptions options = {
            .prepared_location = properties->plan->file_location,
            .directories = directories, .extension = property_text(properties, UI_PROP_EXTENSION, (Text){0}),
            .title = caption, .size = style.size, .has_size = (fields & UI_STYLE_SIZE) != 0, .name = name,
        };
        failure = ui_make_file_dialog(context.heap, context.frame, context.site, options, handle);
        if (failure) return failure;
        node = heap_ui_node(context.heap, handle->as.object.handle);
        failure = ui_configure_layout(node, style, fields, layout);
    } else {
        failure = ui_create(kind, name, caption, style, fields, &node);
        if (failure) return failure;
        if (styled && styled->count) {
            size_t size = styled->count * sizeof *styled->colors;
            TextColorRun *colors = malloc(size);
            if (!colors) failure = "out of memory instantiating UI blueprint text";
            else {
                memcpy(colors, styled->colors, size);
                failure = ui_set_styled_text(node, ui_text(node), colors, styled->count);
                if (failure) free(colors);
            }
        }
        if (!failure && (properties->by_id[UI_PROP_MAXIMUM] || properties->by_id[UI_PROP_WEIGHT] ||
            properties->by_id[UI_PROP_LAYOUT_AXIS] || properties->by_id[UI_PROP_RATIO] || properties->by_id[UI_PROP_SPLIT]))
            failure = ui_configure_layout(node, style, fields, layout);
    }
    if (!failure) failure = apply_appearance(properties, node);
    if (!failure) failure = apply_behavior(properties, node);
    if (!failure && kind != UI_FILEDIALOG) {
        HeapStatus status = heap_make_ui(context.heap, node, context.frame, context.site, handle);
        if (status != HEAP_OK) failure = heap_status_message(status);
        else managed = true;
    }
    if (!failure && kind == UI_ANIMATEDIMAGE) {
        failure = heap_ui_animate(context.heap, *handle, context.animations, context.clock,
                                  properties->plan->animation, property_text(properties, UI_PROP_ANIMATION, (Text){0}),
                                  property_value(properties, UI_PROP_AUTOPLAY).as.boolean,
                                  property_value(properties, UI_PROP_ANIMATION_SPEED).as.decimal, context.frame, context.site);
    }
    if (failure) {
        if (managed) heap_free(context.heap, *handle);
        else ui_destroy(node);
    }
    return failure;
}

static const char *store_refs(UiPreparedBlueprint *prepared, Heap *heap, uint32_t root, const Value *handles)
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = prepared->definition.topology[root].end;
    uint32_t first = ui_blueprint_scope_begin(def, root);
    uint32_t after = ui_blueprint_scope_begin(def, end);
    uint32_t first_name = ui_blueprint_names_begin(def, root);
    uint32_t after_names = ui_blueprint_names_begin(def, end);
    while (first < after || first_name < after_names) {
        uint32_t ref_scope = first < after ? def->refs[first].scope : UI_BLUEPRINT_NONE;
        uint32_t name_scope = first_name < after_names ? def->names[first_name].scope : UI_BLUEPRINT_NONE;
        uint32_t scope = ref_scope < name_scope ? ref_scope : name_scope;
        uint32_t next = first, next_name = first_name;
        while (next < after && def->refs[next].scope == scope) ++next;
        while (next_name < after_names && def->names[next_name].scope == scope) ++next_name;
        Value owner = handles[scope - root];
        if (owner.kind == VALUE_UI_NODE) {
            UiNode *node = heap_ui_node(heap, owner.as.object.handle);
            if (!ui_make_node_overrides(node)) return "out of memory creating UI blueprint references";
            uint32_t ref_count = next - first;
            uint32_t count = ref_count + next_name - first_name;
            UiBlueprintRefs *refs = malloc(sizeof *refs + count * sizeof *refs->handles);
            if (!refs) return "out of memory creating UI blueprint references";
            refs->prepared = prepared;
            refs->scope = scope;
            refs->first = first;
            refs->first_name = first_name;
            refs->ref_count = ref_count;
            ui_blueprint_retain(prepared);
            for (uint32_t i = first; i < next; ++i)
                refs->handles[i - first] = handles[def->refs[i].node - root].as.object.handle;
            for (uint32_t i = first_name; i < next_name; ++i)
                refs->handles[ref_count + i - first_name] = handles[def->names[i].node - root].as.object.handle;
            node->node_overrides->blueprint_refs = refs;
        }
        first = next;
        first_name = next_name;
    }
    return NULL;
}

static uint32_t find_caption(const UiPreparedBlueprint *prepared, uint32_t root, Text name)
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = prepared->definition.topology[root].end;
    for (uint32_t i = root; i < end;) {
        const UiBlueprintNode *node = &def->nodes[i];
        if (i != root && node->relation == UI_BLUEPRINT_ITEM_TEMPLATE) {
            i = prepared->definition.topology[i].end;
            continue;
        }
        for (uint32_t j = 0; j < node->property_count; ++j) {
            const UiBlueprintProperty *property = &def->properties[node->first_property + j];
            if (property->id == UI_PROP_NAME && text_equal(def->strings[property->as.index], name))
                return node->kind == UI_LABEL ? i : UI_BLUEPRINT_NONE;
        }
        ++i;
    }
    return UI_BLUEPRINT_NONE;
}

static const char *install_row_template(UiNode *view, UiPreparedBlueprint *prepared, uint32_t root,
                                        Value binder, Text caption, bool implicit_caption)
{
    if (ui_overlay_kind(prepared->definition.nodes[root].kind)) return "a blueprint row must have an inline root";
    uint32_t label = caption.length ? find_caption(prepared, root, caption) : UI_BLUEPRINT_NONE;
    if (caption.length && label == UI_BLUEPRINT_NONE) {
        if (!implicit_caption) return "row blueprint must contain the named caption label";
        caption = (Text){0};
    }
    UiItemTemplate template = {
        .factory = {.kind = VALUE_NIL}, .binder = binder, .caption = caption,
        .blueprint = prepared, .blueprint_root = root, .blueprint_caption = label,
    };
    return ui_install_item_template(view, &template);
}

const char *ui_use_blueprint_item_template(UiNode *view, UiPreparedBlueprint *prepared,
                                           Value binder, Text caption)
{
    return install_row_template(view, prepared, 0, binder, caption, false);
}

static const char *activate_tabs(const UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                 const Value *handles, uint32_t root, uint32_t *index)
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = prepared->definition.topology[root].end;
    for (*index = root; *index < end; ++*index) {
        Value handle = handles[*index - root];
        if (handle.kind != VALUE_UI_NODE) continue;
        const UiBlueprintNode *record = &def->nodes[*index];
        if (record->kind != UI_TABPANEL) continue;
        for (uint32_t i = 0; i < record->property_count; ++i) {
            const UiBlueprintProperty *property = &def->properties[record->first_property + i];
            if (property->id == UI_PROP_ACTIVE_TAB) {
                UiNode *node = heap_ui_node(context.heap, handle.as.object.handle);
                const char *failure = ui_select_tab(node, property->as.value.as.integer);
                if (failure) return failure;
                break;
            }
        }
    }
    return NULL;
}

static UiContractContext instance_context(UiBlueprintInstanceContext context, UiComponentInstance *instance)
{
    return (UiContractContext){.schema_heap = &instance->prepared->metadata_heap,
        .contract = contract_definition(instance->prepared, instance->scope),
        .output_heap = context.heap, .frame = context.frame, .site = context.site};
}

static const char *create_component_instance(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                             uint32_t scope, uint32_t root, const Value *handles)
{
    Heap *schema = &prepared->metadata_heap;
    Value properties = contract_properties(prepared, scope);
    size_t count = 0, binding_count = 0;
    if (properties.kind == VALUE_ARRAY) heap_count(schema, properties, &count);
    PreparedContract *plan = &prepared->contracts[scope];
    for (uint32_t i = plan->first_binding; i != UI_BLUEPRINT_NONE; i = prepared->bindings[i].next) ++binding_count;
    UiComponentInstance *instance = calloc(1, sizeof *instance + binding_count * sizeof *instance->targets);
    if (!instance) return "out of memory creating component instance";
    Value root_value = handles[scope - root];
    UiNode *node = heap_ui_node(context.heap, root_value.as.object.handle);
    if (!ui_make_node_overrides(node)) {
        free(instance);
        return "out of memory storing component values";
    }
    instance->prepared = prepared;
    instance->scope = scope;
    Value values;
    HeapStatus status = heap_make_dict(context.heap, TYPE_STRING, TYPE_ANY, false, context.frame, context.site, &values);
    if (status != HEAP_OK) {
        free(instance);
        return heap_status_message(status);
    }
    const char *failure = NULL;
    UiContractContext copy = instance_context(context, instance);
    Value overrides = plan->overrides;
    size_t override_count = 0;
    if (overrides.kind == VALUE_DICT) heap_count(schema, overrides, &override_count);
    for (size_t i = 0; i < override_count && !failure; ++i) {
        HeapEntry entry;
        if (heap_entry(schema, overrides, i, &entry) != HEAP_OK || value_type(entry.key) != TYPE_STRING ||
            ui_contract_find_id(schema, properties, value_string_text(entry.key)).kind != VALUE_DICT)
            failure = "component override references an unknown property";
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        Value property, value, normalized;
        heap_array_get(schema, properties, i, &property);
        Value key = ui_contract_field(schema, property, "id");
        bool present = false;
        if (overrides.kind == VALUE_DICT) heap_dict_contains(schema, overrides, key, &present);
        if (present) heap_dict_get(schema, overrides, key, &value);
        else value = ui_contract_field(schema, property, "default");
        failure = ui_contract_copy_value(copy, property, schema, value, &normalized);
        if (!failure) {
            status = heap_dict_insert(context.heap, values, key, normalized, TYPE_ANY, true);
            if (status != HEAP_OK) {
                failure = heap_status_message(status);
                ui_contract_release_value(context.heap, normalized);
            } else value_release(normalized);
        }
    }
    if (!failure) {
        status = heap_ui_adopt_value(context.heap, root_value, values);
        if (status != HEAP_OK) failure = heap_status_message(status);
    }
    if (failure) {
        heap_free(context.heap, values);
        free(instance);
        return failure;
    }
    instance->values = heap_borrow(values);
    size_t index = 0;
    for (uint32_t i = plan->first_binding; i != UI_BLUEPRINT_NONE; i = prepared->bindings[i].next)
        instance->targets[index++] = handles[prepared->bindings[i].target - root].as.object.handle;
    ui_blueprint_retain(prepared);
    node->node_overrides->component_instance = instance;
    return NULL;
}

static const char *binding_value(UiBlueprintInstanceContext context, UiComponentInstance *instance,
                                 const PreparedBinding *plan, Value value, Value *result)
{
    UiPreparedBlueprint *prepared = instance->prepared;
    Heap *schema = &prepared->metadata_heap;
    Value contract = contract_definition(prepared, instance->scope);
    Value definition = plan->source;
    bool array = ui_contract_array(schema, definition);
    size_t count;
    heap_count(schema, plan->path, &count);
    for (size_t i = 1; i < count; ++i) {
        Value part;
        heap_array_get(schema, plan->path, i, &part);
        if (array) {
            int64_t index;
            value_as_integer(part, &index);
            if (heap_array_get(context.heap, value, (size_t)index, &value) != HEAP_OK)
                return "component binding array index is outside the current value";
            array = false;
        } else {
            Value dictionary = schema_for(schema, contract, definition, "dictionaries");
            definition = ui_contract_find_id(schema, ui_contract_field(schema, dictionary, "fields"), value_string_text(part));
            Value name = ui_contract_field(schema, definition, "name");
            if (heap_dict_get(context.heap, value, name, &value) != HEAP_OK)
                return "component binding cannot read its dictionary field";
            array = ui_contract_array(schema, definition);
        }
    }
    *result = value;
    return NULL;
}

static bool prepared_component_image(UiPreparedBlueprint *prepared, Text path, Rect region, bool has_region,
                                     const Image **image)
{
    const UiBlueprint *def = &prepared->definition;
    for (uint32_t i = 0; i < def->resource_count; ++i) {
        const UiBlueprintResource *record = &def->resources[i];
        if (record->kind == UI_BLUEPRINT_IMAGE && text_equal(def->strings[record->path], path) &&
            record->has_region == has_region && (!has_region || (record->region.x == region.x &&
            record->region.y == region.y && record->region.width == region.width && record->region.height == region.height))) {
            *image = prepared->resources[i].image;
            if (!*image) *image = prepared->error_image;
            return true;
        }
    }
    return false;
}

static const char *component_image(UiPreparedBlueprint *prepared, UiAssets assets, Heap *heap, Value value,
                                   Image **temporary, const Image **image)
{
    Text path;
    Rect region = {0};
    bool has_region;
    *image = NULL;
    *temporary = NULL;
    const char *failure = ui_contract_image(heap, value, false, &path, &region, &has_region);
    if (failure || !path.length) return failure;
    if (prepared_component_image(prepared, path, region, has_region, image)) return NULL;
    if (!assets.vfs) return "component image is not in the prepared blueprint";
    UiMediaCache cache = {.assets = assets};
    const Image *source;
    failure = ui_media_image(&cache, prepared->asset_root, path, &source);
    if (!failure) {
        UiBlueprintResource record = {.has_region = has_region, .region = region};
        failure = prepare_image(source, &record, temporary);
    }
    ui_media_destroy(&cache);
    *image = *temporary;
    return failure;
}

typedef struct {
    UiPreparedBlueprint *prepared;
    UiAssets assets;
} ComponentResourceCheck;

static const char *validate_component_resource(void *user, bool image, Text path, Rect region, bool has_region)
{
    ComponentResourceCheck *check = user;
    if (!check->assets.vfs) return NULL;
    if (image) {
        const Image *source;
        if (prepared_component_image(check->prepared, path, region, has_region, &source)) return NULL;
        UiMediaCache cache = {.assets = check->assets};
        const char *failure = ui_media_image(&cache, check->prepared->asset_root, path, &source);
        if (!failure && has_region) {
            ImageView view = image_view(source);
            if (region.x + region.width > view.width || region.y + region.height > view.height)
                failure = "component image slice lies outside its image";
        }
        ui_media_destroy(&cache);
        return failure;
    }
    char *file = NULL;
    const char *failure = path_project(check->prepared->asset_root, path, &file);
    FileInfo info;
    if (!failure && (vfs_info(check->assets.vfs, file, &info) || info.kind != FILE_REGULAR))
        failure = "cannot resolve component resource";
    free(file);
    return failure;
}

static const char *apply_control_binding(UiBlueprintInstanceContext context, UiAssets assets, UiComponentInstance *instance,
                                         const PreparedBinding *plan, UiNode *target, Value value)
{
    UiPropertyId id = plan->property;
    if (id <= UI_PROP_STYLE_LAST) {
        UiStyle style = ui_authored_style(target);
        UiLayoutOptions options = ui_layout_options(target);
        unsigned fields = 0;
        const char *failure = ui_style_property(ui_kind(target), id, value, &style, &options, &fields);
        return failure ? failure : ui_configure_layout(target, style, fields, options);
    }
    if (id >= UI_PROP_IMAGE && id <= UI_PROP_FOCUSED_IMAGE) {
        Heap *heap = context.heap;
        if (plan->conversion == BIND_ENUM_IMAGE) {
            heap = &instance->prepared->metadata_heap;
            Value schema = schema_for(heap, contract_definition(instance->prepared, instance->scope), plan->terminal, "enums");
            Value member = ui_contract_find_id(heap, ui_contract_field(heap, schema, "values"), value_string_text(value));
            value = ui_contract_field(heap, member, "image");
        }
        Image *temporary;
        const Image *image;
        const char *failure = component_image(instance->prepared, assets, heap, value, &temporary, &image);
        if (!failure) {
            UiSkinSpec skin = {0};
            const UiSkin *existing = ui_effective_skin(target);
            if (existing) {
                for (size_t i = 0; i < UI_SKIN_COUNT; ++i) skin.images[i] = existing->images[i];
                if (existing->has_patch) skin.patch = &existing->patch;
                else skin.borders = existing->borders;
            }
            static const UiSkinState states[] = {UI_NORMAL, UI_HOVERED, UI_PRESSED, UI_DISABLED, UI_FOCUSED};
            skin.images[states[id - UI_PROP_IMAGE]] = image;
            failure = ui_set_skin(target, &skin);
        }
        image_destroy(temporary);
        return failure;
    }
    char number[VALUE_FORMAT_CAPACITY];
    switch (id) {
    case UI_PROP_TEXT: case UI_PROP_TITLE:
        return ui_set_text(target, plan->conversion == BIND_NUMBER_TEXT ? value_format(value, number) : value_string_text(value));
    case UI_PROP_ANIMATION: {
        Animator *player = ui_animator(target);
        Text name = value_string_text(value);
        if (animation_state(player) == ANIMATION_PLAYING)
            return animation_play(player, name, ANIMATION_FORWARD, -1, true, context.clock);
        return animation_select(player, name, context.clock);
    }
    case UI_PROP_AUTOPLAY: {
        Animator *player = ui_animator(target);
        if (!value.as.boolean) {
            animation_stop(player);
            return NULL;
        }
        Text name = animation_current_clip(player);
        return name.length ? animation_play(player, name, ANIMATION_FORWARD, -1, true, context.clock) : NULL;
    }
    case UI_PROP_ANIMATION_SPEED: {
        Value speed;
        if (value_coerce(value, TYPE_FLOAT, &speed)) return "binding requires an animation speed";
        return animation_speed(ui_animator(target), speed.as.decimal, context.clock);
    }
    case UI_PROP_TINT: ui_set_paint(target, &value.as.color, NULL); return NULL;
    case UI_PROP_BACKGROUND: ui_set_paint(target, NULL, &value.as.color); return NULL;
    case UI_PROP_CHECKED: return ui_set_checked(target, value.as.boolean);
    case UI_PROP_COLOR: return ui_set_color(target, value.as.color);
    case UI_PROP_EXPANDED: ui_set_expanded(target, value.as.boolean); return NULL;
    case UI_PROP_RESIZABLE: ui_set_window_resizable(target, value.as.boolean); return NULL;
    case UI_PROP_VARIATION: return ui_set_variation(target, value_string_text(value));
    case UI_PROP_RANGE_VALUE: {
        Value converted;
        if (value_coerce(value, TYPE_FLOAT, &converted)) return "binding requires a number";
        UiRange range = ui_range(target);
        range.value = converted.as.decimal;
        return ui_set_range(target, range);
    }
    case UI_PROP_TEXT_WRAP: case UI_PROP_LETTER_SPACING: case UI_PROP_LINE_SPACING: {
        TextLayoutOptions options = ui_text_style(target);
        Value converted;
        if (value_coerce(value, TYPE_FLOAT, &converted)) return "binding requires a number";
        unsigned fields;
        if (id == UI_PROP_TEXT_WRAP) { options.wrap = converted.as.decimal; fields = UI_TEXT_WRAP; }
        else if (id == UI_PROP_LETTER_SPACING) { options.spacing = converted.as.decimal; fields = UI_TEXT_SPACING; }
        else { options.line_spacing = converted.as.decimal; fields = UI_TEXT_LINE_SPACING; }
        ui_set_text_layout(target, options, fields);
        return NULL;
    }
    default: return "control property does not support binding";
    }
}

static const char *set_component_value(UiBlueprintInstanceContext context, UiAssets assets,
                                       UiComponentInstance *instance, Value property, Value value);

static const char *propagate_component_value(UiBlueprintInstanceContext context, UiAssets assets,
                                             UiComponentInstance *instance, Value property, Value value)
{
    UiPreparedBlueprint *prepared = instance->prepared;
    uint32_t first = prepared->contracts[instance->scope].first_binding;
    size_t index = 0;
    for (uint32_t i = first; i != UI_BLUEPRINT_NONE; i = prepared->bindings[i].next, ++index) {
        const PreparedBinding *plan = &prepared->bindings[i];
        if (!value_equal(plan->source, property)) continue;
        UiNode *target = heap_ui_node(context.heap, instance->targets[index]);
        if (!target) continue;
        if (heap_mutation_blocked(context.heap, heap_ui_ref(target))) return "component binding target is mutation guarded";
        Value selected;
        const char *failure = binding_value(context, instance, plan, value, &selected);
        if (failure) return failure;
        if (plan->linked) {
            UiComponentInstance *child = component_instance(target);
            if (!child) return "missing linked component contract";
            failure = set_component_value(context, assets, child, plan->destination, selected);
        } else failure = apply_control_binding(context, assets, instance, plan, target, selected);
        if (failure) return failure;
    }
    return NULL;
}

static const char *set_component_value(UiBlueprintInstanceContext context, UiAssets assets,
                                       UiComponentInstance *instance, Value property, Value value)
{
    Value normalized;
    UiContractContext copy = instance_context(context, instance);
    const char *failure = ui_contract_copy_value(copy, property, context.heap, value, &normalized);
    if (failure) return failure;
    ComponentResourceCheck check = {instance->prepared, assets};
    failure = ui_contract_visit_value(copy, property, context.heap, normalized, validate_component_resource, &check);
    if (failure) {
        ui_contract_release_value(context.heap, normalized);
        return failure;
    }
    Value key = ui_contract_field(&instance->prepared->metadata_heap, property, "id"), old;
    HeapStatus status = heap_dict_get(context.heap, instance->values, key, &old);
    bool has_old = status == HEAP_OK;
    if (has_old) failure = propagate_component_value(context, assets, instance, property, normalized);
    else failure = heap_status_message(status);
    if (!failure) {
        status = heap_dict_set(context.heap, instance->values, key, normalized, TYPE_ANY);
        if (status != HEAP_OK) failure = heap_status_message(status);
    }
    if (failure) {
        if (has_old) propagate_component_value(context, assets, instance, property, old);
        ui_contract_release_value(context.heap, normalized);
    } else value_release(normalized);
    return failure;
}

static const char *component_property(UiNode *node, Text name, UiComponentInstance **instance, Value *property)
{
    *instance = component_instance(node);
    if (!*instance) return "UI node has no component contract";
    UiPreparedBlueprint *prepared = (*instance)->prepared;
    *property = ui_contract_find_name(&prepared->metadata_heap, contract_properties(prepared, (*instance)->scope), name);
    return property->kind == VALUE_DICT ? NULL : "unknown component property";
}

const char *ui_component_get(UiBlueprintInstanceContext context, UiNode *node, Text name, Value *result)
{
    UiComponentInstance *instance;
    Value property, value;
    const char *failure = component_property(node, name, &instance, &property);
    if (failure) return failure;
    Value key = ui_contract_field(&instance->prepared->metadata_heap, property, "id");
    HeapStatus status = heap_dict_get(context.heap, instance->values, key, &value);
    if (status != HEAP_OK) return heap_status_message(status);
    return ui_contract_copy_value(instance_context(context, instance), property, context.heap, value, result);
}

const char *ui_component_set(UiBlueprintInstanceContext context, UiAssets assets, UiNode *node, Text name, Value value)
{
    UiComponentInstance *instance;
    Value property;
    const char *failure = component_property(node, name, &instance, &property);
    return failure ? failure : set_component_value(context, assets, instance, property, value);
}

const char *ui_component_enum(UiNode *node, Text type, Text member, Value *result)
{
    UiComponentInstance *instance = component_instance(node);
    if (!instance) return "UI node has no component contract";
    UiPreparedBlueprint *prepared = instance->prepared;
    Heap *heap = &prepared->metadata_heap;
    Value schema = ui_contract_find_name(heap, ui_contract_field(heap, contract_definition(prepared, instance->scope), "enums"), type);
    Value entry = ui_contract_find_name(heap, ui_contract_field(heap, schema, "values"), member);
    if (entry.kind != VALUE_DICT) return "unknown component enum or member";
    *result = ui_contract_field(heap, entry, "id");
    value_retain(*result);
    return NULL;
}

static const char *instantiate_component_signals(UiBlueprintInstanceContext context, UiComponentInstance *instance,
                                                 Value root_value, uint32_t root, const Value *handles)
{
    PreparedContract *plan = &instance->prepared->contracts[instance->scope];
    if (!plan->signal_count) return NULL;
    instance->signals = calloc(plan->signal_count, sizeof *instance->signals);
    if (!instance->signals) return "out of memory storing component signals";
    for (uint32_t i = 0; i < plan->signal_count; ++i) {
        const PreparedPublicSignal *signal_plan = &plan->signals[i];
        Value signal;
        HeapStatus status = heap_make_signal(context.heap, &signal_plan->info, context.frame, context.site, &signal);
        if (status != HEAP_OK) return heap_status_message(status);
        status = heap_ui_adopt_value(context.heap, root_value, signal);
        if (status != HEAP_OK) {
            heap_free(context.heap, signal);
            return heap_status_message(status);
        }
        instance->signals[i] = signal.as.object.handle;
        SignalState *state = heap_signal(context.heap, instance->signals[i]);
        state->contract_owner = root_value.as.object.handle;
        state->contract_signal = i;
        if (signal_plan->node != UI_BLUEPRINT_NONE) {
            Value source = handles[signal_plan->node - root], event;
            const SignalInfo *info = ui_event_definition(instance->prepared->definition.nodes[signal_plan->node].kind,
                                                         signal_plan->event);
            status = heap_ui_signal(context.heap, source, signal_plan->event, info, context.frame, context.site, &event);
            if (status != HEAP_OK) return heap_status_message(status);
            SignalState *source_state = heap_signal(context.heap, event.as.object.handle);
            if (!reserve(&source_state->forwards, &source_state->forward_capacity, source_state->forward_count + 1, sizeof *source_state->forwards))
                return "out of memory storing component signal forwarding";
            source_state->forwards[source_state->forward_count++] = (SignalForward){root_value.as.object.handle, i};
        }
    }
    return NULL;
}

const char *ui_component_signal(UiNode *node, Text name, Value *result)
{
    UiComponentInstance *instance = component_instance(node);
    if (!instance) return "UI node has no component contract";
    PreparedContract *plan = &instance->prepared->contracts[instance->scope];
    for (uint32_t i = 0; i < plan->signal_count; ++i) {
        if (text_equal(plan->signals[i].info.name, name)) {
            *result = (Value){VALUE_SIGNAL, {.object = {.handle = instance->signals[i]}}};
            return NULL;
        }
    }
    return "unknown component signal";
}

const char *ui_component_forward(UiBlueprintInstanceContext context, ObjectHandle owner, uint32_t signal_index,
                                 const Value *event, ObjectHandle *target, Value arguments[64], uint32_t *count)
{
    UiComponentInstance *instance = component_instance(heap_ui_node(context.heap, owner));
    *target = (ObjectHandle){0};
    *count = 0;
    if (!instance) return NULL;
    const PreparedPublicSignal *signal = &instance->prepared->contracts[instance->scope].signals[signal_index];
    Heap *schema = &instance->prepared->metadata_heap;
    Value parameters = ui_contract_field(schema, signal->record, "parameters");
    for (uint32_t i = 0; i < signal->info.count; ++i) {
        const PreparedSignalArgument *binding = &signal->arguments[i];
        Value value, selected, parameter;
        const char *failure = NULL;
        if (binding->event_argument != UI_BLUEPRINT_NONE) selected = event[binding->event_argument];
        else {
            Value key = ui_contract_field(schema, binding->path.source, "id");
            HeapStatus status = heap_dict_get(context.heap, instance->values, key, &value);
            failure = status != HEAP_OK ? heap_status_message(status) : binding_value(context, instance, &binding->path, value, &selected);
        }
        heap_array_get(schema, parameters, i, &parameter);
        if (!failure) failure = ui_contract_copy_value(instance_context(context, instance), parameter, context.heap, selected, &arguments[i]);
        if (failure) {
            for (uint32_t j = 0; j < *count; ++j) ui_contract_release_value(context.heap, arguments[j]);
            *count = 0;
            return failure;
        }
        ++*count;
    }
    *target = instance->signals[signal_index];
    return NULL;
}

const char *ui_component_validate_signal(UiBlueprintInstanceContext context, ObjectHandle owner, uint32_t signal_index,
                                         const Value *arguments)
{
    UiComponentInstance *instance = component_instance(heap_ui_node(context.heap, owner));
    if (!instance) return "component signal owner has been released";
    const PreparedPublicSignal *signal = &instance->prepared->contracts[instance->scope].signals[signal_index];
    Heap *schema = &instance->prepared->metadata_heap;
    Value parameters = ui_contract_field(schema, signal->record, "parameters");
    for (uint32_t i = 0; i < signal->info.count; ++i) {
        Value parameter, normalized;
        heap_array_get(schema, parameters, i, &parameter);
        const char *failure = ui_contract_copy_value(instance_context(context, instance), parameter, context.heap, arguments[i], &normalized);
        if (failure) return failure;
        ui_contract_release_value(context.heap, normalized);
    }
    return NULL;
}

static const char *instantiate_contracts(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                         uint32_t root, uint32_t end, const Value *handles)
{
    if (!prepared->contracts) return NULL;
    for (uint32_t scope = root; scope < end; ++scope) {
        if (handles[scope - root].kind != VALUE_UI_NODE || prepared->contracts[scope].contract.kind != VALUE_DICT) continue;
        const char *failure = create_component_instance(prepared, context, scope, root, handles);
        if (failure) return failure;
        UiNode *node = heap_ui_node(context.heap, handles[scope - root].as.object.handle);
        failure = instantiate_component_signals(context, component_instance(node), handles[scope - root], root, handles);
        if (failure) return failure;
    }
    for (uint32_t scope = root; scope < end; ++scope) {
        if (handles[scope - root].kind != VALUE_UI_NODE) continue;
        UiNode *node = heap_ui_node(context.heap, handles[scope - root].as.object.handle);
        UiComponentInstance *instance = component_instance(node);
        if (!instance) continue;
        Value properties = contract_properties(prepared, scope);
        size_t count = 0;
        Heap *schema = &prepared->metadata_heap;
        if (properties.kind == VALUE_ARRAY) heap_count(schema, properties, &count);
        for (size_t i = 0; i < count; ++i) {
            Value property, value;
            heap_array_get(schema, properties, i, &property);
            Value key = ui_contract_field(schema, property, "id");
            if (heap_dict_get(context.heap, instance->values, key, &value) != HEAP_OK) return "missing component property";
            const char *failure = propagate_component_value(context, (UiAssets){0}, instance, property, value);
            if (failure) return failure;
        }
    }
    return NULL;
}

static const char *instantiate_tree(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context, uint32_t root,
                                    uint32_t row_caption, Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = def->topology[root].end;
    Value *handles = calloc(end - root, sizeof *handles);
    if (!handles) return "out of memory allocating UI blueprint instance handles";
    const char *failure = NULL;
    uint32_t index = root;
    while (index < end) {
        const UiBlueprintNode *record = &def->nodes[index];
        const PreparedNode *plan = &prepared->nodes[index];
        const UiBlueprintTopology *topology = &def->topology[index];
        if (index != root && record->relation == UI_BLUEPRINT_ITEM_TEMPLATE) {
            index = topology->end;
            continue;
        }
        NodeProperties properties = {.prepared = prepared, .node = record, .plan = plan, .item_template = topology->item_template != 0};
        for (uint32_t j = 0; j < record->property_count; ++j) {
            const UiBlueprintProperty *property = &def->properties[record->first_property + j];
            properties.by_id[property->id] = property;
        }
        Value node;
        failure = make_node(&properties, context, &node);
        if (failure) break;
        if (topology->item_template) {
            UiNode *view = heap_ui_node(context.heap, node.as.object.handle);
            failure = install_row_template(view, prepared, topology->item_template, (Value){.kind = VALUE_NIL},
                                           text_from_cstr("caption"), true);
        }
        HeapStatus status = !failure && topology->children ? heap_ui_reserve(context.heap, node, topology->children) : HEAP_OK;
        if (!failure && status == HEAP_OK && index != root) {
            Value parent = handles[record->parent - root];
            status = record->relation == UI_BLUEPRINT_TOOLTIP ?
                     heap_ui_set_tooltip(context.heap, parent, node, prepared->nodes[record->parent].tooltip_delay) :
                     heap_ui_add(context.heap, parent, node, false);
        }
        if (failure || status != HEAP_OK) {
            heap_free(context.heap, node);
            if (!failure) failure = heap_status_message(status);
            break;
        }
        handles[index - root] = index == root ? node : heap_borrow(node);
        ++index;
    }
    if (!failure) failure = activate_tabs(prepared, context, handles, root, &index);
    if (!failure) {
        UiNode *node = heap_ui_node(context.heap, handles[0].as.object.handle);
        failure = store_refs(prepared, context.heap, root, handles);
        if (!failure) failure = instantiate_contracts(prepared, context, root, end, handles);
        if (!failure && row_caption != UI_BLUEPRINT_NONE) {
            if (!ui_make_node_overrides(node)) failure = "out of memory storing blueprint row caption";
            else node->node_overrides->binding_caption = heap_ui_node(context.heap, handles[row_caption - root].as.object.handle);
        }
    }
    if (failure) {
        if (handles[0].kind == VALUE_UI_NODE) heap_free(context.heap, handles[0]);
        if (index < end) failure = describe_node_failure(def, index, failure, detail);
    } else {
        *result = handles[0];
    }
    free(handles);
    return failure;
}

const char *ui_blueprint_instantiate(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                     Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    return instantiate_tree(prepared, context, 0, UI_BLUEPRINT_NONE, result, detail);
}

const char *ui_blueprint_create_row(const UiItemTemplate *template, UiBlueprintInstanceContext context,
                                    Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    return instantiate_tree(template->blueprint, context, template->blueprint_root, template->blueprint_caption, result, detail);
}
