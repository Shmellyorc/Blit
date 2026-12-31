#include "language_server.h"
#include "asset_paths.h"
#include "file_system.h"
#include "formatter.h"
#include "paths.h"
#include "platform.h"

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
        if (offset < ref->span.start || offset > ref->span.end || !same_file(ref->source, source)) {
            continue;
        }
        if (!best || (offset < ref->span.end && offset == best->span.end) ||
            ref->span.end - ref->span.start < best->span.end - best->span.start) {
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
    Type enum_list_element;
    const Parameter *syntax;
    const Source *source;
} Signature;

static Signature signature(const Program *program, uint32_t callable, bool native)
{
    if (native && callable < NATIVE_COUNT) {
        const Native *fn = &natives[callable];
        return (Signature){.parameters = fn->parameters, .count = fn->parameter_count,
                           .required = fn->minimum_arguments, .result = fn->result, .native = fn};
    }
    if (!native && callable < program->functions.count) {
        const Function *fn = program->functions.data[callable];
        return (Signature){.parameters = fn->parameters, .count = fn->parameter_count,
                           .required = fn->parameter_count - fn->default_count, .result = fn->result,
                           .syntax = fn->declaration ? fn->declaration->as.function.parameters : NULL,
                           .source = &fn->module->source};
    }
    return (Signature){.result = TYPE_INFER};
}

static Signature reference_signature(Signature sig, const SemanticReference *ref)
{
    if (!ref) return sig;
    sig.enum_conversion = ref->enum_conversion;
    sig.enum_list_element = ref->enum_list_element;
    if (ref->awaited_play && sig.native == &natives[NATIVE_TWEEN_PLAY]) sig.result = TYPE_TWEEN_STATE;
    if (ref->receiver_method && sig.count) {
        ++sig.parameters;
        if (sig.syntax) sig.syntax = sig.syntax->next;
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
    if (ref->bound_method) ref = &program->references.data[ref->bound_method - 1];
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

static NativeId signature_native_id(Signature sig)
{
    return sig.native && sig.native != &native_dict_add ? (NativeId)(sig.native - natives) : NATIVE_COUNT;
}

static Signature coordinate_signature(Signature sig)
{
    const Native *form = native_coordinate_signature(signature_native_id(sig));
    if (!form) return (Signature){0};
    sig.parameters = form->parameters;
    sig.count = form->parameter_count;
    sig.required = form->minimum_arguments;
    return sig;
}

static void signature_label(WireOutput *label, const Program *program, Text name, Signature sig)
{
    wire_raw(label, "fn ");
    wire_append(label, name);
    wire_raw(label, "(");
    if (sig.count == NO_INDEX) {
        wire_raw(label, "values : any...");
    } else {
        const Parameter *syntax = sig.syntax;
        for (uint32_t i = 0; i < sig.count; ++i, syntax = syntax ? syntax->next : NULL) {
            if (i) {
                wire_raw(label, ", ");
            }
            const ParameterInfo *param = &sig.parameters[i];
            wire_append(label, param->name);
            wire_raw(label, " : ");
            const char *type = types_name(&program->types, param->type);
            if (native_draw_source_argument(signature_native_id(sig), i)) type = "image or canvas or animator";
            if (sig.native == &natives[NATIVE_CONVERT] && i == 1) type = "scalar type or string";
            if (sig.enum_conversion) {
                type = i == 0 ? "string or number" : sig.enum_conversion == TYPE_ENUM ? "enum type" :
                    types_name(&program->types, sig.enum_conversion);
            }
            wire_raw(label, type);
            if (param->element) {
                wire_raw(label, "[");
                wire_raw(label, type_name(param->element));
                wire_raw(label, "]");
            }
            if (param->alternate) {
                wire_raw(label, " or ");
                wire_raw(label, type_name(param->alternate));
            }
            if (i >= sig.required) {
                wire_raw(label, " = ");
                if (syntax && syntax->default_value) {
                    wire_append(label, slice(sig.source, syntax->default_value->span));
                } else {
                    wire_raw(label, "optional");
                }
            }
        }
    }
    wire_raw(label, ") -> ");
    if (sig.enum_list_element != TYPE_INFER) {
        wire_raw(label, "array[");
        wire_raw(label, types_name(&program->types, sig.enum_list_element));
        wire_raw(label, "]");
    } else {
        wire_raw(label, types_name(&program->types, sig.enum_conversion ? sig.enum_conversion : sig.result));
    }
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
    while (type < TYPE_BUILTIN_COUNT && (!types_known(NULL, type) || !equals(name, type_name(type)))) ++type;
    if (type == TYPE_BUILTIN_COUNT) return false;

    Program program = {0};
    wire_raw(markdown, "# ");
    wire_append(markdown, name);
    wire_raw(markdown, "\n\n");
    NativeId ctor = native_type_constructor(type);
    if (ctor != NATIVE_COUNT) {
        wire_raw(markdown, "## Constructor\n\n");
        Signature primary = signature(&program, ctor, true);
        reference_callable(markdown, &program, name, primary);
        Signature coordinate = coordinate_signature(primary);
        if (coordinate.count) reference_callable(markdown, &program, name, coordinate);
        wire_raw(markdown, "\n");
    }
    for (size_t i = 0;; ++i) {
        const NativeConstant *constant = native_static_constant_at(type, i);
        if (!constant) break;
        if (!i) wire_raw(markdown, "## Constants\n\n");
        wire_raw(markdown, "- `");
        wire_append(markdown, name);
        wire_raw(markdown, ".");
        wire_append(markdown, constant->name);
        wire_raw(markdown, " = ");
        wire_raw(markdown, constant->description);
        wire_raw(markdown, "`\n");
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
            wire_raw(markdown, member.read_only ? "` (read-only)\n" : "`\n");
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
    if (ref->receiver_type != TYPE_INFER && ref->type != TYPE_INFER &&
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
    wire_raw(out, constant->description);
    if (value_type(constant->value) != TYPE_STRING) return;
    Text order = value_string_text(constant->value);
    size_t glyphs = 0;
    for (size_t i = 0; i < order.length; ++i) {
        glyphs += ((unsigned char)order.data[i] & 0xc0) != 0x80;
    }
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
        Signature coordinate = coordinate_signature(sig);
        if (coordinate.count) {
            wire_raw(&label, "\n");
            signature_label(&label, program, ref->name, coordinate);
        }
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
    Span last_edit;
    SourcePosition start;
    SourcePosition end;
    CompletionNames names;
    bool any;
    bool fold_prefix;
    bool conversion_target;
    bool function_argument_placeholders;
} Completion;

static bool starts_with_folded(Text name, Text prefix)
{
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

static bool completion_prefix(const Completion *list, Text name)
{
    Text prefix = list->decoded_prefix.data ? list->decoded_prefix : slice(list->source, list->prefix);
    return list->fold_prefix ? starts_with_folded(name, prefix) : starts_with(name, prefix);
}

static void complete_item(Completion *list, Text name, Text label, Text insertion, int kind, Text detail,
                          const NativeConstant *constant, Text command, bool snippet)
{
    if (!label.length || (!completion_prefix(list, name) && !completion_prefix(list, label))) {
        return;
    }
    // An empty name leaves the ordinary identifier available alongside a named argument.
    if (name.length) {
        for (size_t i = 0; i < list->names.count; ++i) {
            if (text_equal(name, list->names.data[i])) return;
        }
        if (!VECTOR_PUSH(&list->names, name)) {
            list->out->failed = true;
            return;
        }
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
    if (snippet) wire_raw(list->out, ",\"insertTextFormat\":2");
    wire_raw(list->out, ",\"textEdit\":{\"range\":");
    Span edit = list->prefix;
    if (list->edit_start) {
        edit.start = list->edit_start;
    }
    if (list->edit_end) {
        edit.end = list->edit_end;
    }
    // Most items replace the same text. Reuse positions only for that exact
    // span in this response. Directory and qualified edits can differ.
    if (!list->any || edit.start != list->last_edit.start || edit.end != list->last_edit.end) {
        list->last_edit = edit;
        size_t cursor = 0;
        list->start = source_scan_to(list->source, &cursor, edit.start, (SourcePosition){1, 1, 1});
        list->end = source_scan_to(list->source, &cursor, edit.end, list->start);
    }
    editor_write_range(list->out, list->start, list->end);
    wire_raw(list->out, ",\"newText\":");
    wire_string(list->out, insertion);
    wire_raw(list->out, "}}");
    list->any = true;
}

static void complete(Completion *list, Text name, int kind, const char *detail)
{
    complete_item(list, name, name, name, kind, detail ? text_from_cstr(detail) : (Text){0}, NULL, (Text){0}, false);
}

static void call_snippet(WireOutput *out, Text name, Signature sig)
{
    wire_append(out, name);
    wire_raw(out, "(");
    for (uint32_t i = 0; i < sig.required; ++i) {
        if (i) wire_raw(out, ", ");
        wire_raw(out, "${");
        wire_int(out, i + 1);
        wire_raw(out, ":");
        wire_append(out, sig.parameters[i].name);
        wire_raw(out, "}");
    }
    wire_raw(out, ")$0");
}

static void complete_callable(Completion *list, const Program *program, Text name, int kind, Signature sig)
{
    if (!completion_prefix(list, name)) return;
    WireOutput label = {0};
    signature_label(&label, program, name, sig);
    Signature coordinate = coordinate_signature(sig);
    if (coordinate.count) {
        wire_raw(&label, "\n");
        signature_label(&label, program, name, coordinate);
    }
    bool snippet = list->function_argument_placeholders && sig.count != NO_INDEX && sig.required <= sig.count;
    WireOutput insertion = {0};
    if (snippet) call_snippet(&insertion, name, sig);
    if (label.failed || insertion.failed) list->out->failed = true;
    else complete_item(list, name, name, snippet ? string_text(insertion.builder.string) : name, kind,
                       string_text(label.builder.string), NULL, (Text){0}, snippet);
    string_builder_destroy(&insertion.builder);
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
            if (symbol->function != NO_INDEX) {
                complete_callable(list, program, symbol->name, completion_kind(SEMANTIC_FUNCTION),
                                  signature(program, symbol->function, false));
            } else if (symbol->type == TYPE_FN && symbol->analysis_index < program->references.count &&
                       program->references.data[symbol->analysis_index].bound_method) {
                const SemanticReference *decl = &program->references.data[symbol->analysis_index];
                complete_callable(list, program, symbol->name, 3, resolved_signature(program, decl));
            } else {
                SemanticKind kind = symbol->global == NO_INDEX ? SEMANTIC_TYPE : SEMANTIC_VALUE;
                complete(list, symbol->name, completion_kind(kind), types_name(&program->types, symbol->type));
            }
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
                                   Type type)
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
        NativeMember member = native_member_at(type, i);
        if (!member.name.length) break;
        if (member.type == TYPE_FN) {
            complete_callable(list, program, member.name, 2, member_signature(member));
            continue;
        }
        complete(list, member.name, 5, types_name(&program->types, member.type));
    }
}

static void complete_enum_type_methods(Completion *list, const Program *program, Type type)
{
    for (NativeId id = NATIVE_ENUM_NAMES; id <= NATIVE_ENUM_CONTAINS; ++id) {
        Signature sig = signature(program, id, true);
        sig.enum_list_element = native_enum_list_element(id, type);
        complete_callable(list, program, natives[id].name, 2, sig);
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

// Follow only the statement containing the cursor. Sibling branches and
// declarations in completed blocks cannot hide names here.
static const Node *statement_at(const Node *body, size_t at)
{
    while (body && body->span.end < at) body = body->next;
    return body && body->span.start <= at ? body : NULL;
}

static const Node *function_body(const Module *module, size_t at)
{
    const Node *scope = module ? statement_at(module->statements, at) : NULL;
    return scope && scope->kind == AST_FN ? scope->as.function.body : NULL;
}

static const Node *inner_body(const Node *node, size_t at)
{
    switch (node->kind) {
    case AST_IF:
        for (; node; node = node->as.branch.else_if) {
            if (statement_at(node->as.branch.yes, at)) return node->as.branch.yes;
            if (statement_at(node->as.branch.no, at)) return node->as.branch.no;
        }
        return NULL;
    case AST_SWITCH:
        for (const SwitchCase *arm = node->as.selection.cases; arm; arm = arm->next) {
            if (statement_at(arm->body, at)) return arm->body;
        }
        return statement_at(node->as.selection.otherwise, at) ? node->as.selection.otherwise : NULL;
    case AST_FOR: return node->as.loop.body;
    case AST_TRY:
        if (statement_at(node->as.attempt.body, at)) return node->as.attempt.body;
        return statement_at(node->as.attempt.handler, at) ? node->as.attempt.handler : NULL;
    case AST_DEFER_BLOCK: return node->as.expression;
    case AST_DECLARATION: {
        const Node *value = node->as.declaration.initializer;
        return value && value->kind == AST_FN ? value->as.function.body : NULL;
    }
    default: return NULL;
    }
}

// Failed analysis can leave local types unknown. These names still hide
// outer values, but only after their initializer.
static const Node *next_local(const Node *node, size_t at)
{
    while (node && node->span.start <= at) {
        if (node->span.end >= at) node = inner_body(node, at);
        else if (node->kind == AST_DECLARATION) return node;
        else node = node->next;
    }
    return NULL;
}

// A failed analysis can stop before an inner binding is recorded.
// Reserve names after the last resolved local, or check a single receiver.
static bool local_name(Completion *list, Text receiver, size_t after, Text name, Span span)
{
    if (!name.length || span.start <= after) return false;
    if (!list) return text_equal(name, receiver);
    if (completion_prefix(list, name) && !VECTOR_PUSH(&list->names, name)) list->out->failed = true;
    return false;
}

static bool unresolved_locals(const Node *node, size_t at, size_t after, Completion *list, Text receiver)
{
    while (node && node->span.start <= at) {
        if (node->span.end < at) {
            if (node->kind == AST_DECLARATION &&
                local_name(list, receiver, after, node->as.declaration.name, node->as.declaration.name_span)) return true;
            node = node->next;
            continue;
        }
        const Node *body = inner_body(node, at);
        if (!body || body->span.start > at) break;
        if (node->kind == AST_FOR) {
            if (local_name(list, receiver, after, node->as.loop.key, node->as.loop.key_span) ||
                local_name(list, receiver, after, node->as.loop.variable, node->as.loop.variable_span)) return true;
        } else if (node->kind == AST_TRY && body == node->as.attempt.handler) {
            if (local_name(list, receiver, after, node->as.attempt.name, node->as.attempt.name_span)) return true;
        } else if (node->kind == AST_DECLARATION) {
            const Node *fn = node->as.declaration.initializer;
            for (const Parameter *p = fn->as.function.parameters; p; p = p->next) {
                if (local_name(list, receiver, after, p->name, p->span)) return true;
            }
        }
        node = body;
    }
    return false;
}

// In 0..ship.speed the first two dots form a range, not a qualifier.
static bool after_member_dot(const Source *source, size_t start)
{
    return start && source->data[start - 1] == '.' && (start < 2 || source->data[start - 2] != '.');
}

static void complete_members(Completion *list, const Program *program, const Module *module, const Node *body)
{
    size_t operator = list->prefix.start - 1;
    Span receiver = word_at(list->source, operator);
    Text name = slice(list->source, receiver);
    bool qualified = after_member_dot(list->source, receiver.start);
    Type static_type = static_receiver(program, list->source, receiver, qualified, module);
    if (static_type != TYPE_INFER) {
        for (size_t i = 0;; ++i) {
            const NativeConstant *constant = native_static_constant_at(static_type, i);
            if (!constant) break;
            complete_item(list, constant->name, constant->name, constant->name, 21,
                          text_from_cstr(type_name(static_type)), constant, (Text){0}, false);
        }
        for (size_t i = 0;; ++i) {
            NativeId id = native_static_method_at(static_type, i);
            if (id == NATIVE_COUNT) break;
            complete_callable(list, program, natives[id].name, 3, signature(program, id, true));
        }
        return;
    }
    const SemanticReference *access = member_receiver(program, list->source, list->prefix.start);
    if (access) {
        complete_typed_members(list, program, module, access->receiver_type);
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
                                  member, (Text){0}, false);
                }
                return;
            }
            const NativeEnum *entry = native_enum_group(target->library, name);
            if (entry) {
                for (size_t field = 0; field < entry->count; ++field) {
                    complete(list, entry->names[field], 20, types_name(&program->types, entry->type));
                }
                if (!followed_by_declaration(list->source, list->prefix.end)) {
                    complete_enum_type_methods(list, program, entry->type);
                }
                return;
            }
        }
    }
    const Symbol *symbol = owner ? module_symbol(owner, name) : NULL;
    const SemanticReference *ref = receiver_reference(program, list->source, receiver, qualified);
    if (!qualified && body && (!ref || ref->declaration) &&
        unresolved_locals(body, receiver.start, ref ? ref->span.start : 0, NULL, name)) return;
    if (symbol && symbol->global == NO_INDEX && symbol->function == NO_INDEX &&
        (!ref || ref->kind == SEMANTIC_TYPE) && (!qualified || symbol->exported) && type_base(symbol->type) == TYPE_ENUM) {
        size_t count;
        const EnumMember *members = types_enum_members(&program->types, symbol->type, &count);
        for (size_t i = 0; i < count; ++i) {
            complete(list, members[i].name, 20, types_name(&program->types, symbol->type));
        }
        if (!followed_by_declaration(list->source, list->prefix.end)) {
            complete_enum_type_methods(list, program, symbol->type);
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
    complete_typed_members(list, program, module, type);
}

static size_t source_path_separator(const Source *source, size_t at, size_t end)
{
    if (source->data[at] == '/') return 1;
    return source->data[at] == '\\' && at + 1 < end && source->data[at + 1] == '\\' ? 2 : 0;
}

static void complete_path_entry(Completion *list, Text name, bool directory, Text separator, bool imported)
{
    WireOutput insertion = {0};
    for (size_t i = 0; i < name.length; ++i) {
        char byte = name.data[i];
        if (imported && ((unsigned char)byte < 0x20 || byte == '\\' || byte == ':')) {
            string_builder_destroy(&insertion.builder);
            return;
        }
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
        complete_item(list, name, name, string_text(insertion.builder.string), directory ? 19 : 17,
                      text_from_cstr(directory ? "folder" : imported ? "Blit source" : "file"), NULL,
                      separator.length ? list->asset_path_command : (Text){0}, false);
    }
    string_builder_destroy(&insertion.builder);
}

// In an unfinished argument the lexer can pair the opening quote with
// the start of a later string. Keep that argument and its separator.
static bool later_argument_quote(const Source *source, size_t start, size_t quote)
{
    const char *text = source->data;
    size_t prev = quote, next = quote + 1;
    while (prev > start && isblank((unsigned char)text[prev - 1])) --prev;
    if (prev == start || !strchr(",=", text[prev - 1])) return false;
    while (next < source->length && isblank((unsigned char)text[next])) ++next;
    if (next == source->length || strchr(",)]}", text[next])) return false;
    while (next < source->length && !strchr("\"\r\n", text[next])) ++next;
    return next < source->length && text[next] == '"';
}

// On an unfinished line, punctuation may belong to a real filename rather
// than the surrounding call. Prefer the longest matching directory entry.
static void extend_path_edit(Completion *list, const FileNames *names, size_t limit)
{
    if (!limit) return;
    const char *text = list->source->data;
    for (size_t i = 0; i < names->count; ++i) {
        const char *name = names->data[i];
        size_t at = list->prefix.start;
        while (*name && at < limit) {
            if (text[at] == '\\' && at + 1 < limit && strchr("\"{}", text[at + 1])) ++at;
            if (text[at] != *name) break;
            ++name;
            ++at;
        }
        if (!*name && at > list->edit_end && (at == limit || strchr(" \t,)]}", text[at]))) list->edit_end = at;
    }
}

// Keep source offsets for edits and decoded text for filtering and directory lookup.
static bool path_component(Completion *list, size_t quote, size_t offset, bool imported, Arena *decoded,
                           Text *parent, size_t *unfinished)
{
    *unfinished = 0;
    const Source *source = list->source;
    size_t leaf = quote;
    for (size_t i = quote; i < offset; ++i) {
        size_t width = source_path_separator(source, i, offset);
        if (width) {
            leaf = i + width;
            i += width - 1;
        } else if (source->data[i] == '\\') {
            if (++i == offset) return false;
        } else if (source->data[i] == '"') {
            return false;
        }
    }
    Diagnostic diag = {0};
    Text path;
    Token partial = {.kind = TOK_STRING, .span = {quote - 1, offset + 1}};
    if (!string_decode(source, partial, decoded, &diag, &path)) return false;
    size_t component = path.length;
    while (component && path.data[component - 1] != '/' && path.data[component - 1] != '\\') --component;
    *parent = (Text){path.data, component};
    list->decoded_prefix = (Text){path.data + component, path.length - component};
    list->prefix = (Span){leaf, offset};
    size_t end = offset, boundary = source->length;
    while (end < source->length && !source_path_separator(source, end, source->length) &&
           !strchr("\"{\r\n", source->data[end])) {
        if (boundary == source->length && (imported ?
            (source->length - end >= 3 && isblank((unsigned char)source->data[end]) &&
             !memcmp(source->data + end + 1, "as", 2) &&
             (end + 3 == source->length || strchr(" \t\r\n", source->data[end + 3]))) :
            strchr(",)]}", source->data[end]) != NULL)) {
            boundary = end;
        }
        if (source->data[end] == '\\' && end + 1 < source->length && !strchr("\r\n", source->data[end + 1])) ++end;
        ++end;
    }
    // A later argument's opening quote or a trailing comment can also
    // terminate the scan when the path's own closing quote is missing.
    if (boundary < end && (end == source->length || strchr("\r\n", source->data[end]) ||
        (source->data[end] == '/' && end + 1 < source->length && source->data[end + 1] == '/') ||
        (!imported && source->data[end] == '"' && later_argument_quote(source, boundary, end)))) {
        *unfinished = end;
        end = boundary;
        // Keep the padding before an alias or argument delimiter outside the edit.
        while (end > offset && isblank((unsigned char)source->data[end - 1])) --end;
    }
    list->edit_end = end;
    return true;
}

static void complete_asset_path(Completion *list, const Program *program, const NativeAssetPath *metadata,
                                Text root, size_t quote, size_t offset)
{
    const Source *source = list->source;
    Arena decoded = {0};
    Text directory;
    size_t unfinished;
    if (!path_component(list, quote, offset, false, &decoded, &directory, &unfinished)) {
        arena_destroy(&decoded);
        return;
    }
    if (!directory.length) directory = text_from_cstr(".");
    char *actual = asset_path_resolve(metadata, program->root, root, directory, true);
    if (actual) {
        size_t end = list->edit_end;
        size_t separator_width = end < source->length ? source_path_separator(source, end, source->length) : 0;
        list->edit_end = end + separator_width;
        Text separator = separator_width ? slice(source, (Span){end, end + separator_width}) : text_from_cstr("/");
        FileNames entries = {0};
        if (!file_list(actual, &entries)) {
            extend_path_edit(list, &entries, unfinished);
            for (size_t i = 0; i < entries.count; ++i) {
                const char *entry = entries.data[i];
                Text name = text_from_cstr(entry);
                if (!completion_prefix(list, name) || strchr(entry, '\\') ||
                    (entry[0] == '.' && (!list->decoded_prefix.length || list->decoded_prefix.data[0] != '.'))) continue;
                char *entry_path = path_combine(actual, name);
                FileInfo info;
                if (entry_path && !(metadata->base == ASSET_PATH_RELATIVE
                    ? file_info_nofollow(entry_path, &info) : file_info(entry_path, &info))) {
                    if (info.kind == FILE_DIRECTORY) complete_path_entry(list, name, true, separator, false);
                    else if (!separator_width && info.kind == FILE_REGULAR && (metadata->flags & ASSET_PATH_FILE) &&
                             asset_path_extension(metadata, entry)) complete_path_entry(list, name, false, (Text){0}, false);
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
    Arena decoded = {0};
    Text relative;
    size_t unfinished;
    if (!path_component(list, at + 1, cursor, true, &decoded, &relative, &unfinished)) {
        arena_destroy(&decoded);
        // Do not insert ordinary symbols between an escape and its character.
        return source->data[cursor - 1] == '\\';
    }
    bool folder = list->edit_end < source->length && source_path_separator(source, list->edit_end, source->length);
    char *parent = path_directory(source->path);
    const char *project = server->root ? server->root : parent;
    bool from_root = relative.length && relative.data[0] == '/';
    if (from_root) {
        ++relative.data;
        --relative.length;
    }
    char *directory = project && parent ?
        path_combine(from_root ? project : parent, relative.length ? relative : text_from_cstr(".")) : NULL;
    char *canonical = directory ? path_real(directory, true) : NULL;
    if (canonical && path_contains(project, canonical)) {
        FileNames names = {0};
        if (!file_list(canonical, &names)) {
            extend_path_edit(list, &names, unfinished);
            for (size_t i = 0; i < names.count; ++i) {
                Text name = text_from_cstr(names.data[i]);
                if (!name.length || name.data[0] == '.' || !completion_prefix(list, name)) {
                    continue;
                }
                char *path = path_combine(canonical, name);
                FileInfo info;
                if (path && !file_info(path, &info) && info.kind == FILE_DIRECTORY) {
                    complete_path_entry(list, name, true, (Text){0}, true);
                } else if (!folder && language_file(name)) {
                    complete_path_entry(list, name, false, (Text){0}, true);
                }
                free(path);
            }
        }
        for (size_t i = 0; i < server->count; ++i) {
            const char *path = server->data[i].path;
            if (text_equal(path_dirname(path), text_from_cstr(canonical))) {
                Text name = path_basename(path);
                if (!folder && language_file(name)) {
                    complete_path_entry(list, name, false, (Text){0}, true);
                }
            }
        }
        file_names_destroy(&names);
    }
    free(canonical);
    free(directory);
    free(parent);
    arena_destroy(&decoded);
    return true;
}

static bool complete_call_argument(Completion *list, LanguageServer *server, const Program *program,
                                   const Module *module, const Program *before_repair, size_t offset);

static bool visible_local(const SemanticReference *ref, const Source *source, size_t offset)
{
    return ref->declaration && ref->visible_until && ref->span.end <= offset &&
           ref->visible_until >= offset && same_file(ref->source, source);
}

static bool complete_call_structure(LanguageServer *server, const Source *source, size_t offset)
{
    if (!server->snippet_support || !server->function_argument_placeholders) return false;
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = offset};
    switch (lexer_next(&lexer).kind) {
    case TOK_LPAREN: case TOK_LBRACE: case TOK_LBRACKET: case TOK_DOT:
    case TOK_COLON: case TOK_DECLARE: case TOK_ASSIGN:
        return false;
    default:
        return true;
    }
}

// Both temporary overlays keep the original offsets before the cursor.
typedef struct {
    Source original;
    Span names[2];
} OmittedLocals;

static void completion(LanguageServer *server, const Program *program, const Source *source,
                       size_t offset, bool incomplete, const SemanticReference *selected,
                       const OmittedLocals *omitted, const Program *before_repair, WireOutput *out)
{
    wire_raw(out, "[");
    Completion list = {.out = out, .source = source, .prefix = word_at(source, offset),
                       .asset_path_command = wire_text(server->asset_path_completion_command)};
    // Filter by the typed prefix but replace the entire identifier.
    list.edit_end = offset;
    while (list.edit_end < source->length && identifier_byte((unsigned char)source->data[list.edit_end])) ++list.edit_end;
    list.function_argument_placeholders = complete_call_structure(server, source, list.edit_end);
    const Module *module = find_module(program, source->path);
    if (!complete_import(&list, server, offset) &&
        !complete_call_argument(&list, server, program, module, before_repair, offset)) {
        const Node *body = incomplete ? function_body(module, offset) : NULL;
        bool member = after_member_dot(source, list.prefix.start);
        bool unresolved = false;
        for (size_t i = 0; i < 2; ++i) {
            Span span = omitted->names[i];
            if (!span.end) continue;
            Text name = slice(&omitted->original, span);
            // A later, resolved declaration can shadow the omitted one.
            bool hidden = false;
            for (size_t j = program->references.count; j; --j) {
                const SemanticReference *ref = &program->references.data[j - 1];
                if (ref->span.start >= span.start && visible_local(ref, source, offset) &&
                    text_equal(ref->name, name)) {
                    hidden = true;
                    break;
                }
            }
            if (hidden) continue;
            if (member) unresolved = true;
            else if (!VECTOR_PUSH(&list.names, name)) out->failed = true;
        }
        if (member) {
            if (!unresolved) complete_members(&list, program, module, body);
        } else {
            if (body) {
                // Closures can be analyzed before the enclosing assignment.
                // Find the last visible binding in source order, then reserve
                // the unanalyzed tail once before offering outer values.
                size_t last = 0;
                for (size_t i = 0; i < program->references.count; ++i) {
                    const SemanticReference *ref = &program->references.data[i];
                    if (visible_local(ref, source, offset) && ref->span.start > last) last = ref->span.start;
                }
                unresolved_locals(body, offset, last, &list, (Text){0});
            }
            for (size_t i = program->references.count; i; --i) {
                const SemanticReference *ref = &program->references.data[i - 1];
                if (visible_local(ref, source, offset)) {
                    // An initializer can refer to an outer value with the same name.
                    if (selected && selected->target == ref->source && selected->kind == SEMANTIC_VALUE &&
                        selected->target_span.start < ref->span.start && text_equal(ref->name, selected->name)) continue;
                    if (ref->bound_method || (ref->type == TYPE_FN && ref->callable != NO_INDEX)) {
                        complete_callable(&list, program, ref->name, 3, resolved_signature(program, ref));
                    } else {
                        complete(&list, ref->name, completion_kind(ref->kind), types_name(&program->types, ref->type));
                    }
                }
            }
            complete_module(&list, program, module, false);
            if (list.conversion_target) {
                // Existing bindings take priority over contextual type names.
                for (Type type = TYPE_ANY; type < TYPE_BUILTIN_COUNT; ++type) {
                    if (type_is_conversion_target(type)) {
                        complete(&list, text_from_cstr(type_name(type)), 7, "scalar conversion target");
                    }
                }
            }
            for (const Import *import = module ? module->imports : NULL; import; import = import->next) {
                complete(&list, import->alias, 9, "module");
            }
            for (size_t i = 0; native_builtin_at(i) != NATIVE_COUNT; ++i) {
                NativeId id = native_builtin_at(i);
                complete_callable(&list, program, natives[id].name, 3, signature(program, id, true));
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
    size_t coordinate_start;
    Token array;
    size_t item_start;
    size_t argument_tokens;
    bool call;
    bool named;
    bool named_before;
    bool nested;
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
            if (frame->argument_tokens == 1 && token_argument_label(previous) && token.kind == TOK_ASSIGN) frame->named = true;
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
            if (!frame->named && ++frame->positional == 1) frame->coordinate_start = token.span.end;
            frame->named_before |= frame->named;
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
            context.nested = depth + 1 < innermost;
            if (context.nested && stack[depth + 1].open.kind == TOK_LBRACKET) {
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
    if (token_argument_label(name.kind) && assignment.kind == TOK_ASSIGN && assignment.span.end <= offset) {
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
    bool qualified = after_member_dot(source, receiver.start);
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
        bool qualified = after_member_dot(source, receiver.start);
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
    size_t saved_end = list->edit_end;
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
            complete_item(list, member->name, qualified, qualified, 21, detail, member, (Text){0}, false);
        }
        string_builder_destroy(&label.builder);
    }
    list->prefix = saved_prefix;
    list->edit_start = 0;
    list->edit_end = saved_end;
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

// Insert only after the text being completed. All offsets through the
// replacement range remain identical to the open document.
static char *insert_closing(Source *source, size_t offset, const char *end)
{
    size_t added = strlen(end);
    if (source->length > SIZE_MAX - added) return NULL;
    char *text = malloc(source->length + added);
    if (!text) return NULL;
    memcpy(text, source->data, offset);
    memcpy(text + offset, end, added);
    memcpy(text + offset + added, source->data + offset, source->length - offset);
    source->data = text;
    source->length += added;
    return text;
}

static void complete_unterminated_asset_root(Completion *list, LanguageServer *server, const NativeAssetPath *path,
                                             size_t start, size_t offset)
{
    const Source *source = list->source;
    if (offset < source->length && source->data[offset] != '\r' && source->data[offset] != '\n') return;
    Source repaired = *source;
    char *text = insert_closing(&repaired, offset, "\")");
    if (!text) return;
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

static size_t input_edit_end(const Source *source, size_t quote, size_t end, size_t limit,
                             NativeId callable, size_t parameter)
{
    // An unfinished name may contain spaces. Keep trailing call syntax unless
    // the delimiter completes a control name such as "Keypad )" or ",".
    size_t delimiter = end;
    while (delimiter < limit && !strchr(",)]}", source->data[delimiter])) ++delimiter;
    if (delimiter == limit) return delimiter;
    size_t next = delimiter + 1;
    while (next < limit && isblank((unsigned char)source->data[next])) ++next;
    if (next == limit || strchr(",)]}", source->data[next])) {
        Text name = slice(source, (Span){quote, delimiter + 1});
        for (size_t i = 0;; ++i) {
            Text option = native_input_option(callable, parameter, i);
            if (!option.data) break;
            if (option.length == name.length && starts_with_folded(option, name)) return delimiter + 1;
        }
    }
    // Leave whitespace before the next argument intact without crossing the cursor.
    while (delimiter > end && isblank((unsigned char)source->data[delimiter - 1])) --delimiter;
    return delimiter;
}

// Ignore the argument being edited. An empty name checks for a positional
// argument after the cursor, which would make any inserted label invalid.
static bool other_argument(const Source *source, CallContext call, Text name)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.open.span.end};
    unsigned depth = 0;
    bool first = true;
    size_t start = call.open.span.end;
    for (;;) {
        Token token = lexer_next(&lexer);
        if (token.kind == TOK_EOF || token.kind == TOK_ERROR ||
            (!depth && (token.kind == TOK_DECLARE || token.kind == TOK_END))) return false;
        if (!depth && first && start != call.argument_start &&
            token.kind != TOK_RPAREN && token.kind != TOK_COMMA) {
            Lexer next = lexer;
            bool named = token_argument_label(token.kind) && lexer_next(&next).kind == TOK_ASSIGN;
            if (named && text_equal(token_text(source, token), name)) return true;
            if (!named && !name.length && start > call.argument_start) return true;
        }
        first = !depth && token.kind == TOK_COMMA;
        if (first) start = token.span.end;
        switch (token.kind) {
        case TOK_LPAREN: case TOK_LBRACKET: case TOK_LBRACE: case TOK_STRING_START:
            ++depth;
            break;
        case TOK_RPAREN: case TOK_RBRACKET: case TOK_RBRACE: case TOK_STRING_END:
            if (!depth) return false;
            --depth;
            break;
        default:
            break;
        }
    }
}

static bool uses_coordinate_form(const Program *program, const Source *source, CallContext call, Signature coordinate)
{
    NativeId id = signature_native_id(coordinate);
    uint32_t index = native_coordinate_parameter(id);
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token name = lexer_next(&lexer);
    if (name.kind == TOK_NAME && lexer_next(&lexer).kind == TOK_ASSIGN) {
        Text argument = token_text(source, name);
        if (text_equal(argument, coordinate.parameters[index].name) ||
            (id == NATIVE_RECT && text_equal(argument, coordinate.parameters[1].name))) return true;
    }
    if (other_argument(source, call, coordinate.parameters[index].name) ||
        (id == NATIVE_RECT && other_argument(source, call, coordinate.parameters[1].name))) return true;
    size_t start = index == 0 ? call.open.span.end : call.coordinate_start;
    if (!start) return false;
    lexer = (Lexer){.source = source, .diag = &diag, .cursor = start};
    name = lexer_next(&lexer);
    if (name.kind != TOK_NAME) return false;
    Type type = coordinate.parameters[index].type;
    const SemanticReference *ref = symbol_at(program, source, name.span.start);
    if (ref && ref->type == type) return true;
    if (!equals(token_text(source, name), type_name(type))) return false;
    Token next = lexer_next(&lexer);
    if (next.kind == TOK_LPAREN) return true;
    if (next.kind != TOK_DOT) return false;
    Token member = lexer_next(&lexer);
    ref = member.kind == TOK_NAME ? symbol_at(program, source, member.span.start) : NULL;
    return ref && ref->type == type;
}

static void complete_named_arguments(Completion *list, const Program *program, CallContext call, Signature sig)
{
    const Source *source = list->source;
    if (call.nested || !sig.parameters || sig.count == NO_INDEX || list->prefix.start == list->prefix.end) return;

    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token first = lexer_next(&lexer);
    if (first.span.start != list->prefix.start || !token_argument_label(first.kind)) return;
    Token next = lexer_next(&lexer);
    if (next.kind != TOK_ASSIGN && next.kind != TOK_RPAREN && next.kind != TOK_COMMA && next.kind != TOK_EOF &&
        (next.span.start <= list->edit_end ||
         !memchr(source->data + list->edit_end, '\n', next.span.start - list->edit_end))) return;

    if (other_argument(source, call, (Text){0})) return;
    Signature coordinate = coordinate_signature(sig);
    if (coordinate.count && uses_coordinate_form(program, source, call, coordinate)) sig = coordinate;
    for (size_t i = call.positional; i < sig.count; ++i) {
        const ParameterInfo *parameter = &sig.parameters[i];
        if (!completion_prefix(list, parameter->name) || other_argument(source, call, parameter->name)) {
            continue;
        }
        WireOutput label = {0}, insertion = {0};
        wire_append(&label, parameter->name);
        wire_raw(&label, " =");
        wire_append(&insertion, parameter->name);
        if (next.kind != TOK_ASSIGN) wire_raw(&insertion, " = ");
        if (label.failed || insertion.failed) list->out->failed = true;
        else complete_item(list, (Text){0}, string_text(label.builder.string),
                           string_text(insertion.builder.string), 10,
                           text_from_cstr(types_name(&program->types, parameter->type)), NULL, (Text){0}, false);
        string_builder_destroy(&label.builder);
        string_builder_destroy(&insertion.builder);
    }
}

static bool complete_call_argument(Completion *list, LanguageServer *server, const Program *program,
                                   const Module *module, const Program *before_repair, size_t offset)
{
    const Source *source = list->source;
    CallContext call = enclosing_call(source, offset);
    if (call.open.kind != TOK_LPAREN) return false;
    Span callee = call_word(source, call);
    Signature sig = call_signature(program, source, module, callee);
    // Omitting the broken line can recover local names and erase a resolved receiver call.
    if (before_repair) {
        Signature original = resolved_signature(before_repair, symbol_at(before_repair, source, callee.end));
        if (original.result != TYPE_INFER) {
            sig = original;
            program = before_repair;
            module = find_module(program, source->path);
        }
    }
    complete_named_arguments(list, program, call, sig);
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

    if (callable == NATIVE_CONVERT && parameter == 1) {
        while (start < list->prefix.start &&
               (source->data[start] == '(' || isspace((unsigned char)source->data[start]))) ++start;
        list->conversion_target = start == list->prefix.start;
        return false;
    }
    if (quoted && first.kind == TOK_STRING_START && !path) return true;
    bool closed = quoted && !path && first.kind == TOK_STRING &&
                  !later_argument_quote(source, quote, first.span.end - 1);
    const NativeConstantGroup *constants = argument_constants(sig, parameter);
    if (constants) {
        const Import *import = charset_import(source, module, callee);
        if (!import) return false;
        size_t end = offset;
        if (quoted) {
            end = closed ? first.span.end : list->edit_end;
        } else {
            for (size_t i = start; i < offset; ++i) {
                if (!qualified_name_byte((unsigned char)source->data[i])) return false;
            }
            // Limit replacement to the module, group and constant. Keep subsequent member access.
            unsigned dots = 0;
            end = start;
            while (end < source->length && qualified_name_byte((unsigned char)source->data[end])) {
                if (source->data[end] == '.' && ++dots > 2) break;
                ++end;
            }
            if (end < offset) return false;
        }
        complete_argument_constants(list, constants, import->alias,
                                    (Span){quoted ? quote : start, offset}, (Span){start, end});
        return quoted;
    }
    if (!quoted) return false;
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
        if (closed) list->edit_end = first.span.end - 1;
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
    if (closed) {
        list->edit_end = first.span.end - 1;
    } else {
        size_t limit = first.kind == TOK_STRING ? first.span.end - 1 : first.span.end;
        list->edit_end = input_edit_end(source, quote, list->edit_end, limit, callable, parameter);
    }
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

static size_t signature_parameter(const Source *source, CallContext call, Signature sig, size_t offset)
{
    size_t active = active_parameter(source, call, sig, offset);
    if (call.named || call.nested || call.argument_tokens > 1) return active;

    Text prefix = {0};
    if (call.argument_tokens) {
        Span word = word_at(source, offset);
        Diagnostic diag = {0};
        Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
        Token first = lexer_next(&lexer);
        if (first.span.start != word.start || !token_argument_label(first.kind)) return active;
        Token next = lexer_next(&lexer);
        if (!call.named_before && next.kind != TOK_ASSIGN &&
            (next.kind != TOK_COMMA || other_argument(source, call, (Text){0}))) return active;
        prefix = next.kind == TOK_ASSIGN ? token_text(source, first) : slice(source, word);
    } else if (!call.named_before) {
        return active;
    }
    size_t available = sig.count;
    for (size_t i = call.positional; i < sig.count; ++i) {
        Text name = sig.parameters[i].name;
        if (other_argument(source, call, name)) continue;
        if (available == sig.count) available = i;
        if (starts_with(name, prefix)) return i;
    }
    return available == sig.count ? active : available;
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
    bool alternate_active = false;
    wire_raw(out, "{\"signatures\":[");
    write_signature(out, program, name, sig);
    if (sig.native == &natives[NATIVE_ADD]) {
        const Native *dictionary = &native_dict_add;
        Signature alternate = {.parameters = dictionary->parameters, .count = dictionary->parameter_count,
                               .required = dictionary->minimum_arguments, .result = dictionary->result,
                               .native = dictionary};
        wire_raw(out, ",");
        write_signature(out, program, name, alternate);
    } else if (sig.native == &natives[NATIVE_CONVERT]) {
        Signature alternate = sig;
        alternate.enum_conversion = sig.enum_conversion ? TYPE_INFER : TYPE_ENUM;
        wire_raw(out, ",");
        write_signature(out, program, name, alternate);
    } else {
        Signature coordinate = coordinate_signature(sig);
        if (coordinate.count) {
            wire_raw(out, ",");
            write_signature(out, program, name, coordinate);
            alternate_active = uses_coordinate_form(program, source, call, coordinate);
            if (alternate_active) sig = coordinate;
        }
    }
    wire_raw(out, "],\"activeSignature\":");
    wire_int(out, alternate_active ? 1 : 0);
    if (sig.count && sig.count != NO_INDEX) {
        wire_raw(out, ",\"activeParameter\":");
        wire_int(out, (int64_t)signature_parameter(source, call, sig, offset));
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

typedef struct {
    Span line;
    size_t reuse;
    Span retained;
} StatementRepair;

static void omit_statement(char *copy, StatementRepair repair)
{
    // Keep the declaration in scope when testing a possible shadow.
    // No reference through the cursor may read the placeholder.
    if (repair.retained.end) {
        for (size_t i = repair.retained.end; i < repair.line.end; ++i) {
            if (copy[i] != '\n' && copy[i] != '\r') copy[i] = ' ';
        }
        memcpy(copy + repair.retained.end, ":=0", 3);
    } else {
        memset(copy + repair.line.start, ' ', repair.line.end - repair.line.start);
    }
}

// Accept a later declaration only after normal analysis has distinguished
// its scope from the original and resolved it independently.
static bool separate_binding(const Program *program, const Source *source, size_t offset, StatementRepair repair)
{
    if (repair.reuse == SIZE_MAX) return true;
    const Module *module = find_module(program, source->path);
    const Node *fn = module ? statement_at(module->statements, repair.line.start) : NULL;
    // The cursor itself may be a partial use missing from the token scan.
    if (fn && fn->kind == AST_FN && fn->span.end > repair.line.end && fn->span.end <= repair.reuse &&
        (offset < repair.line.start || offset >= fn->span.end)) return true;
    if (!repair.retained.end) return false;

    bool original = false, later = false;
    for (size_t i = 0; i < program->references.count; ++i) {
        const SemanticReference *ref = &program->references.data[i];
        if (same_span(ref->target_span, repair.retained) && same_file(ref->target, source)) {
            if (!ref->declaration && ref->span.start <= offset) return false;
            if (ref->declaration) original = ref->visible_until != 0;
        }
        if (ref->span.start == repair.reuse && visible_local(ref, source, offset)) later = true;
    }
    if (!original || !later) return false;
    const Node *body = function_body(find_module(program, source->path), offset);
    for (const Node *local = next_local(body, offset); local; local = next_local(local->next, offset)) {
        if (local->as.declaration.name_span.start == repair.reuse) return true;
    }
    return false;
}

// A partially typed name is not a full identifier in the token scan
// below. Remember only declarations visible at this particular cursor.
static bool covers_cursor(const Program *program, const Source *source, Span name, size_t end, size_t offset)
{
    if (offset <= end) return false;
    const Node *body = function_body(find_module(program, source->path), offset);
    if (body) {
        for (const Node *local = next_local(body, offset); local; local = next_local(local->next, offset)) {
            if (same_span(local->as.declaration.name_span, name)) return true;
        }
        return false;
    }
    // Without a parsed function, cross only recognizable child blocks.
    // Stop at a sibling branch or an end that might close our scope.
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = end};
    size_t depth = 0;
    TokenKind previous = TOK_EOF;
    for (;;) {
        Token token = lexer_next(&lexer);
        if (token.span.start >= offset || token.kind == TOK_EOF) return true;
        TokenKind kind = token.kind;
        if (kind == TOK_ERROR) return false;
        if (kind == TOK_END) {
            if (!depth) return false;
            --depth;
        } else if (kind == TOK_ELSE || kind == TOK_CASE || kind == TOK_CATCH) {
            if (!depth) return false;
        } else if ((kind == TOK_IF && previous != TOK_ELSE) || kind == TOK_FOR ||
                   kind == TOK_SWITCH || kind == TOK_TRY || (kind == TOK_THEN && previous == TOK_DEFER) ||
                   (kind == TOK_FN && (previous == TOK_DECLARE || previous == TOK_ASSIGN))) {
            ++depth;
        }
        previous = kind;
    }
}

// The first unqualified reuse must be a new declaration or be outside
// the function. Reads directly before a block boundary can be set aside
// with the failed declaration, but never erase another binding or block.
static bool declaration_repair(const Source *source, size_t offset, Token name, bool completion,
                               StatementRepair *repair)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = repair->line.end};
    Text identifier = token_text(source, name);
    bool retain = completion && repair->line.end - name.span.end >= 3;
    bool saw_end = false, reads = false, skippable = retain;
    TokenKind prior = TOK_EOF;
    for (;;) {
        Token token = lexer_next(&lexer);
        TokenKind kind = token.kind;
        if (kind == TOK_EOF) return !reads;
        if (reads && token.span.start >= offset) return false;
        if (kind == TOK_IF || kind == TOK_FOR || kind == TOK_SWITCH || kind == TOK_TRY ||
            kind == TOK_ELSE || kind == TOK_END || kind == TOK_CASE || kind == TOK_CATCH) {
            if (reads && skippable) repair->line.end = token.span.start;
            skippable = false;
        }
        if (kind == TOK_FN || kind == TOK_DECLARE || kind == TOK_COLON || kind == TOK_THEN) {
            if (reads && skippable) return false;
            skippable = false;
        }
        if (kind == TOK_END) saw_end = true;
        if (saw_end && kind == TOK_FN) retain = false;
        bool reuse = kind == TOK_NAME && prior != TOK_DOT && text_equal(token_text(source, token), identifier);
        prior = kind;
        if (!reuse && kind != TOK_ERROR) continue;
        if (reuse && retain && token.span.end < offset) {
            Lexer peek = lexer;
            Token op = lexer_next(&peek);
            if (op.kind == TOK_DECLARE || op.kind == TOK_COLON) {
                if (reads && skippable) return false;
                repair->retained = name.span;
            } else if (skippable) {
                reads = true;
                continue;
            }
        }
        if (!repair->retained.end && (!saw_end || reads)) return false;
        repair->reuse = token.span.start;
        return true;
    }
}

// Isolate a broken statement only when the rest of the overlay can
// keep the same bindings, byte offsets and line endings.
static bool statement_span(const Source *source, size_t offset, size_t at, bool syntax, StatementRepair *repair,
                           const Program *program, Span *omitted)
{
    if (at > source->length) return false;
    size_t start = at, end = at;
    while (start && source->data[start - 1] != '\n') --start;
    // A dangling declaration or call can be diagnosed on the next line.
    // Never remove just its initializer, even across blank or comment lines.
    size_t previous = start;
    while (previous) {
        while (previous && isspace((unsigned char)source->data[previous - 1])) --previous;
        if (!previous) break;
        size_t prior = previous;
        while (prior && source->data[prior - 1] != '\n') --prior;
        Source prefix = {.data = source->data, .length = previous, .path = source->path};
        Diagnostic check = {0};
        Lexer scan = {.source = &prefix, .diag = &check, .cursor = prior};
        TokenKind last = TOK_EOF;
        for (;;) {
            Token token = lexer_next(&scan);
            if (token.kind == TOK_EOF) break;
            if (token.kind == TOK_ERROR) return false;
            last = token.kind;
        }
        if (last == TOK_DECLARE || last == TOK_DOT || last == TOK_LPAREN || last == TOK_COMMA) {
            if (!syntax) return false;
            start = prior;
            end = previous;
            syntax = false;
        } else if (last != TOK_EOF) {
            if ((last >= TOK_ASSIGN && last <= TOK_SHR_SET) || last == TOK_LBRACKET || last == TOK_LBRACE ||
                last == TOK_COLON || last == TOK_RANGE || last == TOK_AND || last == TOK_OR ||
                last == TOK_NOT || last == TOK_AWAIT) return false;
            break;
        }
        previous = prior;
    }
    while (end < source->length && source->data[end] != '\r' && source->data[end] != '\n') ++end;
    if (start == end || (offset >= start && offset <= end)) return false;

    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = start};
    Token name = lexer_next(&lexer);
    if (name.kind == TOK_CONST || name.kind == TOK_DEFER) name = lexer_next(&lexer);
    if (name.kind != TOK_NAME || name.span.start >= end) return false;
    Token next = lexer_next(&lexer);
    bool declaration = next.kind == TOK_DECLARE || next.kind == TOK_COLON;
    // Several statements can share a line. Keep other declarations and scope boundaries intact.
    for (Token token = next; token.span.start < end && token.kind != TOK_EOF; token = lexer_next(&lexer)) {
        if (token.kind == TOK_ERROR) {
            if (token.span.end < end) return false;
            break;
        }
        if ((token.span.start != next.span.start && (token.kind == TOK_DECLARE || token.kind == TOK_COLON)) ||
            (token.kind >= TOK_CONST && token.kind <= TOK_USING &&
             token.kind != TOK_TRUE && token.kind != TOK_FALSE && token.kind != TOK_NIL &&
             token.kind != TOK_AND && token.kind != TOK_OR && token.kind != TOK_NOT)) return false;
    }
    *repair = (StatementRepair){.line = {start, end}, .reuse = SIZE_MAX};
    if (declaration) {
        // Never expose an outer binding by hiding a broken local declaration.
        Text identifier = token_text(source, name);
        // When recovery backed up a line, the cursor can still be
        // inside the initializer, where the outer name is in scope.
        if (omitted && offset > at) {
            Span prefix = word_at(source, offset);
            bool match;
            if (after_member_dot(source, prefix.start)) {
                Span receiver = word_at(source, prefix.start - 1);
                match = !after_member_dot(source, receiver.start) && text_equal(identifier, slice(source, receiver));
            } else {
                match = starts_with(identifier, slice(source, prefix));
            }
            if (match && covers_cursor(program, source, name.span, end, offset)) {
                *omitted = name.span;
            }
        }
        return declaration_repair(source, offset, name, omitted != NULL, repair);
    }
    return true;
}

static size_t semantic_error(const Diagnostic *failure, const Source *source)
{
    if (failure->code && same_file(failure->source, source) &&
        (!strncmp(failure->code, "BL2", 3) || !strcmp(failure->code, "BL3001"))) return failure->span.start;
    return SIZE_MAX;
}

static char *repair_statement(LanguageServer *server, Source *source, size_t offset, Program *program,
                              const Diagnostic *failure, size_t syntax_error, OmittedLocals *omitted)
{
    StatementRepair first;
    Span *names = omitted ? omitted->names : NULL;
    // Call recovery can report a syntax error on the next valid line.
    // Prefer an earlier semantic failure in that case.
    size_t semantic = semantic_error(failure, source);
    bool syntax = syntax_error < offset || semantic == SIZE_MAX;
    if (!statement_span(source, offset, syntax ? syntax_error : semantic, syntax, &first, program, names)) {
        syntax = !syntax;
        if (!statement_span(source, offset, syntax ? syntax_error : semantic, syntax, &first, program, names)) return NULL;
    }

    char *copy = malloc(source->length);
    if (!copy) return NULL;
    memcpy(copy, source->data, source->length);
    omit_statement(copy, first);
    Source view = {.path = source->path, .data = copy, .length = source->length};
    // A strict parse after a syntax error can identify a second bad line.
    // A partial call at the cursor still needs normal call recovery.
    Program alternative = {.recover_syntax = !syntax, .discover_members = true};
    Diagnostic retry = {0};
    bool ok = lsp_compile_override(server, &view, &alternative, &retry);
    // Bound recovery to one more independent statement. Keep the first
    // result if a failed retry does not reveal any more references.
    if (!ok && retry.code && !symbol_at(&alternative, &view, offset)) {
        bool parse = syntax && same_file(retry.source, &view) && !strncmp(retry.code, "BL1", 3);
        size_t at = parse ? retry.span.start : semantic_error(&retry, &view);
        StatementRepair second;
        bool omit = statement_span(&view, offset, at, parse, &second, &alternative,
                                   names ? &names[1] : NULL);
        if (parse || omit) {
            if (omit) omit_statement(copy, second);
            Program next = {.recover_syntax = true, .discover_members = true};
            Diagnostic last = {0};
            ok = lsp_compile_override(server, &view, &next, &last);
            if ((!omit || separate_binding(&next, &view, offset, second)) &&
                (ok || parse || next.references.count > alternative.references.count)) {
                program_destroy(&alternative);
                alternative = next;
            } else {
                program_destroy(&next);
                ok = false;
                if (omit) {
                    Span restore = second.line;
                    memcpy(copy + restore.start, source->data + restore.start, restore.end - restore.start);
                }
            }
        }
    }
    if ((!ok && alternative.references.count <= program->references.count) ||
        !separate_binding(&alternative, &view, offset, first)) {
        program_destroy(&alternative);
        free(copy);
        return NULL;
    }
    program_destroy(program);
    *program = alternative;
    *source = view;
    return copy;
}

// A missing quote can hide the conversion target inside the value string.
// Restore it before analysis so normal resolution decides whether the target
// is an enum, even when the next argument contains another call.
static char *repair_conversion(Source *source, size_t offset, size_t error)
{
    Span word = word_at(source, offset);
    if (!word.start || source->data[word.start - 1] != '"') return NULL;
    size_t end = offset;
    while (end < source->length && identifier_byte((unsigned char)source->data[end])) ++end;
    size_t next = end;
    while (next < source->length && isspace((unsigned char)source->data[next])) ++next;
    char delimiter = next < source->length ? source->data[next] : 0;
    bool close_call = delimiter != ',' && delimiter != ')';
    if (close_call && delimiter && !memchr(source->data + end, '\n', next - end)) return NULL;

    // Avoid scanning the document for unrelated incomplete literals.
    size_t before = word.start - 1;
    while (before && isspace((unsigned char)source->data[before - 1])) --before;
    if (!before || (source->data[before - 1] != '(' && source->data[before - 1] != '=')) return NULL;
    bool named = source->data[--before] == '=';
    while (before && isspace((unsigned char)source->data[before - 1])) --before;
    const Native *convert = &natives[NATIVE_CONVERT];
    Text expected = named ? convert->parameters[0].name : convert->name;
    if (!text_equal(slice(source, word_at(source, before)), expected)) return NULL;

    CallContext call = enclosing_call(source, offset);
    if (call.open.kind != TOK_LPAREN) return NULL;
    Span callee = call_word(source, call);
    if (!text_equal(slice(source, callee), convert->name)) return NULL;
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token value = lexer_next(&lexer);
    if (named) {
        if (value.kind != TOK_NAME || lexer_next(&lexer).kind != TOK_ASSIGN) return NULL;
        value = lexer_next(&lexer);
    } else if (call.positional || delimiter != ',') {
        return NULL;
    }
    if (value.span.start != word.start - 1 || value.span.end < end) return NULL;
    if (value.kind == TOK_STRING || value.kind == TOK_STRING_START) {
        // A later literal or brace can look like the end of this value. Only
        // intervene when the call terminator was swallowed on the error line.
        size_t prev = value.span.end - 1;
        while (prev > end && isblank((unsigned char)source->data[prev - 1])) --prev;
        if (prev <= end || !strchr(",=([", source->data[prev - 1]) ||
            error < word.start || error > source->length ||
            memchr(source->data + word.start, '\n', error - word.start) ||
            !memchr(source->data + end, ')', value.span.end - end)) return NULL;
    } else if (value.kind != TOK_ERROR) {
        return NULL;
    }
    return insert_closing(source, end, close_call ? "\")" : "\"");
}

// A bare argument at the end of a line can make the next statement
// part of the call. Keep its name intact while resolving earlier locals.
static char *repair_argument(Source *source, size_t offset, size_t *comma, bool signature)
{
    Span word = word_at(source, offset);
    size_t before = word.start;
    while (before && isblank((unsigned char)source->data[before - 1])) --before;
    if (!before || !strchr("(,", source->data[before - 1])) return NULL;
    // A missing final argument can hide every declaration in a nested
    // block. Analyze the call without its trailing comma, then restore
    // the original argument position for contextual suggestions.
    if (source->data[before - 1] == ',' && word.start == offset) {
        size_t cursor = offset;
        while (cursor < source->length && isblank((unsigned char)source->data[cursor])) ++cursor;
        if (cursor < source->length && source->data[cursor] == ')' && enclosing_call(source, offset).call) {
            char *view = malloc(source->length);
            if (!view) return NULL;
            memcpy(view, source->data, source->length);
            *comma = before - 1;
            view[*comma] = ' ';
            source->data = view;
            return view;
        }
    }
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .cursor = word.start, .diag = &diag};
    Token name = lexer_next(&lexer);
    // Before a block terminator an unfinished call can hide local bindings.
    // Analyze just the supplied arguments and keep the original cursor.
    if (signature) {
        if (name.kind != TOK_END || word.start != offset) return NULL;
        CallContext call = enclosing_call(source, offset);
        if (!call.call || call.argument_start != before) return NULL;
        char *view = insert_closing(source, offset, ")");
        if (view && view[before - 1] == ',') {
            *comma = before - 1;
            view[*comma] = ' ';
        }
        return view;
    }
    if (name.kind != TOK_NAME || name.span.start != word.start || name.span.end < offset) return NULL;
    Token next = lexer_next(&lexer);
    if (next.kind != TOK_NAME || !memchr(source->data + name.span.end, '\n', next.span.start - name.span.end)) return NULL;
    CallContext call = enclosing_call(source, word.start);
    if (!call.call || call.argument_start != before) return NULL;
    return insert_closing(source, name.span.end, ")");
}

static void repair_completion(LanguageServer *server, const Source *source, size_t offset,
                              Program *program, Program *before_repair)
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
    // Omitting the line must not also erase a declaration before the cursor.
    const Module *module = find_module(program, source->path);
    const Node *body = function_body(module, offset);
    for (const Node *local = next_local(body, offset); local; local = next_local(local->next, offset)) {
        if (local->span.start >= start) return;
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
        *before_repair = *program;
        *program = alternative;
    } else {
        program_destroy(&alternative);
    }
    free(copy);
}

static bool close_member_call(const Source *source, size_t offset)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = offset};
    Token next = lexer_next(&lexer);
    if (next.kind != TOK_EOF && !memchr(source->data + offset, '\n', next.span.start - offset)) {
        return false;
    }
    // Only close the call before a token that cannot continue its member argument.
    if (next.kind == TOK_NAME) {
        Token after = lexer_next(&lexer);
        if (after.kind != TOK_DECLARE && after.kind != TOK_COLON) return false;
    } else if (next.kind != TOK_EOF && next.kind != TOK_END && next.kind != TOK_ELSE &&
               next.kind != TOK_CATCH && next.kind != TOK_CASE) {
        return false;
    }
    CallContext call = enclosing_call(source, offset);
    return call.call && !call.nested;
}

static bool repair_member(LanguageServer *server, const Source *source, size_t offset, Program *program,
                          OmittedLocals *omitted)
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
    const char *ending = missing_name ? "_()" : "()";
    if (dictionary_key) ending = "_";
    else if (missing_name && close_member_call(source, offset)) ending = "_)";
    Text suffix = text_from_cstr(ending);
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
    // After filling a bare dot, report any remaining syntax error to
    // statement recovery instead of silently losing the function body.
    Program alternative = {.recover_syntax = !missing_name, .discover_members = program->discover_members};
    Diagnostic diag = {0};
    lsp_compile_override(server, &repaired, &alternative, &diag);
    // Completing a member can uncover a different error later in the file.
    char *statement = NULL;
    if (diag.code && !member_receiver(&alternative, source, prefix.start)) {
        size_t syntax = same_file(diag.source, &repaired) && !strncmp(diag.code, "BL1", 3)
                            ? diag.span.start : SIZE_MAX;
        statement = repair_statement(server, &repaired, offset, &alternative, &diag, syntax, omitted);
    }
    receiver = symbol_at(&alternative, source, prefix.start - 1);
    bool found = member_receiver(&alternative, source, prefix.start) != NULL ||
                 (receiver && receiver->kind == SEMANTIC_TYPE);
    if (found) {
        program_destroy(program);
        *program = alternative;
    } else {
        program_destroy(&alternative);
    }
    free(statement);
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
    // At a bare dot in an argument, repair the missing member directly.
    // The original call cannot resolve this receiver before parsing it.
    bool bare_member = is_completion && doc->syntax_error != SIZE_MAX && offset < source.length &&
                       source.data[offset] == ')' && after_member_dot(&source, offset);
    if (bare_member) {
        Program member = {.discover_members = true};
        OmittedLocals hidden = {.original = source};
        if (repair_member(server, &source, offset, &member, &hidden)) {
            completion(server, &member, &source, offset, true, NULL, &hidden, NULL, out);
            program_destroy(&member);
            return true;
        }
    }
    char *closed = NULL;
    size_t comma = SIZE_MAX;
    size_t syntax_error = doc->syntax_error;
    if ((is_completion || is_signature) && syntax_error != SIZE_MAX) {
        if (is_completion) closed = repair_conversion(&source, offset, syntax_error);
        if (closed) syntax_error = SIZE_MAX;
        else {
            closed = repair_argument(&source, offset, &comma, is_signature);
            if (closed && syntax_error >= offset) syntax_error = SIZE_MAX;
        }
    }
    Program program = {.recover_syntax = is_completion || is_signature,
                       .discover_members = is_completion || is_signature || is_hover || is_definition};
    Diagnostic diag = {0};
    bool compiled = closed ? lsp_compile_override(server, &source, &program, &diag) :
                             lsp_compile(server, doc->path, true, &program, &diag);
    const SemanticReference *ref = symbol_at(&program, &source, offset);
    char *repaired = NULL;
    OmittedLocals omitted = {.original = source};
    if (program.discover_members && !ref && (!compiled || syntax_error != SIZE_MAX)) {
        repaired = repair_statement(server, &source, offset, &program, &diag, syntax_error, is_completion ? &omitted : NULL);
        if (repaired) ref = symbol_at(&program, &source, offset);
    }
    if (comma != SIZE_MAX) (repaired ? repaired : closed)[comma] = ',';
    if (is_completion) {
        Program before_repair = {0};
        bool unresolved = !repaired && (omitted.names[0].end || omitted.names[1].end) &&
                          after_member_dot(&source, word_at(&source, offset).start);
        // Retry the same bare member only if statement recovery changed its context.
        bool member = !closed && !unresolved && (!bare_member || repaired) &&
                      repair_member(server, &source, offset, &program, &omitted);
        if (!closed && !unresolved && !member && !ref) {
            repair_completion(server, &source, offset, &program, &before_repair);
        }
        completion(server, &program, &source, offset, !compiled || syntax_error != SIZE_MAX,
                   member ? NULL : ref, &omitted, before_repair.entry ? &before_repair : NULL, out);
        program_destroy(&before_repair);
    } else if (is_signature) {
        signature_help(&program, &source, offset, out);
    } else if (is_hover) {
        hover(out, &program, ref);
    } else if (is_definition) {
        Type builtin = builtin_reference_type(&program, ref);
        if (ref && ref->target) {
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
    free(repaired);
    free(closed);
    program_destroy(&program);
    return true;
}

// A bare library name or trailing dot may put the parser diagnostic on the
// next line. Check an actual library member in a temporary expression instead.
// type() accepts a function value in both a statement and an initializer, so
// there is no need to guess a call signature. Only the import edit is returned.
static char *unfinished_import(Source *source, size_t start, size_t end, Span *receiver)
{
    // The cursor may be on the receiver, on its member, or in the empty
    // parentheses inserted by the editor. Never consume supplied arguments.
    size_t at = end;
    if (at && source->data[at - 1] == ')') --at;
    if (at && source->data[at - 1] == '(') --at;
    while (at < source->length && identifier_byte((unsigned char)source->data[at])) ++at;
    Span name = word_at(source, at);
    if (after_member_dot(source, name.start)) name = word_at(source, name.start - 1);
    if (name.start == name.end || start < name.start || after_member_dot(source, name.start)) return NULL;
    const NativeLibrary *library = native_library(slice(source, name));
    if (!library) return NULL;
    NativeLibraryFunction member = native_library_function_at(library, 0);
    at = name.end;
    if (at < source->length && source->data[at] == '.') {
        size_t from = ++at;
        while (at < source->length && identifier_byte((unsigned char)source->data[at])) ++at;
        if (at > from) {
            Text field = slice(source, (Span){from, at});
            NativeId id = native_library_function(library, field);
            if (id == NATIVE_COUNT) return NULL;
            member = (NativeLibraryFunction){id, field};
            if (at < source->length && source->data[at] == '(') {
                ++at;
                if (at < source->length && source->data[at] == ')') ++at;
                else if (at < source->length && source->data[at] != '\r' && source->data[at] != '\n') return NULL;
            } else if (end <= name.end) return NULL;
        }
    } else {
        // Whitespace and comments are legal before a member access.
        Diagnostic diag = {0};
        Lexer lexer = {.source = source, .diag = &diag, .cursor = at};
        if (lexer_next(&lexer).kind == TOK_DOT) return NULL;
    }
    if (end > at || (at < source->length && !strchr(" \t\r\n),]}", source->data[at]))) return NULL;
    if (member.id == NATIVE_COUNT) return NULL;

    size_t length = sizeof("type(.)") - 1 + library->name.length + member.name.length;
    if (source->length > SIZE_MAX - length) return NULL;
    char *copy = malloc(source->length + length);
    if (!copy) return NULL;
    memcpy(copy, source->data, name.start);
    snprintf(copy + name.start, length + 1, "type(%.*s.%.*s)", (int)library->name.length,
             library->name.data, (int)member.name.length, member.name.data);
    memcpy(copy + name.start + length, source->data + at, source->length - at);
    source->data = copy;
    source->length = source->length - (at - name.start) + length;
    receiver->start = name.start + sizeof("type(") - 1;
    receiver->end = receiver->start + library->name.length;
    return copy;
}

static bool requested_import(Heap *heap, Value params, Source *source, Span *span, char **repair)
{
    Value context = wire_get(heap, params, "context");
    Value only = wire_get(heap, context, "only");
    bool quick = !wire_count(heap, only);
    for (size_t i = 0; i < wire_count(heap, only); ++i) {
        if (equals(wire_text(wire_at(heap, only, i)), "quickfix")) quick = true;
    }
    Value requested = wire_get(heap, params, "range");
    size_t start, end;
    if (!quick || !editor_offset(source, wire_get(heap, requested, "start"), heap, &start) ||
        !editor_offset(source, wire_get(heap, requested, "end"), heap, &end) || start > end) return false;

    *repair = unfinished_import(source, start, end, span);
    if (*repair) return true;

    Value diagnostics = wire_get(heap, context, "diagnostics");
    for (size_t i = 0; i < wire_count(heap, diagnostics); ++i) {
        Value item = wire_at(heap, diagnostics, i);
        Value range = wire_get(heap, item, "range");
        if (equals(wire_text(wire_get(heap, item, "code")), "BL2002") &&
            equals(wire_text(wire_get(heap, item, "source")), "blit") &&
            editor_offset(source, wire_get(heap, range, "start"), heap, &span->start) &&
            editor_offset(source, wire_get(heap, range, "end"), heap, &span->end) &&
            span->start < span->end && span->end >= start && span->start <= end) return true;
    }
    return false;
}

// Keep header comments, aliases, and project imports intact. Insert into the
// leading native group without moving comments or crossing a region boundary.
static size_t import_position(const Source *source, const Module *module, Text name)
{
    const Node *node = module->statements;
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag};
    size_t first = lexer_next(&lexer).span.start;
    size_t at = first;
    while (at && (source->data[at - 1] == ' ' || source->data[at - 1] == '\t')) --at;
    if (first < node->span.start) return at;
    for (; node && node->kind == AST_IMPORT && !node->as.import.quoted; node = node->next) {
        Text other = node->as.import.path;
        if (!native_library(other)) break;
        int order = memcmp(name.data, other.data, name.length < other.length ? name.length : other.length);
        if (order < 0 || (!order && name.length < other.length)) break;
        const char *line = memchr(source->data + node->span.end, '\n', source->length - node->span.end);
        if (!line || (node->next && node->next->span.start < (size_t)(line - source->data))) break;
        at = (size_t)(line - source->data) + 1;
        lexer.cursor = node->span.end;
        if (node->next && lexer_next(&lexer).span.start < node->next->span.start) break;
    }
    return at;
}

static NativeId import_candidate(const Source *source, const Module *module, Span receiver,
                                 bool unfinished, size_t *member_offset)
{
    Text name = slice(source, receiver);
    const NativeLibrary *library = native_library(name);
    if (!library || !module || !module->statements || module_symbol(module, name) || module_import(module, name)) {
        return NATIVE_COUNT;
    }
    for (const Import *it = module->imports; it; it = it->next) {
        if (it->library == library) return NATIVE_COUNT;
    }
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = receiver.end};
    if (lexer_next(&lexer).kind != TOK_DOT) return NATIVE_COUNT;
    Token member = lexer_next(&lexer);
    if (member.kind != TOK_NAME || (!unfinished && lexer_next(&lexer).kind != TOK_LPAREN)) return NATIVE_COUNT;
    if (member_offset) *member_offset = member.span.start;
    return native_library_function(library, token_text(source, member));
}

// Analysis can stop before the cursor or before recording later bindings.
// For a partial check, require a real receiver token (not a comment or
// string) and reject any other occurrence that could declare this name.
static bool only_module_uses(const Source *source, Span receiver)
{
    Text name = slice(source, receiver);
    bool found = false;
    TokenKind previous = TOK_EOF;
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag};
    for (;;) {
        Token token = lexer_next(&lexer);
        if (diag.code) return false;
        if (token.kind == TOK_EOF) return found;
        // A qualified field or a type annotation cannot introduce a binding.
        bool qualified = previous == TOK_DOT || previous == TOK_COLON || previous == TOK_ARROW;
        if (!qualified && token.kind == TOK_NAME && text_equal(name, token_text(source, token))) {
            if (same_span(token.span, receiver)) found = true;
            token = lexer_next(&lexer);
            if (token.kind != TOK_DOT) return false;
        }
        previous = token.kind;
    }
}

static void import_action(LanguageServer *server, const EditorDocument *doc, const Source *source,
                          const Program *program, Span receiver, bool unfinished, WireOutput *out)
{
    const Module *module = find_module(program, source->path);
    size_t member;
    NativeId id = import_candidate(source, module, receiver, unfinished, &member);
    if (id == NATIVE_COUNT) return;

    Text name = slice(source, receiver);
    size_t at = import_position(source, module, name);
    const char *lf = memchr(source->data, '\n', source->length);
    bool crlf = lf && lf > source->data && lf[-1] == '\r';
    if (at > receiver.start) return;

    // The compiler stops at the first missing receiver. Validate further
    // independent native calls in the same temporary buffer, one distinct
    // library per pass. Only the requested import goes into the editor.
    Source changed = *source;
    char *copy = NULL;
    Text next = name;
    size_t added = 0;
    Program check = {0};
    bool compiled = false;
    bool partial = false;
    for (;;) {
        size_t length = sizeof("import ") - 1 + next.length + (crlf ? 2 : 1);
        if (changed.length > SIZE_MAX - length) break;
        char *buffer = malloc(changed.length + length);
        if (!buffer) break;
        size_t insert = at + added;
        memcpy(buffer, changed.data, insert);
        snprintf(buffer + insert, length + 1, "import %.*s%s", (int)next.length, next.data, crlf ? "\r\n" : "\n");
        memcpy(buffer + insert + length, changed.data + insert, changed.length - insert);
        free(copy);
        copy = buffer;
        changed.data = copy;
        changed.length += length;
        if (!added) added = length;
        member += length;

        Diagnostic diag = {0};
        compiled = lsp_compile_override(server, &changed, &check, &diag);
        if (compiled || !diag.code || !same_file(diag.source, &changed)) break;
        const Module *current = find_module(&check, source->path);
        bool binding_error = !strcmp(diag.code, "BL2002");
        if (!binding_error || import_candidate(&changed, current, diag.span, false, NULL) == NATIVE_COUNT) {
            // A typed function may still need a return. An unfinished
            // expression can also have a different type than its probe.
            bool type_error = !strcmp(diag.code, "BL2001");
            const Import *import = current ? module_import(current, name) : NULL;
            partial = ((unfinished && (type_error || binding_error)) ||
                       (type_error && diag.span.start == diag.span.end)) &&
                      import && import->library == native_library(name) && only_module_uses(source, receiver);
            break;
        }
        next = slice(&changed, diag.span);
        program_destroy(&check);
    }
    if (compiled || partial) {
        const SemanticReference *ref = symbol_at(&check, &changed, member);
        bool valid = ref ? ref->native && ref->kind == SEMANTIC_FUNCTION && ref->callable == id :
                           partial && unfinished;
        // Imports take precedence over ordinary bindings, including parameters
        // in other functions. Never silently redirect an existing receiver.
        for (size_t i = 0; valid && i < check.references.count; ++i) {
            const SemanticReference *binding = &check.references.data[i];
            if (binding->declaration && binding->visible_until &&
                same_file(binding->source, source) && text_equal(binding->name, name)) valid = false;
        }
        if (valid) {
            wire_raw(out, "{\"title\":\"Import ");
            wire_append(out, name);
            wire_raw(out, "\",\"kind\":\"quickfix\",\"edit\":{\"documentChanges\":[{\"textDocument\":{\"uri\":");
            wire_string(out, wire_text(doc->uri));
            wire_raw(out, ",\"version\":");
            wire_int(out, doc->version);
            wire_raw(out, "},\"edits\":[{\"range\":");
            editor_range(out, source, (Span){at, at});
            wire_raw(out, ",\"newText\":");
            wire_string(out, (Text){copy + at, added});
            wire_raw(out, "}]}]}}");
        }
    }
    program_destroy(&check);
    free(copy);
}

void lsp_code_actions(LanguageServer *server, const EditorDocument *doc, Heap *heap, Value params, WireOutput *out)
{
    Source source = lsp_source(doc);
    wire_raw(out, "[");
    Span receiver;
    char *repair = NULL;
    if (requested_import(heap, params, &source, &receiver, &repair)) {
        Program current = {0};
        Diagnostic issue = {0};
        bool compiled = repair ? lsp_compile_override(server, &source, &current, &issue) :
                                 lsp_compile(server, doc->path, true, &current, &issue);
        if (!compiled && issue.code && same_file(issue.source, &source)) {
            // A cursor request can follow another unfinished statement.
            // Diagnostic-based fixes still require the exact current span.
            bool binding_error = !strcmp(issue.code, "BL2002");
            if (repair ? binding_error || !strcmp(issue.code, "BL2001") :
                         binding_error && same_span(issue.span, receiver)) {
                import_action(server, doc, &source, &current, receiver, repair != NULL, out);
            }
        }
        program_destroy(&current);
        free(repair);
    }
    wire_raw(out, "]");
}
