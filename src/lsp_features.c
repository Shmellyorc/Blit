#include "language_server.h"
#include "blueprint_analysis.h"
#include "file_system.h"
#include "formatter.h"
#include "paths.h"
#include "ui.h"
#include "ui_blueprint_project.h"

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
            (ref->span.end - ref->span.start < best->span.end - best->span.start)) {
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

static void hover(WireOutput *out, const Program *program, const SemanticReference *ref)
{
    if (!ref) {
        wire_raw(out, "null");
        return;
    }
    WireOutput label = {0};
    if (ref->callable != NO_INDEX) {
        Signature sig = signature(program, ref->callable, ref->native);
        sig.enum_conversion = ref->enum_conversion;
        signature_label(&label, program, ref->name, sig);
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
        if (blueprint_origin_known(ref->blueprint)) {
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
    size_t edit_end;
    CompletionNames names;
    bool any;
    bool fold_prefix;
} Completion;

static bool completion_prefix(const Completion *list, Text name)
{
    Text prefix = slice(list->source, list->prefix);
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

static void complete(Completion *list, Text name, int kind, const char *detail)
{
    if (!name.length || !completion_prefix(list, name)) {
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
    wire_string(list->out, name);
    wire_raw(list->out, ",\"kind\":");
    wire_int(list->out, kind);
    if (detail) {
        wire_raw(list->out, ",\"detail\":");
        wire_cstr(list->out, detail);
    }
    wire_raw(list->out, ",\"textEdit\":{\"range\":");
    Span edit = list->prefix;
    if (list->edit_end) {
        edit.end = list->edit_end;
    }
    editor_range(list->out, list->source, edit);
    wire_raw(list->out, ",\"newText\":");
    wire_string(list->out, name);
    wire_raw(list->out, "}}");
    list->any = true;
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

static void complete_typed_members(Completion *list, const Program *program, Type type, unsigned ui_kind)
{
    const RecordShape *shape = types_shape(&program->types, type);
    if (shape) {
        for (size_t i = 0; i < shape->count; ++i) {
            complete(list, shape->fields[i].name, 5, types_name(&program->types, shape->fields[i].type));
        }
    }
    for (size_t i = 0;; ++i) {
        NativeMember member = native_member_at(type, i);
        if (!member.name.length) {
            break;
        }
        if (member.type == TYPE_SIGNAL && ui_kind && !ui_event_supported((UiKind)(ui_kind - 1), (UiEvent)i)) {
            continue;
        }
        const char *detail = type_base(type) == TYPE_UI_NODE && member.type == TYPE_SIGNAL && !ui_kind ? "signal (depends on control)" :
                             types_name(&program->types, member.type);
        complete(list, member.name, member.type == TYPE_FN ? 2 : 5, detail);
    }
}

static void complete_blueprint_references(Completion *list, BlueprintOrigin origin, bool member)
{
    if (!blueprint_origin_known(origin)) return;
    const UiBlueprint *index = &origin.asset->index;
    for (uint32_t i = ui_blueprint_scope_begin(index, origin.node);
         i < index->ref_count && index->refs[i].scope == origin.node; ++i) {
        UiBlueprintReference reference = index->refs[i];
        Text name = index->strings[reference.name];
        if (!member || editor_identifier(name))
            complete(list, name, 5, ui_control_names[origin.asset->kinds[reference.node]].data);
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
        complete(list, natives[id].name, 2, types_name(&program->types, natives[id].result));
    }
}

static bool followed_by_declaration(const Source *source, size_t offset)
{
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = offset};
    return lexer_next(&lexer).kind == TOK_DECLARE;
}

static void complete_members(Completion *list, const Program *program, const Module *module)
{
    const SemanticReference *access = member_receiver(program, list->source, list->prefix.start);
    if (access) {
        if (access->receiver_type == TYPE_UI_REFS) complete_blueprint_references(list, access->receiver_blueprint, true);
        else complete_typed_members(list, program, access->receiver_type,
                                     blueprint_ui_kind(access->receiver_blueprint, access->receiver_ui_kind));
        return;
    }
    size_t operator = list->prefix.start - 1;
    Span receiver = word_at(list->source, operator);
    Text name = slice(list->source, receiver);
    bool qualified = receiver.start && list->source->data[receiver.start - 1] == '.';
    const Import *import = module && !qualified ? module_import(module, name) : NULL;
    if (import && import->library) {
        for (size_t i = 0;; ++i) {
            NativeId id = native_library_function_at(import->library, i);
            if (id == NATIVE_COUNT) {
                break;
            }
            complete(list, natives[id].name, 3, types_name(&program->types, natives[id].result));
        }
        size_t count;
        const NativeConstant *constants = native_library_constants(import->library, &count);
        for (size_t i = 0; i < count; ++i) {
            complete(list, constants[i].name, 21, types_name(&program->types, value_type(constants[i].value)));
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
    if (!qualified && text_equal(name, natives[NATIVE_COLOR].name) &&
        ((!ref && !symbol) || (ref && ref->native && ref->callable == NATIVE_COLOR))) {
        complete(list, natives[NATIVE_COLOR_FROM_HSV].name, 3, "color");
        return;
    }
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
                    complete(list, factory->name, 3, types_name(&program->types, sig.result));
                }
            }
        }
        return;
    }
    Type type = ref ? ref->type : symbol ? symbol->type : TYPE_INFER;
    BlueprintOrigin origin = ref ? ref->blueprint :
        symbol && symbol->blueprint ? symbol->blueprint->origin : (BlueprintOrigin){0};
    if (type == TYPE_UI_REFS) complete_blueprint_references(list, origin, true);
    else complete_typed_members(list, program, type, blueprint_ui_kind(origin, 0));
}

static bool complete_blueprint_index(Completion *list, const Program *program, size_t offset)
{
    const Source *source = list->source;
    size_t quote = offset;
    while (quote && identifier_byte((unsigned char)source->data[quote - 1])) --quote;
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
    else if (qualified && equals(slice(source, receiver), "refs")) {
        Span node = word_at(source, receiver.start - 1);
        bool nested = node.start && source->data[node.start - 1] == '.';
        ref = receiver_reference(program, source, node, nested);
        if (ref && ref->type == TYPE_UI_NODE) origin = ref->blueprint;
        symbol = !ref && !nested && module ? module_symbol(module, slice(source, node)) : NULL;
        if (symbol && symbol->type == TYPE_UI_NODE && symbol->blueprint) origin = symbol->blueprint->origin;
    }
    if (!origin.asset) return false;
    list->prefix = (Span){quote, offset};
    size_t end = offset;
    while (end < source->length && identifier_byte((unsigned char)source->data[end])) ++end;
    list->edit_end = end;
    complete_blueprint_references(list, origin, false);
    return true;
}

static void complete_blueprint_path(Completion *list, const Program *program, size_t quote, size_t offset)
{
    if (!program->root) return;
    size_t leaf = quote;
    for (size_t i = quote; i < offset; ++i) {
        char c = list->source->data[i];
        if (c == '\\' || c == '{' || c == '}') return;
        if (c == '/') leaf = i + 1;
    }
    Text directory = leaf == quote ? text_from_cstr(".") : slice(list->source, (Span){quote, leaf});
    char *candidate = NULL;
    if (path_project(program->root, directory, &candidate)) return;
    char *actual = path_real(candidate, true);
    free(candidate);
    if (actual && path_contains(program->root, actual)) {
        list->prefix = (Span){leaf, offset};
        size_t end = offset;
        Source const *source = list->source;
        while (end < source->length && source->data[end] != '"' && source->data[end] != '/' &&
               source->data[end] != '\r' && source->data[end] != '\n') ++end;
        list->edit_end = end;
        FileNames entries = {0};
        if (!file_list(actual, &entries)) {
            for (size_t i = 0; i < entries.count; ++i) {
                const char *entry = entries.data[i];
                if (entry[0] == '.' || strpbrk(entry, "\"\\{}")) continue;
                Text name = text_from_cstr(entry);
                char *path = path_combine(actual, name);
                FileInfo info;
                if (path && !file_info_nofollow(path, &info)) {
                    if (info.kind == FILE_DIRECTORY) complete(list, name, 19, "folder");
                    else if (info.kind == FILE_REGULAR && ui_blueprint_path(name))
                        complete(list, name, 17, "UI blueprint");
                }
                free(path);
            }
        }
        file_names_destroy(&entries);
    }
    free(actual);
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

static bool complete_string_argument(Completion *list, const Program *program, const Module *module, size_t offset);

static void completion(LanguageServer *server, const Program *program, const Source *source,
                       size_t offset, WireOutput *out)
{
    wire_raw(out, "[");
    Completion list = {.out = out, .source = source, .prefix = word_at(source, offset)};
    const Module *module = find_module(program, source->path);
    if (!complete_import(&list, server, offset) && !complete_blueprint_index(&list, program, offset) &&
        !complete_string_argument(&list, program, module, offset)) {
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
            for (TokenKind kind = TOK_CONST; kind <= TOK_CASE; ++kind) {
                complete(&list, text_from_cstr(token_name(kind)), 14, NULL);
            }
        }
    }
    free(list.names.data);
    wire_raw(out, "]");
}

typedef struct {
    Token open;
    size_t argument;
    size_t argument_start;
    bool call;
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
            ++stack[depth - 1].argument;
            stack[depth - 1].argument_start = token.span.end;
        }
        previous = token.kind;
    }
    while (depth) {
        CallContext context = stack[--depth];
        if (context.call) {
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
    return call.argument < sig.count ? call.argument : sig.count - 1;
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
        const Import *import = module && word.start && source->data[word.start - 1] == '.' ?
            module_import(module, slice(source, word_at(source, word.start - 1))) : NULL;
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
        } else {
            for (size_t i = 0; callable == NO_INDEX && native_builtin_at(i) != NATIVE_COUNT; ++i) {
                NativeId id = native_builtin_at(i);
                if (text_equal(natives[id].name, name)) {
                    callable = id;
                    native = true;
                }
            }
        }
    }
    Signature result = signature(program, callable, native);
    result.enum_conversion = ref ? ref->enum_conversion : TYPE_INFER;
    return result;
}

static bool complete_string_argument(Completion *list, const Program *program, const Module *module, size_t offset)
{
    const Source *source = list->source;
    size_t quote = offset;
    while (quote && source->data[quote - 1] != '"' && source->data[quote - 1] != '\n') {
        --quote;
    }
    if (!quote || source->data[quote - 1] != '"' || offset - quote >= 4096) {
        return false;
    }
    CallContext call = enclosing_call(source, offset);
    if (call.open.kind != TOK_LPAREN || call.argument_start >= quote) {
        return false;
    }
    Diagnostic diag = {0};
    Lexer lexer = {.source = source, .diag = &diag, .cursor = call.argument_start};
    Token first = lexer_next(&lexer);
    if (first.kind == TOK_NAME && lexer_next(&lexer).kind == TOK_ASSIGN) {
        first = lexer_next(&lexer);
    }
    if (first.span.start + 1 != quote || (first.kind != TOK_STRING && first.kind != TOK_ERROR)) {
        return false;
    }
    Signature sig = call_signature(program, source, module, call_word(source, call));
    if (!sig.native || !sig.count || sig.count == NO_INDEX) {
        return false;
    }
    size_t parameter = active_parameter(source, call, sig, offset);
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
    NativeId callable = (NativeId)(sig.native - natives);
    if ((callable == NATIVE_UI_LOAD || callable == NATIVE_UI_BLUEPRINT) && parameter == 0) {
        complete_blueprint_path(list, program, quote, offset);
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
    for (size_t i = 0; i < program->references.count; ++i) {
        const SemanticReference *ref = &program->references.data[i];
        if (!same_target(ref, selected) || (!include_declaration && ref->declaration)) {
            continue;
        }
        if (!add_edit(edits, ref)) {
            return false;
        }
        if (!rename.length) {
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
    if (ok && !edits.conflict && root && (ref->exported || ref->kind == SEMANTIC_VALUE ||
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
    Program alternative = {0};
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
    Program alternative = {.recover_syntax = true};
    Diagnostic diag = {0};
    lsp_compile_override(server, &repaired, &alternative, &diag);
    const SemanticReference *receiver = symbol_at(&alternative, source, prefix.start - 1);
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
    Program program = {.recover_syntax = is_completion || is_signature};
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
        hover(out, &program, ref);
    } else if (is_definition) {
        if (ref && ref->blueprint_line && blueprint_origin_known(ref->blueprint)) {
            if (server->blueprint_documents) {
                editor_blueprint_location(out, ref->blueprint.asset->file, ref->blueprint_line - 1,
                                          ref->blueprint_line > 1 ? ref->name.length : 0);
            } else {
                Source asset = {.path = ref->blueprint.asset->file};
                editor_location(out, &asset, (Span){0});
            }
        } else if (ref && ref->target) {
            editor_location(out, ref->target, ref->target_span);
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
