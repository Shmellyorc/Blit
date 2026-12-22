#include "language_server.h"
#include "asset_paths.h"
#include "blueprint_analysis.h"
#include "file_system.h"
#include "formatter.h"
#include "paths.h"
#include "platform.h"
#include "ui.h"
#include "ui_blueprint_project.h"
#include "ui_contract.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool equals(Text text, const char *spelling)
{
    return text_equal(text, text_from_cstr(spelling));
}

static bool starts_with(Text text, Text prefix)
{
    return prefix.length <= text.length && (!prefix.length || memcmp(text.data, prefix.data, prefix.length) == 0);
}

static bool identifier_byte(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static Span word_at(const Source *source, size_t end)
{
    size_t start = end;
    while (start && identifier_byte((unsigned char)source->data[start - 1])) {
        --start;
    }
    return (Span){start, end};
}

static Text slice(const Source *source, Span span)
{
    return (Text){source->data + span.start, span.end - span.start};
}

static bool same_span(Span a, Span b)
{
    return a.start == b.start && a.end == b.end;
}

static bool same_file(const Source *a, const Source *b)
{
    return a && b && strcmp(a->path, b->path) == 0;
}

static const Module *find_module(const Program *program, const char *path)
{
    for (const Module *module = program->modules; module; module = module->next) {
        if (strcmp(module->source.path, path) == 0) {
            return module;
        }
    }
    return NULL;
}

static const SemanticReference *symbol_at(const Program *program, const Source *source, size_t offset)
{
    const SemanticReference *best = NULL;
    for (size_t i = 0; i < program->references.count; ++i) {
        const SemanticReference *ref = &program->references.data[i];
        if (!same_file(ref->source, source) || offset < ref->span.start || offset > ref->span.end) {
            continue;
        }
        if (!best || (offset < ref->span.end && offset == best->span.end) ||
            (ref->span.end - ref->span.start < best->span.end - best->span.start) ||
            (ref->span.start == best->span.start && ref->span.end == best->span.end &&
             ref->blueprint.data_element != TYPE_INFER && ref->receiver_blueprint.data_element != TYPE_INFER)) {
            best = ref;
        }
    }
    return best;
}

typedef struct {
    const ParameterInfo *parameters;
    uint32_t count;
    uint32_t required;
    Type result;
    const Native *native;
    Type enum_conversion;
} Signature;

static Signature signature(const Program *program, uint32_t callable, bool native)
{
    if (native && callable < NATIVE_COUNT) {
        const Native *fn = &natives[callable];
        return (Signature){fn->parameters, fn->parameter_count, fn->minimum_arguments, fn->result, fn, TYPE_INFER};
    }
    if (!native && callable < program->functions.count) {
        const Function *fn = program->functions.data[callable];
        return (Signature){fn->parameters, fn->parameter_count, fn->parameter_count, fn->result, NULL, TYPE_INFER};
    }
    return (Signature){.result = TYPE_INFER};
}

static Signature reference_signature(Signature sig, const SemanticReference *ref)
{
    if (!ref) return sig;
    sig.enum_conversion = ref->enum_conversion;
    if (ref->receiver_method && sig.count) {
        ++sig.parameters;
        --sig.count;
        if (sig.required) --sig.required;
    }
    return sig;
}

static Signature member_signature(NativeMember member)
{
    return (Signature){.parameters = member.parameters, .count = member.parameter_count,
                       .required = member.minimum_arguments, .result = member.call_result};
}

static Signature resolved_signature(const Program *program, const SemanticReference *ref)
{
    if (!ref) return (Signature){.result = TYPE_INFER};
    if (ref->callable != NO_INDEX) {
        return reference_signature(signature(program, ref->callable, ref->native), ref);
    }
    if (ref->kind == SEMANTIC_MEMBER && ref->type == TYPE_FN && !ref->record_field) {
        for (size_t i = 0;; ++i) {
            NativeMember member = native_member_at(ref->receiver_type, i);
            if (!member.name.length) break;
            if (member.type == TYPE_FN && text_equal(member.name, ref->name)) return member_signature(member);
        }
    }
    return (Signature){.result = TYPE_INFER};
}

static void signature_label(WireOutput *label, const Program *program, Text name, Signature sig)
{
    wire_raw(label, "fn ");
    wire_append(label, name);
    wire_raw(label, "(");
    if (sig.count == NO_INDEX) {
        wire_raw(label, "values : any...");
    } else {
        for (uint32_t i = 0; i < sig.count; ++i) {
            if (i) {
                wire_raw(label, ", ");
            }
            const ParameterInfo *param = &sig.parameters[i];
            wire_append(label, param->name);
            wire_raw(label, " : ");
            const char *type = types_name(&program->types, param->type);
            if (sig.enum_conversion) {
                type = i == 0 ? "string or number" : sig.enum_conversion == TYPE_ENUM ? "enum type" :
                    types_name(&program->types, sig.enum_conversion);
            }
            wire_raw(label, type);
            if (i >= sig.required) {
                wire_raw(label, " = optional");
            }
        }
    }
    wire_raw(label, ") -> ");
    wire_raw(label, types_name(&program->types, sig.enum_conversion ? sig.enum_conversion : sig.result));
}

static void reference_callable(WireOutput *markdown, const Program *program, Text name, Signature sig)
{
    wire_raw(markdown, "- `");
    signature_label(markdown, program, name, sig);
    wire_raw(markdown, "`\n");
}

bool lsp_builtin_reference(Text name, WireOutput *markdown)
{
    Type type = TYPE_ANY;
    while (type < TYPE_BUILTIN_COUNT && !equals(name, type_name(type))) ++type;
    if (type == TYPE_BUILTIN_COUNT) return false;

    Program program = {0};
    wire_raw(markdown, "# ");
    wire_append(markdown, name);
    wire_raw(markdown, "\n\n");
    NativeId ctor = native_type_constructor(type);
    if (ctor != NATIVE_COUNT) {
        wire_raw(markdown, "## Constructor\n\n");
        reference_callable(markdown, &program, name, signature(&program, ctor, true));
        wire_raw(markdown, "\n");
    }
    for (size_t i = 0;; ++i) {
        NativeId id = native_static_method_at(type, i);
        if (id == NATIVE_COUNT) break;
        if (!i) wire_raw(markdown, "## Static methods\n\n");
        WireOutput member = {0};
        wire_append(&member, name);
        wire_raw(&member, ".");
        wire_append(&member, natives[id].name);
        if (member.failed) markdown->failed = true;
        else reference_callable(markdown, &program, string_text(member.builder.string), signature(&program, id, true));
        string_builder_destroy(&member.builder);
    }
    for (size_t i = 0;; ++i) {
        NativeMember member = native_member_at(type, i);
        if (!member.name.length) break;
        if (!i) wire_raw(markdown, "\n## Instance members\n\n");
        if (member.type == TYPE_FN) {
            reference_callable(markdown, &program, member.name, member_signature(member));
        } else {
            wire_raw(markdown, "- `");
            wire_append(markdown, member.name);
            wire_raw(markdown, " : ");
            wire_raw(markdown, type_name(member.type));
            wire_raw(markdown, "`\n");
        }
    }
    const NativeEnum *enumeration = native_enum(type);
    if (enumeration) {
        wire_raw(markdown, "\n## Values\n\n");
        for (size_t i = 0; i < enumeration->count; ++i) {
            if (!enumeration->names[i].length) continue;
            wire_raw(markdown, "- `");
            wire_append(markdown, enumeration->names[i]);
            wire_raw(markdown, "`\n");
        }
    }
    const NativeLibrary *library = native_library(name);
    if (library) {
        wire_raw(markdown, "\n## Module functions\n\n");
        for (size_t i = 0;; ++i) {
            NativeLibraryFunction function = native_library_function_at(library, i);
            if (function.id == NATIVE_COUNT) break;
            reference_callable(markdown, &program, function.name, signature(&program, function.id, true));
        }
    }
    return true;
}

static Type builtin_reference_type(const Program *program, const SemanticReference *ref)
{
    if (!ref) return TYPE_INFER;
    if (ref->kind == SEMANTIC_TYPE && !ref->target && ref->type < TYPE_BUILTIN_COUNT) return ref->type;
    if (ref->native && ref->callable < NATIVE_COUNT) {
        Type result = natives[ref->callable].result;
        if (ref->callable == native_type_constructor(result)) return result;
    }
    if (!ref->receiver_blueprint.property_namespace && !ref->receiver_blueprint.enum_namespace && ref->receiver_type != TYPE_INFER && ref->receiver_type != TYPE_UI_REFS && ref->type != TYPE_INFER &&
        !types_shape(&program->types, ref->receiver_type)) return type_base(ref->receiver_type);
    return TYPE_INFER;
}

static void builtin_location(const LanguageServer *server, WireOutput *out, Type type)
{
    if (server->builtin_documents) {
        wire_raw(out, "{\"uri\":\"blit-builtin:///");
        wire_raw(out, type_name(type));
        wire_raw(out, ".md\",\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":0}}}");
        return;
    }
    char *raw = platform_executable();
    char *executable = raw ? path_real(raw, false) : NULL;
    free(raw);
    char *directory = executable ? path_directory(executable) : NULL;
    char *candidate = directory ? path_combine(directory, text_from_cstr("../share/blit/reference/language.md")) : NULL;
    char *path = candidate ? path_real(candidate, false) : NULL;
    if (path) editor_location(out, &(Source){.path = path}, (Span){0});
    else wire_raw(out, "null");
    free(executable);
    free(directory);
    free(candidate);
    free(path);
}

static const char charset_parameter_doc[] =
    "Glyph order as a custom string or a font.charset constant. Supply one character per cell.";

static const NativeConstantGroup *argument_constants(Signature sig, size_t parameter)
{
    if (parameter == 1 && (sig.native == &natives[NATIVE_FONT_CREATE] ||
                           sig.native == &natives[NATIVE_FONT_FROM_IMAGE])) {
        return native_constant_group(native_library(text_from_cstr("font")), text_from_cstr("charset"));
    }
    return NULL;
}

static void constant_documentation(WireOutput *out, const NativeConstant *constant)
{
    Text order = value_string_text(constant->value);
    size_t glyphs = 0;
    for (size_t i = 0; i < order.length; ++i) {
        glyphs += ((unsigned char)order.data[i] & 0xc0) != 0x80;
    }
    wire_raw(out, constant->description);
    wire_raw(out, "\nGlyph order\n[");
    wire_append(out, order);
    wire_raw(out, "]\n");
    wire_int(out, (int64_t)glyphs);
    wire_raw(out, " glyph cells");
}

static void hover(WireOutput *out, const Program *program, const SemanticReference *ref)
{
    if (!ref) {
        wire_raw(out, "null");
        return;
    }
    WireOutput label = {0};
    Signature sig = resolved_signature(program, ref);
    if (sig.result != TYPE_INFER) {
        if (ref->receiver_method && ref->declaration) {
            const ParameterInfo *receiver = program->functions.data[ref->callable]->parameters;
            if (ref->exported) wire_raw(&label, "export ");
            wire_raw(&label, "(");
            wire_append(&label, receiver->name);
            wire_raw(&label, " : ");
            wire_raw(&label, types_name(&program->types, receiver->type));
            wire_raw(&label, ") ");
        }
        signature_label(&label, program, ref->name, sig);
        if (argument_constants(sig, 1)) {
            wire_raw(&label, "\n");
            wire_raw(&label, charset_parameter_doc);
        }
        if (sig.native == &natives[NATIVE_CONVERT] && !sig.enum_conversion) {
            wire_raw(&label, "\n");
            sig.enum_conversion = TYPE_ENUM;
            signature_label(&label, program, ref->name, sig);
        }
    } else {
        wire_append(&label, ref->name);
        if (ref->kind == SEMANTIC_MODULE || ref->kind == SEMANTIC_IMPORT_PATH) {
            wire_raw(&label, " : module");
        } else {
            wire_raw(&label, " : ");
            wire_raw(&label, types_name(&program->types, ref->type == TYPE_INFER ? TYPE_ANY : ref->type));
        }
        if (ref->constant && ref->constant->description) {
            wire_raw(&label, "\n");
            constant_documentation(&label, ref->constant);
        }
        if (ref->documentation.length) {
            wire_raw(&label, "\n");
            wire_append(&label, ref->documentation);
        }
        if (blueprint_origin_known(ref->blueprint) && ref->blueprint.data_element == TYPE_INFER) {
            wire_raw(&label, "\n");
            wire_append(&label, ui_control_names[blueprint_origin_kind(ref->blueprint)]);
            wire_raw(&label, " in ");
            wire_append(&label, ref->blueprint.asset->path);
        }
    }
    wire_raw(out, "{\"contents\":{\"kind\":\"plaintext\",\"value\":");
    if (label.failed) {
        out->failed = true;
    } else {
        wire_string(out, string_text(label.builder.string));
    }
    string_builder_destroy(&label.builder);
    wire_raw(out, "},\"range\":");
    editor_range(out, ref->source, ref->span);
    wire_raw(out, "}");
}

typedef struct {
    Text *data;
    size_t count;
    size_t capacity;
} CompletionNames;

typedef struct {
    WireOutput *out;
    const Source *source;
    Span prefix;
    Text decoded_prefix;
    Text asset_path_command;
    size_t edit_start;
    size_t edit_end;
    CompletionNames names;
    bool any;
    bool fold_prefix;
} Completion;

static bool completion_prefix(const Completion *list, Text name)
{
    Text prefix = list->decoded_prefix.data ? list->decoded_prefix : slice(list->source, list->prefix);
    if (!list->fold_prefix) {
        return starts_with(name, prefix);
    }
    if (prefix.length > name.length) {
        return false;
    }
    for (size_t i = 0; i < prefix.length; ++i) {
        if (tolower((unsigned char)prefix.data[i]) != tolower((unsigned char)name.data[i])) {
            return false;
        }
    }
    return true;
}

static void complete_item(Completion *list, Text name, Text label, Text insertion, int kind, Text detail,
                          const NativeConstant *constant, Text command)
{
    if (!name.length || (!completion_prefix(list, name) && !completion_prefix(list, label))) {
        return;
    }
    for (size_t i = 0; i < list->names.count; ++i) {
        if (text_equal(name, list->names.data[i])) {
            return;
        }
    }
    if (!VECTOR_PUSH(&list->names, name)) {
        list->out->failed = true;
        return;
    }
    if (list->any) {
        wire_raw(list->out, ",");
    }
    wire_raw(list->out, "{\"label\":");
    wire_string(list->out, label);
    wire_raw(list->out, ",\"kind\":");
    wire_int(list->out, kind);
    if (detail.data) {
        wire_raw(list->out, ",\"detail\":");
        wire_string(list->out, detail);
    }
    if (constant && constant->description) {
        WireOutput docs = {0};
        constant_documentation(&docs, constant);
        wire_raw(list->out, ",\"documentation\":{\"kind\":\"plaintext\",\"value\":");
        if (docs.failed) list->out->failed = true;
        else wire_string(list->out, string_text(docs.builder.string));
        string_builder_destroy(&docs.builder);
        wire_raw(list->out, "}");
    }
    if (command.length) {
        wire_raw(list->out, ",\"command\":{\"title\":\"Suggest directory contents\",\"command\":");
        wire_string(list->out, command);
        wire_raw(list->out, "}");
    }
    wire_raw(list->out, ",\"textEdit\":{\"range\":");
    Span edit = list->prefix;
    if (list->edit_start) {
        edit.start = list->edit_start;
    }
    if (list->edit_end) {
        edit.end = list->edit_end;
    }
    editor_range(list->out, list->source, edit);
    wire_raw(list->out, ",\"newText\":");
    wire_string(list->out, insertion);
    wire_raw(list->out, "}}");
    list->any = true;
}

static void complete(Completion *list, Text name, int kind, const char *detail)
{
    complete_item(list, name, name, name, kind, detail ? text_from_cstr(detail) : (Text){0}, NULL, (Text){0});
}

static void complete_callable(Completion *list, const Program *program, Text name, int kind, Signature sig)
{
    if (!completion_prefix(list, name)) return;
    WireOutput label = {0};
    signature_label(&label, program, name, sig);
    if (label.failed) list->out->failed = true;
    else complete_item(list, name, name, name, kind, string_text(label.builder.string), NULL, (Text){0});
    string_builder_destroy(&label.builder);
}

static int completion_kind(SemanticKind kind)
{
    switch (kind) {
    case SEMANTIC_FUNCTION: return 3;
    case SEMANTIC_TYPE: return 7;
    case SEMANTIC_MEMBER: return 20;
    case SEMANTIC_MODULE: case SEMANTIC_IMPORT_PATH: return 9;
    default: return 6;
    }
}

static void complete_module(Completion *list, const Program *program, const Module *module, bool exported_only)
{
    for (const Symbol *symbol = module ? module->symbols : NULL; symbol; symbol = symbol->next) {
        if (!exported_only || symbol->exported) {
            SemanticKind kind = symbol->global == NO_INDEX ? SEMANTIC_TYPE :
                symbol->function != NO_INDEX ? SEMANTIC_FUNCTION : SEMANTIC_VALUE;
            complete(list, symbol->name, completion_kind(kind), types_name(&program->types, symbol->type));
        }
    }
}

static const SemanticReference *member_receiver(const Program *program, const Source *source, size_t start)
{
    for (size_t i = program->references.count; i; --i) {
        const SemanticReference *ref = &program->references.data[i - 1];
        if (ref->receiver_type != TYPE_INFER && ref->span.start == start && same_file(ref->source, source)) {
            return ref;
        }
    }
    return NULL;
}

static const SemanticReference *receiver_reference(const Program *program, const Source *source,
                                                   Span receiver, bool qualified)
{
    const SemanticReference *ref = symbol_at(program, source, receiver.end);
    if (!ref && !qualified) {
        Text name = slice(source, receiver);
        for (size_t i = program->references.count; i; --i) {
            const SemanticReference *local = &program->references.data[i - 1];
            if (local->declaration && local->visible_until >= receiver.end && local->span.end <= receiver.start &&
                same_file(local->source, source) && text_equal(local->name, name)) {
                return local;
            }
        }
    }
    return ref;
}

static void complete_typed_members(Completion *list, const Program *program, const Module *module,
                                   Type type, unsigned ui_kind)
{
    const RecordShape *shape = types_shape(&program->types, type);
    if (shape) {
        for (size_t i = 0; i < shape->count; ++i) {
            complete(list, shape->fields[i].name, 5, types_name(&program->types, shape->fields[i].type));
        }
        const Module *owner = types_nominal_module(&program->types, type);
        for (size_t i = 0; i < shape->method_count; ++i) {
            const RecordMethod *method = &shape->methods[i];
            if (method->exported || owner == module) {
                Signature sig = reference_signature(signature(program, method->function, false),
                                                     &(SemanticReference){.receiver_method = true});
                complete_callable(list, program, method->name, 2, sig);
            }
        }
    }
    for (size_t i = 0;; ++i) {
        bool ui_node = type_base(type) == TYPE_UI_NODE;
        NativeMember member;
        if (ui_node && i >= UI_NODE_BUILTIN_FIELDS) {
            NativeId operation;
            member = ui_node_member_at(ui_kind ? (UiKind)(ui_kind - 1) : UI_CONTROL_COUNT,
                                       i - UI_NODE_BUILTIN_FIELDS, &operation);
            if (operation == NATIVE_COUNT) break;
            if (!member.name.length) continue;
        } else {
            member = native_member_at(type, i);
            if (!member.name.length) break;
        }
        if (ui_node && equals(member.name, "refs")) continue;
        if (member.type == TYPE_SIGNAL && ui_kind && !ui_event_supported((UiKind)(ui_kind - 1), (UiEvent)i)) {
            continue;
        }
        if (member.type == TYPE_FN) {
            complete_callable(list, program, member.name, 2, member_signature(member));
            continue;
        }
        const char *detail = type_base(type) == TYPE_UI_NODE && member.type == TYPE_SIGNAL && !ui_kind ? "signal (depends on control)" :
                             types_name(&program->types, member.type);
        complete(list, member.name, 5, detail);
    }
}

static void component_detail(WireOutput *label, Heap *heap, Value contract, Value record,
                             NativeId operation, size_t parameter);

static Value component_member_records(Heap *heap, Value contract, BlueprintOrigin origin)
{
    if (origin.property_namespace) return ui_contract_field(heap, contract, "properties");
    Value enums = ui_contract_field(heap, contract, "enums");
    if (!origin.enum_name.data) return enums;
    Value schema = ui_contract_find_name(heap, enums, origin.enum_name);
    return ui_contract_field(heap, schema, "values");
}

static bool complete_component_members(Completion *list, BlueprintOrigin origin)
{
    if (!origin.property_namespace && !origin.enum_namespace) return false;
    NativeId operation = origin.enum_namespace ? NATIVE_UI_ENUM_VALUE : NATIVE_UI_GET_PROPERTY;
    size_t parameter = origin.enum_name.data ? 2 : 1;
    Heap heap = {0};
    Value contract;
    if (!blueprint_contract_decode(origin, &heap, &contract)) {
        Value records = component_member_records(&heap, contract, origin);
        size_t count = 0;
        if (records.kind == VALUE_ARRAY) heap_count(&heap, records, &count);
        for (size_t i = 0; i < count; ++i) {
            Value record;
            heap_array_get(&heap, records, i, &record);
            Text name = value_string_text(ui_contract_field(&heap, record, "name"));
            if (!editor_identifier(name)) continue;
            WireOutput detail = {0};
            component_detail(&detail, &heap, contract, record, operation, parameter);
            if (!detail.failed) complete_item(list, name, name, name, origin.enum_namespace ? (parameter == 1 ? 13 : 20) : 5,
                                              string_text(detail.builder.string), NULL, (Text){0});
            string_builder_destroy(&detail.builder);
        }
    }
    heap_destroy(&heap);
    return true;
}

static void complete_blueprint_references(Completion *list, BlueprintOrigin origin, bool member)
{
    if (!blueprint_origin_known(origin)) return;
    const UiBlueprint *index = &origin.asset->index;
    const UiBlueprintReference *table = origin.named ? index->names : index->refs;
    uint32_t count = origin.named ? index->name_count : index->ref_count;
    uint32_t start = origin.named ? ui_blueprint_names_begin(index, origin.node) :
                                    ui_blueprint_scope_begin(index, origin.node);
    while (start < count && table[start].scope == origin.node) {
        UiBlueprintReference reference = table[start];
        Text name = index->strings[reference.name];
        uint32_t next = start + 1;
        while (next < count && table[next].scope == origin.node && text_equal(index->strings[table[next].name], name)) ++next;
        if (next == start + 1) {
            Text kind = ui_control_names[origin.asset->kinds[reference.node]];
            if (member) {
                if (editor_identifier(name)) complete(list, name, 5, kind.data);
            } else if (completion_prefix(list, name)) {
                WireOutput escaped = {0};
                for (size_t i = 0; i < name.length; ++i) {
                    char c = name.data[i];
                    if (c == '\n') wire_raw(&escaped, "\\n");
                    else if (c == '\r') wire_raw(&escaped, "\\r");
                    else if (c == '\t') wire_raw(&escaped, "\\t");
                    else {
                        if (c == '"' || c == '\\' || c == '{' || c == '}') wire_raw(&escaped, "\\");
                        wire_append(&escaped, (Text){&name.data[i], 1});
                    }
                }
                if (escaped.failed) list->out->failed = true;
                else complete_item(list, name, name, string_text(escaped.builder.string), 5, kind, NULL, (Text){0});
                string_builder_destroy(&escaped.builder);
            }
        }
        start = next;
    }
}

static bool complete_component_data(Completion *list, const Program *program, const Module *module, BlueprintOrigin origin)
{
    if (!blueprint_origin_known(origin) || origin.data_element == TYPE_INFER) return false;
    if (origin.data_array || origin.data_element != TYPE_DICT || !origin.data_schema.length) {
        complete_typed_members(list, program, module, origin.data_array ? TYPE_ARRAY : origin.data_element, 0);
        return true;
    }
    Heap heap = {0};
    Value contract;
    if (!blueprint_contract_decode(origin, &heap, &contract)) {
        Value schema = ui_contract_find_id(&heap, ui_contract_field(&heap, contract, "dictionaries"), origin.data_schema);
        Value fields = ui_contract_field(&heap, schema, "fields");
        size_t count = 0;
        if (fields.kind == VALUE_ARRAY) heap_count(&heap, fields, &count);
        for (size_t i = 0; i < count; ++i) {
            Value field;
            heap_array_get(&heap, fields, i, &field);
            Text name = value_string_text(ui_contract_field(&heap, field, "name"));
            Type type = ui_contract_value_type(ui_contract_type(&heap, field), ui_contract_array(&heap, field));
            complete(list, name, 5, types_name(&program->types, type));
        }
    }
    heap_destroy(&heap);
    return true;
}

static void complete_ui_component_namespaces(Completion *list, Type type, BlueprintOrigin origin, unsigned ui_kind)
{
    if (type_base(type) != TYPE_UI_NODE) return;
    if (blueprint_origin_known(origin) ?
        ui_blueprint_metadata(&origin.asset->index, origin.node, UI_BLUEPRINT_CONTRACT) != NULL : !ui_kind) {
        complete(list, text_from_cstr("properties"), 5, "public component properties");
        complete(list, text_from_cstr("enums"), 5, "public component enums");
    }
}

static unsigned blueprint_ui_kind(BlueprintOrigin origin, unsigned fallback)
{
    if (!origin.asset) return fallback;
    return blueprint_origin_known(origin) ? (unsigned)blueprint_origin_kind(origin) + 1 : 0;
}

static void complete_enum_type_methods(Completion *list, const Program *program)
{
    for (NativeId id = NATIVE_ENUM_NAMES; id <= NATIVE_ENUM_CONTAINS; ++id) {
        complete_callable(list, program, natives[id].name, 2, signature(program, id, true));
    }
}

static bool followed_by_declaration(const Source *source, size_t offset)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = offset};
    return lexer_next(&lexer).kind == TOK_DECLARE;
}

static Type static_receiver(const Program *program, const Source *source, Span receiver, bool qualified,
                            const Module *module)
{
    if (qualified) return TYPE_INFER;
    const SemanticReference *ref = receiver_reference(program, source, receiver, false);
    if ((!ref && module && module_symbol(module, slice(source, receiver))) || (ref && !ref->native)) return TYPE_INFER;
    Type type = native_static_type(slice(source, receiver));
    return !ref || ref->kind == SEMANTIC_TYPE || ref->callable == native_type_constructor(type) ? type : TYPE_INFER;
}

static void complete_members(Completion *list, const Program *program, const Module *module)
{
    size_t operator = list->prefix.start - 1;
    Span receiver = word_at(list->source, operator);
    Text name = slice(list->source, receiver);
    bool qualified = receiver.start && list->source->data[receiver.start - 1] == '.';
    Type static_type = static_receiver(program, list->source, receiver, qualified, module);
    if (static_type != TYPE_INFER) {
        for (size_t i = 0;; ++i) {
            NativeId id = native_static_method_at(static_type, i);
            if (id == NATIVE_COUNT) break;
            complete_callable(list, program, natives[id].name, 3, signature(program, id, true));
        }
        return;
    }
    const SemanticReference *access = member_receiver(program, list->source, list->prefix.start);
    if (access) {
        if (complete_component_members(list, access->receiver_blueprint) ||
            complete_component_data(list, program, module, access->receiver_blueprint)) return;
        if (access->receiver_type == TYPE_UI_REFS) complete_blueprint_references(list, access->receiver_blueprint, true);
        else {
            unsigned ui_kind = blueprint_ui_kind(access->receiver_blueprint, access->receiver_ui_kind);
            complete_ui_component_namespaces(list, access->receiver_type, access->receiver_blueprint, ui_kind);
            complete_typed_members(list, program, module, access->receiver_type, ui_kind);
        }
        return;
    }
    const Import *import = module && !qualified ? module_import(module, name) : NULL;
    if (import && import->library) {
        for (size_t i = 0;; ++i) {
            NativeLibraryFunction function = native_library_function_at(import->library, i);
            if (function.id == NATIVE_COUNT) {
                break;
            }
            complete_callable(list, program, function.name, 3, signature(program, function.id, true));
        }
        size_t count;
        const NativeConstantGroup *groups = native_constant_groups(import->library, &count);
        for (size_t i = 0; i < count; ++i) {
            const NativeConstantGroup *group = groups + i;
            if (group->name.length) {
                complete(list, group->name, 9, "constants");
                continue;
            }
            for (size_t field = 0; field < group->count; ++field) {
                const NativeConstant *member = group->members + field;
                complete(list, member->name, 21, types_name(&program->types, value_type(member->value)));
            }
        }
        const NativeEnum *enums = native_enums(&count);
        for (size_t i = 0; i < count; ++i) {
            if (enums[i].start == import->library->first) {
                complete(list, enums[i].group, 13, types_name(&program->types, enums[i].type));
            }
        }
        return;
    }
    if (import) {
        complete_module(list, program, import->module, true);
        return;
    }
    const Module *owner = module;
    if (qualified && module) {
        Text qualifier = slice(list->source, word_at(list->source, receiver.start - 1));
        const Import *target = module_import(module, qualifier);
        owner = target ? target->module : NULL;
        if (target && target->library) {
            const NativeConstantGroup *constants = native_constant_group(target->library, name);
            if (constants) {
                for (size_t field = 0; field < constants->count; ++field) {
                    const NativeConstant *member = constants->members + field;
                    complete_item(list, member->name, member->name, member->name, 21,
                                  text_from_cstr(types_name(&program->types, value_type(member->value))),
                                  member, (Text){0});
                }
                return;
            }
            const NativeEnum *entry = native_enum_group(target->library, name);
            if (entry) {
                for (size_t field = 0; field < entry->count; ++field) {
                    complete(list, entry->names[field], 20, types_name(&program->types, entry->type));
                }
                if (!followed_by_declaration(list->source, list->prefix.end)) {
                    complete_enum_type_methods(list, program);
                }
                return;
            }
        }
    }
    const Symbol *symbol = owner ? module_symbol(owner, name) : NULL;
    const SemanticReference *ref = receiver_reference(program, list->source, receiver, qualified);
    if (symbol && symbol->global == NO_INDEX && symbol->function == NO_INDEX &&
        (!ref || ref->kind == SEMANTIC_TYPE) && (!qualified || symbol->exported) && type_base(symbol->type) == TYPE_ENUM) {
        size_t count;
        const EnumMember *members = types_enum_members(&program->types, symbol->type, &count);
        for (size_t i = 0; i < count; ++i) {
            complete(list, members[i].name, 20, types_name(&program->types, symbol->type));
        }
        if (!followed_by_declaration(list->source, list->prefix.end)) {
            complete_enum_type_methods(list, program);
        }
        return;
    }
    if (symbol && symbol->record && (!ref || ref->kind == SEMANTIC_TYPE)) {
        if (!qualified || symbol->exported) {
            for (const RecordFactory *factory = symbol->record->factories; factory; factory = factory->next) {
                if (!qualified || factory->exported) {
                    Signature sig = signature(program, factory->function, false);
                    complete_callable(list, program, factory->name, 3, sig);
                }
            }
        }
        return;
    }
    Type type = ref ? ref->type : symbol ? symbol->type : TYPE_INFER;
    BlueprintOrigin origin = ref ? ref->blueprint :
        symbol && symbol->blueprint ? symbol->blueprint->origin : (BlueprintOrigin){0};
    if (complete_component_members(list, origin) || complete_component_data(list, program, module, origin)) return;
    if (type == TYPE_UI_REFS) complete_blueprint_references(list, origin, true);
    else {
        unsigned ui_kind = blueprint_ui_kind(origin, 0);
        complete_ui_component_namespaces(list, type, origin, ui_kind);
        complete_typed_members(list, program, module, type, ui_kind);
    }
}

static bool complete_blueprint_index(Completion *list, const Program *program, size_t offset)
{
    const Source *source = list->source;
    size_t quote = offset;
    while (quote && source->data[quote - 1] != '"' && source->data[quote - 1] != '\r' && source->data[quote - 1] != '\n') --quote;
    if (!quote || source->data[quote - 1] != '"') return false;
    size_t bracket = quote - 1;
    while (bracket && (source->data[bracket - 1] == ' ' || source->data[bracket - 1] == '\t')) --bracket;
    if (!bracket || source->data[bracket - 1] != '[') return false;
    size_t receiver_end = bracket - 1;
    while (receiver_end && (source->data[receiver_end - 1] == ' ' || source->data[receiver_end - 1] == '\t')) --receiver_end;
    Span receiver = word_at(source, receiver_end);
    bool qualified = receiver.start && source->data[receiver.start - 1] == '.';
    const SemanticReference *ref = receiver_reference(program, source, receiver, qualified);
    const Module *module = find_module(program, source->path);
    const Symbol *symbol = !ref && !qualified && module ? module_symbol(module, slice(source, receiver)) : NULL;
    BlueprintOrigin origin = {0};
    if (ref && ref->type == TYPE_UI_REFS) origin = ref->blueprint;
    else if (symbol && symbol->type == TYPE_UI_REFS && symbol->blueprint) origin = symbol->blueprint->origin;
    else if (qualified && (equals(slice(source, receiver), "refs") || equals(slice(source, receiver), "nodes"))) {
        Span node = word_at(source, receiver.start - 1);
        bool nested = node.start && source->data[node.start - 1] == '.';
        ref = receiver_reference(program, source, node, nested);
        if (ref && ref->type == TYPE_UI_NODE) origin = ref->blueprint;
        symbol = !ref && !nested && module ? module_symbol(module, slice(source, node)) : NULL;
        if (symbol && symbol->type == TYPE_UI_NODE && symbol->blueprint) origin = symbol->blueprint->origin;
        origin.named = equals(slice(source, receiver), "nodes");
    }
    if (!origin.asset) return false;
    list->prefix = (Span){quote, offset};
    size_t end = offset;
    while (end < source->length && source->data[end] != '"' && source->data[end] != '\r' && source->data[end] != '\n') ++end;
    list->edit_end = end;
    complete_blueprint_references(list, origin, false);
    return true;
}

static size_t source_path_separator(const Source *source, size_t at, size_t end)
{
    if (source->data[at] == '/') return 1;
    return source->data[at] == '\\' && at + 1 < end && source->data[at + 1] == '\\' ? 2 : 0;
}

static void complete_asset_entry(Completion *list, Text name, Text separator)
{
    WireOutput insertion = {0};
    for (size_t i = 0; i < name.length; ++i) {
        char byte = name.data[i];
        switch (byte) {
        case '\n': wire_raw(&insertion, "\\n"); break;
        case '\r': wire_raw(&insertion, "\\r"); break;
        case '\t': wire_raw(&insertion, "\\t"); break;
        default:
            if (byte == '"' || byte == '{' || byte == '}') wire_raw(&insertion, "\\");
            wire_append(&insertion, (Text){&byte, 1});
        }
    }
    if (separator.length) wire_append(&insertion, separator);
    if (insertion.failed) list->out->failed = true;
    else {
        bool directory = separator.length != 0;
        complete_item(list, name, name, string_text(insertion.builder.string), directory ? 19 : 17,
                      text_from_cstr(directory ? "folder" : "file"), NULL,
                      directory ? list->asset_path_command : (Text){0});
    }
    string_builder_destroy(&insertion.builder);
}

static void complete_asset_path(Completion *list, const Program *program, const NativeAssetPath *metadata,
                                Text root, size_t quote, size_t offset)
{
    const Source *source = list->source;
    size_t leaf = quote;
    for (size_t i = quote; i < offset; ++i) {
        size_t width = source_path_separator(source, i, offset);
        if (width) {
            leaf = i + width;
            i += width - 1;
        } else if (source->data[i] == '\\') {
            if (++i == offset) return;
        }
    }
    Arena decoded = {0};
    Diagnostic diag = {0};
    Text path;
    Token partial = {.kind = TOK_STRING, .span = {quote - 1, offset + 1}};
    if (!string_decode(source, partial, &decoded, &diag, &path)) {
        arena_destroy(&decoded);
        return;
    }
    size_t component = path.length;
    while (component && path.data[component - 1] != '/' && path.data[component - 1] != '\\') --component;
    Text directory = component ? (Text){path.data, component} : text_from_cstr(".");
    char *actual = asset_path_resolve(metadata, program->root, root, directory, true);
    if (actual) {
        list->decoded_prefix = (Text){path.data + component, path.length - component};
        list->prefix = (Span){leaf, offset};
        size_t end = offset;
        while (end < source->length && !source_path_separator(source, end, source->length) &&
               !strchr("\"{\r\n", source->data[end])) {
            if (source->data[end] == '\\' && end + 1 < source->length) ++end;
            ++end;
        }
        size_t separator_width = end < source->length ? source_path_separator(source, end, source->length) : 0;
        list->edit_end = end + separator_width;
        Text separator = separator_width ? slice(source, (Span){end, end + separator_width}) : text_from_cstr("/");
        FileNames entries = {0};
        if (!file_list(actual, &entries)) {
            for (size_t i = 0; i < entries.count; ++i) {
                const char *entry = entries.data[i];
                Text name = text_from_cstr(entry);
                if (!completion_prefix(list, name) || strchr(entry, '\\') ||
                    (entry[0] == '.' && (!list->decoded_prefix.length || list->decoded_prefix.data[0] != '.'))) continue;
                char *entry_path = path_combine(actual, name);
                FileInfo info;
                if (entry_path && !(metadata->base == ASSET_PATH_RELATIVE
                    ? file_info_nofollow(entry_path, &info) : file_info(entry_path, &info))) {
                    if (info.kind == FILE_DIRECTORY) complete_asset_entry(list, name, separator);
                    else if (!separator_width && info.kind == FILE_REGULAR && (metadata->flags & ASSET_PATH_FILE) &&
                             asset_path_extension(metadata, entry)) complete_asset_entry(list, name, (Text){0});
                }
                free(entry_path);
            }
        }
        file_names_destroy(&entries);
    }
    free(actual);
    arena_destroy(&decoded);
}

static bool language_file(Text name)
{
    return name.length > 3 && memcmp(name.data + name.length - 3, ".bl", 3) == 0;
}

static bool complete_import(Completion *list, LanguageServer *server, size_t cursor)
{
    const Source *source = list->source;
    size_t at = cursor;
    while (at && source->data[at - 1] != '\n') {
        --at;
    }
    while (at < cursor && (source->data[at] == ' ' || source->data[at] == '\t')) {
        ++at;
    }
    if (cursor - at <= 6 || memcmp(source->data + at, "import", 6) != 0 ||
        (source->data[at + 6] != ' ' && source->data[at + 6] != '\t')) {
        return false;
    }
    at += 6;
    while (at < cursor && (source->data[at] == ' ' || source->data[at] == '\t')) {
        ++at;
    }
    if (at == cursor || source->data[at] != '"') {
        if (list->prefix.start != at) {
            return false;
        }
        size_t count;
        const NativeLibrary *libraries = native_libraries(&count);
        for (size_t i = 0; i < count; ++i) {
            complete(list, libraries[i].name, 9, "native module");
        }
        for (size_t i = 0; i < server->count; ++i) {
            const char *path = server->data[i].path;
            if (text_equal(path_dirname(path), path_dirname(source->path))) {
                Text name = path_basename(path);
                if (language_file(name)) {
                    name.length -= 3;
                    if (editor_identifier(name)) {
                        complete(list, name, 9, "project module");
                    }
                }
            }
        }
        return true;
    }
    ++at;
    Span tail = {at, cursor};
    for (size_t i = at; i < cursor; ++i) {
        char c = source->data[i];
        if (c == '"' || c == '\\') {
            return false;
        }
        if (c == '/') {
            tail.start = i + 1;
        }
    }
    list->prefix = tail;
    char *parent = path_directory(source->path);
    const char *project = server->root ? server->root : parent;
    bool from_root = at < cursor && source->data[at] == '/';
    Text relative = {source->data + at + from_root, tail.start - at - from_root};
    char *directory = project && parent ?
        path_combine(from_root ? project : parent, relative.length ? relative : text_from_cstr(".")) : NULL;
    char *canonical = directory ? path_real(directory, true) : NULL;
    if (canonical && path_contains(project, canonical)) {
        FileNames names = {0};
        if (!file_list(canonical, &names)) {
            for (size_t i = 0; i < names.count; ++i) {
                Text name = text_from_cstr(names.data[i]);
                if (!name.length || name.data[0] == '.') {
                    continue;
                }
                char *path = path_combine(canonical, name);
                FileInfo info;
                if (path && !file_info(path, &info) && info.kind == FILE_DIRECTORY) {
                    complete(list, name, 19, "folder");
                } else if (language_file(name)) {
                    complete(list, name, 17, "Blit source");
                }
                free(path);
            }
        }
        for (size_t i = 0; i < server->count; ++i) {
            const char *path = server->data[i].path;
            if (text_equal(path_dirname(path), text_from_cstr(canonical))) {
                Text name = path_basename(path);
                if (language_file(name)) {
                    complete(list, name, 17, "Blit source");
                }
            }
        }
        file_names_destroy(&names);
    }
    free(canonical);
    free(directory);
    free(parent);
    return true;
}

static bool complete_call_argument(Completion *list, LanguageServer *server, const Program *program,
                                   const Module *module, size_t offset);

static void completion(LanguageServer *server, const Program *program, const Source *source,
                       size_t offset, WireOutput *out)
{
    wire_raw(out, "[");
    Completion list = {.out = out, .source = source, .prefix = word_at(source, offset),
                       .asset_path_command = wire_text(server->asset_path_completion_command)};
    const Module *module = find_module(program, source->path);
    if (!complete_import(&list, server, offset) && !complete_blueprint_index(&list, program, offset) &&
        !complete_call_argument(&list, server, program, module, offset)) {
        if (list.prefix.start && source->data[list.prefix.start - 1] == '.') {
            complete_members(&list, program, module);
        } else {
            for (size_t i = program->references.count; i; --i) {
                const SemanticReference *ref = &program->references.data[i - 1];
                if (ref->declaration && ref->visible_until && same_file(ref->source, source) &&
                    ref->span.end <= offset && ref->visible_until >= offset) {
                    complete(&list, ref->name, completion_kind(ref->kind), types_name(&program->types, ref->type));
                }
            }
            complete_module(&list, program, module, false);
            for (const Import *import = module ? module->imports : NULL; import; import = import->next) {
                complete(&list, import->alias, 9, "module");
            }
            for (size_t i = 0; native_builtin_at(i) != NATIVE_COUNT; ++i) {
                NativeId id = native_builtin_at(i);
                complete(&list, natives[id].name, 3, types_name(&program->types, natives[id].result));
            }
            for (TokenKind kind = TOK_CONST; kind <= TOK_USING; ++kind) {
                complete(&list, text_from_cstr(token_name(kind)), 14, NULL);
            }
        }
    }
    free(list.names.data);
    wire_raw(out, "]");
}

typedef struct {
    Token open;
    size_t positional;
    size_t argument_start;
    Token array;
    size_t item_start;
    size_t argument_tokens;
    bool call;
    bool named;
} CallContext;

static CallContext enclosing_call(const Source *source, size_t offset)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag};
    CallContext stack[256];
    size_t depth = 0;
    TokenKind previous = TOK_EOF;
    for (;;) {
        Token token = lexer_next(&lexer);
        if (token.kind == TOK_EOF || token.kind == TOK_ERROR || token.span.start >= offset) {
            break;
        }
        if (depth && token.kind != TOK_COMMA) {
            CallContext *frame = stack + depth - 1;
            if (frame->argument_tokens == 1 && previous == TOK_NAME && token.kind == TOK_ASSIGN) frame->named = true;
            ++frame->argument_tokens;
        }
        if (token.kind == TOK_LPAREN || token.kind == TOK_LBRACKET || token.kind == TOK_LBRACE ||
            token.kind == TOK_STRING_START) {
            if (depth == sizeof stack / sizeof *stack) {
                return (CallContext){0};
            }
            bool call = token.kind == TOK_LPAREN && (previous == TOK_NAME || previous == TOK_RPAREN ||
                                                    previous == TOK_RBRACKET);
            stack[depth++] = (CallContext){.open = token, .argument_start = token.span.end, .call = call};
        } else if ((token.kind == TOK_RPAREN || token.kind == TOK_RBRACKET ||
                    token.kind == TOK_RBRACE || token.kind == TOK_STRING_END) && depth) {
            --depth;
        } else if (token.kind == TOK_COMMA && depth) {
            CallContext *frame = stack + depth - 1;
            if (!frame->named) ++frame->positional;
            frame->argument_start = token.span.end;
            frame->argument_tokens = 0;
            frame->named = false;
        }
        previous = token.kind;
    }
    size_t innermost = depth;
    while (depth) {
        CallContext context = stack[--depth];
        if (context.call) {
            if (depth + 1 < innermost && stack[depth + 1].open.kind == TOK_LBRACKET) {
                context.array = stack[depth + 1].open;
                context.item_start = stack[depth + 1].argument_start;
            }
            return context;
        }
    }
    return (CallContext){0};
}

static size_t active_parameter(const Source *source, CallContext call, Signature sig, size_t offset)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token name = lexer_next(&lexer);
    Token assignment = lexer_next(&lexer);
    if (name.kind == TOK_NAME && assignment.kind == TOK_ASSIGN && assignment.span.end <= offset) {
        for (size_t i = 0; i < sig.count; ++i) {
            if (text_equal(sig.parameters[i].name, token_text(source, name))) {
                return i;
            }
        }
    }
    return call.positional < sig.count ? call.positional : sig.count - 1;
}

static const Symbol *call_factory_type(const Program *program, const Source *source,
                                        const Module *module, Span member)
{
    if (!module || !member.start || source->data[member.start - 1] != '.') {
        return NULL;
    }
    Span receiver = word_at(source, member.start - 1);
    bool qualified = receiver.start && source->data[receiver.start - 1] == '.';
    const SemanticReference *ref = receiver_reference(program, source, receiver, qualified);
    if (ref && ref->kind != SEMANTIC_TYPE) {
        return NULL;
    }
    const Import *import = qualified ? module_import(module, slice(source, word_at(source, receiver.start - 1))) : NULL;
    const Module *owner = qualified ? (import ? import->module : NULL) : module;
    const Symbol *symbol = owner ? module_symbol(owner, slice(source, receiver)) : NULL;
    return symbol && symbol->record ? symbol : NULL;
}

static Span call_word(const Source *source, CallContext call)
{
    size_t at = call.open.span.start;
    while (at && (source->data[at - 1] == ' ' || source->data[at - 1] == '\t')) {
        --at;
    }
    return word_at(source, at);
}

static Signature call_signature(const Program *program, const Source *source, const Module *module, Span word)
{
    Text name = slice(source, word);
    const SemanticReference *ref = symbol_at(program, source, word.end);
    Signature known = resolved_signature(program, ref);
    if (known.result != TYPE_INFER) return known;
    bool dotted = word.start && source->data[word.start - 1] == '.';
    if (dotted) {
        Span receiver = word_at(source, word.start - 1);
        bool qualified = receiver.start && source->data[receiver.start - 1] == '.';
        Type type = static_receiver(program, source, receiver, qualified, module);
        NativeId id = native_static_method(type, name);
        if (id != NATIVE_COUNT) return signature(program, id, true);
    }
    uint32_t callable = ref ? ref->callable : NO_INDEX;
    bool native = ref && ref->native;
    if (callable == NO_INDEX && name.length) {
        const Symbol *type = call_factory_type(program, source, module, word);
        if (type) {
            const RecordFactory *factory = record_factory(type->record, name);
            if (!factory || (type->module != module && (!type->exported || !factory->exported))) {
                return (Signature){.result = TYPE_INFER};
            }
            callable = factory->function;
        }
        const Import *import = module && dotted ?
            module_import(module, slice(source, word_at(source, word.start - 1))) : NULL;
        if (!type && !import && dotted) return (Signature){.result = TYPE_INFER};
        const Module *owner = import ? import->module : module;
        const Symbol *symbol = owner ? module_symbol(owner, name) : NULL;
        if (callable == NO_INDEX && symbol && (!import || symbol->exported)) {
            callable = symbol->function;
        }
        if (callable == NO_INDEX && import && import->library) {
            callable = native_library_function(import->library, name);
            native = callable != NATIVE_COUNT;
            if (!native) {
                callable = NO_INDEX;
            }
        } else if (!dotted) {
            for (size_t i = 0; callable == NO_INDEX && native_builtin_at(i) != NATIVE_COUNT; ++i) {
                NativeId id = native_builtin_at(i);
                if (text_equal(natives[id].name, name)) {
                    callable = id;
                    native = true;
                }
            }
        }
    }
    return reference_signature(signature(program, callable, native), ref);
}

static bool qualified_name_byte(unsigned char byte)
{
    return identifier_byte(byte) || byte == '.';
}

static const Import *charset_import(const Source *source, const Module *module, Span callee)
{
    if (!module) return NULL;
    const NativeLibrary *font = native_library(text_from_cstr("font"));
    if (callee.start && source->data[callee.start - 1] == '.') {
        Text alias = slice(source, word_at(source, callee.start - 1));
        const Import *import = module_import(module, alias);
        if (import && import->library == font) return import;
    }
    for (const Import *import = module->imports; import; import = import->next) {
        if (import->library == font) return import;
    }
    return NULL;
}

static void complete_argument_constants(Completion *list, const NativeConstantGroup *group, Text alias,
                                        Span prefix, Span edit)
{
    Span saved_prefix = list->prefix;
    list->prefix = prefix;
    list->edit_start = edit.start;
    list->edit_end = edit.end;
    list->fold_prefix = true;
    for (size_t i = 0; i < group->count; ++i) {
        const NativeConstant *member = group->members + i;
        WireOutput label = {0};
        wire_append(&label, alias);
        wire_raw(&label, ".");
        wire_append(&label, group->name);
        wire_raw(&label, ".");
        wire_append(&label, member->name);
        if (label.failed) list->out->failed = true;
        else {
            Text qualified = string_text(label.builder.string);
            Text detail = member->description ? text_from_cstr(member->description) : (Text){0};
            complete_item(list, member->name, qualified, qualified, 21, detail, member, (Text){0});
        }
        string_builder_destroy(&label.builder);
    }
    list->prefix = saved_prefix;
    list->edit_start = 0;
    list->edit_end = 0;
    list->fold_prefix = false;
}

static bool literal_base(const Source *source, CallContext call, Signature sig, unsigned index,
                         Arena *arena, Text *root)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.open.span.end};
    unsigned positional = 0;
    size_t depth = 0;
    bool argument_start = true;
    for (;;) {
        Token token = lexer_next(&lexer);
        if (token.kind == TOK_ERROR || token.kind == TOK_EOF || (!depth && token.kind == TOK_RPAREN)) return true;
        if (argument_start) {
            Lexer peek = lexer;
            Token next = lexer_next(&peek);
            bool named = token.kind == TOK_NAME && next.kind == TOK_ASSIGN;
            bool match = named ? text_equal(token_text(source, token), sig.parameters[index].name) : positional++ == index;
            if (named) {
                lexer = peek;
                token = lexer_next(&lexer);
            }
            if (match) {
                peek = lexer;
                next = lexer_next(&peek);
                return token.kind == TOK_STRING && (next.kind == TOK_COMMA || next.kind == TOK_RPAREN || next.kind == TOK_EOF) &&
                       string_decode(source, token, arena, &diag, root);
            }
        }
        if (token.kind == TOK_LPAREN || token.kind == TOK_LBRACKET || token.kind == TOK_LBRACE ||
            token.kind == TOK_STRING_START) ++depth;
        if (depth && (token.kind == TOK_RPAREN || token.kind == TOK_RBRACKET ||
                      token.kind == TOK_RBRACE || token.kind == TOK_STRING_END)) --depth;
        argument_start = !depth && token.kind == TOK_COMMA;
    }
}

static bool component_argument(NativeId operation, size_t parameter)
{
    return ((operation == NATIVE_UI_GET_PROPERTY || operation == NATIVE_UI_SET_PROPERTY ||
             operation == NATIVE_UI_COMPONENT_SIGNAL) && parameter == 1) ||
           (operation == NATIVE_UI_ENUM_VALUE && (parameter == 1 || parameter == 2));
}

static BlueprintOrigin component_origin(const Program *program, const Source *source, CallContext call, Signature sig)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.open.span.end};
    size_t depth = 0, positional = 0, start = 0, end = 0;
    bool argument_start = true, selected = false;
    for (;;) {
        Token token = lexer_next(&lexer);
        if (token.kind == TOK_ERROR || token.kind == TOK_EOF || (!depth && token.kind == TOK_RPAREN)) {
            if (selected) end = token.span.start;
            break;
        }
        if (!depth && token.kind == TOK_COMMA) {
            if (selected) {
                end = token.span.start;
                break;
            }
            argument_start = true;
            continue;
        }
        if (argument_start) {
            Lexer peek = lexer;
            Token next = lexer_next(&peek);
            bool named = token.kind == TOK_NAME && next.kind == TOK_ASSIGN;
            selected = named ? text_equal(token_text(source, token), sig.parameters[0].name) : positional++ == 0;
            if (named) {
                lexer = peek;
                token = lexer_next(&lexer);
            }
            if (selected) start = token.span.start;
            argument_start = false;
        }
        if (token.kind == TOK_LPAREN || token.kind == TOK_LBRACKET || token.kind == TOK_LBRACE ||
            token.kind == TOK_STRING_START) ++depth;
        else if (depth && (token.kind == TOK_RPAREN || token.kind == TOK_RBRACKET ||
                          token.kind == TOK_RBRACE || token.kind == TOK_STRING_END)) --depth;
    }
    if (!start || end <= start) return (BlueprintOrigin){0};
    const SemanticReference *best = NULL;
    for (size_t i = 0; i < program->references.count; ++i) {
        const SemanticReference *ref = &program->references.data[i];
        if (same_file(ref->source, source) && ref->span.start >= start && ref->span.end <= end &&
            ref->blueprint.asset && ref->type == TYPE_UI_NODE && (!best || ref->span.end >= best->span.end))
            best = ref;
    }
    if (best) return best->blueprint;
    while (end > start && isspace((unsigned char)source->data[end - 1])) --end;
    Span word = word_at(source, end);
    bool qualified = word.start && source->data[word.start - 1] == '.';
    const SemanticReference *ref = receiver_reference(program, source, word, qualified);
    if (ref && ref->type == TYPE_UI_NODE) return ref->blueprint;
    const Module *module = find_module(program, source->path);
    const Symbol *symbol = !qualified && module ? module_symbol(module, slice(source, word)) : NULL;
    return symbol && symbol->type == TYPE_UI_NODE && symbol->blueprint ? symbol->blueprint->origin : (BlueprintOrigin){0};
}

static Value component_records(Heap *heap, Value contract, const Source *source, CallContext call, Signature sig,
                               NativeId operation, size_t parameter)
{
    if (operation == NATIVE_UI_COMPONENT_SIGNAL) return ui_contract_field(heap, contract, "signals");
    if (operation != NATIVE_UI_ENUM_VALUE) return ui_contract_field(heap, contract, "properties");
    Value enums = ui_contract_field(heap, contract, "enums");
    if (parameter == 1) return enums;
    Arena arena = {0};
    Text name = {0};
    Value values = {.kind = VALUE_NIL};
    if (literal_base(source, call, sig, 1, &arena, &name)) {
        Value schema = ui_contract_find_name(heap, enums, name);
        values = ui_contract_field(heap, schema, "values");
    }
    arena_destroy(&arena);
    return values;
}

static void component_type_label(WireOutput *label, Heap *heap, Value contract, Value property)
{
    Value type = ui_contract_field(heap, property, "type");
    UiContractType kind = ui_contract_type(heap, property);
    if (kind == UI_CONTRACT_ENUM || kind == UI_CONTRACT_DICT) {
        Value schemas = ui_contract_field(heap, contract, kind == UI_CONTRACT_ENUM ? "enums" : "dictionaries");
        Value schema = ui_contract_find_id(heap, schemas, value_string_text(ui_contract_field(heap, property, "definition")));
        type = ui_contract_field(heap, schema, "name");
    }
    wire_append(label, value_string_text(type));
    if (ui_contract_array(heap, property)) wire_raw(label, "[]");
}

static void component_detail(WireOutput *label, Heap *heap, Value contract, Value record,
                             NativeId operation, size_t parameter)
{
    if (operation == NATIVE_UI_COMPONENT_SIGNAL) {
        wire_raw(label, "signal ");
        wire_append(label, value_string_text(ui_contract_field(heap, record, "name")));
        wire_raw(label, "(");
        Value parameters = ui_contract_field(heap, record, "parameters");
        size_t count = 0;
        if (parameters.kind == VALUE_ARRAY) heap_count(heap, parameters, &count);
        for (size_t i = 0; i < count; ++i) {
            Value property;
            heap_array_get(heap, parameters, i, &property);
            if (i) wire_raw(label, ", ");
            wire_append(label, value_string_text(ui_contract_field(heap, property, "name")));
            wire_raw(label, " : ");
            component_type_label(label, heap, contract, property);
        }
        wire_raw(label, ")");
    } else if (operation == NATIVE_UI_ENUM_VALUE) {
        wire_raw(label, parameter == 1 ? "component enum" : "enum member");
    } else {
        wire_raw(label, "property : ");
        component_type_label(label, heap, contract, record);
    }
    Value description = ui_contract_field(heap, record, "description");
    if (value_type(description) == TYPE_STRING && value_string_text(description).length) {
        wire_raw(label, "\n");
        wire_append(label, value_string_text(description));
    }
}

static bool complete_component_argument(Completion *list, const Program *program, CallContext call, Signature sig,
                                        NativeId operation, size_t parameter, size_t quote, size_t offset, size_t end)
{
    if (!component_argument(operation, parameter)) return false;
    BlueprintOrigin origin = component_origin(program, list->source, call, sig);
    Heap heap = {0};
    Value contract;
    if (blueprint_contract_decode(origin, &heap, &contract)) {
        heap_destroy(&heap);
        return true;
    }
    Value records = component_records(&heap, contract, list->source, call, sig, operation, parameter);
    size_t count = 0;
    if (records.kind == VALUE_ARRAY) heap_count(&heap, records, &count);
    list->prefix = (Span){quote, offset};
    list->edit_end = end;
    for (size_t i = 0; i < count; ++i) {
        Value record;
        heap_array_get(&heap, records, i, &record);
        Text name = value_string_text(ui_contract_field(&heap, record, "name"));
        WireOutput detail = {0};
        component_detail(&detail, &heap, contract, record, operation, parameter);
        if (!detail.failed) complete_item(list, name, name, name, operation == NATIVE_UI_COMPONENT_SIGNAL ? 3 : 6,
                                         string_text(detail.builder.string), NULL, (Text){0});
        string_builder_destroy(&detail.builder);
    }
    heap_destroy(&heap);
    return true;
}

static bool component_member_hover(WireOutput *out, const SemanticReference *ref)
{
    if (!ref || (!ref->receiver_blueprint.property_namespace && !ref->receiver_blueprint.enum_namespace)) return false;
    BlueprintOrigin origin = ref->receiver_blueprint;
    NativeId operation = origin.enum_namespace ? NATIVE_UI_ENUM_VALUE : NATIVE_UI_GET_PROPERTY;
    size_t parameter = origin.enum_name.data ? 2 : 1;
    Heap heap = {0};
    Value contract;
    bool found = false;
    if (!blueprint_contract_decode(origin, &heap, &contract)) {
        Value record = ui_contract_find_name(&heap, component_member_records(&heap, contract, origin), ref->name);
        if (record.kind == VALUE_DICT) {
            WireOutput label = {0};
            if (origin.enum_name.data) {
                wire_append(&label, origin.enum_name);
                wire_raw(&label, ".");
            }
            wire_append(&label, ref->name);
            wire_raw(&label, "\n");
            component_detail(&label, &heap, contract, record, operation, parameter);
            if (!label.failed) {
                wire_raw(out, "{\"contents\":{\"kind\":\"plaintext\",\"value\":");
                wire_string(out, string_text(label.builder.string));
                wire_raw(out, "},\"range\":");
                editor_range(out, ref->source, ref->span);
                wire_raw(out, "}");
                found = true;
            }
            string_builder_destroy(&label.builder);
        }
    }
    heap_destroy(&heap);
    return found;
}

static bool component_hover(WireOutput *out, const Program *program, const Source *source, size_t offset)
{
    CallContext call = enclosing_call(source, offset);
    if (call.open.kind != TOK_LPAREN) return false;
    const Module *module = find_module(program, source->path);
    Signature sig = call_signature(program, source, module, call_word(source, call));
    if (!sig.native || !sig.count || sig.count == NO_INDEX) return false;
    NativeId operation = (NativeId)(sig.native - natives);
    size_t parameter = active_parameter(source, call, sig, offset);
    if (!component_argument(operation, parameter)) return false;
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token token = lexer_next(&lexer);
    if (token.kind == TOK_NAME) {
        Token assignment = lexer_next(&lexer);
        if (assignment.kind == TOK_ASSIGN) token = lexer_next(&lexer);
    }
    if (token.kind != TOK_STRING || offset < token.span.start || offset > token.span.end) return false;
    Arena arena = {0};
    Text name;
    if (!string_decode(source, token, &arena, &diag, &name)) {
        arena_destroy(&arena);
        return false;
    }
    Heap heap = {0};
    Value contract;
    bool found = false;
    if (!blueprint_contract_decode(component_origin(program, source, call, sig), &heap, &contract)) {
        Value records = component_records(&heap, contract, source, call, sig, operation, parameter);
        Value record = ui_contract_find_name(&heap, records, name);
        if (record.kind == VALUE_DICT) {
            WireOutput label = {0};
            wire_append(&label, name);
            wire_raw(&label, "\n");
            component_detail(&label, &heap, contract, record, operation, parameter);
            if (!label.failed) {
                wire_raw(out, "{\"contents\":{\"kind\":\"plaintext\",\"value\":");
                wire_string(out, string_text(label.builder.string));
                wire_raw(out, "},\"range\":");
                editor_range(out, source, token.span);
                wire_raw(out, "}");
                found = true;
            }
            string_builder_destroy(&label.builder);
        }
    }
    heap_destroy(&heap);
    arena_destroy(&arena);
    return found;
}

static void complete_unterminated_asset_root(Completion *list, LanguageServer *server, const NativeAssetPath *path,
                                             size_t start, size_t offset)
{
    const Source *source = list->source;
    if (offset < source->length && source->data[offset] != '\r' && source->data[offset] != '\n') return;
    const char end[] = "\")";
    size_t added = sizeof end - 1;
    if (source->length > SIZE_MAX - added) return;
    char *text = malloc(source->length + added);
    if (!text) return;
    memcpy(text, source->data, offset);
    memcpy(text + offset, end, added);
    memcpy(text + offset + added, source->data + offset, source->length - offset);
    Source repaired = {.path = source->path, .data = text, .length = source->length + added};
    Program alternative = {.recover_syntax = true};
    Diagnostic diag = {0};
    lsp_compile_override(server, &repaired, &alternative, &diag);
    const SemanticReference *reference = symbol_at(&alternative, source, start + 1);
    if (reference && reference->asset_path == path && reference->span.start == start) {
        complete_asset_path(list, &alternative, path, reference->asset_root, start + 1, offset);
    }
    program_destroy(&alternative);
    free(text);
}

static bool complete_call_argument(Completion *list, LanguageServer *server, const Program *program,
                                   const Module *module, size_t offset)
{
    const Source *source = list->source;
    CallContext call = enclosing_call(source, offset);
    if (call.open.kind != TOK_LPAREN) return false;
    Span callee = call_word(source, call);
    Signature sig = call_signature(program, source, module, callee);
    if (!sig.native || !sig.count || sig.count == NO_INDEX) return false;
    size_t parameter = active_parameter(source, call, sig, offset);
    NativeId callable = (NativeId)(sig.native - natives);
    const NativeAssetPath *path = native_asset_path(callable, parameter);

    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token first = lexer_next(&lexer);
    size_t start = call.argument_start;
    if (first.kind == TOK_NAME) {
        Token assignment = lexer_next(&lexer);
        if (assignment.kind == TOK_ASSIGN && assignment.span.end <= offset) {
            start = assignment.span.end;
            first = lexer_next(&lexer);
        }
    }
    if (path && (path->flags & ASSET_PATH_ARRAY)) {
        if (first.kind != TOK_LBRACKET || first.span.start != call.array.span.start || !call.item_start) return false;
        start = call.item_start;
        lexer = (Lexer){.source = source, .diag = &diag, .cursor = start};
        first = lexer_next(&lexer);
    }
    while (start < offset && isspace((unsigned char)source->data[start])) ++start;
    bool quoted = first.span.start == start && start < offset && source->data[start] == '"' &&
        (((first.kind == TOK_STRING || first.kind == TOK_STRING_START) && offset < first.span.end) || first.kind == TOK_ERROR);
    size_t quote = start + 1;
    if (quoted && (offset - quote >= 4096 ||
        memchr(source->data + quote, '\n', offset - quote))) return false;

    const NativeConstantGroup *constants = argument_constants(sig, parameter);
    if (constants) {
        const Import *import = charset_import(source, module, callee);
        if (!import) return false;
        size_t end = offset;
        if (quoted) {
            if (first.kind == TOK_STRING) end = first.span.end;
        } else {
            for (size_t i = start; i < offset; ++i) {
                if (!qualified_name_byte((unsigned char)source->data[i])) return false;
            }
            while (end < source->length && qualified_name_byte((unsigned char)source->data[end])) ++end;
        }
        complete_argument_constants(list, constants, import->alias,
                                    (Span){quoted ? quote : start, offset}, (Span){start, end});
        return quoted;
    }
    if (!quoted) return false;
    if (complete_component_argument(list, program, call, sig, callable, parameter, quote, offset,
                                    first.kind == TOK_STRING ? first.span.end - 1 : offset)) return true;
    if (path) {
        if (path->base == ASSET_PATH_VIRTUAL) return true;
        Arena arena = {0};
        Text root = {0};
        const SemanticReference *reference = path->root_argument ? symbol_at(program, source, quote) : NULL;
        if (reference && reference->asset_path == path && reference->span.start == start) {
            complete_asset_path(list, program, path, reference->asset_root, quote, offset);
        } else if (!path->root_argument || literal_base(source, call, sig, path->root_argument - 1, &arena, &root)) {
            complete_asset_path(list, program, path, root, quote, offset);
        } else if (first.kind == TOK_ERROR) {
            complete_unterminated_asset_root(list, server, path, start, offset);
        }
        arena_destroy(&arena);
        return true;
    }
    if (sig.enum_conversion && parameter == 0) {
        const NativeEnum *native = native_enum(sig.enum_conversion);
        size_t count = native ? native->count : 0;
        const EnumMember *members = native ? NULL : types_enum_members(&program->types, sig.enum_conversion, &count);
        list->prefix = (Span){quote, offset};
        list->edit_end = first.kind == TOK_STRING ? first.span.end - 1 : offset;
        for (size_t i = 0; i < count; ++i) {
            Text name = native ? native->names[i] : members[i].name;
            if (name.length) {
                complete(list, name, 20, "enum member");
            }
        }
        return true;
    }
    Text option = native_input_option(callable, parameter, 0);
    if (!option.data) {
        return false;
    }
    list->prefix = (Span){quote, offset};
    list->edit_end = first.kind == TOK_STRING ? first.span.end - 1 : offset;
    list->fold_prefix = true;
    for (size_t i = 0; option.data; option = native_input_option(callable, parameter, ++i)) {
        if (option.length && strcspn(option.data, "\"\\{}") == option.length) {
            complete(list, option, 12, "input control");
        }
    }
    return true;
}

static void write_signature(WireOutput *out, const Program *program, Text name, Signature sig)
{
    WireOutput label = {0};
    signature_label(&label, program, name, sig);
    wire_raw(out, "{\"label\":");
    if (label.failed) {
        out->failed = true;
    } else {
        wire_string(out, string_text(label.builder.string));
    }
    string_builder_destroy(&label.builder);
    wire_raw(out, ",\"parameters\":[");
    if (sig.count != NO_INDEX) {
        for (uint32_t i = 0; i < sig.count; ++i) {
            if (i) {
                wire_raw(out, ",");
            }
            wire_raw(out, "{\"label\":");
            wire_string(out, sig.parameters[i].name);
            if (argument_constants(sig, i)) {
                wire_raw(out, ",\"documentation\":");
                wire_cstr(out, charset_parameter_doc);
            }
            wire_raw(out, "}");
        }
    }
    wire_raw(out, "]}");
}

static void signature_help(const Program *program, const Source *source, size_t offset, WireOutput *out)
{
    CallContext call = enclosing_call(source, offset);
    if (call.open.kind != TOK_LPAREN) {
        wire_raw(out, "null");
        return;
    }
    Span word = call_word(source, call);
    Signature sig = call_signature(program, source, find_module(program, source->path), word);
    if (sig.result == TYPE_INFER) {
        wire_raw(out, "null");
        return;
    }
    Text name = slice(source, word);
    wire_raw(out, "{\"signatures\":[");
    write_signature(out, program, name, sig);
    if (sig.native == &natives[NATIVE_ADD]) {
        const Native *dictionary = &native_dict_add;
        Signature alternate = {dictionary->parameters, dictionary->parameter_count, dictionary->minimum_arguments,
                               dictionary->result, dictionary, TYPE_INFER};
        wire_raw(out, ",");
        write_signature(out, program, name, alternate);
    } else if (sig.native == &natives[NATIVE_CONVERT]) {
        Signature alternate = sig;
        alternate.enum_conversion = sig.enum_conversion ? TYPE_INFER : TYPE_ENUM;
        wire_raw(out, ",");
        write_signature(out, program, name, alternate);
    }
    wire_raw(out, "],\"activeSignature\":0");
    if (sig.count && sig.count != NO_INDEX) {
        wire_raw(out, ",\"activeParameter\":");
        wire_int(out, (int64_t)active_parameter(source, call, sig, offset));
    }
    wire_raw(out, "}");
}

typedef struct {
    char **data;
    size_t count;
    size_t capacity;
} PathSet;

typedef struct {
    char *path;
    Span span;
    SourcePosition start;
    SourcePosition end;
} Edit;

typedef struct {
    Edit *data;
    size_t count;
    size_t capacity;
    bool conflict;
} Edits;

enum { WORKSPACE_SOURCE_LIMIT = 4096, WORKSPACE_DIRECTORY_LIMIT = 4096 };

static void path_set_destroy(PathSet *paths)
{
    for (size_t i = 0; i < paths->count; ++i) {
        free(paths->data[i]);
    }
    free(paths->data);
}

static bool contains_path(const PathSet *set, const char *path)
{
    for (size_t i = 0; i < set->count; ++i) {
        if (strcmp(set->data[i], path) == 0) {
            return true;
        }
    }
    return false;
}

static char *copy_path(const char *path)
{
    size_t size = strlen(path) + 1;
    char *copy = malloc(size);
    if (copy) {
        memcpy(copy, path, size);
    }
    return copy;
}

static bool add_path(PathSet *set, const char *path, size_t limit)
{
    if (contains_path(set, path)) {
        return true;
    }
    if (set->count == limit) {
        return false;
    }
    char *copy = copy_path(path);
    if (!copy || !VECTOR_PUSH(set, copy)) {
        free(copy);
        return false;
    }
    return true;
}

static bool list_sources(const char *root, const char *directory, PathSet *files, PathSet *directories,
                         unsigned depth)
{
    if (depth > 64 || !add_path(directories, directory, WORKSPACE_DIRECTORY_LIMIT)) {
        return false;
    }
    FileNames names = {0};
    if (file_list(directory, &names)) {
        return false;
    }
    bool ok = true;
    for (size_t i = 0; ok && i < names.count; ++i) {
        const char *name = names.data[i];
        if (name[0] == '.' || strcmp(name, "build") == 0 || strncmp(name, "build-", 6) == 0) {
            continue;
        }
        Text part = text_from_cstr(name);
        char *path = path_combine(directory, part);
        if (!path) {
            ok = false;
            break;
        }
        FileInfo info;
        if (file_info(path, &info) == 0 && (info.kind == FILE_DIRECTORY ||
                                            (info.kind == FILE_REGULAR && language_file(part)))) {
            bool folder = info.kind == FILE_DIRECTORY;
            char *canonical = path_real(path, folder);
            if (canonical && path_contains(root, canonical)) {
                if (folder) {
                    ok = contains_path(directories, canonical) ||
                         list_sources(root, canonical, files, directories, depth + 1);
                } else {
                    ok = add_path(files, canonical, WORKSPACE_SOURCE_LIMIT);
                }
            }
            free(canonical);
        }
        free(path);
    }
    file_names_destroy(&names);
    return ok;
}

static bool same_target(const SemanticReference *ref, const SemanticReference *selected)
{
    return same_file(ref->target, selected->target) && same_span(ref->target_span, selected->target_span) &&
           ref->kind != SEMANTIC_IMPORT_PATH;
}

static bool record_rename_conflicts(const Program *program, const SemanticReference *selected, Text rename)
{
    for (const Module *module = program->modules; module; module = module->next) {
        for (const Symbol *symbol = module->symbols; symbol; symbol = symbol->next) {
            const RecordDefinition *record = symbol->record;
            if (!record || !record->default_functions) continue;
            bool has_name = false, has_target = false;
            for (size_t i = 0; i < record->shape->count; ++i) {
                const Function *origin = program->functions.data[record->default_functions[i]];
                has_name |= text_equal(origin->name, rename);
                has_target |= same_file(&origin->module->source, selected->target) &&
                              same_span(origin->default_syntax->span, selected->target_span);
            }
            if (has_name && has_target) return true;
        }
    }
    return false;
}

static bool add_edit(Edits *edits, const SemanticReference *ref)
{
    for (size_t i = 0; i < edits->count; ++i) {
        const Edit *previous = &edits->data[i];
        if (same_span(previous->span, ref->span) && strcmp(previous->path, ref->source->path) == 0) {
            return true;
        }
    }
    Edit edit = {.path = copy_path(ref->source->path), .span = ref->span,
                 .start = source_position(ref->source, ref->span.start),
                 .end = source_position(ref->source, ref->span.end)};
    if (!edit.path || !VECTOR_PUSH(edits, edit)) {
        free(edit.path);
        return false;
    }
    return true;
}

static bool collect_edits(const Program *program, const SemanticReference *selected,
                          bool include_declaration, Text rename, Edits *edits)
{
    if (rename.length && selected->record_field && record_rename_conflicts(program, selected, rename)) {
        edits->conflict = true;
        return true;
    }
    for (size_t i = 0; i < program->references.count; ++i) {
        const SemanticReference *ref = &program->references.data[i];
        if (!same_target(ref, selected) || (!include_declaration && ref->declaration)) {
            continue;
        }
        if (!add_edit(edits, ref)) {
            return false;
        }
        if (!rename.length || selected->record_field) {
            continue;
        }
        for (size_t j = 0; j < program->references.count; ++j) {
            const SemanticReference *other = &program->references.data[j];
            if (other->declaration && other->factory_owner == ref->factory_owner &&
                text_equal(other->name, rename) && !same_target(other, selected) &&
                same_file(other->source, ref->source)) {
                edits->conflict = true;
                return true;
            }
        }
    }
    return true;
}

static int compare_edits(const void *left, const void *right)
{
    const Edit *a = left, *b = right;
    int path = strcmp(a->path, b->path);
    return path ? path : (a->span.start > b->span.start) - (a->span.start < b->span.start);
}

static void edit_position(WireOutput *out, SourcePosition position)
{
    wire_raw(out, "{\"line\":");
    wire_int(out, (int64_t)(position.line - 1));
    wire_raw(out, ",\"character\":");
    wire_int(out, (int64_t)(position.utf16_column - 1));
    wire_raw(out, "}");
}

static void edit_range(WireOutput *out, const Edit *edit)
{
    wire_raw(out, "{\"start\":");
    edit_position(out, edit->start);
    wire_raw(out, ",\"end\":");
    edit_position(out, edit->end);
    wire_raw(out, "}");
}

static void write_edits(WireOutput *out, Edits *edits, Text rename)
{
    if (edits->count) {
        qsort(edits->data, edits->count, sizeof *edits->data, compare_edits);
    }
    wire_raw(out, rename.length ? "{\"changes\":{" : "[");
    for (size_t i = 0; i < edits->count; ++i) {
        const Edit *edit = &edits->data[i];
        if (rename.length) {
            if (!i || strcmp(edit->path, edits->data[i - 1].path) != 0) {
                if (i) {
                    wire_raw(out, "],");
                }
                editor_write_uri(out, edit->path);
                wire_raw(out, ":[");
            } else {
                wire_raw(out, ",");
            }
            wire_raw(out, "{\"range\":");
            edit_range(out, edit);
            wire_raw(out, ",\"newText\":");
            wire_string(out, rename);
        } else {
            wire_raw(out, i ? ",{\"uri\":" : "{\"uri\":");
            editor_write_uri(out, edit->path);
            wire_raw(out, ",\"range\":");
            edit_range(out, edit);
        }
        wire_raw(out, "}");
    }
    if (rename.length) {
        wire_raw(out, edits->count ? "]}}" : "}}");
    } else {
        wire_raw(out, "]");
    }
}

static bool editable(const SemanticReference *ref)
{
    return ref && ref->target && !ref->native && ref->kind != SEMANTIC_IMPORT_PATH &&
           ref->target_span.start < ref->target_span.end;
}

static void references(LanguageServer *server, const Program *program, const SemanticReference *ref,
                       bool include_declaration, Text rename, WireOutput *out, const char **error)
{
    if (!editable(ref)) {
        if (rename.length) {
            *error = "select a declared Blit identifier to rename";
        } else {
            wire_raw(out, "[]");
        }
        return;
    }
    if (rename.length && text_equal(ref->name, rename)) {
        wire_raw(out, "{\"changes\":{}}");
        return;
    }
    PathSet files = {0}, directories = {0};
    Edits edits = {0};
    const char *root = program->root;
    bool ok = collect_edits(program, ref, include_declaration, rename, &edits);
    if (ok && !edits.conflict && root && (ref->exported || ref->record_field || ref->kind == SEMANTIC_VALUE ||
                                          !same_file(ref->source, ref->target))) {
        ok = list_sources(root, root, &files, &directories, 0);
        for (size_t i = 0; ok && i < server->count; ++i) {
            const char *file = server->data[i].path;
            if (path_contains(root, file) && language_file(text_from_cstr(file))) {
                ok = add_path(&files, file, WORKSPACE_SOURCE_LIMIT);
            }
        }
        for (size_t i = 0; ok && !edits.conflict && i < files.count; ++i) {
            if (find_module(program, files.data[i])) {
                continue;
            }
            Program extra = {0};
            Diagnostic diag = {0};
            bool compiled = lsp_compile(server, files.data[i], true, &extra, &diag);
            if (rename.length && !compiled && find_module(&extra, ref->target->path)) {
                *error = "resolve errors in source files that use this declaration before renaming it";
            } else {
                ok = collect_edits(&extra, ref, include_declaration, rename, &edits);
            }
            program_destroy(&extra);
            if (*error) {
                break;
            }
        }
    }
    if (!*error) {
        if (!ok) {
            *error = "workspace reference search exceeded its limits or could not read a directory";
        } else if (edits.conflict) {
            *error = "new name conflicts with a declaration in an affected source file";
        } else {
            write_edits(out, &edits, rename);
        }
    }
    for (size_t i = 0; i < edits.count; ++i) {
        free(edits.data[i].path);
    }
    free(edits.data);
    path_set_destroy(&files);
    path_set_destroy(&directories);
}

static void repair_completion(LanguageServer *server, const Source *source, size_t offset, Program *program)
{
    size_t start = offset, end = offset;
    while (start && source->data[start - 1] != '\n') {
        --start;
    }
    while (end < source->length && source->data[end] != '\r' && source->data[end] != '\n') {
        ++end;
    }
    if (end == start) {
        return;
    }
    char *copy = malloc(source->length);
    if (!copy) {
        return;
    }
    memcpy(copy, source->data, source->length);
    memset(copy + start, ' ', end - start);
    Source repaired = {.path = source->path, .data = copy, .length = source->length};
    Program alternative = {.discover_members = program->discover_members};
    Diagnostic diag = {0};
    if (lsp_compile_override(server, &repaired, &alternative, &diag) &&
        alternative.references.count >= program->references.count) {
        program_destroy(program);
        *program = alternative;
    } else {
        program_destroy(&alternative);
    }
    free(copy);
}

static bool repair_member(LanguageServer *server, const Source *source, size_t offset, Program *program)
{
    Span prefix = word_at(source, offset);
    if (!prefix.start || source->data[prefix.start - 1] != '.') {
        return false;
    }
    if (member_receiver(program, source, prefix.start)) {
        return true;
    }
    const SemanticReference *receiver = symbol_at(program, source, prefix.start - 1);
    if (receiver && receiver->span.end == prefix.start - 1 &&
        (receiver->kind == SEMANTIC_MODULE || receiver->kind == SEMANTIC_IMPORT_PATH)) {
        return true;
    }
    bool missing_name = prefix.start == prefix.end;
    bool dictionary_key = followed_by_declaration(source, prefix.end);
    if (dictionary_key && !missing_name) {
        return false;
    }
    // A standalone member can be repaired as a call. A dictionary key only needs its name.
    Text suffix = text_from_cstr(dictionary_key ? "_" : missing_name ? "_()" : "()");
    if (source->length > SIZE_MAX - suffix.length) {
        return false;
    }
    char *copy = malloc(source->length + suffix.length);
    if (!copy) {
        return false;
    }
    memcpy(copy, source->data, offset);
    memcpy(copy + offset, suffix.data, suffix.length);
    memcpy(copy + offset + suffix.length, source->data + offset, source->length - offset);
    Source repaired = {.path = source->path, .data = copy, .length = source->length + suffix.length};
    Program alternative = {.recover_syntax = true, .discover_members = program->discover_members};
    Diagnostic diag = {0};
    lsp_compile_override(server, &repaired, &alternative, &diag);
    receiver = symbol_at(&alternative, source, prefix.start - 1);
    bool found = member_receiver(&alternative, source, prefix.start) != NULL ||
                 (receiver && receiver->kind == SEMANTIC_TYPE);
    if (found) {
        program_destroy(program);
        *program = alternative;
    } else {
        program_destroy(&alternative);
    }
    free(copy);
    return found;
}

static void format_document(const Source *source, Heap *heap, Value params, WireOutput *out,
                            const char **error)
{
    Value options = wire_get(heap, params, "options");
    Value spaces = wire_get(heap, options, "insertSpaces");
    int64_t width;
    if (spaces.kind != VALUE_BOOL || !value_as_integer(wire_get(heap, options, "tabSize"), &width) ||
        width < 1 || width > 16) {
        *error = "formatting requires insertSpaces and a tabSize between 1 and 16";
        return;
    }
    Value formatted;
    Diagnostic diag = {0};
    FormatOptions format = {.indent_width = (unsigned)width, .tabs = !spaces.as.boolean};
    if (!format_source(source, format, &diag, &formatted)) {
        *error = "resolve syntax errors before formatting this document";
        return;
    }
    Text output = value_string_text(formatted);
    if (text_equal(output, (Text){source->data, source->length})) {
        wire_raw(out, "[]");
    } else {
        wire_raw(out, "[{\"range\":");
        editor_range(out, source, (Span){0, source->length});
        wire_raw(out, ",\"newText\":");
        wire_string(out, output);
        wire_raw(out, "}]");
    }
    value_release(formatted);
}

bool lsp_feature(LanguageServer *server, const EditorDocument *doc, Text method,
                 Heap *heap, Value params, WireOutput *out, const char **error)
{
    bool is_format = equals(method, "textDocument/formatting");
    bool is_completion = equals(method, "textDocument/completion");
    bool is_signature = equals(method, "textDocument/signatureHelp");
    bool is_hover = equals(method, "textDocument/hover");
    bool is_definition = equals(method, "textDocument/definition");
    bool is_references = equals(method, "textDocument/references");
    bool is_prepare = equals(method, "textDocument/prepareRename");
    bool is_rename = equals(method, "textDocument/rename");
    if (!is_format && !is_completion && !is_signature && !is_hover && !is_definition &&
        !is_references && !is_prepare && !is_rename) {
        return false;
    }
    if (!doc) {
        *error = "text document must be open in the language server";
        return true;
    }
    Source source = lsp_source(doc);
    if (is_format) {
        format_document(&source, heap, params, out, error);
        return true;
    }
    size_t offset;
    if (!editor_offset(&source, wire_get(heap, params, "position"), heap, &offset)) {
        *error = "position must identify a UTF-16 boundary in this document";
        return true;
    }
    Program program = {.recover_syntax = is_completion || is_signature,
                       .discover_members = is_completion || is_signature || is_hover || is_definition};
    Diagnostic diag = {0};
    bool compiled = lsp_compile(server, doc->path, true, &program, &diag);
    const SemanticReference *ref = symbol_at(&program, &source, offset);
    if (is_completion) {
        if (!repair_member(server, &source, offset, &program) && !ref) {
            repair_completion(server, &source, offset, &program);
        }
        completion(server, &program, &source, offset, out);
    } else if (is_signature) {
        signature_help(&program, &source, offset, out);
    } else if (is_hover) {
        if (!component_member_hover(out, ref) && !component_hover(out, &program, &source, offset)) hover(out, &program, ref);
    } else if (is_definition) {
        Type builtin = builtin_reference_type(&program, ref);
        if (ref && ref->blueprint_line && blueprint_origin_known(ref->blueprint)) {
            if (server->blueprint_documents) {
                editor_blueprint_location(out, ref->blueprint.asset->file, ref->blueprint_line - 1,
                                          ref->blueprint_line > 1 && !ref->receiver_blueprint.named ? ref->name.length : 0);
            } else {
                Source asset = {.path = ref->blueprint.asset->file};
                editor_location(out, &asset, (Span){0});
            }
        } else if (ref && ref->target) {
            editor_location(out, ref->target, ref->target_span);
        } else if (ref && ref->asset_path) {
            char *path = lsp_asset_location(&program, ref);
            if (path) {
                Source asset = {.path = path};
                editor_location(out, &asset, (Span){0});
            } else {
                wire_raw(out, "null");
            }
            free(path);
        } else if (builtin > TYPE_INFER && builtin < TYPE_BUILTIN_COUNT) {
            builtin_location(server, out, builtin);
        } else {
            wire_raw(out, "null");
        }
    } else if (is_prepare) {
        if (editable(ref)) {
            editor_range(out, ref->source, ref->span);
        } else {
            wire_raw(out, "null");
        }
    } else if (is_rename) {
        Text name = wire_text(wire_get(heap, params, "newName"));
        if (!editor_identifier(name)) {
            *error = "new name must be a Blit identifier";
        } else if (!compiled) {
            *error = "resolve source errors before renaming an identifier";
        } else {
            references(server, &program, ref, true, name, out, error);
        }
    } else {
        Value context = wire_get(heap, params, "context");
        Value include = wire_get(heap, context, "includeDeclaration");
        references(server, &program, ref, include.kind == VALUE_BOOL && include.as.boolean, (Text){0}, out, error);
    }
    program_destroy(&program);
    return true;
}
