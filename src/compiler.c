#include "program.h"
#include "paths.h"
#include "asset_paths.h"
#include "game_value.h"
#include "date.h"
#include "file_system.h"

#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

typedef struct Local {
    Text name;
    Span declaration;
    size_t analysis_index;
    size_t debug_index;
    Type type;
    uint32_t reg;
    uint32_t callable;
    bool constant;
    Text literal;
    struct Local *next;
} Local;

typedef struct JumpPatch {
    uint32_t ip;
    struct JumpPatch *next;
} JumpPatch;

typedef struct Loop {
    JumpPatch *breaks;
    JumpPatch *continues;
    struct Loop *parent;
    const Node *source;
    uint32_t source_peak;
    uint32_t receiver_moves;
    uint32_t scope_depth;
} Loop;

typedef struct {
    const Node *source;
    uint32_t callee;
} SaveInput;

typedef struct InputGuard {
    const Node *source;
    uint32_t callee, peak, guards;
    uint8_t argument;
    bool inside_receiver;
} InputGuard;

typedef struct Compiler {
    Program *program;
    struct Compiler *parent;
    Function *fn;
    Diagnostic *diag;
    Local *locals;
    Local *scope_start;
    const Parameter *pending_defaults;
    Loop *loop;
    SaveInput save;
    InputGuard *input;
    const Node *discarded_call;
    uint32_t next_reg;
    uint32_t scope_depth;
    unsigned defer_depth;
} Compiler;

typedef struct {
    Local *locals;
    Local *outer_scope;
    uint32_t mark;
} LexicalScope;

typedef struct {
    Type type;
    Type call_result;
    uint32_t callable;
    uint32_t receiver;
    bool bound_receiver;
    bool native;
    bool constant;
    bool allocates_root;
    const NativeDiscard *discard;
    Value value;
    Text literal;
} Expr;

typedef struct {
    Text name;
    Type type;
    uint32_t slot;
    uint32_t callable;
    size_t declaration_ref;
    bool global;
    bool constant;
    bool captured;
    const Source *source;
    Span declaration;
    bool exported;
    Text literal;
} Binding;

typedef enum {
    CALL_PLAIN, CALL_DEFERRED, CALL_AWAITED,
} CallMode;

static Expr compile_expression(Compiler *c, const Node *node, uint32_t result);
static Expr compile_access(Compiler *c, const Node *node, uint32_t dst, bool called);
static Expr compile_expected(Compiler *c, const Node *node, uint32_t result, Type expected);
static bool compile_statements(Compiler *c, const Node *node, bool module_scope);
static const Symbol *nominal_receiver(Compiler *c, const Node *node);
static uint32_t add_function(Program *program, Module *module, const Node *node, Diagnostic *diag);
static bool compile_function(Program *program, Function *fn, Diagnostic *diag, Compiler *parent);

static bool symbol_definition(Program *program, Diagnostic *diag, Symbol *symbol)
{
    if (!program->analyze) {
        return true;
    }
    const Source *source = &symbol->module->source;
    symbol->analysis_index = program->references.count;
    SemanticKind kind = symbol->global == NO_INDEX ? SEMANTIC_TYPE :
                        symbol->function != NO_INDEX ? SEMANTIC_FUNCTION : SEMANTIC_VALUE;
    return program_reference(program, diag, (SemanticReference){.source = source,
        .span = symbol->span, .target = source, .target_span = symbol->span, .name = symbol->name,
        .type = symbol->type, .kind = kind, .callable = symbol->function,
        .declaration = true, .exported = symbol->exported});
}

static bool import_reference(Program *program, Diagnostic *diag, const Source *source,
                             const Import *import, Span span)
{
    const Node *decl = import->declaration;
    bool explicit_alias = decl->as.import.alias.length != 0;
    const Source *destination = explicit_alias ? source : import->module ? &import->module->source : NULL;
    return program_reference(program, diag, (SemanticReference){.source = source,
        .span = span, .target = destination, .target_span = decl->as.import.alias_span,
        .name = import->alias, .kind = explicit_alias ? SEMANTIC_MODULE : SEMANTIC_IMPORT_PATH,
        .callable = NO_INDEX, .native = !explicit_alias && import->library != NULL});
}

static const Symbol *type_symbol(const Module *module, const TypeReference *reference, const Import *import)
{
    const Module *target = reference->qualifier.length ? (import ? import->module : NULL) : module;
    const Symbol *symbol = target ? module_symbol(target, reference->name) : NULL;
    return symbol && symbol->global == NO_INDEX && (!reference->qualifier.length || symbol->exported) ? symbol : NULL;
}

static Type resolve_type(Program *program, const Module *module, Diagnostic *diag, Type type);

static Type resolve_type_symbol(Program *program, const Module *module, Diagnostic *diag, Type type,
                                const Symbol **resolved_symbol)
{
    const TypeReference *reference = types_get_reference(&program->types, type);
    if (reference) {
        const Import *import = reference->qualifier.length ? module_import(module, reference->qualifier) : NULL;
        if (program->analyze && import &&
            !import_reference(program, diag, &module->source, import,
                (Span){reference->span.start, reference->span.start + reference->qualifier.length})) {
            return TYPE_INFER;
        }
        const NativeEnum *enumeration = import && import->library ? native_enum_group(import->library, reference->name) : NULL;
        if (enumeration) {
            Span name = {reference->span.end - reference->name.length, reference->span.end};
            if (program->analyze && !program_reference(program, diag, (SemanticReference){.source = &module->source,
                .span = name, .name = reference->name, .type = enumeration->type,
                .kind = SEMANTIC_TYPE, .callable = NO_INDEX})) {
                return TYPE_INFER;
            }
            return enumeration->type;
        }
        const Symbol *symbol = type_symbol(module, reference, import);
        if (symbol) {
            if (resolved_symbol) *resolved_symbol = symbol;
            Span name = {reference->span.end - reference->name.length, reference->span.end};
            if (program->analyze && !program_reference(program, diag, (SemanticReference){.source = &module->source,
                .span = name, .target = &symbol->module->source, .target_span = symbol->span, .name = symbol->name,
                .type = symbol->type, .kind = SEMANTIC_TYPE, .callable = NO_INDEX, .exported = symbol->exported})) {
                return TYPE_INFER;
            }
            return symbol->type;
        }
        if (program->recover_analysis && !resolved_symbol) return TYPE_ANY;
        diagnostic_set(diag, &module->source, reference->span, "BL2001", "unknown type '%.*s'",
                       (int)reference->name.length, reference->name.data);
        return TYPE_INFER;
    }
    if (type < TYPE_BUILTIN_COUNT || types_shape(&program->types, type)) {
        return type;
    }
    Type base = type_base(type);
    if (base != TYPE_ARRAY && base != TYPE_DICT) {
        return type;
    }
    Type element = types_element(&program->types, type);
    Type resolved = resolve_type(program, module, diag, element);
    Type key = types_key(&program->types, type);
    Type resolved_key = base == TYPE_DICT ? resolve_type(program, module, diag, key) : key;
    if (resolved == TYPE_INFER || (base == TYPE_DICT && resolved_key == TYPE_INFER)) {
        return TYPE_INFER;
    }
    Type key_kind = type_base(resolved_key);
    if (base == TYPE_DICT && (key_kind == TYPE_SIGNAL || key_kind == TYPE_FN || key_kind == TYPE_RANDOM_GENERATOR ||
                             key_kind == TYPE_FILE || key_kind == TYPE_ARCHIVE || key_kind == TYPE_TIMER ||
                             key_kind == TYPE_CHECKED_BINARY || key_kind == TYPE_SPATIAL_INDEX || key_kind == TYPE_PRELOAD_BATCH ||
                             key_kind == TYPE_IMAGE || key_kind == TYPE_CANVAS || key_kind == TYPE_CAMERA ||
                             key_kind == TYPE_FONT || key_kind == TYPE_PHYSICS_WORLD || key_kind == TYPE_PHYSICS_BODY ||
                             key_kind == TYPE_PHYSICS_JOINT || key_kind == TYPE_SOUND || key_kind == TYPE_VOICE ||
                             key_kind == TYPE_ANIMATION || key_kind == TYPE_ANIMATOR || key_kind == TYPE_TWEEN ||
                             key_kind == TYPE_TILEMAP || key_kind == TYPE_TILE_COLLISION || key_kind == TYPE_TILE_WORLD ||
                             key_kind == TYPE_ROOM_STREAM || key_kind == TYPE_TILE_ROOM ||
                             key_kind == TYPE_PATH_GRID || key_kind == TYPE_PARTICLE_EMITTER ||
                             key_kind == TYPE_SCENE ||
                             key_kind == TYPE_NET_HOST || key_kind == TYPE_NET_PEER || key_kind == TYPE_SOCKET ||
                             key_kind == TYPE_HTTP_REQUEST || key_kind == TYPE_WEBSOCKET ||
                             key_kind == TYPE_ARRAY || key_kind == TYPE_DICT)) {
        diagnostic_set(diag, &module->source, (Span){0}, "BL2001",
                       "dictionary keys require immutable scalar types");
        return TYPE_INFER;
    }
    if (element == resolved && key == resolved_key) {
        return type;
    }
    Type result = base == TYPE_ARRAY ? types_array(&program->types, resolved) :
        types_dict(&program->types, resolved_key, resolved);
    if (result == TYPE_INFER) {
        diagnostic_set(diag, &module->source, (Span){0}, "BL0001", "cannot allocate collection type");
    }
    return result;
}

static Type resolve_type(Program *program, const Module *module, Diagnostic *diag, Type type)
{
    return resolve_type_symbol(program, module, diag, type, NULL);
}

static bool error(Compiler *c, Span span, const char *code, const char *format, ...)
{
    char message[512];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    diagnostic_set(c->diag, &c->fn->module->source, span, code, "%s", message);
    return false;
}

static bool warn_discard(Compiler *c, Span span, Expr result)
{
    const NativeDiscard *discard = result.discard;
    if ((!result.allocates_root && (!discard || discard->silent)) || c->diag->code) {
        return !c->diag->code;
    }
    Diagnostic warning = {.warning = true};
    if (discard) {
        bool dictionary = discard->kind == VALUE_DICT;
        warning.help = dictionary ? "Keep the dictionary in a variable and free it when finished." :
            discard->unpacked_array ? "Keep the array in a variable and free it when finished." :
            "Keep the bytes in a variable and free them when finished, or pass them to a byte consumer.";
        diagnostic_set(&warning, &c->fn->module->source, span, "BL2004",
                       "unused %s result. Blit releases the returned %s", discard->name,
                       dictionary ? "dictionary" : discard->unpacked_array ? "array" : "bytes");
    } else {
        warning.help = "Keep the returned owner and free it when it is no longer needed.";
        diagnostic_set(&warning, &c->fn->module->source, span, "BL2003",
                       "discarded collection allocation may leak; store, adopt or free the result");
    }
    return VECTOR_PUSH(&c->program->warnings, warning) ||
        error(c, span, "BL0001", "out of memory");
}

static void *allocate(Compiler *c, Span span, size_t size)
{
    void *memory = arena_alloc(&c->program->arena, size);
    if (!memory) {
        error(c, span, "BL0001", "out of memory");
    }
    return memory;
}

static uint32_t next_ip(const Compiler *c)
{
    return (uint32_t)c->fn->instructions.count;
}

static uint32_t emit(Compiler *c, Span span, Opcode op, uint32_t a, uint32_t b, uint32_t d,
                     TokenKind operation)
{
    uint32_t ip = next_ip(c);
    if (ip >= NO_INDEX - 1) {
        error(c, span, "BL2002", "function contains too many instructions");
        return NO_INDEX;
    }
    Instruction ins = {a, b, d, (uint8_t)op, (uint8_t)operation, false};
    if (!VECTOR_PUSH(&c->fn->instructions, ins) || !VECTOR_PUSH(&c->fn->spans, span)) {
        error(c, span, "BL0001", "out of memory");
        return NO_INDEX;
    }
    return ip;
}

static uint32_t instruction(Compiler *c, Span span, Opcode op, uint32_t a, uint32_t b, uint32_t d)
{
    return emit(c, span, op, a, b, d, TOK_ERROR);
}

static void patch(Compiler *c, uint32_t ip, uint32_t destination)
{
    if (ip == NO_INDEX) {
        return;
    }
    Instruction *ins = &c->fn->instructions.data[ip];
    if (ins->op == OP_JUMP || ins->op == OP_JUMP_UNWIND || ins->op == OP_DEFER_BLOCK) {
        ins->a = destination;
    } else {
        ins->b = destination;
    }
}

static uint32_t reg(Compiler *c, Span span)
{
    if (c->next_reg == NO_INDEX) {
        error(c, span, "BL2002", "function uses too many registers");
        return NO_INDEX;
    }
    uint32_t result = c->next_reg++;
    if (c->input && c->next_reg > c->input->peak) c->input->peak = c->next_reg;
    if (c->loop && c->loop->source && c->next_reg > c->loop->source_peak) {
        c->loop->source_peak = c->next_reg;
    }
    if (c->next_reg > c->fn->register_count) {
        c->fn->register_count = c->next_reg;
    }
    return result;
}

static Expr expression_type(Type type)
{
    return (Expr){.type = type, .callable = NO_INDEX};
}

static Text literal_string(Expr expression)
{
    return expression.constant && expression.value.kind == VALUE_STRING ?
        value_string_text(expression.value) : expression.literal;
}

static bool same_constant(Value a, Value b)
{
    if (a.kind != b.kind) {
        return false;
    }
    switch (a.kind) {
    case VALUE_NIL: return true;
    case VALUE_BOOL: return a.as.boolean == b.as.boolean;
    case VALUE_STRING: return text_equal(a.as.string, b.as.string);
    case VALUE_FLOAT: return memcmp(&a.as.decimal, &b.as.decimal, sizeof a.as.decimal) == 0;
    case VALUE_BYTE: return a.as.byte == b.as.byte;
    case VALUE_SHORT: return a.as.short_int == b.as.short_int;
    case VALUE_INT: return a.as.integer == b.as.integer;
    case VALUE_ENUM: return value_equal(a, b);
    case VALUE_COLOR: return a.as.color == b.as.color;
    default: return false;
    }
}

static uint32_t constant_index(Compiler *c, Span span, Value value)
{
    Values *constants = &c->program->constants;
    size_t index = 0;
    while (index < constants->count && !same_constant(constants->data[index], value)) {
        ++index;
    }
    if (index == constants->count) {
        if (index >= NO_INDEX) {
            error(c, span, "BL2002", "program contains too many constants");
            return NO_INDEX;
        }
        if (!VECTOR_PUSH(constants, value)) {
            error(c, span, "BL0001", "out of memory");
            return NO_INDEX;
        }
    }
    return (uint32_t)index;
}

static Expr emit_constant(Compiler *c, Span span, uint32_t dst, Value value)
{
    uint32_t index = constant_index(c, span, value);
    if (index == NO_INDEX) {
        return expression_type(TYPE_INFER);
    }
    instruction(c, span, OP_CONST, dst, index, 0);
    Expr result = expression_type(value_type(value));
    result.constant = true;
    result.value = value;
    return result;
}

static bool static_compatible(Type expected, Type actual)
{
    if (actual == TYPE_VOID) {
        return expected == TYPE_VOID;
    }
    return expected == actual || expected == TYPE_INFER || expected == TYPE_ANY ||
        (actual == TYPE_ANY && expected != TYPE_VOID) ||
        (type_base(expected) == TYPE_ARRAY && type_base(actual) == TYPE_ARRAY &&
         (expected == TYPE_ARRAY || actual == TYPE_ARRAY)) ||
        (type_base(expected) == TYPE_DICT && type_base(actual) == TYPE_DICT &&
         (expected == TYPE_DICT || actual == TYPE_DICT)) ||
        (type_is_number(expected) && type_is_number(actual));
}

// Short type names are normally enough. When two enums share a name,
// insert the caller's import alias inside any surrounding array brackets.
static const char *enum_origin(const Compiler *c, Type type, const char *name, char *buffer, size_t size)
{
    const Types *types = &c->program->types;
    size_t prefix = 0;
    while (type_base(type) == TYPE_ARRAY) {
        type = types_element(types, type);
        prefix += sizeof "array[" - 1;
    }
    if (type_base(type) != TYPE_ENUM || prefix >= size) return name;
    const Module *owner = types_nominal_module(types, type);
    if (!owner || owner == c->fn->module) return name;
    for (const Import *import = c->fn->module->imports; import; import = import->next) {
        if (import->module == owner) {
            snprintf(buffer, size, "%.*s%.*s.%s", (int)prefix, name,
                     (int)import->alias.length, import->alias.data, name + prefix);
            return buffer;
        }
    }
    // A function can return a type from a transitive import.
    const char *path = owner->source.path;
    if (!path) return name;
    if (c->program->root && path_contains(c->program->root, path)) {
        path += strlen(c->program->root);
        if (*path == '/') ++path;
    }
    Text file = text_from_cstr(path);
    Text suffix = path_diagnostic_suffix(file, 128);
    snprintf(buffer, size, "%s (from %s%.*s)", name, file.length == suffix.length ? "" : "...",
             (int)suffix.length, suffix.data);
    return buffer;
}

static bool type_mismatch(Compiler *c, Span span, Type expected, Type actual)
{
    const char *wanted = types_name(&c->program->types, expected);
    const char *given = types_name(&c->program->types, actual);
    char left[240], right[240];
    if (strcmp(wanted, given) == 0) {
        wanted = enum_origin(c, expected, wanted, left, sizeof left);
        given = enum_origin(c, actual, given, right, sizeof right);
    }
    return error(c, span, "BL2001", "expected %s, got %s", wanted, given);
}

static bool require_type(Compiler *c, Span span, Type expected, Expr actual)
{
    if (c->diag->code) {
        return false;
    }
    if (!static_compatible(expected, actual.type)) {
        return type_mismatch(c, span, expected, actual.type);
    }
    if (actual.constant && expected != TYPE_INFER) {
        Value result;
        const char *failure = value_coerce(actual.value, expected, &result);
        if (failure) {
            return error(c, span, "BL2001", "cannot store %s as %s: %s",
                         type_name(actual.type), type_name(expected), failure);
        }
    }
    return true;
}

static Binding global_binding(const Compiler *c, Symbol *symbol)
{
    bool local_to_program = symbol->module->order_index >= c->program->borrowed_order;
    return (Binding){.name = symbol->name, .type = symbol->type, .slot = symbol->global,
        .callable = symbol->function, .global = true, .constant = symbol->constant,
        .source = &symbol->module->source, .declaration = symbol->span, .exported = symbol->exported,
        .declaration_ref = local_to_program ? symbol->analysis_index + 1 : 0,
        .literal = local_to_program ? symbol->literal : (Text){0}};
}

static Local *captured_local(Compiler *parent, Span declaration)
{
    for (; parent; parent = parent->parent)
        for (Local *local = parent->locals; local; local = local->next)
            if (local->declaration.start == declaration.start && local->declaration.end == declaration.end)
                return local;
    return NULL;
}

static bool lexical_binding(Compiler *c, Text name, Span span, Binding *binding)
{
    for (Local *local = c->locals; local; local = local->next) {
        if (text_equal(local->name, name)) {
            if (local->reg == NO_INDEX) return error(c, span, "BL2002", "unresolved local");
            *binding = (Binding){.name = name, .type = local->type, .slot = local->reg,
                .callable = local->callable, .constant = local->constant, .source = &c->fn->module->source,
                .declaration = local->declaration, .declaration_ref = local->analysis_index + 1,
                .literal = local->literal};
            return true;
        }
    }
    for (const Parameter *p = c->pending_defaults; p; p = p->next) {
        if (text_equal(name, p->name)) {
            return error(c, span, "BL2002", "parameter '%.*s' is not initialized in this default expression",
                         (int)name.length, name.data);
        }
    }
    Captures *captures = &c->fn->captures;
    for (size_t i = 0; i < captures->count; ++i) {
        CaptureInfo capture = captures->data[i];
        if (text_equal(capture.name, name)) {
            Local *local = captured_local(c->parent, capture.declaration);
            *binding = (Binding){.name = name, .type = capture.type, .slot = (uint32_t)i,
                .callable = local ? local->callable : NO_INDEX, .constant = capture.constant, .captured = true,
                .source = &c->fn->module->source, .declaration = capture.declaration,
                .declaration_ref = local ? local->analysis_index + 1 : 0,
                .literal = local ? local->literal : (Text){0}};
            return true;
        }
    }
    Binding outer;
    if (!c->parent || !lexical_binding(c->parent, name, span, &outer)) {
        return false;
    }
    uint32_t index = (uint32_t)captures->count;
    CaptureInfo capture = {.name = name, .type = outer.type, .index = outer.slot,
        .enclosing_capture = outer.captured, .constant = outer.constant, .declaration = outer.declaration};
    if (captures->count >= NO_INDEX || !VECTOR_PUSH(captures, capture)) {
        return error(c, span, "BL0001", "cannot allocate another closure capture");
    }
    *binding = (Binding){.name = name, .type = capture.type, .slot = index,
        .callable = outer.callable, .constant = capture.constant, .captured = true,
        .source = &c->fn->module->source, .declaration = capture.declaration,
        .declaration_ref = outer.declaration_ref, .literal = outer.literal};
    return true;
}

static Span identifier_span(const Source *source, const Node *node)
{
    if (node->kind == AST_MEMBER) {
        return node->as.member.name_span;
    }
    // A grouped name's expression span includes its parentheses. Its spelling still points at the token.
    size_t start = (size_t)(node->as.text.data - source->data);
    return (Span){start, start + node->as.text.length};
}

static bool module_use(Compiler *c, const Import *import, const Node *node)
{
    const Source *source = &c->fn->module->source;
    return import_reference(c->program, c->diag, source, import, identifier_span(source, node));
}

static bool resolve_binding(Compiler *c, const Node *node, Binding *binding, bool writing)
{
    if (node->kind == AST_MEMBER && node->as.member.object->kind == AST_NAME) {
        const Import *import = module_import(c->fn->module, node->as.member.object->as.text);
        if (!import) {
            return error(c, node->span, "BL2002", "member access requires an imported module");
        }
        if (c->program->analyze && !module_use(c, import, node->as.member.object)) {
            return false;
        }
        if (import->library) {
            return error(c, node->span, "BL2002", writing ? "cannot assign to a native module" :
                         "native module has no exported member '%.*s'",
                         (int)node->as.member.name.length, node->as.member.name.data);
        }
        Text name = node->as.member.name;
        Symbol *symbol = module_symbol(import->module, name);
        if (!symbol || !symbol->exported) {
            return error(c, node->as.member.name_span, "BL3001", "module has no export '%.*s'",
                         (int)name.length, name.data);
        }
        if (symbol->global == NO_INDEX) {
            return error(c, node->span, "BL2002", "a type name requires a member");
        }
        *binding = global_binding(c, symbol);
        return true;
    }
    if (node->kind != AST_NAME) {
        return error(c, node->span, "BL2002", "assignment requires a variable");
    }
    Text name = node->as.text;
    if (lexical_binding(c, name, node->span, binding)) {
        return true;
    }
    if (c->diag->code) {
        return false;
    }
    Symbol *symbol = module_symbol(c->fn->module, name);
    if (!symbol) {
        if (!writing) {
            for (size_t i = 0; native_builtin_at(i) != NATIVE_COUNT; ++i) {
                NativeId id = native_builtin_at(i);
                if (text_equal(natives[id].name, name)) {
                    *binding = (Binding){.name = name, .type = TYPE_FN, .slot = NO_INDEX,
                                         .callable = id, .constant = true};
                    return true;
                }
            }
        }
        return error(c, node->span, "BL2002", "%s undeclared variable '%.*s'",
                     writing ? "cannot assign to" : "use of", (int)name.length, name.data);
    }
    if (symbol->global == NO_INDEX) {
        return error(c, node->span, "BL2002", "a type name requires a member");
    }
    *binding = global_binding(c, symbol);
    return true;
}

static bool find_binding(Compiler *c, const Node *node, Binding *binding, bool writing)
{
    if (!resolve_binding(c, node, binding, writing)) {
        return false;
    }
    if (!c->program->analyze) {
        return true;
    }
    // A signature hint must never turn a reassignable fn into a static call.
    size_t method = 0;
    if (binding->type == TYPE_FN && binding->declaration_ref) {
        SemanticReference *decl = &c->program->references.data[binding->declaration_ref - 1];
        if (writing) decl->bound_method = 0;
        method = decl->bound_method;
    }
    Span span = identifier_span(&c->fn->module->source, node);
    return program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
        .span = span, .target = binding->source, .target_span = binding->declaration, .name = binding->name,
        .type = binding->type, .kind = binding->type == TYPE_FN ? SEMANTIC_FUNCTION : SEMANTIC_VALUE,
        .callable = binding->callable, .native = !binding->source, .exported = binding->exported,
        .bound_method = method});
}

static Expr emit_load(Compiler *c, Span span, uint32_t dst, Binding binding)
{
    Expr result = expression_type(binding.type == TYPE_INFER ? TYPE_ANY : binding.type);
    result.callable = binding.callable;
    result.literal = binding.literal;
    if (binding.global) {
        instruction(c, span, OP_GET_GLOBAL, dst, binding.slot, 0);
    } else if (binding.captured) {
        instruction(c, span, OP_GET_CAPTURE, dst, binding.slot, 0);
    } else if (binding.slot == NO_INDEX) {
        instruction(c, span, OP_NATIVE, dst, binding.callable, 0);
        result.native = true;
    } else {
        instruction(c, span, OP_MOVE, dst, binding.slot, 0);
    }
    return result;
}

static Text member_name(const Node *node)
{
    return node->as.member.name;
}

static Expr compile_name(Compiler *c, const Node *node, uint32_t dst)
{
    if (node->kind == AST_MEMBER && node->as.member.object->kind == AST_NAME) {
        const Import *import = module_import(c->fn->module, node->as.member.object->as.text);
        if (import && import->library) {
            if (c->program->analyze && !module_use(c, import, node->as.member.object)) {
                return expression_type(TYPE_INFER);
            }
            const NativeLibrary *library = import->library;
            NativeId id = native_library_function(library, member_name(node));
            if (id != NATIVE_COUNT) {
                if (c->program->analyze &&
                    !program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
                        .span = node->as.member.name_span, .name = natives[id].name, .type = TYPE_FN,
                        .kind = SEMANTIC_FUNCTION, .callable = id, .native = true})) {
                    return expression_type(TYPE_INFER);
                }
                instruction(c, node->span, OP_NATIVE, dst, id, 0);
                Expr result = expression_type(TYPE_FN);
                result.callable = id;
                result.native = true;
                return result;
            }
            const NativeConstantGroup *constants = native_constant_group(library, (Text){0});
            Text name = node->as.member.name;
            const NativeConstant *constant = native_constant_member(constants, name);
            if (constant) {
                if (c->program->analyze && !program_reference(c->program, c->diag, (SemanticReference){
                    .source = &c->fn->module->source, .span = node->as.member.name_span,
                    .name = name, .type = TYPE_NUMBER, .kind = SEMANTIC_MEMBER, .callable = NO_INDEX, .native = true})) {
                    return expression_type(TYPE_INFER);
                }
                return emit_constant(c, node->span, dst, constant->value);
            }
        }
    }
    Binding binding;
    if (!find_binding(c, node, &binding, false)) {
        return expression_type(TYPE_INFER);
    }
    return emit_load(c, node->span, dst, binding);
}

static Expr compile_unary(Compiler *c, const Node *node, uint32_t dst)
{
    const Node *operand = node->as.unary.operand;
    TokenKind op = node->as.unary.op;
    if (op == TOK_MINUS && operand->kind == AST_INTEGER) {
        uint64_t magnitude;
        if (integer_magnitude(operand->as.text, UINT64_C(1) << 63, &magnitude) &&
            magnitude == UINT64_C(1) << 63) {
            return emit_constant(c, node->span, dst, value_integer(INT64_MIN));
        }
    }
    uint32_t first_ip = next_ip(c);
    Expr expr = compile_expression(c, operand, dst);
    Type expected = op == TOK_NOT ? TYPE_BOOL :
        (op == TOK_PLUS || op == TOK_MINUS) && expr.type == TYPE_VEC2 ? TYPE_VEC2 : TYPE_NUMBER;
    if (!require_type(c, operand->span, expected, expr)) {
        return expression_type(TYPE_INFER);
    }
    Value value;
    if (expr.constant && !value_unary(op, expr.value, &value)) {
        c->fn->instructions.count = first_ip;
        c->fn->spans.count = first_ip;
        return emit_constant(c, node->span, dst, value);
    }
    emit(c, node->as.unary.op_span, OP_UNARY, dst, dst, 0, op);
    return expression_type(expected == TYPE_NUMBER && expr.type == TYPE_ANY && op != TOK_BIT_NOT ?
                           TYPE_ANY : expected);
}

static bool integer_type(Type type)
{
    return type == TYPE_INT || type == TYPE_BYTE || type == TYPE_SHORT;
}

static Expr emit_binary(Compiler *c, Span span, TokenKind op, uint32_t dst,
                        uint32_t a, Expr left, uint32_t b, Expr right, uint32_t fold_from)
{
    bool equality = op == TOK_EQ || op == TOK_NE;
    bool vector = left.type == TYPE_VEC2 || right.type == TYPE_VEC2;
    if (vector && !equality) {
        Type left_type, right_type;
        if (op == TOK_PLUS || op == TOK_MINUS) {
            left_type = right_type = TYPE_VEC2;
        } else if (op == TOK_STAR || op == TOK_SLASH) {
            left_type = op == TOK_SLASH || left.type == TYPE_VEC2 ? TYPE_VEC2 : TYPE_NUMBER;
            right_type = left_type == TYPE_VEC2 ? TYPE_NUMBER : TYPE_VEC2;
        } else {
            error(c, span, "BL2001", "invalid operator for a vec2");
            return expression_type(TYPE_INFER);
        }
        if (!require_type(c, span, left_type, left) || !require_type(c, span, right_type, right)) {
            return expression_type(TYPE_INFER);
        }
        emit(c, span, OP_BINARY, dst, a, b, op);
        return expression_type(TYPE_VEC2);
    }
    Type expected = equality ? TYPE_ANY : TYPE_NUMBER;
    if (!require_type(c, span, expected, left) || !require_type(c, span, expected, right)) {
        return expression_type(TYPE_INFER);
    }
    Value value;
    if (fold_from != NO_INDEX && left.constant && right.constant &&
        !value_binary(op, left.value, right.value, &value)) {
        c->fn->instructions.count = fold_from;
        c->fn->spans.count = fold_from;
        return emit_constant(c, span, dst, value);
    }
    bool specialized = integer_type(left.type) && integer_type(right.type) &&
        (op == TOK_PLUS || op == TOK_MINUS || op == TOK_STAR);
    emit(c, span, specialized ? OP_BINARY_INT : OP_BINARY, dst, a, b, op);
    bool comparison = equality || op == TOK_LT || op == TOK_LE || op == TOK_GT || op == TOK_GE;
    bool dynamic = (op == TOK_PLUS || op == TOK_MINUS || op == TOK_STAR || op == TOK_SLASH) &&
                   (left.type == TYPE_ANY || right.type == TYPE_ANY);
    return expression_type(comparison ? TYPE_BOOL : dynamic ? TYPE_ANY : TYPE_NUMBER);
}

static Expr compile_binary(Compiler *c, const Node *node, uint32_t dst)
{
    TokenKind op = node->as.binary.op;
    Span op_span = node->as.binary.op_span;
    uint32_t first_ip = next_ip(c);
    Expr left = compile_expression(c, node->as.binary.left, dst);
    if (op == TOK_AND || op == TOK_OR) {
        if (!require_type(c, node->as.binary.left->span, TYPE_BOOL, left)) {
            return expression_type(TYPE_INFER);
        }
        uint32_t jump = instruction(c, op_span, op == TOK_AND ? OP_JUMP_FALSE : OP_JUMP_TRUE,
                                    dst, NO_INDEX, 0);
        Expr right = compile_expression(c, node->as.binary.right, dst);
        if (!require_type(c, node->as.binary.right->span, TYPE_BOOL, right)) {
            return expression_type(TYPE_INFER);
        }
        instruction(c, node->as.binary.right->span, OP_BOOL, dst, 0, 0);
        patch(c, jump, next_ip(c));
        return expression_type(TYPE_BOOL);
    }
    uint32_t mark = c->next_reg;
    uint32_t other = reg(c, node->as.binary.right->span);
    Expr right = compile_expression(c, node->as.binary.right, other);
    c->next_reg = mark;
    return emit_binary(c, op_span, op, dst, dst, left, other, right, first_ip);
}

static uint32_t parameter_index(const ParameterInfo *parameters, uint32_t count, Text name)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (text_equal(parameters[i].name, name)) {
            return i;
        }
    }
    return NO_INDEX;
}

static bool check_argument_names(Compiler *c, const Argument *arguments)
{
    for (const Argument *arg = arguments; arg; arg = arg->next) {
        if (!arg->name.length) {
            continue;
        }
        for (const Argument *earlier = arguments; earlier != arg; earlier = earlier->next) {
            if (text_equal(arg->name, earlier->name)) {
                return error(c, arg->name_span, "BL2002", "duplicate argument '%.*s'",
                             (int)arg->name.length, arg->name.data);
            }
        }
    }
    return true;
}

static Type packed_constructor(const Node *callee)
{
    if (callee->kind != AST_INDEX || callee->as.index.object->kind != AST_NAME ||
        callee->as.index.index->kind != AST_NAME ||
        !text_equal(callee->as.index.object->as.text, text_from_cstr("array"))) {
        return TYPE_INFER;
    }
    for (Type type = TYPE_BYTE; type <= TYPE_FLOAT; ++type) {
        if (text_equal(callee->as.index.index->as.text, text_from_cstr(type_name(type)))) {
            return type;
        }
    }
    return TYPE_INFER;
}

static size_t record_field(const RecordShape *shape, Text name)
{
    for (size_t i = 0; i < shape->count; ++i) {
        if (text_equal(shape->fields[i].name, name)) {
            return i;
        }
    }
    return SIZE_MAX;
}

static const Symbol *record_symbol(Program *program, Type type)
{
    const Module *module = types_nominal_module(&program->types, type);
    const Symbol *symbol = module ? module_symbol(module, text_from_cstr(types_name(&program->types, type))) : NULL;
    return symbol && symbol->type == type && symbol->record ? symbol : NULL;
}

static bool record_reference(Compiler *c, const Symbol *symbol, size_t index, Span span)
{
    if (!symbol) {
        return true;
    }
    const Function *origin = c->program->functions.data[symbol->record->default_functions[index]];
    const Field *field = origin->default_syntax;
    return program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
        .span = span, .target = &origin->module->source, .target_span = field->span, .name = field->name,
        .type = origin->default_field->type, .receiver_type = symbol->type, .kind = SEMANTIC_MEMBER,
        .callable = NO_INDEX, .exported = symbol->exported, .record_field = true});
}

static bool record_key_reference(Compiler *c, Type type, const Node *key)
{
    if (!c->program->analyze || key->kind != AST_STRING) return true;
    const RecordShape *shape = types_shape(&c->program->types, type);
    if (!shape) return true;
    size_t index = record_field(shape, key->as.text);
    Span name = {key->span.start + 1, key->span.end - 1};
    return index == SIZE_MAX || record_reference(c, record_symbol(c->program, type), index, name);
}

static bool member_reference(Compiler *c, const Node *node, Expr receiver, Type type)
{
    return program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
        .span = node->as.member.name_span, .name = node->as.member.name, .type = type,
        .receiver_type = receiver.type,
        .kind = SEMANTIC_MEMBER, .callable = NO_INDEX});
}

static const char *native_member_error(Type base)
{
    switch (base) {
    case TYPE_VEC2: case TYPE_RECT: case TYPE_COLOR: case TYPE_NINEPATCH: return "unknown game value member";
    case TYPE_DATE: return "unknown date component";
    case TYPE_TIMER: return "unknown timer property";
    case TYPE_TILE_ROOM: return "unknown tile room property";
    case TYPE_SIGNAL: return "unknown signal method";
    case TYPE_RANDOM_GENERATOR: return "unknown random generator method";
    case TYPE_CHECKED_BINARY: return "unknown checked binary method";
    default: return NULL;
    }
}

static NativeMember find_native_member(Type receiver, Text name)
{
    for (size_t i = 0;; ++i) {
        NativeMember member = native_member_at(receiver, i);
        if (!member.name.length || text_equal(member.name, name)) {
            return member.name.length ? member : (NativeMember){0};
        }
    }
}

// Follow the source through lookups and literal entries. Only receivers
// and get arguments need extra slots. Literal entries already belong to
// their container, but may themselves borrow from another temporary.
static Expr compile_source_child(Compiler *c, const Node *parent, const Node *node, uint32_t slot,
                                 Type expected, bool receiver)
{
    bool follow = parent && c->loop && c->loop->source == parent;
    if (follow) c->loop->source = node;
    bool save_entry = parent && !receiver && c->save.source == parent;
    if (save_entry) c->save.source = node;
    InputGuard *input = c->input;
    bool track = input && parent && input->source == parent &&
                 (parent->kind == AST_INDEX || parent->kind == AST_MEMBER ||
                  parent->kind == AST_ARRAY || parent->kind == AST_DICT);
    bool nested = track && input->inside_receiver;
    if (track) {
        input->source = node;
        input->inside_receiver = nested || receiver;
    }
    Expr value = compile_expected(c, node, slot, expected);
    if (track) {
        input->source = parent;
        input->inside_receiver = nested;
        Type base = type_base(value.type);
        bool fresh = node->kind == AST_CALL || node->kind == AST_ARRAY || node->kind == AST_DICT ||
                     node->kind == AST_AWAIT;
        if (fresh && (receiver || nested) && !c->diag->code &&
            (base == TYPE_ARRAY || base == TYPE_DICT || base == TYPE_ANY)) {
            // Keep the original receiver before a lookup overwrites its slot.
            // Nested literal entries need restoration if a sibling throws.
            if (receiver) instruction(c, node->span, OP_MOVE, NO_INDEX, slot, 0);
            uint32_t guard = instruction(c, node->span, OP_GUARD_INPUT, receiver ? NO_INDEX : slot,
                                         input->callee, input->guards);
            if (guard != NO_INDEX) {
                c->fn->instructions.data[guard].operation = input->argument;
                input->guards = guard;
            }
        }
    }
    if (save_entry) {
        c->save.source = parent;
        // A sibling may throw before the enclosing literal exists.
        Type type = type_base(value.type);
        if (!c->diag->code && node->kind != AST_NAME &&
            (type == TYPE_ARRAY || type == TYPE_DICT || type == TYPE_ANY)) {
            instruction(c, node->span, OP_GUARD_CHILDREN, slot, c->save.callee, 1);
        }
    }
    if (follow) {
        c->loop->source = parent;
        Type type = type_base(value.type);
        if (receiver && !c->diag->code && node->kind != AST_NAME &&
            (type == TYPE_ANY || type == TYPE_ARRAY || type == TYPE_DICT)) {
            c->loop->receiver_moves = instruction(c, node->span, OP_MOVE, c->loop->receiver_moves, slot, 0);
        }
    }
    return value;
}

static Expr compile_record_constructor(Compiler *c, const Node *node, Span span, const Argument *arguments,
                                       const Symbol *symbol, uint32_t dst)
{
    const RecordDefinition *record = symbol->record;
    const RecordShape *shape = record->shape;
    uint32_t start = c->next_reg;
    bool *provided = shape->count ? allocate(c, span, shape->count * sizeof *provided) : NULL;
    if (shape->count && !provided) {
        return expression_type(TYPE_INFER);
    }
    for (size_t i = 0; i < shape->count; ++i) {
        reg(c, span);
    }
    for (const Argument *arg = arguments; arg; arg = arg->next) {
        if (!arg->name.length) {
            error(c, arg->value->span, "BL2002", "named dictionary constructors require named fields");
            return expression_type(TYPE_INFER);
        }
        size_t index = record_field(shape, arg->name);
        if (index == SIZE_MAX || provided[index]) {
            error(c, arg->name_span, "BL2002", index == SIZE_MAX ?
                  "unknown named dictionary field '%.*s'" : "duplicate named dictionary field '%.*s'",
                  (int)arg->name.length, arg->name.data);
            return expression_type(TYPE_INFER);
        }
        Type expected = shape->fields[index].type;
        if (expected == TYPE_INFER) {
            expected = c->program->functions.data[record->default_functions[index]]->default_field->type;
        }
        if (c->program->analyze && !record_reference(c, symbol, index, arg->name_span)) {
            return expression_type(TYPE_INFER);
        }
        Expr value = compile_source_child(c, node, arg->value, start + (uint32_t)index, expected, false);
        if (!require_type(c, arg->value->span, expected, value)) {
            return expression_type(TYPE_INFER);
        }
        provided[index] = true;
    }
    uint32_t call = NO_INDEX;
    uint32_t callee = NO_INDEX;
    for (size_t i = 0; i < shape->count; ++i) {
        if (provided[i]) {
            continue;
        }
        if (call == NO_INDEX) {
            if (c->fn->calls.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->calls, ((CallSite){0}))) {
                error(c, span, "BL0001", "cannot allocate constructor call metadata");
                return expression_type(TYPE_INFER);
            }
            call = (uint32_t)c->fn->calls.count - 1;
            callee = reg(c, span);
        }
        instruction(c, span, OP_FUNCTION, callee, record->default_functions[i], 0);
        instruction(c, span, OP_CALL, start + (uint32_t)i, callee, call);
    }
    DictSite site = {.type = symbol->type, .count = (uint32_t)shape->count, .fields = shape->fields};
    uint32_t index = (uint32_t)c->fn->dictionaries.count;
    if (c->fn->dictionaries.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->dictionaries, site)) {
        error(c, span, "BL0001", "cannot allocate named dictionary metadata");
        return expression_type(TYPE_INFER);
    }
    instruction(c, span, OP_DICT, dst, start, index);
    c->next_reg = start;
    Expr result = expression_type(symbol->type);
    result.allocates_root = true;
    return result;
}

static const Argument *conversion_target_argument(const Argument *first, const ParameterInfo *parameters)
{
    const Argument *second = first->next;
    if (text_equal(first->name, parameters[1].name)) {
        return !second->name.length || text_equal(second->name, parameters[0].name) ? first : NULL;
    }
    if (!first->name.length && !second->name.length) {
        return second;
    }
    return (!first->name.length || text_equal(first->name, parameters[0].name)) &&
        text_equal(second->name, parameters[1].name) ? second : NULL;
}

// Only an unbound name in convert's target slot can stand for a built-in type.
static Type conversion_builtin(Compiler *c, const Node *node)
{
    if (node->kind != AST_NAME || module_symbol(c->fn->module, node->as.text)) return TYPE_INFER;
    Binding binding;
    if (lexical_binding(c, node->as.text, node->span, &binding) || c->diag->code) return TYPE_INFER;
    for (Type type = TYPE_ANY; type < TYPE_BUILTIN_COUNT; ++type) {
        if (!types_known(NULL, type) || !text_equal(node->as.text, text_from_cstr(type_name(type)))) continue;
        Span span = identifier_span(&c->fn->module->source, node);
        if (!type_is_conversion_target(type)) {
            error(c, span, "BL2001", "unsupported convert target '%s': expected bool, string, number, byte, short, int, float or an enum type",
                  type_name(type));
            return TYPE_INFER;
        }
        if (c->program->analyze && !program_reference(c->program, c->diag, (SemanticReference){
                .source = &c->fn->module->source, .span = span, .name = node->as.text, .type = type,
                .kind = SEMANTIC_TYPE, .callable = NO_INDEX, .native = true})) {
            return TYPE_INFER;
        }
        return type;
    }
    return TYPE_INFER;
}

static Type conversion_enum(Compiler *c, const Node *node)
{
    const Symbol *symbol = nominal_receiver(c, node);
    if (symbol && type_base(symbol->type) == TYPE_ENUM) {
        return symbol->type;
    }
    if (node->kind != AST_MEMBER || node->as.member.object->kind != AST_NAME) {
        return TYPE_INFER;
    }
    const Node *object = node->as.member.object;
    const Import *import = module_import(c->fn->module, object->as.text);
    const NativeEnum *native = import && import->library ? native_enum_group(import->library, node->as.member.name) : NULL;
    if (!native) {
        return TYPE_INFER;
    }
    if (c->program->analyze && (!module_use(c, import, object) ||
        !program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
            .span = node->as.member.name_span, .name = node->as.member.name, .type = native->type,
            .kind = SEMANTIC_TYPE, .callable = NO_INDEX, .native = true}))) {
        return TYPE_INFER;
    }
    return native->type;
}

typedef struct {
    const NativeAssetPath *path;
    const Node *value;
    uint32_t parameter;
    Text literal;
} AssetArgument;

static Text asset_root_literal(const Node *node, Expr value)
{
    Text literal = literal_string(value);
    if (literal.data || node->kind != AST_MEMBER || node->as.member.object->kind != AST_DICT) {
        return literal;
    }

    // A new dictionary literal has no aliases. A dynamic key can replace any field.
    const Node *member = NULL;
    for (const Field *field = node->as.member.object->as.fields; field; field = field->next) {
        if (field->key && field->key->kind != AST_STRING) return (Text){0};
        Text name = field->key ? field->key->as.text : field->name;
        if (text_equal(name, node->as.member.name)) member = field->value;
    }
    return member && member->kind == AST_STRING ? member->as.text : (Text){0};
}

static bool has_asset_root(NativeId operation, uint32_t parameters)
{
    for (uint32_t parameter = 0; parameter < parameters; ++parameter) {
        const NativeAssetPath *path = native_asset_path(operation, parameter);
        if (path && path->root_argument) return true;
    }
    return false;
}

static bool record_asset_path(Compiler *c, const NativeAssetPath *path, Text root, const Node *argument)
{
    if (!path || path->base == ASSET_PATH_VIRTUAL) return true;
    bool array = (path->flags & ASSET_PATH_ARRAY) != 0;
    if (argument->kind != (array ? AST_ARRAY : AST_STRING)) return true;
    for (const Node *item = array ? argument->as.expression : argument; item; item = array ? item->next : NULL) {
        if (item->kind == AST_STRING && !program_reference(c->program, c->diag, (SemanticReference){
            .source = &c->fn->module->source, .span = item->span, .name = item->as.text,
            .type = TYPE_STRING, .kind = SEMANTIC_ASSET_PATH, .callable = NO_INDEX,
            .asset_path = path, .asset_root = root,
        })) return false;
    }
    return true;
}

static bool record_rooted_asset_paths(Compiler *c, const AssetArgument *arguments, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const AssetArgument *argument = arguments + i;
        const NativeAssetPath *path = argument->path;
        if (!path) continue;
        Text root = {0};
        bool dynamic = false;
        if (path->root_argument) {
            uint32_t parameter = path->root_argument - 1;
            for (uint32_t j = 0; j < count; ++j) {
                if (arguments[j].parameter == parameter) {
                    root = arguments[j].literal;
                    dynamic = !root.data;
                    break;
                }
            }
        }
        if (!dynamic && !record_asset_path(c, path, root, argument->value)) return false;
    }
    return true;
}

static Expr compile_closure(Compiler *c, const Node *node, uint32_t dst);

// Lower the setter through normal assignment and closure capture. The
// generated parameter cannot shadow any identifier in the source.
static bool tween_setter(Compiler *c, Node *target, Type type, uint32_t dst)
{
    Span span = target->span;
    Node *nodes = allocate(c, span, 3 * sizeof *nodes);
    Parameter *sample = allocate(c, span, sizeof *sample);
    if (!nodes || !sample) return false;
    *sample = (Parameter){.name = text_from_cstr("<sample>"), .type = type, .span = span};
    nodes[0] = (Node){.kind = AST_NAME, .span = span, .as.text = sample->name};
    nodes[1] = (Node){.kind = AST_ASSIGN, .span = span,
                      .as.assignment = {target, TOK_ASSIGN, span, nodes}};
    nodes[2] = (Node){.kind = AST_FN, .span = span,
                      .as.function = {.parameters = sample, .result = TYPE_VOID, .body = nodes + 1}};
    // Keep the source reference recorded by the initial read, never the
    // synthetic parameter or a second rename edit at the same position.
    size_t references = c->program->references.count;
    Expr closure = compile_closure(c, &nodes[2], dst);
    c->program->references.count = references;
    return closure.type == TYPE_FN && !c->diag->code;
}

// Register one cleanup before the call for each saved receiver. A throwing
// child exit must not prevent the remaining owners from being restored.
static void defer_input(Compiler *c, Span span, uint32_t owner, uint32_t callee, uint32_t site, uint8_t argument)
{
    uint32_t block = instruction(c, span, OP_DEFER_BLOCK, NO_INDEX, 0, 0);
    uint32_t skip = instruction(c, span, OP_JUMP, NO_INDEX, 0, 0);
    patch(c, block, next_ip(c));
    uint32_t guard = instruction(c, span, OP_GUARD_INPUT, owner, callee, site);
    if (guard != NO_INDEX) c->fn->instructions.data[guard].operation = argument;
    instruction(c, span, OP_RELEASE_INPUT, owner, callee, c->fn->calls.data[site].arguments[argument].reg);
    instruction(c, span, OP_DEFER_END, 0, 0, 0);
    patch(c, skip, next_ip(c));
    // A register write clears the construction guard. Until the cleanup
    // runs, even an unwind must leave the graph intact for the snapshot.
    instruction(c, span, OP_MOVE, owner, owner, 0);
}

static Expr compile_call(Compiler *c, const Node *node, uint32_t dst, CallMode mode)
{
    const Symbol *nominal = nominal_receiver(c, node->as.call.callee);
    if (nominal && nominal->record) {
        if (mode == CALL_DEFERRED) {
            error(c, node->span, "BL2002", "use a deferred block for a named dictionary constructor");
            return expression_type(TYPE_INFER);
        }
        return compile_record_constructor(c, node, node->span, node->as.call.arguments, nominal, dst);
    }
    if (node->as.call.record) {
        error(c, node->span, "BL2002", "field overrides require a named dictionary type");
        return expression_type(TYPE_INFER);
    }
    Type packed = packed_constructor(node->as.call.callee);
    if (packed != TYPE_INFER) {
        if (mode == CALL_DEFERRED) {
            error(c, node->span, "BL2002", "use a deferred block for a packed array constructor");
            return expression_type(TYPE_INFER);
        }
        const Argument *size = node->as.call.arguments;
        if (!size || size->next || size->name.length) {
            error(c, node->span, "BL2002", "packed array construction requires one positional size");
            return expression_type(TYPE_INFER);
        }
        Expr length = compile_expression(c, size->value, dst);
        if (!require_type(c, size->value->span, TYPE_NUMBER, length)) {
            return expression_type(TYPE_INFER);
        }
        Type type = types_array(&c->program->types, packed);
        if (type == TYPE_INFER) {
            error(c, node->span, "BL0001", "cannot allocate packed array type");
        }
        instruction(c, node->span, OP_NEW_ARRAY, dst, dst, packed);
        Expr result = expression_type(type);
        result.allocates_root = true;
        return result;
    }
    uint32_t mark = c->next_reg;
    uint32_t callee = reg(c, node->as.call.callee->span);
    const Node *callee_node = node->as.call.callee;
    uint32_t callee_ip = next_ip(c);
    size_t callee_reference = c->program->references.count;
    bool loop_source = c->loop && c->loop->source == node;
    if (loop_source && callee_node->kind == AST_MEMBER) c->loop->source = callee_node;
    Expr target = callee_node->kind == AST_MEMBER ? compile_access(c, callee_node, callee, true) :
                                                   compile_expression(c, callee_node, callee);
    if (loop_source) c->loop->source = node;
    if (!require_type(c, node->as.call.callee->span, TYPE_FN, target) ||
        !check_argument_names(c, node->as.call.arguments)) {
        return expression_type(TYPE_INFER);
    }
    const ParameterInfo *parameters = NULL;
    uint32_t required = 0, maximum = NO_INDEX;
    NativeId operation = target.native ? (NativeId)target.callable : NATIVE_COUNT;
    bool value_tween = operation == NATIVE_TWEEN_VALUE;
    if (value_tween && mode != CALL_AWAITED) {
        error(c, node->span, "BL2002", "use await tween.value to animate a variable");
        return expression_type(TYPE_INFER);
    }
    const Native *coordinate_form = native_coordinate_signature(operation);
    uint32_t coordinate_index = native_coordinate_parameter(operation);
    const Argument *positional_coordinate = NULL;
    Type result = target.call_result == TYPE_INFER ? TYPE_ANY : target.call_result;
    if (target.callable != NO_INDEX) {
        if (target.native) {
            const Native *native = &natives[target.callable];
            required = native->minimum_arguments;
            maximum = native->parameter_count;
            // The runtime selects the add signature from the evaluated receiver.
            parameters = target.callable == NATIVE_ADD ? NULL : native->parameters;
            result = target.call_result == TYPE_INFER ? native->result : target.call_result;
            if (mode == CALL_AWAITED && operation == NATIVE_TWEEN_PLAY) {
                result = TYPE_TWEEN_STATE;
                SemanticReferences *refs = &c->program->references;
                if (c->program->analyze && refs->count > callee_reference) {
                    refs->data[refs->count - 1].awaited_play = true;
                }
            }
        } else {
            const Function *fn = c->program->functions.data[target.callable];
            uint32_t receiver_count = target.bound_receiver ? 1 : 0;
            maximum = fn->parameter_count - receiver_count;
            required = maximum - fn->default_count;
            parameters = fn->parameters ? fn->parameters + receiver_count : NULL;
            result = fn->result;
        }
    }
    uint32_t first_argument = target.bound_receiver && target.receiver != NO_INDEX ? 1 : 0;
    uint32_t count = 0;
    for (const Argument *arg = node->as.call.arguments; arg; arg = arg->next) {
        if (count == UINT32_MAX - first_argument ||
            (size_t)count + 1 + first_argument > SIZE_MAX / sizeof(CallArgument)) {
            error(c, node->span, "BL2002", "too many function arguments");
            return expression_type(TYPE_INFER);
        }
        ++count;
    }
    if (coordinate_form) {
        const Argument *first = node->as.call.arguments;
        const Argument *coordinate = first;
        for (uint32_t i = 0; i < coordinate_index && coordinate && !coordinate->name.length; ++i) {
            coordinate = coordinate->next;
        }
        if (coordinate && !coordinate->name.length) {
            positional_coordinate = coordinate;
        } else {
            for (const Argument *arg = first; arg; arg = arg->next) {
                if (text_equal(arg->name, coordinate_form->parameters[coordinate_index].name)) {
                    parameters = coordinate_form->parameters;
                    required = coordinate_form->minimum_arguments;
                    maximum = coordinate_form->parameter_count;
                    break;
                }
            }
        }
    }
    uint32_t minimum = positional_coordinate ? coordinate_form->minimum_arguments : required;
    bool script = target.callable != NO_INDEX && !target.native;
    if ((!script && !value_tween && count < minimum) || count > maximum) {
        error(c, node->span, "BL2002", "wrong number of arguments");
        return expression_type(TYPE_INFER);
    }
    const Argument *enum_target = NULL;
    if (target.native && target.callable == NATIVE_CONVERT) {
        const Argument *argument = conversion_target_argument(node->as.call.arguments, parameters);
        Type type = argument ? conversion_enum(c, argument->value) : TYPE_INFER;
        if (c->diag->code) {
            return expression_type(TYPE_INFER);
        }
        if (type != TYPE_INFER) {
            enum_target = argument;
            result = type;
            Instruction *load = &c->fn->instructions.data[callee_ip];
            load->op = OP_ENUM_METHOD;
            load->b = type;
            load->c = NATIVE_CONVERT;
            if (c->program->analyze) {
                c->program->references.data[callee_reference].enum_conversion = type;
            }
        }
    }
    if (enum_target) {
        count = 1;
    }
    Node *variable = NULL;
    Type variable_type = TYPE_INFER;
    Expr endpoint = expression_type(TYPE_INFER);
    Span endpoint_span = node->span;
    InputGuard inputs = {.callee = callee, .guards = NO_INDEX};
    CallSite site = {.count = count + first_argument + (value_tween ? 1 : 0)};
    if (site.count) {
        site.arguments = allocate(c, node->span, (size_t)site.count * sizeof *site.arguments);
        if (!site.arguments) {
            return expression_type(TYPE_INFER);
        }
    }
    if (first_argument) {
        site.arguments[0] = (CallArgument){.span = callee_node->as.member.object->span, .reg = target.receiver};
    }
    uint32_t positional = 0;
    uint32_t i = 0;
    uint32_t supplied_required = 0;
    unsigned color_channels = 0;
    bool editor = c->program->analyze;
    bool analyze_paths = target.native && (editor || c->program->analyze_assets);
    AssetArgument local_assets[4];
    AssetArgument *asset_arguments = NULL;
    if (analyze_paths && maximum != NO_INDEX && count && has_asset_root(operation, maximum)) {
        asset_arguments = count <= sizeof local_assets / sizeof *local_assets ? local_assets :
            allocate(c, node->span, (size_t)count * sizeof *asset_arguments);
        if (!asset_arguments) return expression_type(TYPE_INFER);
    }
    for (const Argument *arg = node->as.call.arguments; arg; arg = arg->next) {
        if (arg == enum_target) {
            continue;
        }
        Type expected = TYPE_ANY;
        uint32_t parameter = i;
        if (arg->name.length && target.native && maximum == NO_INDEX) {
            error(c, arg->name_span, "BL2002", "print accepts positional arguments only");
            return expression_type(TYPE_INFER);
        }
        if (parameters) {
            uint32_t index = arg->name.length ? parameter_index(parameters, maximum, arg->name)
                                             : positional++;
            if (index == NO_INDEX || (arg->name.length && index < positional)) {
                error(c, arg->name_span, "BL2002",
                      index == NO_INDEX ? "unknown argument '%.*s'" : "argument '%.*s' already supplied",
                      (int)arg->name.length, arg->name.data);
                return expression_type(TYPE_INFER);
            }
            expected = parameters[index].type;
            if (parameters[index].element) {
                expected = types_array(&c->program->types, parameters[index].element);
                if (expected == TYPE_INFER) {
                    error(c, arg->value->span, "BL0001", "cannot allocate argument array type");
                    return expression_type(TYPE_INFER);
                }
            }
            parameter = index;
            supplied_required += index < required;
            if (operation == NATIVE_COLOR) color_channels |= 1u << index;
            if (c->program->analyze && arg->name.length && !target.native && target.callable != NO_INDEX) {
                const Function *fn = c->program->functions.data[target.callable];
                if (!program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
                    .span = arg->name_span, .target = &fn->module->source, .target_span = parameters[index].span,
                    .name = arg->name, .type = expected, .kind = SEMANTIC_VALUE, .callable = NO_INDEX})) {
                    return expression_type(TYPE_INFER);
                }
            }
        }
        uint32_t slot = reg(c, arg->value->span);
        uint32_t first = next_ip(c);
        bool save_value = parameter == native_snapshot_parameter(operation);
        bool startup = native_scene_startup(operation) && save_value;
        if (startup && operation != NATIVE_SCENE_ADD) c->program->extended_scene_data = true;
        if (target.callable == NO_INDEX) {
            // The guard checks the actual callee before protecting a literal.
            uint32_t data = native_snapshot_parameter(NATIVE_SCENE_ADD);
            startup = arg->name.length ? text_equal(arg->name, natives[NATIVE_SCENE_ADD].parameters[data].name) :
                                         i == data || i == native_snapshot_parameter(NATIVE_SCENE_REPLACE);
            save_value = startup || (arg->name.length ?
                text_equal(arg->name, natives[NATIVE_BINARY_ENCODE].parameters[0].name) : i < 2);
        }
        Type scalar = operation == NATIVE_CONVERT && parameter == 1 ? conversion_builtin(c, arg->value) : TYPE_INFER;
        if (c->diag->code) return expression_type(TYPE_INFER);
        Expr value;
        if (scalar != TYPE_INFER) {
            result = scalar;
            value = emit_constant(c, arg->value->span, slot, value_string(text_from_cstr(type_name(scalar))));
        } else {
            bool lookup = operation == NATIVE_GET && (parameter == 0 || parameter == 2);
            SaveInput outer = c->save;
            if (save_value) c->save = (SaveInput){arg->value, callee};
            InputGuard *previous = c->input;
            NodeKind kind = arg->value->kind;
            bool indexed = (mode == CALL_PLAIN || startup) && first_argument + i <= UINT8_MAX &&
                (kind == AST_INDEX || kind == AST_MEMBER || kind == AST_ARRAY || kind == AST_DICT) &&
                (target.callable == NO_INDEX || operation == NATIVE_PRINT ||
                 (parameter < 32 && (native_indexed_inputs(operation) & (1u << parameter))));
            if (indexed && mode != CALL_PLAIN && target.callable == NO_INDEX && inputs.callee == callee) {
                // A function parameter can also refer to a different native reader.
                // Only scene startup can extend an indexed input across the call.
                const NativeId readers[] = {NATIVE_SCENE_ADD, NATIVE_SCENE_REPLACE, NATIVE_XPACK_ADD_SCENE};
                enum { READER_COUNT = sizeof(readers) / sizeof(readers[0]) };
                uint32_t matched[READER_COUNT - 1];
                inputs.callee = reg(c, arg->value->span);
                for (uint32_t j = 0; j < READER_COUNT; ++j) {
                    instruction(c, node->span, OP_NATIVE, inputs.callee, readers[j], 0);
                    emit(c, node->span, OP_BINARY, inputs.callee, inputs.callee, callee, TOK_EQ);
                    if (j + 1 < READER_COUNT) {
                        matched[j] = instruction(c, node->span, OP_JUMP_TRUE, inputs.callee, NO_INDEX, 0);
                    }
                }
                uint32_t skip = instruction(c, node->span, OP_JUMP_FALSE, inputs.callee, NO_INDEX, 0);
                for (uint32_t j = 0; j + 1 < READER_COUNT; ++j) patch(c, matched[j], next_ip(c));
                instruction(c, node->span, OP_MOVE, inputs.callee, callee, 0);
                patch(c, skip, next_ip(c));
            }
            // Later arguments can need more scratch registers than the
            // original lookup, including nested calls in named arguments.
            bool tracking = indexed || inputs.guards != NO_INDEX;
            if (tracking) {
                inputs.source = indexed ? arg->value : NULL;
                inputs.argument = (uint8_t)(first_argument + i);
                c->input = &inputs;
            }
            value = compile_source_child(c, lookup ? node : NULL, arg->value, slot,
                                         arg == positional_coordinate ? TYPE_ANY : expected, true);
            c->input = previous;
            if (tracking && previous && previous->peak < inputs.peak) previous->peak = inputs.peak;
            c->save = outer;
        }
        // A later option can throw after a temporary has adopted named
        // children, before the native can restore their original ownership.
        bool group = (operation == NATIVE_TWEEN_SEQUENCE || operation == NATIVE_TWEEN_PARALLEL ||
                      target.callable == NO_INDEX) &&
                     (arg->name.length ? text_equal(arg->name, natives[NATIVE_TWEEN_SEQUENCE].parameters[0].name) : i == 0);
        bool blockers = (operation == NATIVE_BLIT_LIGHT || target.callable == NO_INDEX) &&
                        (arg->name.length ? text_equal(arg->name, natives[NATIVE_BLIT_LIGHT].parameters[10].name) : i == 10);
        bool array_argument = (group || blockers) && (type_base(value.type) == TYPE_ARRAY || value.type == TYPE_ANY);
        bool snapshot = save_value && (type_base(value.type) == TYPE_ARRAY || type_base(value.type) == TYPE_DICT ||
                                       value.type == TYPE_ANY);
        if (arg->next && !c->diag->code && (array_argument || snapshot) &&
            (arg->value->kind == AST_ARRAY || arg->value->kind == AST_DICT ||
             arg->value->kind == AST_CALL || arg->value->kind == AST_AWAIT)) {
            instruction(c, arg->value->span, OP_GUARD_CHILDREN, slot, callee, 0);
        }
        if (arg == positional_coordinate && !c->diag->code) {
            Type coordinate = coordinate_form->parameters[coordinate_index].type;
            if (value.type == coordinate) {
                parameters = coordinate_form->parameters;
                required = coordinate_form->minimum_arguments;
                maximum = coordinate_form->parameter_count;
                expected = coordinate;
            } else if (value.type == TYPE_ANY) {
                // The evaluated position determines which native parameter list is bound.
                parameters = NULL;
                required = minimum;
                expected = TYPE_ANY;
            } else if (!static_compatible(expected, value.type)) {
                error(c, arg->value->span, "BL2001", "expected %s or %s, got %s", type_name(expected),
                      type_name(coordinate), types_name(&c->program->types, value.type));
                return expression_type(TYPE_INFER);
            }
            if (count < required || count > maximum) {
                error(c, node->span, "BL2002", "wrong number of arguments");
                return expression_type(TYPE_INFER);
            }
        }
        // Direct resource queries can inspect the identity of a released binding.
        if (target.native && (target.callable == NATIVE_RESOURCE_VALID || target.callable == NATIVE_RESOURCE_INFO ||
                              target.callable == NATIVE_FREE) && next_ip(c) == first + 1) {
            Instruction *load = c->fn->instructions.data + first;
            if (load->op == OP_GET_GLOBAL || load->op == OP_GET_CAPTURE) {
                load->c = LOAD_FOR_INSPECTION;
            }
        }
        Type alternate = parameters ? parameters[parameter].alternate : TYPE_INFER;
        if (alternate && !static_compatible(expected, value.type)) {
            if (!static_compatible(alternate, value.type)) {
                error(c, arg->value->span, "BL2001", "expected %s or %s, got %s",
                      type_name(expected), type_name(alternate), types_name(&c->program->types, value.type));
                return expression_type(TYPE_INFER);
            }
            expected = alternate;
        }
        if (!require_type(c, arg->value->span, expected, value)) {
            return expression_type(TYPE_INFER);
        }
        if (native_draw_source_argument(operation, parameter) && value.type != TYPE_ANY &&
            value.type != TYPE_IMAGE && value.type != TYPE_CANVAS && value.type != TYPE_ANIMATOR) {
            error(c, arg->value->span, "BL2001", "expected image, canvas or animator, got %s",
                  types_name(&c->program->types, value.type));
            return expression_type(TYPE_INFER);
        }
        const NativeAssetPath *asset_path = analyze_paths ? native_asset_path(operation, parameter) : NULL;
        if (asset_arguments) {
            asset_arguments[i] = (AssetArgument){asset_path, arg->value, parameter,
                                                asset_root_literal(arg->value, value)};
        } else if (asset_path && !record_asset_path(c, asset_path, (Text){0}, arg->value)) {
            return expression_type(TYPE_INFER);
        }
        if (enum_target) {
            Value converted;
            const char *failure = value.constant ? native_convert_enum(&c->program->types, result, value.value, &converted) :
                (value.type == TYPE_ANY || value.type == TYPE_STRING || type_is_number(value.type) ? NULL : "expected a string or number");
            if (failure) {
                error(c, arg->value->span, "BL2001", "%s for enum %s", failure, types_name(&c->program->types, result));
                return expression_type(TYPE_INFER);
            }
        }
        if (value_tween && parameter == 0) {
            variable = arg->value;
            variable_type = value.type;
        } else if (value_tween && parameter == 1) {
            endpoint = value;
            endpoint_span = arg->value->span;
        }
        site.arguments[first_argument + i++] = (CallArgument){arg->name, arg->value->span, slot};
    }
    // Dynamic calls bind at runtime. Enum conversion consumes its type
    // argument separately, and color and assert have specific diagnostics.
    if (parameters && supplied_required < required && !enum_target &&
        operation != NATIVE_COLOR && operation != NATIVE_ASSERT) {
        for (uint32_t j = positional; j < required; ++j) {
            const Argument *arg = node->as.call.arguments;
            while (arg && !text_equal(arg->name, parameters[j].name)) arg = arg->next;
            if (!arg) {
                Text name = parameters[j].name;
                error(c, node->span, "BL2002", "missing argument '%.*s'", (int)name.length, name.data);
                return expression_type(TYPE_INFER);
            }
        }
    }
    if (operation == NATIVE_COLOR) {
        const char *failure = color_constructor_error(color_channels);
        if (failure) {
            error(c, node->span, "BL2002", "%s", failure);
            return expression_type(TYPE_INFER);
        }
    }
    if (asset_arguments && !record_rooted_asset_paths(c, asset_arguments, count)) {
        return expression_type(TYPE_INFER);
    }
    if (target.native && target.callable == NATIVE_ASSERT && count == 1 &&
        site.arguments[0].name.length &&
        !text_equal(site.arguments[0].name, parameters[0].name)) {
        error(c, node->span, "BL2002", "assert requires the condition argument");
        return expression_type(TYPE_INFER);
    }
    if (value_tween) {
        if (!variable || variable->kind != AST_NAME) {
            error(c, variable ? variable->span : node->span, "BL2002",
                  "tween.value needs a writable variable, use tween.property for fields or elements");
            return expression_type(TYPE_INFER);
        }
        Binding binding;
        if (!resolve_binding(c, variable, &binding, true)) return expression_type(TYPE_INFER);
        if (binding.constant) {
            error(c, variable->span, "BL2002", "cannot animate a constant with tween.value");
            return expression_type(TYPE_INFER);
        }
        if (!type_is_number(variable_type) && variable_type != TYPE_VEC2 && variable_type != TYPE_COLOR &&
            variable_type != TYPE_ANY) {
            error(c, variable->span, "BL2001", "tween.value needs a number, vec2 or color variable");
            return expression_type(TYPE_INFER);
        }
        if (!require_type(c, endpoint_span, variable_type, endpoint)) return expression_type(TYPE_INFER);
        uint32_t setter = reg(c, variable->span);
        if (!tween_setter(c, variable, variable_type, setter)) return expression_type(TYPE_INFER);
        site.arguments[i] = (CallArgument){native_tween_value_call.parameters[maximum].name, variable->span, setter};
    }
    uint32_t index = (uint32_t)c->fn->calls.count;
    if (c->fn->calls.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->calls, site)) {
        error(c, node->span, "BL0001", "cannot allocate another call site");
        return expression_type(TYPE_INFER);
    }
    bool discarded = node == c->discarded_call || mode == CALL_DEFERRED;
    const NativeDiscard *discard = discarded ? native_discard_result(operation) : NULL;
    if (mode != CALL_DEFERRED) {
        uint32_t ip = instruction(c, node->span, mode == CALL_AWAITED ? OP_AWAIT_CALL : OP_CALL, dst, callee, index);
        if (ip != NO_INDEX && (discard || (discarded && target.callable == NO_INDEX))) {
            c->fn->instructions.data[ip].operation = CALL_DISCARD_RESULT;
        }
    }
    // Like loop receivers, place saved roots past the expression scratch
    // registers. Patch the call site only after nested calls have compiled.
    if (inputs.peak > c->next_reg) c->next_reg = inputs.peak;
    if (mode == CALL_DEFERRED) {
        // Defers run backwards. Register in construction order to keep
        // the same release order as ordinary calls.
        uint32_t head = NO_INDEX;
        while (inputs.guards != NO_INDEX) {
            uint32_t ip = inputs.guards;
            Instruction *guard = &c->fn->instructions.data[ip];
            inputs.guards = guard->c;
            guard->c = head;
            head = ip;
        }
        inputs.guards = head;
    }
    while (inputs.guards != NO_INDEX) {
        uint32_t ip = inputs.guards;
        Instruction *guard = &c->fn->instructions.data[ip];
        inputs.guards = guard->c;
        guard->c = index;
        if (guard->a == NO_INDEX) {
            // Only saved startup receivers need the extended lifetime. Mark
            // the existing guard so older players reject the whole image.
            guard->scene_input = mode != CALL_PLAIN;
            uint32_t owner = reg(c, node->span);
            guard->a = c->fn->instructions.data[ip - 1].a = owner;
            uint8_t argument = guard->operation;
            if (mode == CALL_DEFERRED) {
                defer_input(c, node->span, owner, inputs.callee, index, argument);
                mark = c->next_reg;
            } else {
                instruction(c, node->span, OP_RELEASE_INPUT, owner, inputs.callee, site.arguments[argument].reg);
            }
        }
    }
    if (mode == CALL_DEFERRED) instruction(c, node->span, OP_DEFER_CALL, callee, index, 0);
    c->next_reg = mark;
    Expr expression = expression_type(result);
    expression.discard = discard;
    expression.allocates_root = target.native &&
        (target.callable == NATIVE_COPY || target.callable == NATIVE_CREATE);
    return expression;
}

static bool imported_member(Compiler *c, const Node *node)
{
    return node->kind == AST_MEMBER && node->as.member.object->kind == AST_NAME &&
        module_import(c->fn->module, node->as.member.object->as.text);
}

static const Symbol *nominal_receiver(Compiler *c, const Node *node)
{
    const Symbol *symbol = NULL;
    if (node->kind == AST_NAME) {
        Binding binding;
        if (lexical_binding(c, node->as.text, node->span, &binding)) {
            return NULL;
        }
        symbol = module_symbol(c->fn->module, node->as.text);
    } else if (imported_member(c, node)) {
        const Import *import = module_import(c->fn->module, node->as.member.object->as.text);
        if (import->module) {
            symbol = module_symbol(import->module, node->as.member.name);
            if (symbol && !symbol->exported) {
                return NULL;
            }
        }
    }
    if (!symbol || symbol->global != NO_INDEX) {
        return NULL;
    }
    if (c->program->analyze) {
        Span span = node->kind == AST_MEMBER ? node->as.member.name_span : node->span;
        if (node->kind == AST_MEMBER &&
            !module_use(c, module_import(c->fn->module, node->as.member.object->as.text), node->as.member.object)) {
            return NULL;
        }
        if (!program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
            .span = span, .target = &symbol->module->source, .target_span = symbol->span,
            .name = symbol->name, .type = symbol->type, .kind = SEMANTIC_TYPE,
            .callable = NO_INDEX, .exported = symbol->exported})) {
            return NULL;
        }
    }
    return symbol;
}

static Expr compile_factory_access(Compiler *c, const Node *node, const Symbol *owner, uint32_t dst)
{
    Text name = node->as.member.name;
    Span span = node->as.member.name_span;
    const RecordFactory *factory = record_factory(owner->record, name);
    if (!factory || (!factory->exported && owner->module != c->fn->module)) {
        error(c, span, "BL2002", "no visible factory '%.*s' on '%.*s'",
              (int)name.length, name.data, (int)owner->name.length, owner->name.data);
        return expression_type(TYPE_INFER);
    }
    if (c->program->analyze && !program_reference(c->program, c->diag, (SemanticReference){
        .source = &c->fn->module->source, .span = span, .target = &owner->module->source,
        .target_span = factory->span, .name = name, .type = TYPE_FN, .kind = SEMANTIC_FUNCTION,
        .factory_owner = owner->type, .callable = factory->function, .exported = factory->exported})) {
        return expression_type(TYPE_INFER);
    }
    instruction(c, node->span, OP_FUNCTION, dst, factory->function, 0);
    Expr result = expression_type(TYPE_FN);
    result.callable = factory->function;
    return result;
}

static Expr compile_enum_method(Compiler *c, const Node *node, uint32_t dst, Type type, NativeId method)
{
    Expr result = expression_type(TYPE_FN);
    Type element = native_enum_list_element(method, type);
    if (element != TYPE_INFER) {
        result.call_result = types_array(&c->program->types, element);
        if (result.call_result == TYPE_INFER) {
            error(c, node->span, "BL0001", "cannot allocate enum list type");
            return expression_type(TYPE_INFER);
        }
    }
    if (c->program->analyze && !program_reference(c->program, c->diag, (SemanticReference){
        .source = &c->fn->module->source, .span = node->as.member.name_span, .name = node->as.member.name,
        .type = TYPE_FN, .kind = SEMANTIC_MEMBER, .callable = method, .native = true, .enum_list_element = element})) {
        return expression_type(TYPE_INFER);
    }
    instruction(c, node->span, OP_ENUM_METHOD, dst, type, method);
    result.callable = method;
    result.native = true;
    return result;
}

static Expr compile_access_value(Compiler *c, const Node *node, uint32_t dst, bool called,
                                 Expr object, uint32_t mark);

static Expr compile_access(Compiler *c, const Node *node, uint32_t dst, bool called)
{
    bool member = node->kind == AST_MEMBER;
    if (member && imported_member(c, node)) {
        return compile_name(c, node, dst);
    }
    if (member && node->as.member.object->kind == AST_MEMBER) {
        const Node *group = node->as.member.object;
        const Node *receiver = group->as.member.object;
        if (receiver->kind == AST_NAME) {
            const Import *import = module_import(c->fn->module, receiver->as.text);
            if (import && import->library) {
                Value value = {0};
                Text name = node->as.member.name;
                Text group_name = group->as.member.name;
                const NativeConstantGroup *constants = native_constant_group(import->library, group_name);
                const NativeConstant *constant = native_constant_member(constants, name);
                Type type;
                if (constants) {
                    if (constant) value = constant->value;
                    type = value_type(value);
                } else {
                    type = native_constant(import->library, group_name, name, &value);
                }
                if (type != TYPE_INFER) {
                    NativeId method = called && !constants ? native_enum_type_method(name) : NATIVE_COUNT;
                    if (method != NATIVE_COUNT) {
                        if (c->program->analyze && !module_use(c, import, receiver)) {
                            return expression_type(TYPE_INFER);
                        }
                        return compile_enum_method(c, node, dst, type, method);
                    }
                    if (value.kind != VALUE_VOID) {
                        if (c->program->analyze && (!module_use(c, import, receiver) ||
                            !program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
                                .span = node->as.member.name_span, .name = name, .constant = constant, .type = type,
                                .kind = SEMANTIC_MEMBER, .callable = NO_INDEX, .native = true}))) {
                            return expression_type(TYPE_INFER);
                        }
                        return emit_constant(c, node->span, dst, value);
                    }
                    if (!constants) group_name = text_from_cstr(type_name(type));
                    error(c, node->as.member.name_span, "BL2002", "unknown %.*s member '%.*s'",
                          (int)group_name.length, group_name.data, (int)name.length, name.data);
                    return expression_type(TYPE_INFER);
                }
            }
        }
    }
    const Symbol *nominal = member ? nominal_receiver(c, node->as.member.object) : NULL;
    if (nominal && nominal->record) {
        return compile_factory_access(c, node, nominal, dst);
    }
    if (nominal && type_base(nominal->type) == TYPE_ENUM) {
        Text name = node->as.member.name;
        NativeId method = called ? native_enum_type_method(name) : NATIVE_COUNT;
        if (method != NATIVE_COUNT) {
            return compile_enum_method(c, node, dst, nominal->type, method);
        }
        size_t count;
        const EnumMember *members = types_enum_members(&c->program->types, nominal->type, &count);
        for (size_t i = 0; i < count; ++i) {
            const EnumMember *option = &members[i];
            if (text_equal(option->name, name)) {
                if (c->program->analyze &&
                    !program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
                        .span = node->as.member.name_span, .target = &nominal->module->source,
                        .target_span = option->span, .name = name, .type = nominal->type,
                        .kind = SEMANTIC_MEMBER, .callable = NO_INDEX, .exported = nominal->exported})) {
                    return expression_type(TYPE_INFER);
                }
                return emit_constant(c, node->span, dst, (Value){VALUE_ENUM, {
                    .enumeration = {nominal->type, option->value}}});
            }
        }
        error(c, node->as.member.name_span, "BL2002", "unknown enum member '%.*s'",
              (int)name.length, name.data);
        return expression_type(TYPE_INFER);
    }
    const Node *source = member ? node->as.member.object : node->as.index.object;
    Span index_span = member ? node->as.member.name_span : node->as.index.index->span;
    Type static_type = member && source->kind == AST_NAME ? native_static_type(source->as.text) : TYPE_INFER;
    NativeId static_method = static_type != TYPE_INFER ? native_static_method(static_type, node->as.member.name) : NATIVE_COUNT;
    const NativeConstant *constant = static_type != TYPE_INFER ?
        native_static_constant(static_type, node->as.member.name) : NULL;
    if (static_method != NATIVE_COUNT || constant) {
        Binding binding;
        if (!resolve_binding(c, source, &binding, false)) {
            return expression_type(TYPE_INFER);
        }
        if (!binding.source && binding.slot == NO_INDEX && binding.callable == native_type_constructor(static_type)) {
            if (c->program->analyze) {
                const Source *origin = &c->fn->module->source;
                if (!program_reference(c->program, c->diag, (SemanticReference){.source = origin,
                        .span = identifier_span(origin, source), .name = source->as.text, .type = static_type,
                        .kind = SEMANTIC_TYPE, .callable = NO_INDEX, .native = true}) ||
                    !program_reference(c->program, c->diag, (SemanticReference){.source = origin,
                        .span = index_span, .name = node->as.member.name, .type = constant ? static_type : TYPE_FN,
                        .receiver_type = static_type, .kind = constant ? SEMANTIC_VALUE : SEMANTIC_FUNCTION,
                        .callable = constant ? NO_INDEX : (uint32_t)static_method, .constant = constant,
                        .native = true})) return expression_type(TYPE_INFER);
            }
            if (constant) return emit_constant(c, node->span, dst, constant->value);
            instruction(c, node->span, OP_NATIVE, dst, static_method, 0);
            Expr result = expression_type(TYPE_FN);
            result.native = true;
            result.callable = static_method;
            return result;
        }
    }
    uint32_t mark = c->next_reg;
    Expr object = compile_source_child(c, node, source, dst, TYPE_INFER, true);
    return compile_access_value(c, node, dst, called, object, mark);
}

static bool value_method_receiver(Type base)
{
    return base == TYPE_STRING || base == TYPE_VEC2 || base == TYPE_RECT || base == TYPE_COLOR ||
           base == TYPE_ENUM || native_enum(base);
}

static Expr compile_access_value(Compiler *c, const Node *node, uint32_t dst, bool called,
                                 Expr object, uint32_t mark)
{
    bool member = node->kind == AST_MEMBER;
    const Node *source = member ? node->as.member.object : node->as.index.object;
    Span index_span = member ? node->as.member.name_span : node->as.index.index->span;
    if (c->diag->code) return expression_type(TYPE_INFER);
    Type base = type_base(object.type);
    // Reading a value method captures its receiver just like the callee of a direct call.
    // Keep dynamic lookups, collection keys and borrowed resources on their existing paths.
    NativeId method = NATIVE_COUNT;
    if (member && (called || value_method_receiver(base))) {
        method = native_method(base, node->as.member.name);
    }
    const RecordShape *shape = member ? types_shape(&c->program->types, object.type) : NULL;
    if (shape) {
        Text name = node->as.member.name;
        const RecordMethod *receiver_method = record_method(shape, name);
        if (receiver_method) {
            const Function *fn = c->program->functions.data[receiver_method->function];
            if (!receiver_method->exported && fn->module != c->fn->module) {
                error(c, index_span, "BL2002", "receiver method '%.*s' is private", (int)name.length, name.data);
                return expression_type(TYPE_INFER);
            }
            if (c->program->analyze && !program_reference(c->program, c->diag, (SemanticReference){
                .source = &c->fn->module->source, .span = index_span, .target = &fn->module->source,
                .target_span = fn->declaration ? fn->declaration->as.function.name_span : fn->span,
                .name = name, .type = TYPE_FN,
                .receiver_type = object.type, .kind = SEMANTIC_MEMBER, .callable = fn->index,
                .receiver_method = true, .exported = receiver_method->exported})) {
                return expression_type(TYPE_INFER);
            }
            Expr result = expression_type(TYPE_FN);
            result.callable = fn->index;
            result.bound_receiver = true;
            bool lifecycle = text_equal(name, text_from_cstr("enter")) || text_equal(name, text_from_cstr("exit"));
            if (!called || lifecycle) {
                uint32_t key = reg(c, index_span);
                emit_constant(c, index_span, key, value_string(name));
                instruction(c, node->span, OP_METHOD, dst, dst, key);
                result.receiver = NO_INDEX;
            } else {
                uint32_t receiver = reg(c, source->span);
                instruction(c, source->span, OP_MOVE, receiver, dst, 0);
                instruction(c, index_span, OP_FUNCTION, dst, fn->index, 0);
                result.receiver = receiver;
            }
            return result;
        }
        size_t offset = record_field(shape, name);
        if (offset != SIZE_MAX) {
            if (c->program->analyze &&
                !record_reference(c, record_symbol(c->program, object.type), offset, index_span)) {
                return expression_type(TYPE_INFER);
            }
            instruction(c, node->span, OP_RECORD_GET, dst, dst, (uint32_t)offset);
            Type type = shape->fields[offset].type;
            if (type == TYPE_INFER) {
                const Symbol *symbol = record_symbol(c->program, object.type);
                type = c->program->functions.data[symbol->record->default_functions[offset]]->default_field->type;
            }
            return expression_type(type == TYPE_INFER ? TYPE_ANY : type);
        }
        if (method == NATIVE_COUNT) {
            if (!member_reference(c, node, object, TYPE_INFER)) {
                return expression_type(TYPE_INFER);
            }
            const char *message = called && shape->method_count ? "named dictionary has no method or field '%.*s'" :
                                               "unknown named dictionary field '%.*s'";
            error(c, index_span, "BL2002", message, (int)name.length, name.data);
            return expression_type(TYPE_INFER);
        }
    }
    uint32_t index = reg(c, index_span);
    Expr position = member ? emit_constant(c, index_span, index, value_string(node->as.member.name)) :
                             compile_expression(c, node->as.index.index, index);
    c->next_reg = mark;
    if (method != NATIVE_COUNT || (member && called && base == TYPE_ANY)) {
        if (base != TYPE_ANY && c->program->analyze && !program_reference(c->program, c->diag, (SemanticReference){
            .source = &c->fn->module->source, .span = index_span, .name = node->as.member.name,
            .type = TYPE_FN, .receiver_type = object.type, .kind = SEMANTIC_MEMBER, .native = true, .callable = method})) {
            return expression_type(TYPE_INFER);
        }
        instruction(c, node->span, OP_METHOD, dst, dst, index);
        if (base == TYPE_STRING || base == TYPE_ARRAY || base == TYPE_CHECKED_BINARY || game_value_type(base) ||
            (base != TYPE_ANY && method == NATIVE_ENUM_NAME)) {
            Expr result = expression_type(TYPE_FN);
            result.native = true;
            result.callable = method;
            return result;
        }
        return expression_type(TYPE_ANY);
    }
    const char *unknown = native_member_error(base);
    if (member && c->program->discover_members && !unknown && !member_reference(c, node, object, TYPE_INFER)) {
        return expression_type(TYPE_INFER);
    }
    if (!c->diag->code && base != TYPE_DICT && base != TYPE_ANY && !unknown &&
        (member || (base != TYPE_STRING && base != TYPE_ARRAY))) {
        error(c, source->span, "BL2001", member ? "member access requires a dictionary" :
                                                "indexing requires a collection or string");
        return expression_type(TYPE_INFER);
    }
    Type key = unknown ? TYPE_STRING :
               base == TYPE_DICT ? types_key(&c->program->types, object.type) :
                                   base == TYPE_ANY ? TYPE_ANY : TYPE_NUMBER;
    if (!require_type(c, index_span, key, position)) {
        return expression_type(TYPE_INFER);
    }
    if (!member && !record_key_reference(c, object.type, node->as.index.index)) {
        return expression_type(TYPE_INFER);
    }
    uint32_t ip = instruction(c, node->span, OP_INDEX, dst, dst, index);
    if (ip != NO_INDEX && !member && source->kind == AST_CALL) {
        c->fn->instructions.data[ip].operation = INDEX_CALL_RESULT;
    }
    Type element = base == TYPE_ARRAY ? types_element(&c->program->types, object.type) :
        base == TYPE_DICT ? TYPE_ANY : base == TYPE_SIGNAL || base == TYPE_RANDOM_GENERATOR ? TYPE_FN : base;
    if (base == TYPE_DICT && c->program->discover_members) {
        // Missing dictionary keys yield nil. Use the value type for editor discovery only.
        element = types_element(&c->program->types, object.type);
        if (!member) {
            const RecordShape *record = types_shape(&c->program->types, object.type);
            Text field = literal_string(position);
            size_t offset = record && field.data ? record_field(record, field) : SIZE_MAX;
            if (offset != SIZE_MAX) element = record->fields[offset].type;
        }
    }
    if (member && unknown) {
        NativeMember field = find_native_member(base, node->as.member.name);
        element = field.type;
        if (field.read_only && c->program->analyze) {
            if (!program_reference(c->program, c->diag, (SemanticReference){.source = &c->fn->module->source,
                    .span = index_span, .name = node->as.member.name, .type = element, .receiver_type = object.type,
                    .kind = SEMANTIC_MEMBER, .callable = NO_INDEX, .documentation = text_from_cstr("Read-only.")})) {
                return expression_type(TYPE_INFER);
            }
        } else if (!member_reference(c, node, object, element)) {
            return expression_type(TYPE_INFER);
        }
        if (element == TYPE_INFER) {
            error(c, index_span, "BL2002", "%s", unknown);
        }
        Expr result = expression_type(type_is_number(element) ? TYPE_NUMBER : element);
        result.call_result = base == TYPE_SIGNAL ? TYPE_INFER : field.call_result;
        return result;
    } else if (game_value_type(base) || base == TYPE_TIMER || base == TYPE_TILE_ROOM) {
        element = TYPE_ANY;
    } else if (base == TYPE_DATE) {
        element = TYPE_NUMBER;
    }
    return expression_type(type_is_number(element) ? TYPE_NUMBER : element);
}


static Expr compile_interpolation(Compiler *c, const Node *node, uint32_t dst)
{
    uint32_t start = c->next_reg;
    for (const Node *part = node->as.expression; part; part = part->next) {
        reg(c, part->span);
    }
    uint32_t count = c->next_reg - start;
    uint32_t slot = start;
    for (const Node *part = node->as.expression; part; part = part->next, ++slot) {
        Expr expr = compile_expression(c, part, slot);
        if (!require_type(c, part->span, TYPE_ANY, expr)) {
            return expression_type(TYPE_INFER);
        }
    }
    instruction(c, node->span, OP_INTERPOLATE, dst, start, count);
    c->next_reg = start;
    return expression_type(TYPE_STRING);
}

static Expr compile_array(Compiler *c, const Node *node, uint32_t dst, Type expected)
{
    Type explicit_element = type_base(expected) == TYPE_ARRAY && expected != TYPE_ARRAY ?
        types_element(&c->program->types, expected) : TYPE_INFER;
    uint32_t start = c->next_reg;
    for (const Node *item = node->as.expression; item; item = item->next) {
        reg(c, item->span);
    }
    uint32_t count = c->next_reg - start;
    uint32_t slot = start;
    Type common = TYPE_INFER;
    bool dynamic = false;
    for (const Node *item = node->as.expression; item; item = item->next, ++slot) {
        Expr expr = compile_source_child(c, node, item, slot, explicit_element, false);
        if (!require_type(c, item->span, explicit_element == TYPE_INFER ? TYPE_ANY : explicit_element,
                          expr)) {
            return expression_type(TYPE_INFER);
        }
        Type type = type_is_number(expr.type) ? TYPE_NUMBER : expr.type;
        if (type == TYPE_ANY || type == TYPE_ARRAY) {
            dynamic = true;
        } else if (common == TYPE_INFER) {
            common = type;
        } else if (common != type) {
            common = TYPE_ANY;
        }
    }
    Type element = explicit_element;
    if (element == TYPE_INFER && (!dynamic || common == TYPE_ANY)) {
        element = common == TYPE_INFER ? TYPE_ANY : common;
    }
    ArraySite array = {element, count};
    uint32_t site = (uint32_t)c->fn->arrays.count;
    if (c->fn->arrays.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->arrays, array)) {
        error(c, node->span, "BL0001", "cannot allocate array literal metadata");
        return expression_type(TYPE_INFER);
    }
    Type type = element == TYPE_INFER ? TYPE_ARRAY : types_array(&c->program->types, element);
    if (type == TYPE_INFER) {
        error(c, node->span, "BL0001", "cannot allocate array type");
    }
    instruction(c, node->span, OP_ARRAY, dst, start, site);
    c->next_reg = start;
    return expression_type(type);
}

static Expr compile_closure(Compiler *c, const Node *node, uint32_t dst)
{
    uint32_t index = add_function(c->program, c->fn->module, node, c->diag);
    if (index == NO_INDEX) {
        return expression_type(TYPE_INFER);
    }
    Function *fn = c->program->functions.data[index];
    fn->lexical_parent = c->fn;
    fn->local_name = fn->name.length != 0;
    if (!fn->name.length) {
        fn->name = text_from_cstr("<fn>");
    }
    if (!compile_function(c->program, fn, c->diag, c)) {
        return expression_type(TYPE_INFER);
    }
    instruction(c, node->span, fn->captures.count ? OP_CLOSURE : OP_FUNCTION, dst, index, 0);
    Expr result = expression_type(TYPE_FN);
    result.callable = index;
    return result;
}

static Expr compile_await(Compiler *c, const Node *node, uint32_t dst)
{
    if (c->defer_depth) {
        error(c, node->span, "BL2002", "deferred code cannot await");
        return expression_type(TYPE_INFER);
    }
    c->fn->may_await = true;
    const Node *operand = node->as.expression;
    if (operand->kind == AST_CALL) {
        bool loop_source = c->loop && c->loop->source == node;
        if (loop_source) c->loop->source = operand;
        Expr result = compile_call(c, operand, dst, CALL_AWAITED);
        if (loop_source) c->loop->source = node;
        return result;
    }
    uint32_t resume = next_ip(c);
    Expr result = compile_expression(c, operand, dst);
    if (result.type != TYPE_BOOL && result.type != TYPE_ANY && result.type != TYPE_SIGNAL &&
        !(result.native && result.callable == NATIVE_TIME_FRAME)) {
        error(c, operand->span, "BL2001",
              "await requires a call, a signal, time.frame or a boolean condition");
        return expression_type(TYPE_INFER);
    }
    instruction(c, node->span, OP_AWAIT, dst, resume, 0);
    return expression_type(TYPE_VOID);
}

static Expr compile_signal(Compiler *c, const Node *node, uint32_t dst)
{
    size_t count = 0;
    for (const Parameter *p = node->as.signal.parameters; p; p = p->next) {
        ++count;
        if (count >= NO_INDEX || count > SIZE_MAX / sizeof(ParameterInfo)) {
            error(c, p->span, "BL2002", "too many signal parameters");
            return expression_type(TYPE_INFER);
        }
    }
    ParameterInfo *parameters = count ? allocate(c, node->span, count * sizeof *parameters) : NULL;
    if (count && !parameters) {
        return expression_type(TYPE_INFER);
    }
    uint32_t index = 0;
    for (const Parameter *p = node->as.signal.parameters; p; p = p->next, ++index) {
        if (parameter_index(parameters, index, p->name) != NO_INDEX) {
            error(c, p->span, "BL2002", "duplicate signal parameter '%.*s'", (int)p->name.length, p->name.data);
            return expression_type(TYPE_INFER);
        }
        Type type = resolve_type(c->program, c->fn->module, c->diag, p->type);
        if (c->diag->code) {
            return expression_type(TYPE_INFER);
        }
        parameters[index] = (ParameterInfo){.name = p->name, .type = type, .span = p->span};
    }
    SignalInfo info = {node->as.signal.name, parameters, (uint32_t)count};
    index = (uint32_t)c->fn->signals.count;
    if (c->fn->signals.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->signals, info)) {
        error(c, node->span, "BL0001", "cannot allocate signal metadata");
        return expression_type(TYPE_INFER);
    }
    instruction(c, node->span, OP_SIGNAL, dst, index, 0);
    return expression_type(TYPE_SIGNAL);
}

static Expr compile_default(Compiler *c, const Node *node, uint32_t dst, Type type)
{
    if (c->diag->code) {
        return expression_type(TYPE_INFER);
    }
    Span span = node->span;
    Value value;
    if (value_scalar_default(type, &value)) {
        return emit_constant(c, span, dst, value);
    }
    switch (type_base(type)) {
    case TYPE_ARRAY: case TYPE_DICT: {
        const Symbol *record = types_shape(&c->program->types, type) ? record_symbol(c->program, type) : NULL;
        if (record) {
            return compile_record_constructor(c, NULL, span, NULL, record, dst);
        }
        Node empty = {.kind = type_base(type) == TYPE_ARRAY ? AST_ARRAY : AST_DICT, .span = span};
        return compile_expected(c, &empty, dst, type);
    }
    case TYPE_ENUM: {
        size_t count;
        const EnumMember *members = types_enum_members(&c->program->types, type, &count);
        if (count) {
            return emit_constant(c, span, dst, (Value){VALUE_ENUM, {.enumeration = {type, members[0].value}}});
        }
        break;
    }
    default: {
        const NativeEnum *enumeration = native_enum(type);
        if (!enumeration) {
            error(c, span, "BL2001", "%s requires an explicit initializer", types_name(&c->program->types, type));
            return expression_type(TYPE_INFER);
        }
        for (size_t i = 0; i < enumeration->count; ++i) {
            if (enumeration->names[i].length) {
                return emit_constant(c, span, dst, (Value){VALUE_ENUM, {.enumeration = {type, (int64_t)i}}});
            }
        }
        break;
    }
    }
    error(c, span, "BL2001", "empty enum %s has no default member", types_name(&c->program->types, type));
    return expression_type(TYPE_INFER);
}

static Expr compile_expected(Compiler *c, const Node *node, uint32_t result, Type expected)
{
    if (node->kind == AST_DEFAULT) {
        return compile_default(c, node, result, expected);
    }
    if (node->kind == AST_ARRAY) {
        return compile_array(c, node, result, expected);
    }
    if (node->kind != AST_DICT) {
        return compile_expression(c, node, result);
    }
    if (types_shape(&c->program->types, expected)) {
        error(c, node->span, "BL2001", "use the named dictionary type to construct this value");
        return expression_type(TYPE_INFER);
    }
    Type type = type_base(expected) == TYPE_DICT ? expected : TYPE_DICT;
    Type element = types_element(&c->program->types, type);
    Type key = types_key(&c->program->types, type);
    uint32_t start = c->next_reg;
    bool keyed = false;
    for (const Field *field = node->as.fields; field; field = field->next) {
        if (reg(c, field->span) == NO_INDEX) {
            return expression_type(TYPE_INFER);
        }
        keyed |= field->key != NULL;
    }
    uint32_t count = c->next_reg - start;
    DictSite site = {.type = type, .count = count};
    if (count) {
        if (SIZE_MAX / count < sizeof *site.fields) {
            error(c, node->span, "BL0001", "too many dictionary fields");
            return expression_type(TYPE_INFER);
        }
        site.fields = allocate(c, node->span, (size_t)count * sizeof *site.fields);
        if (!site.fields) {
            return expression_type(TYPE_INFER);
        }
    }
    Value *keys = NULL;
    if (keyed) {
        if (SIZE_MAX / count < sizeof *keys) {
            error(c, node->span, "BL0001", "too many dictionary keys");
            return expression_type(TYPE_INFER);
        }
        keys = allocate(c, node->span, (size_t)count * sizeof *keys);
        if (!keys) {
            return expression_type(TYPE_INFER);
        }
        // Keep all key operands after the existing contiguous value operands.
        for (const Field *field = node->as.fields; field; field = field->next) {
            if (reg(c, field->span) == NO_INDEX) {
                return expression_type(TYPE_INFER);
            }
        }
    }
    uint32_t slot = 0;
    for (const Field *field = node->as.fields; field; field = field->next, ++slot) {
        if (!field->key && !static_compatible(key, TYPE_STRING)) {
            error(c, field->span, "BL2001", "dictionary literal fields require string keys");
            return expression_type(TYPE_INFER);
        }
        if (keys) {
            uint32_t key_register = start + count + slot;
            Expr entry = field->key ? compile_expression(c, field->key, key_register) :
                emit_constant(c, field->span, key_register, value_string(field->name));
            if (c->diag->code) {
                return expression_type(TYPE_INFER);
            }
            if (entry.type != TYPE_ANY && !type_is_primitive_dictionary_key(entry.type) &&
                type_base(entry.type) != TYPE_ENUM && !native_enum(entry.type)) {
                error(c, field->span, "BL2001", "dictionary keys must be strings, numbers, booleans, enums or nil, got %s",
                      types_name(&c->program->types, entry.type));
                return expression_type(TYPE_INFER);
            }
            if (!require_type(c, field->span, key, entry)) {
                return expression_type(TYPE_INFER);
            }
            keys[slot] = entry.constant ? entry.value : (Value){.kind = VALUE_VOID};
        }
        for (uint32_t i = 0; i < slot; ++i) {
            if (keys ? value_equal(keys[i], keys[slot]) : text_equal(site.fields[i].name, field->name)) {
                const Source *source = &c->fn->module->source;
                error(c, field->span, "BL2002", field->key ? "duplicate dictionary key '%.*s'" :
                      "duplicate dictionary field '%.*s'", (int)(field->span.end - field->span.start),
                      source->data + field->span.start);
                return expression_type(TYPE_INFER);
            }
        }
        Type annotation = resolve_type(c->program, c->fn->module, c->diag, field->type);
        Type constraint = annotation == TYPE_INFER ? element : annotation;
        Expr value = compile_source_child(c, node, field->value, start + slot, constraint, false);
        if (!require_type(c, field->value->span, constraint, value) ||
            !require_type(c, field->value->span, element, value)) {
            return expression_type(TYPE_INFER);
        }
        site.fields[slot] = (DictFieldInfo){.name = field->name,
            .type = annotation == TYPE_INFER && type != TYPE_DICT ? element : annotation};
    }
    uint32_t index = (uint32_t)c->fn->dictionaries.count;
    if (c->fn->dictionaries.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->dictionaries, site)) {
        error(c, node->span, "BL0001", "cannot allocate dictionary metadata");
        return expression_type(TYPE_INFER);
    }
    instruction(c, node->span, keyed ? OP_DICT_KEYS : OP_DICT, result, start, index);
    c->next_reg = start;
    return expression_type(type);
}

static Expr compile_expression(Compiler *c, const Node *node, uint32_t dst)
{
    if (c->diag->code) {
        return expression_type(TYPE_INFER);
    }
    switch (node->kind) {
    case AST_INTEGER: {
        uint64_t magnitude;
        if (!integer_magnitude(node->as.text, INT64_MAX, &magnitude)) {
            error(c, node->span, "BL2001", "integer literal is outside signed 64-bit range");
            break;
        }
        return emit_constant(c, node->span, dst, value_integer((int64_t)magnitude));
    }
    case AST_DECIMAL: {
        size_t length = node->as.text.length;
        char *text = malloc(length + 1);
        if (!text) {
            error(c, node->span, "BL0001", "out of memory");
            break;
        }
        memcpy(text, node->as.text.data, length);
        text[length] = '\0';
        Value value;
        bool converted = value_decimal(text, &value);
        free(text);
        if (!converted) {
            error(c, node->span, "BL2001", "decimal literal is outside the finite binary64 range");
            break;
        }
        return emit_constant(c, node->span, dst, value);
    }
    case AST_STRING: return emit_constant(c, node->span, dst, value_string(node->as.text));
    case AST_COLOR: return emit_constant(c, node->span, dst, color_literal(node->as.text));
    case AST_ARRAY: return compile_array(c, node, dst, TYPE_INFER);
    case AST_DICT: return compile_expected(c, node, dst, TYPE_INFER);
    case AST_INTERPOLATION: return compile_interpolation(c, node, dst);
    case AST_BOOL: return emit_constant(c, node->span, dst, value_bool(node->as.boolean));
    case AST_NIL: return emit_constant(c, node->span, dst, (Value){.kind = VALUE_NIL});
    case AST_NAME: return compile_name(c, node, dst);
    case AST_MEMBER: case AST_INDEX: return compile_access(c, node, dst, false);
    case AST_UNARY: return compile_unary(c, node, dst);
    case AST_BINARY: return compile_binary(c, node, dst);
    case AST_CALL: return compile_call(c, node, dst, CALL_PLAIN);
    case AST_AWAIT: return compile_await(c, node, dst);
    case AST_SIGNAL: return compile_signal(c, node, dst);
    case AST_FN: return compile_closure(c, node, dst);
    default:
        error(c, node->span, "BL4001", "expected an expression during code generation");
        break;
    }
    return expression_type(TYPE_INFER);
}

static bool add_local(Compiler *c, Text name, Span span, Type type, uint32_t slot, bool constant)
{
    for (const Local *local = c->locals; local != c->scope_start; local = local->next) {
        if (text_equal(local->name, name)) {
            return error(c, span, "BL2002", "duplicate declaration of '%.*s'",
                         (int)name.length, name.data);
        }
    }
    Local *local = allocate(c, span, sizeof *local);
    if (!local) {
        return false;
    }
    *local = (Local){.name = name, .declaration = span, .type = type, .reg = slot,
        .callable = NO_INDEX, .constant = constant, .next = c->locals};
    if (c->program->debug_info) {
        DebugLocals *locals = &c->fn->debug_locals;
        local->debug_index = locals->count;
        if (!VECTOR_PUSH(locals, ((DebugLocal){name, span, type, slot, next_ip(c), NO_INDEX}))) {
            return error(c, span, "BL0001", "cannot store local debug information");
        }
    }
    if (c->program->analyze) {
        const Source *source = &c->fn->module->source;
        local->analysis_index = c->program->references.count;
        if (!program_reference(c->program, c->diag, (SemanticReference){.source = source,
            .span = span, .target = source, .target_span = span, .name = name, .type = type,
            .kind = type == TYPE_FN ? SEMANTIC_FUNCTION : SEMANTIC_VALUE, .callable = NO_INDEX,
            .visible_until = c->fn->span.end, .declaration = true, .unresolved = slot == NO_INDEX})) {
            return false;
        }
    }
    c->locals = local;
    return true;
}

static void local_callable(Compiler *c, uint32_t function)
{
    if (!c->program->functions.data[function]->default_count) return;
    c->locals->callable = function;
    if (c->program->analyze) {
        c->program->references.data[c->locals->analysis_index].callable = function;
    }
}

static bool compile_declaration(Compiler *c, const Node *node, bool module_scope)
{
    Text name = node->as.declaration.name;
    Span name_span = node->as.declaration.name_span;
    if (node->as.declaration.exported && !module_scope) {
        return error(c, name_span, "BL3001", "export is only allowed at module scope");
    }
    NodeKind initializer = node->as.declaration.initializer->kind;
    if (initializer == AST_ENUM_DEFINITION || initializer == AST_RECORD_DEFINITION) {
        return module_scope || error(c, name_span, "BL2002", "type declarations require module scope");
    }
    uint32_t mark = c->next_reg;
    uint32_t dst = reg(c, node->span);
    Type type = resolve_type(c->program, c->fn->module, c->diag, node->as.declaration.type);
    size_t first_reference = c->program->references.count;
    Expr value = compile_expected(c, node->as.declaration.initializer, dst, type);
    if (!require_type(c, node->as.declaration.initializer->span, type, value)) {
        return false;
    }
    if (type == TYPE_INFER && value.type != TYPE_ANY && value.type != TYPE_ARRAY) {
        type = type_is_number(value.type) ? TYPE_NUMBER : value.type;
    }
    size_t method = 0;
    if (c->program->analyze && type == TYPE_FN && (initializer == AST_MEMBER || initializer == AST_NAME)) {
        const SemanticReferences *refs = &c->program->references;
        if (refs->count > first_reference) {
            const SemanticReference *ref = &refs->data[refs->count - 1];
            if (ref->kind == SEMANTIC_MEMBER && ref->type == TYPE_FN &&
                value_method_receiver(type_base(ref->receiver_type))) {
                method = refs->count;
            } else {
                method = ref->bound_method;
            }
        }
    }
    Text literal = node->as.declaration.constant ? literal_string(value) : (Text){0};
    if (module_scope) {
        Symbol *symbol = module_symbol(c->fn->module, name);
        if (c->program->recover_analysis && (!symbol || symbol->span.start != name_span.start)) {
            c->next_reg = mark;
            return true;
        }
        symbol->type = type;
        symbol->literal = literal;
        if (c->program->analyze) {
            SemanticReference *decl = &c->program->references.data[symbol->analysis_index];
            decl->type = type;
            decl->bound_method = method;
        }
        instruction(c, node->span, OP_INIT_GLOBAL, symbol->global, dst, 0);
        c->next_reg = mark;
    } else {
        instruction(c, node->span, OP_BIND, dst, dst, (uint32_t)type);
        if (!add_local(c, name, name_span, type, dst, node->as.declaration.constant)) {
            return false;
        }
        c->locals->literal = literal;
        if (method) c->program->references.data[c->locals->analysis_index].bound_method = method;
        if (node->as.declaration.constant && node->as.declaration.initializer->kind == AST_FN) {
            local_callable(c, value.callable);
        }
    }
    return !c->diag->code;
}

static TokenKind non_assignment(TokenKind op)
{
    switch (op) {
    case TOK_PLUS_SET: return TOK_PLUS;
    case TOK_MINUS_SET: return TOK_MINUS;
    case TOK_STAR_SET: return TOK_STAR;
    case TOK_SLASH_SET: return TOK_SLASH;
    case TOK_PERCENT_SET: return TOK_PERCENT;
    case TOK_AND_SET: return TOK_BIT_AND;
    case TOK_OR_SET: return TOK_BIT_OR;
    case TOK_XOR_SET: return TOK_BIT_XOR;
    case TOK_SHL_SET: return TOK_SHL;
    case TOK_SHR_SET: return TOK_SHR;
    default: return TOK_ERROR;
    }
}

static bool path_member(Compiler *c, const Node *node)
{
    return node->kind == AST_INDEX || (node->kind == AST_MEMBER && !imported_member(c, node));
}

static const Node *path_receiver(const Node *node)
{
    return node->kind == AST_MEMBER ? node->as.member.object : node->as.index.object;
}

static bool compile_index_assignment(Compiler *c, const Node *node)
{
    const Node *target = node->as.assignment.target;
    const Node *base = target;
    size_t count = 0;
    while (path_member(c, base)) {
        ++count;
        base = path_receiver(base);
    }
    const Node **parts = allocate(c, target->span, count * sizeof *parts);
    WriteStep *steps = allocate(c, target->span, count * sizeof *steps);
    if (!parts || !steps) {
        return false;
    }
    const Node *part = target;
    for (size_t i = count; i > 0; --i) {
        parts[i - 1] = part;
        part = path_receiver(part);
    }
    WritePath path = {.steps = steps, .count = (uint32_t)count, .target = WRITE_TEMPORARY};
    uint32_t mark = c->next_reg;
    uint32_t receiver = reg(c, base->span);
    Expr object;
    if (base->kind == AST_NAME || imported_member(c, base)) {
        Binding binding;
        if (!find_binding(c, base, &binding, false)) {
            return false;
        }
        object = emit_load(c, base->span, receiver, binding);
        if (binding.slot != NO_INDEX) {
            path.slot = binding.slot;
            path.target = binding.global ? WRITE_GLOBAL : binding.captured ? WRITE_CAPTURE : WRITE_LOCAL;
            path.constant = binding.constant;
        }
    } else {
        object = compile_expression(c, base, receiver);
    }
    Type element = TYPE_ANY;
    Type receiver_type = TYPE_ANY;
    for (size_t i = 0; i < count && !c->diag->code; ++i) {
        const Node *link = parts[i];
        bool member = link->kind == AST_MEMBER;
        Span key_span = member ? link->as.member.name_span : link->as.index.index->span;
        receiver_type = type_base(object.type);
        if (receiver_type == TYPE_TILE_ROOM && i + 1 == count) {
            return error(c, key_span, "BL2002", "tile room properties are read-only");
        }
        if (receiver_type != TYPE_ANY && receiver_type != TYPE_DICT &&
            receiver_type != TYPE_TILE_ROOM && (member || receiver_type != TYPE_ARRAY) &&
            !game_value_type(receiver_type)) {
            return error(c, path_receiver(link)->span, "BL2001",
                         "assignment requires a collection or game value");
        }
        const RecordShape *shape = member ? types_shape(&c->program->types, object.type) : NULL;
        uint32_t key;
        if (shape) {
            Text name = link->as.member.name;
            size_t offset = record_field(shape, name);
            if (offset == SIZE_MAX) {
                return error(c, key_span, "BL2002", "unknown named dictionary field '%.*s'",
                             (int)name.length, name.data);
            }
            if (c->program->analyze &&
                !record_reference(c, record_symbol(c->program, object.type), offset, key_span)) {
                return false;
            }
            key = (uint32_t)offset;
            element = shape->fields[offset].type;
        } else {
            Type key_type = game_value_type(receiver_type) || receiver_type == TYPE_TILE_ROOM ? TYPE_STRING :
                receiver_type == TYPE_DICT ? types_key(&c->program->types, object.type) :
                receiver_type == TYPE_ARRAY ? TYPE_NUMBER : TYPE_ANY;
            key = reg(c, key_span);
            Expr index = member ? emit_constant(c, key_span, key, value_string(link->as.member.name)) :
                                  compile_expression(c, link->as.index.index, key);
            if (!require_type(c, key_span, key_type, index)) {
                return false;
            }
            if (!member && !record_key_reference(c, object.type, link->as.index.index)) {
                return false;
            }
            element = object.type >= TYPE_BUILTIN_COUNT ?
                types_element(&c->program->types, object.type) : TYPE_ANY;
            if (member && game_value_type(receiver_type)) {
                NativeMember field = find_native_member(receiver_type, link->as.member.name);
                element = field.type;
                if (field.read_only) {
                    return error(c, key_span, "BL2002", "game value property is read-only");
                }
                if (element == TYPE_INFER || element == TYPE_FN) {
                    return error(c, key_span, "BL2002", "game value has no writable member with that name");
                }
                if (!member_reference(c, link, object, element)) {
                    return false;
                }
            }
            if (member && receiver_type == TYPE_TILE_ROOM) {
                element = find_native_member(receiver_type, link->as.member.name).type;
                if (!member_reference(c, link, object, element)) {
                    return false;
                }
                if (element == TYPE_INFER) {
                    return error(c, key_span, "BL2002", "%s", native_member_error(receiver_type));
                }
            }
        }
        steps[i] = (WriteStep){receiver, key, shape != NULL};
        if (i + 1 < count) {
            uint32_t result = reg(c, link->span);
            instruction(c, link->span, shape ? OP_RECORD_GET : OP_INDEX, result, receiver, key);
            Type read_type = receiver_type == TYPE_DICT && !shape ? TYPE_ANY :
                receiver_type == TYPE_ARRAY && type_is_number(element) ? TYPE_NUMBER : element;
            object = expression_type(read_type);
            receiver = result;
        }
    }
    if (c->diag->code) {
        return false;
    }
    WriteStep last = steps[count - 1];
    uint32_t dst = reg(c, node->span);
    TokenKind op = non_assignment(node->as.assignment.op);
    if (op != TOK_ERROR) {
        instruction(c, target->span, last.offset ? OP_RECORD_GET : OP_INDEX, dst, last.receiver, last.key);
    }
    const Node *rhs = node->as.assignment.value;
    uint32_t value_reg = op == TOK_ERROR ? dst : reg(c, rhs->span);
    Expr value = compile_expected(c, rhs, value_reg, element);
    if (op != TOK_ERROR) {
        Type arithmetic_type = type_is_number(element) ? TYPE_NUMBER : element;
        value = emit_binary(c, node->as.assignment.op_span, op, dst, dst,
                            expression_type(arithmetic_type), value_reg, value, NO_INDEX);
    }
    if (!require_type(c, rhs->span, element, value)) {
        return false;
    }
    if (last.offset || receiver_type == TYPE_ARRAY || receiver_type == TYPE_DICT) {
        instruction(c, node->span, last.offset ? OP_RECORD_SET : OP_SET_INDEX, last.receiver, last.key, dst);
    } else {
        if (c->fn->writes.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->writes, path)) {
            return error(c, node->span, "BL0001", "cannot allocate assignment path");
        }
        instruction(c, node->span, OP_WRITE_PATH, (uint32_t)c->fn->writes.count - 1, dst, 0);
    }
    c->next_reg = mark;
    return !c->diag->code;
}

static bool compile_assignment(Compiler *c, const Node *node)
{
    Binding binding;
    const Node *target = node->as.assignment.target;
    if (target->kind == AST_INDEX || (target->kind == AST_MEMBER && !imported_member(c, target))) {
        return compile_index_assignment(c, node);
    }
    if (!find_binding(c, target, &binding, true)) {
        return false;
    }
    if (binding.constant) {
        return error(c, target->span, "BL2002", "cannot assign to constant '%.*s'",
                     (int)binding.name.length, binding.name.data);
    }
    uint32_t mark = c->next_reg;
    uint32_t dst = reg(c, node->span);
    Expr left = expression_type(TYPE_INFER);
    TokenKind op = non_assignment(node->as.assignment.op);
    if (op != TOK_ERROR) {
        left = emit_load(c, target->span, dst, binding);
    }
    const Node *initial = node->as.assignment.value;
    uint32_t rhs = op == TOK_ERROR ? dst : reg(c, initial->span);
    Expr value = compile_expected(c, initial, rhs, binding.type);
    if (op != TOK_ERROR) {
        value = emit_binary(c, node->as.assignment.op_span, op, dst, dst, left, rhs, value, NO_INDEX);
    }
    if (!require_type(c, initial->span, binding.type, value)) {
        return false;
    }
    Opcode store = binding.global ? OP_SET_GLOBAL : binding.captured ? OP_SET_CAPTURE : OP_SET_LOCAL;
    instruction(c, node->span, store, binding.slot, dst, 0);
    c->next_reg = mark;
    return !c->diag->code;
}

static LexicalScope enter_scope(Compiler *c, Span span)
{
    LexicalScope scope = {c->locals, c->scope_start, c->next_reg};
    c->scope_start = c->locals;
    if (++c->scope_depth > c->fn->scope_depth) {
        c->fn->scope_depth = c->scope_depth;
    }
    instruction(c, span, OP_SCOPE_ENTER, 0, 0, 0);
    return scope;
}

static void exit_scope_at(Compiler *c, Span span, LexicalScope scope, const Node *body)
{
    if (c->program->debug_info) {
        uint32_t end = next_ip(c);
        for (const Local *local = c->locals; local != scope.locals; local = local->next) {
            c->fn->debug_locals.data[local->debug_index].past_last = end;
        }
    }
    if (c->program->analyze) {
        size_t end = span.end;
        if (body) {
            const Node *last = body;
            while (last->next) {
                last = last->next;
            }
            end = last->span.end;
        }
        for (const Local *local = c->locals; local != scope.locals; local = local->next) {
            c->program->references.data[local->analysis_index].visible_until = end;
        }
    }
    instruction(c, span, OP_SCOPE_EXIT, 0, 0, 0);
    --c->scope_depth;
    c->locals = scope.locals;
    c->scope_start = scope.outer_scope;
    c->next_reg = scope.mark;
}

static void exit_scope(Compiler *c, Span span, LexicalScope scope)
{
    exit_scope_at(c, span, scope, NULL);
}

static bool compile_scope(Compiler *c, const Node *node)
{
    if (!node) {
        return true;
    }
    LexicalScope scope = enter_scope(c, node->span);
    bool ok = compile_statements(c, node, false);
    exit_scope_at(c, node->span, scope, node);
    return ok && !c->diag->code;
}

static bool add_jump(Compiler *c, Span span, JumpPatch **list, Opcode op, uint32_t depth)
{
    JumpPatch *jump = allocate(c, span, sizeof *jump);
    if (!jump) {
        return false;
    }
    jump->ip = instruction(c, span, op, NO_INDEX, depth, 0);
    jump->next = *list;
    *list = jump;
    return jump->ip != NO_INDEX;
}

static void patch_jumps(Compiler *c, const JumpPatch *list, uint32_t destination)
{
    for (const JumpPatch *jump = list; jump; jump = jump->next) {
        patch(c, jump->ip, destination);
    }
}

// Only the editor can continue past a failed statement. Keep the references
// already resolved inside it, but restore the enclosing scope, temporaries and
// control-flow context. No instruction stream from this pass can be executed.
static bool recover_error(Program *program, Diagnostic *diag)
{
    if (!program->recover_analysis || !diag->code ||
        (strncmp(diag->code, "BL2", 3) && strcmp(diag->code, "BL3001"))) return false;
    *diag = (Diagnostic){0};
    return true;
}

static uint32_t compile_condition(Compiler *c, const Node *condition)
{
    uint32_t mark = c->next_reg;
    uint32_t test = reg(c, condition->span);
    Expr value = compile_expression(c, condition, test);
    c->next_reg = mark;
    if (!require_type(c, condition->span, TYPE_BOOL, value)) {
        return NO_INDEX;
    }
    if (value.constant) {
        return value.value.as.boolean ? NO_INDEX :
            instruction(c, condition->span, OP_JUMP, NO_INDEX, 0, 0);
    }
    return instruction(c, condition->span, OP_JUMP_FALSE, test, NO_INDEX, 0);
}

static bool compile_if(Compiler *c, const Node *node)
{
    JumpPatch *done = NULL;
    for (const Node *branch = node;;) {
        uint32_t skip = compile_condition(c, branch->as.branch.condition);
        if ((c->diag->code && !recover_error(c->program, c->diag)) ||
            !compile_scope(c, branch->as.branch.yes)) {
            return false;
        }
        const Node *otherwise = branch->as.branch.no;
        const Node *continuation = branch->as.branch.else_if;
        if ((otherwise || continuation) && !add_jump(c, branch->span, &done, OP_JUMP, 0)) {
            return false;
        }
        patch(c, skip, next_ip(c));
        if (!continuation) {
            if (!compile_scope(c, otherwise)) {
                return false;
            }
            break;
        }
        branch = continuation;
    }
    patch_jumps(c, done, next_ip(c));
    return !c->diag->code;
}

typedef struct {
    Value value;
    int64_t table_key;
    uint32_t jump;
    bool constant;
} SwitchMatch;

typedef struct {
    SwitchMatch *data;
    size_t count;
    size_t capacity;
} SwitchMatches;

static bool switch_type(Type type)
{
    if (type == TYPE_ANY || type == TYPE_BOOL || type == TYPE_STRING ||
        type_is_number(type) || type_base(type) == TYPE_ENUM) {
        return true;
    }
    return native_enum(type) != NULL;
}

static bool switch_integer(Value value, Type type, int64_t *integer)
{
    if (type == TYPE_NUMBER) {
        return value_as_integer(value, integer);
    }
    if (value.kind != VALUE_ENUM || value.as.enumeration.type != type) {
        return false;
    }
    *integer = value.as.enumeration.integer;
    return true;
}

static uint32_t switch_table(Compiler *c, Span span, uint32_t selector, uint32_t dispatch,
                             SwitchMatches *matches)
{
    if (matches->count < 3) {
        return 0;
    }
    Value base = matches->data[0].value;
    Type type = base.kind == VALUE_ENUM ? base.as.enumeration.type : TYPE_NUMBER;
    int64_t first = INT64_MAX, last = INT64_MIN;
    for (size_t i = 0; i < matches->count; ++i) {
        SwitchMatch *match = &matches->data[i];
        if (!match->constant || !switch_integer(match->value, type, &match->table_key)) {
            return 0;
        }
        int64_t key = match->table_key;
        if (key <= first) {
            first = key;
            base = match->value;
        }
        if (key > last) {
            last = key;
        }
    }
    uint64_t distance = (uint64_t)last - (uint64_t)first;
    if (distance >= SWITCH_TABLE_LIMIT || distance / 2 + 1 > matches->count) {
        return 0;
    }
    uint32_t width = (uint32_t)distance + 1;
    uint32_t constant = constant_index(c, span, base);
    if (constant == NO_INDEX) {
        return 0;
    }
    c->fn->instructions.count = dispatch;
    c->fn->spans.count = dispatch;
    instruction(c, span, OP_SWITCH, selector, constant, width);
    for (uint32_t i = 0; i <= width; ++i) {
        instruction(c, span, OP_JUMP, NO_INDEX, 0, 0);
    }
    for (size_t i = 0; i < matches->count; ++i) {
        SwitchMatch *match = &matches->data[i];
        match->jump = dispatch + 2 + (uint32_t)((uint64_t)match->table_key - (uint64_t)first);
    }
    return width;
}

static bool compile_switch_matches(Compiler *c, const Node *node, Expr selector, uint32_t slot,
                                   SwitchMatches *matches)
{
    uint32_t scratch = reg(c, node->span);
    for (const SwitchCase *arm = node->as.selection.cases; arm; arm = arm->next) {
        for (const Node *value = arm->values; value; value = value->next) {
            uint32_t start = next_ip(c);
            Expr candidate = compile_expression(c, value, scratch);
            c->next_reg = scratch + 1;
            if (c->diag->code) {
                return false;
            }
            if (!switch_type(candidate.type)) {
                return error(c, value->span, "BL2001", "case requires a number, string, bool, or enum");
            }
            if (!static_compatible(selector.type, candidate.type)) {
                return error(c, value->span, "BL2001", "case value has type %s, expected %s",
                             types_name(&c->program->types, candidate.type),
                             types_name(&c->program->types, selector.type));
            }
            bool constant = candidate.constant && next_ip(c) == start + 1 &&
                            c->fn->instructions.data[start].op == OP_CONST;
            for (size_t i = 0; constant && i < matches->count; ++i) {
                if (matches->data[i].constant && value_equal(candidate.value, matches->data[i].value)) {
                    return error(c, value->span, "BL2002", "duplicate constant switch case");
                }
            }
            if (candidate.type == TYPE_ANY) {
                instruction(c, value->span, OP_SWITCH, scratch, NO_INDEX, 0);
            }
            emit(c, value->span, OP_BINARY, scratch, slot, scratch, TOK_EQ);
            uint32_t jump = instruction(c, value->span, OP_JUMP_TRUE, scratch, NO_INDEX, 0);
            SwitchMatch match = {.value = candidate.value, .jump = jump, .constant = constant};
            if (jump == NO_INDEX || !VECTOR_PUSH(matches, match)) {
                return error(c, value->span, "BL0001", "cannot allocate switch branch");
            }
        }
    }
    return true;
}

static bool compile_switch(Compiler *c, const Node *node)
{
    const Node *value = node->as.selection.selector;
    uint32_t mark = c->next_reg;
    uint32_t slot = reg(c, value->span);
    Expr selector = compile_expression(c, value, slot);
    if (c->diag->code) {
        return false;
    }
    if (!switch_type(selector.type)) {
        return error(c, value->span, "BL2001", "switch requires a number, string, bool, or enum");
    }
    c->next_reg = slot + 1;
    uint32_t dispatch = next_ip(c);
    if (selector.type == TYPE_ANY) {
        instruction(c, value->span, OP_SWITCH, slot, NO_INDEX, 0);
    }
    SwitchMatches matches = {0};
    if (!compile_switch_matches(c, node, selector, slot, &matches)) {
        free(matches.data);
        return false;
    }
    uint32_t width = switch_table(c, value->span, slot, dispatch, &matches);
    uint32_t otherwise = width ? dispatch + 1 : instruction(c, value->span, OP_JUMP, NO_INDEX, 0, 0);
    c->next_reg = mark;
    JumpPatch *done = NULL;
    size_t match = 0;
    for (const SwitchCase *arm = node->as.selection.cases; arm && !c->diag->code; arm = arm->next) {
        uint32_t body = next_ip(c);
        for (const Node *case_value = arm->values; case_value; case_value = case_value->next) {
            patch(c, matches.data[match++].jump, body);
        }
        if (!compile_scope(c, arm->body) || !add_jump(c, arm->values->span, &done, OP_JUMP, 0)) {
            break;
        }
    }
    free(matches.data);
    if (c->diag->code) {
        return false;
    }
    uint32_t fallback = next_ip(c);
    for (uint32_t i = 0; i <= width; ++i) {
        if (c->fn->instructions.data[otherwise + i].a == NO_INDEX) {
            patch(c, otherwise + i, fallback);
        }
    }
    if (!compile_scope(c, node->as.selection.otherwise)) {
        return false;
    }
    patch_jumps(c, done, next_ip(c));
    return true;
}

static bool compile_range(Compiler *c, const Node *node, uint32_t evaluated_stop)
{
    RangeSite range = {.index = reg(c, node->span), .first = reg(c, node->span),
                       .stop = evaluated_stop == NO_INDEX ? reg(c, node->span) : evaluated_stop,
                       .step = reg(c, node->span),
                       .reverse = node->as.loop.reverse};
    const Node *first = node->as.loop.first;
    const Node *stop = node->as.loop.stop;
    const Node *step = node->as.loop.step;
    if (stop) {
        Expr value = compile_expression(c, first, range.first);
        if (!require_type(c, first->span, TYPE_NUMBER, value)) {
            return false;
        }
    } else {
        emit_constant(c, node->span, range.first, value_integer(0));
        stop = first;
    }
    if (evaluated_stop == NO_INDEX) {
        Expr limit = compile_expression(c, stop, range.stop);
        if (!require_type(c, stop->span, TYPE_NUMBER, limit)) {
            return false;
        }
    }
    if (step) {
        Expr amount = compile_expression(c, step, range.step);
        if (!require_type(c, step->span, TYPE_NUMBER, amount)) {
            return false;
        }
    } else {
        emit_constant(c, node->span, range.step, value_integer(1));
    }
    uint32_t site = (uint32_t)c->fn->ranges.count;
    if (c->fn->ranges.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->ranges, range)) {
        return error(c, node->span, "BL0001", "cannot allocate another range site");
    }
    uint32_t exit = instruction(c, node->span, OP_RANGE_START, site, NO_INDEX, 0);
    uint32_t body = next_ip(c);
    LexicalScope scope = enter_scope(c, node->span);
    if (!add_local(c, node->as.loop.variable, node->as.loop.variable_span,
                   TYPE_NUMBER, range.index, true) ||
        !compile_statements(c, node->as.loop.body, false)) {
        return false;
    }
    exit_scope(c, node->span, scope);
    patch_jumps(c, c->loop->continues, next_ip(c));
    instruction(c, node->span, OP_RANGE_ADVANCE, site, body, 0);
    patch(c, exit, next_ip(c));
    return !c->diag->code;
}

static bool compile_iterator(Compiler *c, const Node *node)
{
    IterationSite site = {.collection = reg(c, node->span), .index = NO_INDEX};
    Loop *loop = c->loop;
    loop->source = node->as.loop.first;
    loop->source_peak = c->next_reg;
    loop->receiver_moves = NO_INDEX;
    Expr source = compile_expression(c, loop->source, site.collection);
    loop->source = NULL;
    if (c->diag->code) {
        return false;
    }
    Type base = type_base(source.type);
    bool paired = node->as.loop.key.length != 0;
    bool reverse = node->as.loop.reverse;
    if (reverse && type_is_number(base)) {
        if (paired) return error(c, node->as.loop.key_span, "BL2001", "numeric ranges accept one loop binding");
        if (loop->receiver_moves == NO_INDEX) return compile_range(c, node, site.collection);
    }
    if (base != TYPE_ANY && base != TYPE_ARRAY && base != TYPE_DICT &&
        (paired || !type_is_number(base))) {
        return error(c, node->as.loop.first->span, "BL2001", paired ?
                     "two loop bindings require a collection" : "iteration requires a collection or number");
    }
    // Patch moves in reverse evaluation order into consecutive slots
    // immediately before site.value, beyond the expression scratch space.
    uint32_t receivers = 0;
    if (loop->receiver_moves != NO_INDEX) {
        c->next_reg = loop->source_peak;
        while (loop->receiver_moves != NO_INDEX) {
            Instruction *move = &c->fn->instructions.data[loop->receiver_moves];
            loop->receiver_moves = move->a;
            move->a = reg(c, node->span);
            if (++receivers > UINT16_MAX) return error(c, node->span, "BL2002", "too many loop receivers");
        }
    }
    site.value = reg(c, node->as.loop.variable_span);
    if (paired) {
        site.index = reg(c, node->as.loop.key_span);
    }
    uint32_t index = (uint32_t)c->fn->iterations.count;
    if (c->fn->iterations.count >= NO_INDEX || !VECTOR_PUSH(&c->fn->iterations, site)) {
        return error(c, node->span, "BL0001", "cannot allocate iterator metadata");
    }
    instruction(c, node->span, reverse ? OP_ITER_BEGIN_REVERSE : OP_ITER_BEGIN, index, receivers, 0);
    uint32_t next = next_ip(c);
    uint32_t done = instruction(c, node->span, OP_ITER_NEXT, index, NO_INDEX, 0);
    LexicalScope scope = enter_scope(c, node->span);
    Type element = base == TYPE_ARRAY || base == TYPE_DICT ?
        types_element(&c->program->types, source.type) : base;
    Type key = base == TYPE_DICT ? types_key(&c->program->types, source.type) :
                                   base == TYPE_ANY ? TYPE_ANY : TYPE_NUMBER;
    if ((paired && !add_local(c, node->as.loop.key, node->as.loop.key_span,
                              key, site.index, true)) ||
        !add_local(c, node->as.loop.variable, node->as.loop.variable_span,
                   type_is_number(element) ? TYPE_NUMBER : element, site.value, true) ||
        !compile_statements(c, node->as.loop.body, false)) {
        return false;
    }
    exit_scope(c, node->span, scope);
    patch_jumps(c, c->loop->continues, next);
    instruction(c, node->span, OP_JUMP, next, 0, 0);
    patch(c, done, next_ip(c));
    patch_jumps(c, c->loop->breaks, next_ip(c));
    c->loop->breaks = NULL;
    instruction(c, node->span, OP_ITER_END, index, 0, 0);
    return !c->diag->code;
}

static bool compile_loop(Compiler *c, const Node *node)
{
    uint32_t mark = c->next_reg;
    Loop loop = {.parent = c->loop, .scope_depth = c->scope_depth};
    c->loop = &loop;
    bool ok;
    if (node->as.loop.variable.length) {
        bool range = node->as.loop.stop || node->as.loop.step;
        if (range && node->as.loop.key.length) {
            ok = error(c, node->as.loop.key_span, "BL2001", "numeric ranges accept one loop binding");
        } else {
            ok = range ? compile_range(c, node, NO_INDEX) : compile_iterator(c, node);
        }
    } else {
        uint32_t begin = next_ip(c);
        uint32_t exit = node->as.loop.first ? compile_condition(c, node->as.loop.first) : NO_INDEX;
        ok = !c->diag->code && compile_scope(c, node->as.loop.body);
        patch_jumps(c, loop.continues, begin);
        instruction(c, node->span, OP_JUMP, begin, 0, 0);
        patch(c, exit, next_ip(c));
    }
    if (!ok && node->as.loop.body && c->diag->span.start < node->as.loop.body->span.start &&
        recover_error(c->program, c->diag)) {
        // An unknown collection leaves the loop variables in scope.
        LexicalScope scope = enter_scope(c, node->span);
        ok = (!node->as.loop.key.length || add_local(c, node->as.loop.key, node->as.loop.key_span,
                                                    TYPE_ANY, reg(c, node->span), true)) &&
             (!node->as.loop.variable.length || add_local(c, node->as.loop.variable, node->as.loop.variable_span,
                                                         TYPE_ANY, reg(c, node->span), true)) &&
             compile_statements(c, node->as.loop.body, false);
        exit_scope(c, node->span, scope);
    }
    patch_jumps(c, loop.breaks, next_ip(c));
    c->loop = loop.parent;
    c->next_reg = mark;
    return ok && !c->diag->code;
}

static bool compile_return(Compiler *c, const Node *node)
{
    if (c->defer_depth) {
        return error(c, node->span, "BL2002", "return is not allowed in a deferred block");
    }
    if (!c->fn->declaration) {
        return error(c, node->span, "BL2002", "return is only allowed inside a function");
    }
    uint32_t mark = c->next_reg;
    uint32_t value = NO_INDEX;
    uint32_t construction = RETURN_NON_COLLECTION;
    if (node->as.expression) {
        value = reg(c, node->span);
        Expr result = compile_expected(c, node->as.expression, value, c->fn->result);
        Type type = type_base(result.type);
        if (type == TYPE_DICT || type == TYPE_ARRAY || type == TYPE_ANY) {
            construction = RETURN_COLLECTION_POSSIBLE;
        }
        if (!c->fn->implicit_result &&
            !require_type(c, node->as.expression->span, c->fn->result, result)) {
            return false;
        }
    } else if (c->fn->result != TYPE_VOID && !c->fn->implicit_result) {
        return error(c, node->span, "BL2001", "return requires a %s value",
                     types_name(&c->program->types, c->fn->result));
    }
    instruction(c, node->span, OP_RETURN, value, construction, 0);
    c->next_reg = mark;
    return !c->diag->code;
}

static bool compile_try(Compiler *c, const Node *node)
{
    uint32_t mark = c->next_reg;
    uint32_t message = reg(c, node->as.attempt.name_span);
    LexicalScope body = enter_scope(c, node->span);
    uint32_t catcher = instruction(c, node->span, OP_TRY, message, NO_INDEX, 0);
    if (!compile_statements(c, node->as.attempt.body, false)) {
        return false;
    }
    exit_scope_at(c, node->span, body, node->as.attempt.body);
    uint32_t skip = instruction(c, node->span, OP_JUMP, NO_INDEX, 0, 0);
    patch(c, catcher, next_ip(c));
    LexicalScope handler = enter_scope(c, node->as.attempt.name_span);
    instruction(c, node->as.attempt.name_span, OP_BIND, message, message, TYPE_STRING);
    if (!add_local(c, node->as.attempt.name, node->as.attempt.name_span, TYPE_STRING, message, false) ||
        !compile_statements(c, node->as.attempt.handler, false)) {
        return false;
    }
    exit_scope(c, node->span, handler);
    patch(c, skip, next_ip(c));
    c->next_reg = mark;
    return !c->diag->code;
}

static bool compile_throw(Compiler *c, const Node *node)
{
    uint32_t mark = c->next_reg;
    uint32_t message = reg(c, node->span);
    Expr value = compile_expression(c, node->as.expression, message);
    if (!require_type(c, node->as.expression->span, TYPE_STRING, value)) {
        return false;
    }
    instruction(c, node->span, OP_THROW, message, 0, 0);
    c->next_reg = mark;
    return !c->diag->code;
}

static bool compile_defer(Compiler *c, const Node *node)
{
    if (node->kind == AST_DEFER_CALL) {
        Expr result = compile_call(c, node->as.expression, NO_INDEX, CALL_DEFERRED);
        return warn_discard(c, node->span, result);
    }
    uint32_t registration = instruction(c, node->span, OP_DEFER_BLOCK, NO_INDEX, 0, 0);
    uint32_t skip = instruction(c, node->span, OP_JUMP, NO_INDEX, 0, 0);
    patch(c, registration, next_ip(c));
    Loop *outer_loop = c->loop;
    c->loop = NULL;
    ++c->defer_depth;
    c->next_reg = c->fn->register_count;
    bool ok = compile_scope(c, node->as.expression);
    --c->defer_depth;
    c->loop = outer_loop;
    c->next_reg = c->fn->register_count;
    instruction(c, node->span, OP_DEFER_END, 0, 0, 0);
    patch(c, skip, next_ip(c));
    return ok && !c->diag->code;
}

static bool compile_statement(Compiler *c, const Node *node, bool module_scope)
{
    bool ok = true;
    switch (node->kind) {
    case AST_DECLARATION: ok = compile_declaration(c, node, module_scope); break;
    case AST_ASSIGN: ok = compile_assignment(c, node); break;
    case AST_RETURN: ok = compile_return(c, node); break;
    case AST_TRY: ok = compile_try(c, node); break;
    case AST_THROW: ok = compile_throw(c, node); break;
    case AST_DEFER_CALL: case AST_DEFER_BLOCK: ok = compile_defer(c, node); break;
    case AST_IF: ok = compile_if(c, node); break;
    case AST_SWITCH: ok = compile_switch(c, node); break;
    case AST_FOR: ok = compile_loop(c, node); break;
    case AST_BREAK: case AST_CONTINUE:
        if (!c->loop) {
            return error(c, node->span, "BL2002", "%s is only allowed inside a loop",
                         node->kind == AST_BREAK ? "break" : "continue");
        }
        ok = add_jump(c, node->span, node->kind == AST_BREAK ? &c->loop->breaks :
                  &c->loop->continues, OP_JUMP_UNWIND, c->loop->scope_depth);
        break;
    case AST_EXPRESSION: {
        uint32_t mark = c->next_reg;
        uint32_t scratch = reg(c, node->span);
        const Node *value = node->as.expression;
        c->discarded_call = value->kind == AST_AWAIT ? value->as.expression : value;
        Expr result = compile_expression(c, value, scratch);
        c->discarded_call = NULL;
        c->next_reg = mark;
        ok = warn_discard(c, node->span, result);
        break;
    }
    case AST_FN:
        if (!module_scope) {
            if (node->as.function.receiver) {
                return error(c, node->span, "BL2002", "receiver methods require module scope");
            }
            if (node->as.function.owner.length) {
                return error(c, node->as.function.owner_span, "BL2002", "static factories require module scope");
            }
            if (node->as.function.exported) {
                return error(c, node->span, "BL3001", "export is only allowed at module scope");
            }
            uint32_t slot = reg(c, node->span);
            Expr closure = compile_closure(c, node, slot);
            if (c->diag->code) {
                return false;
            }
            instruction(c, node->span, OP_BIND, slot, slot, TYPE_FN);
            ok = add_local(c, node->as.function.name, node->as.function.name_span,
                           TYPE_FN, slot, true);
            if (ok) local_callable(c, closure.callable);
        }
        break;
    case AST_IMPORT:
        if (!module_scope) {
            return error(c, node->span, "BL3001", "import is only allowed at module scope");
        }
        break;
    default:
        return error(c, node->span, "BL4001", "expected a statement during code generation");
    }
    return ok && !c->diag->code;
}

static bool compile_statements(Compiler *c, const Node *node, bool module_scope)
{
    for (; node && !c->diag->code; node = node->next) {
        if (!c->program->recover_analysis) {
            if (!compile_statement(c, node, module_scope)) return false;
            continue;
        }
        Compiler saved = *c;
        bool declaration = node->kind == AST_DECLARATION;
        bool incomplete = declaration && node->as.declaration.incomplete;
        if (incomplete) {
            // A partial call may still resolve its receiver and named arguments.
            compile_expression(c, node->as.declaration.initializer, reg(c, node->span));
        } else if (compile_statement(c, node, module_scope)) continue;
        if (c->diag->code && !recover_error(c->program, c->diag)) return false;
        *c = saved;
        if (declaration && !module_scope) {
            // A failed initializer still shadows its namesake until scope exit.
            if (add_local(c, node->as.declaration.name, node->as.declaration.name_span,
                          TYPE_INFER, NO_INDEX, false)) {
                c->program->references.data[c->locals->analysis_index].visible_after = node->span.end;
            } else if (!recover_error(c->program, c->diag)) return false;
        }
    }
    return !c->diag->code;
}

static uint32_t add_function(Program *program, Module *module, const Node *node, Diagnostic *diag)
{
    Span span = node ? node->span : (Span){0, module->source.length};
    Function *fn = arena_alloc(&program->arena, sizeof *fn);
    if (!fn || program->functions.count >= NO_INDEX) {
        diagnostic_set(diag, &module->source, span, "BL0001", "cannot allocate another function");
        return NO_INDEX;
    }
    fn->module = module;
    fn->declaration = node;
    fn->name = node ? node->as.function.name : text_from_cstr("<module>");
    fn->span = span;
    fn->result = node ? resolve_type(program, module, diag, node->as.function.result) : TYPE_VOID;
    if (diag->code) {
        return NO_INDEX;
    }
    fn->implicit_result = node && node->as.function.implicit_result;
    if (node) {
        const Parameter *params = node->as.function.parameters;
        for (const Parameter *p = params; p; p = p->next) {
            if (fn->parameter_count == UINT32_MAX ||
                (size_t)fn->parameter_count + 1 > SIZE_MAX / sizeof *fn->parameters) {
                diagnostic_set(diag, &module->source, p->span, "BL2002", "too many parameters");
                return NO_INDEX;
            }
            ++fn->parameter_count;
            fn->default_count += p->default_value != NULL;
        }
        if (fn->parameter_count) {
            fn->parameters = arena_alloc(&program->arena,
                                         (size_t)fn->parameter_count * sizeof *fn->parameters);
            if (!fn->parameters) {
                diagnostic_set(diag, &module->source, span, "BL0001", "out of memory");
                return NO_INDEX;
            }
        }
        uint32_t i = 0;
        for (const Parameter *p = params; p; p = p->next, ++i) {
            if (parameter_index(fn->parameters, i, p->name) != NO_INDEX) {
                diagnostic_set(diag, &module->source, p->span, "BL2002", "duplicate parameter '%.*s'",
                               (int)p->name.length, p->name.data);
                return NO_INDEX;
            }
            Type type = resolve_type(program, module, diag, p->type);
            if (diag->code) {
                return NO_INDEX;
            }
            fn->parameters[i] = (ParameterInfo){.name = p->name, .type = type, .span = p->span};
        }
    }
    uint32_t index = (uint32_t)program->functions.count;
    fn->index = index;
    if (!VECTOR_PUSH(&program->functions, fn)) {
        diagnostic_set(diag, &module->source, span, "BL0001", "out of memory");
        return NO_INDEX;
    }
    return index;
}

static bool register_enums(Program *program, Module *module, Diagnostic *diag)
{
    for (const Node *node = module->statements; node; node = node->next) {
        if (node->kind != AST_DECLARATION || node->as.declaration.initializer->kind != AST_ENUM_DEFINITION) {
            continue;
        }
        Text name = node->as.declaration.name;
        Span span = node->as.declaration.name_span;
        if (module_symbol(module, name) || node->as.declaration.type != TYPE_INFER) {
            diagnostic_set(diag, &module->source, span, "BL2002", "invalid or duplicate enum declaration");
            return false;
        }
        const EnumSyntax *syntax = node->as.declaration.initializer->as.members;
        size_t count = 0;
        for (const EnumSyntax *member = syntax; member; member = member->next) {
            ++count;
        }
        EnumMember *members;
        Symbol *symbol = arena_alloc(&program->arena, sizeof *symbol);
        Type type = types_enum(&program->types, module, name, count, &members);
        if (!symbol || type == TYPE_INFER) {
            diagnostic_set(diag, &module->source, span, "BL0001", "cannot allocate enum type");
            return false;
        }
        *symbol = (Symbol){.name = name, .span = span, .module = module, .type = type, .global = NO_INDEX,
            .function = NO_INDEX, .constant = true, .exported = node->as.declaration.exported,
            .next = module->symbols};
        module->symbols = symbol;
        if (!symbol_definition(program, diag, symbol)) {
            return false;
        }
        int64_t value = 0;
        bool overflow = false;
        for (size_t i = 0; syntax; ++i, syntax = syntax->next) {
            if (syntax->digits.length) {
                uint64_t magnitude;
                uint64_t limit = syntax->negative ? UINT64_C(1) << 63 : (uint64_t)INT64_MAX;
                overflow = !integer_magnitude(syntax->digits, limit, &magnitude);
                if (!overflow) {
                    value = magnitude == (UINT64_C(1) << 63) ? INT64_MIN :
                        syntax->negative ? -(int64_t)magnitude : (int64_t)magnitude;
                }
            }
            if (overflow) {
                diagnostic_set(diag, &module->source, syntax->span, "BL2001",
                               "enum member value is outside signed 64-bit range");
                return false;
            }
            for (size_t prior = 0; prior < i; ++prior) {
                if (text_equal(members[prior].name, syntax->name)) {
                    diagnostic_set(diag, &module->source, syntax->span, "BL2002",
                                   "duplicate enum member '%.*s'", (int)syntax->name.length, syntax->name.data);
                    return false;
                }
            }
            Span member_span = {syntax->span.start, syntax->span.start + syntax->name.length};
            members[i] = (EnumMember){.name = syntax->name, .span = member_span, .value = value};
            if (program->analyze &&
                !program_reference(program, diag, (SemanticReference){.source = &module->source,
                    .span = member_span, .target = &module->source, .target_span = member_span, .name = syntax->name,
                    .type = type, .kind = SEMANTIC_MEMBER, .callable = NO_INDEX,
                    .declaration = true, .exported = symbol->exported})) {
                return false;
            }
            overflow = value == INT64_MAX;
            if (!overflow) {
                ++value;
            }
        }
    }
    return true;
}

static bool register_records(Program *program, Module *module, Diagnostic *diag)
{
    for (const Node *node = module->statements; node; node = node->next) {
        if (node->kind != AST_DECLARATION || node->as.declaration.initializer->kind != AST_RECORD_DEFINITION) {
            continue;
        }
        Text name = node->as.declaration.name;
        Span span = node->as.declaration.name_span;
        if (module_symbol(module, name) || node->as.declaration.type != TYPE_INFER) {
            diagnostic_set(diag, &module->source, span, "BL2002",
                           "invalid or duplicate named dictionary declaration");
            return false;
        }
        Field *fields = node->as.declaration.initializer->as.fields;
        Symbol *symbol = arena_alloc(&program->arena, sizeof *symbol);
        RecordDefinition *record = arena_alloc(&program->arena, sizeof *record);
        if (!symbol || !record) {
            diagnostic_set(diag, &module->source, span, "BL0001", "cannot allocate named dictionary type");
            return false;
        }
        Type type = types_record(&program->types, module, name, NULL, 0);
        if (type == TYPE_INFER) {
            diagnostic_set(diag, &module->source, span, "BL0001", "cannot allocate named dictionary shape");
            return false;
        }
        *record = (RecordDefinition){.fields = fields, .shape = types_shape(&program->types, type)};
        *symbol = (Symbol){.name = name, .span = span, .module = module, .type = type, .global = NO_INDEX,
            .function = NO_INDEX, .constant = true, .exported = node->as.declaration.exported,
            .record = record, .next = module->symbols};
        module->symbols = symbol;
        if (!symbol_definition(program, diag, symbol)) {
            return false;
        }
    }
    return true;
}

static bool append_record_field(const Symbol *symbol, Span span, RecordShape *shape, RecordField field,
                                Diagnostic *diag)
{
    if (record_field(shape, field.name) != SIZE_MAX) {
        diagnostic_set(diag, &symbol->module->source, span, "BL2002",
                       "duplicate named dictionary field '%.*s' in '%.*s'",
                       (int)field.name.length, field.name.data, (int)symbol->name.length, symbol->name.data);
        return false;
    }
    shape->fields[shape->count++] = field;
    return true;
}

static bool flatten_record(Program *program, const Symbol *symbol, Diagnostic *diag)
{
    RecordDefinition *record = symbol->record;
    const Module *module = symbol->module;
    size_t count = 0;
    for (const Field *field = record->fields; field; field = field->next) {
        size_t added = field->value ? 1 : field->included->record->shape->count;
        if (added >= NO_INDEX - count || added > SIZE_MAX / sizeof(RecordField) - count) {
            diagnostic_set(diag, &module->source, field->span, "BL2002", "too many dictionary fields");
            return false;
        }
        count += added;
    }
    RecordShape *shape = record->shape;
    shape->fields = count ? arena_alloc(&program->types.arena, count * sizeof *shape->fields) : NULL;
    record->default_functions = count ? arena_alloc(&program->arena, count * sizeof *record->default_functions) : NULL;
    if (count && (!shape->fields || !record->default_functions)) {
        diagnostic_set(diag, &module->source, symbol->span, "BL0001", "cannot allocate named dictionary fields");
        return false;
    }
    for (const Field *field = record->fields; field; field = field->next) {
        size_t i = shape->count;
        if (!field->value) {
            const RecordDefinition *included = field->included->record;
            for (size_t j = 0; j < included->shape->count; ++j) {
                if (!append_record_field(symbol, field->span, shape, included->shape->fields[j], diag)) {
                    return false;
                }
                record->default_functions[i + j] = included->default_functions[j];
            }
            continue;
        }
        Type type = resolve_type(program, module, diag, field->type);
        if (diag->code || !append_record_field(symbol, field->span, shape,
                                              (RecordField){.name = field->name, .type = type}, diag)) {
            return false;
        }
        Function *fn = arena_alloc(&program->arena, sizeof *fn);
        if (!fn || program->functions.count >= NO_INDEX || !VECTOR_PUSH(&program->functions, fn)) {
            diagnostic_set(diag, &module->source, field->span, "BL0001", "cannot allocate dictionary default");
            return false;
        }
        *fn = (Function){.module = (Module *)module, .name = field->name, .span = field->value->span,
            .index = (uint32_t)program->functions.count - 1, .default_syntax = field,
            .default_field = &shape->fields[i], .result = type == TYPE_INFER ? TYPE_ANY : type};
        record->default_functions[i] = fn->index;
    }
    record->inclusion = DEFAULTS_CHECKED;
    return true;
}

typedef struct {
    const Symbol *symbol;
    Field *field;
    size_t index;
} RecordWalk;

typedef struct {
    RecordWalk *data;
    size_t count;
    size_t capacity;
} RecordPath;

static bool visit_record(RecordPath *path, const Symbol *symbol, Diagnostic *diag)
{
    if (!VECTOR_PUSH(path, ((RecordWalk){.symbol = symbol, .field = symbol->record->fields}))) {
        diagnostic_set(diag, &symbol->module->source, symbol->span, "BL0001", "cannot check named dictionary fields");
        return false;
    }
    return true;
}

static bool check_implicit_defaults(Program *program, const Symbol *symbol, Diagnostic *diag);

typedef struct {
    const Symbol **data;
    size_t count;
    size_t capacity;
} ExpandedRecords;

static bool expand_record(Program *program, const Symbol *symbol, ExpandedRecords *expanded, Diagnostic *diag)
{
    if (symbol->record->inclusion == DEFAULTS_CHECKED) {
        return true;
    }
    Field *field = symbol->record->fields;
    while (field && field->value) field = field->next;
    if (!field) {
        return flatten_record(program, symbol, diag);
    }
    RecordPath path = {0};
    bool ok = visit_record(&path, symbol, diag);
    symbol->record->inclusion = DEFAULTS_VISITING;
    while (ok && path.count) {
        RecordWalk *walk = &path.data[path.count - 1];
        field = walk->field;
        if (!field) {
            ok = flatten_record(program, walk->symbol, diag);
            if (ok && walk->symbol->record->includes_fields && !VECTOR_PUSH(expanded, walk->symbol)) {
                diagnostic_set(diag, &walk->symbol->module->source, walk->symbol->span, "BL0001",
                               "cannot track included dictionary fields");
                ok = false;
            }
            --path.count;
            continue;
        }
        walk->field = field->next;
        if (field->value) continue;
        const Module *module = walk->symbol->module;
        const Symbol *included = NULL;
        resolve_type_symbol(program, module, diag, field->type, &included);
        if (diag->code) {
            ok = false;
        } else if (!included || !included->record) {
            diagnostic_set(diag, &module->source, field->span, "BL2001", "'using' requires a named dictionary type");
            ok = false;
        } else if (included->record->inclusion == DEFAULTS_VISITING) {
            diagnostic_set(diag, &module->source, field->span, "BL2002", "circular dictionary inclusion of '%.*s'",
                           (int)included->name.length, included->name.data);
            ok = false;
        } else {
            field->included = included;
            walk->symbol->record->includes_fields = true;
            if (included->record->inclusion == DEFAULTS_UNCHECKED) {
                included->record->inclusion = DEFAULTS_VISITING;
                ok = visit_record(&path, included, diag);
            }
        }
    }
    free(path.data);
    return ok;
}

static bool expand_records(Program *program, Diagnostic *diag)
{
    ExpandedRecords expanded = {0};
    bool ok = true;
    for (size_t i = program->borrowed_order; ok && i < program->order.count; ++i) {
        for (const Symbol *symbol = program->order.data[i]->symbols; ok && symbol; symbol = symbol->next) {
            if (symbol->record) ok = expand_record(program, symbol, &expanded, diag);
        }
    }
    // Check defaults only after every shape and default function is available.
    for (size_t i = program->borrowed_order; ok && i < program->order.count; ++i) {
        for (const Symbol *symbol = program->order.data[i]->symbols; ok && symbol; symbol = symbol->next) {
            if (symbol->record) ok = check_implicit_defaults(program, symbol, diag);
        }
    }
    for (size_t i = 0; ok && i < expanded.count; ++i) {
        const RecordDefinition *record = expanded.data[i]->record;
        for (size_t j = 0; ok && j < record->shape->count; ++j) {
            Function *origin = program->functions.data[record->default_functions[j]];
            RecordField *field = &record->shape->fields[j];
            // Inheriting an inferred field must not leave it untyped while other defaults compile.
            if (field != origin->default_field && origin->default_field->type == TYPE_INFER) {
                ok = compile_function(program, origin, diag, NULL);
            }
            field->type = origin->default_field->type;
        }
    }
    free(expanded.data);
    return ok;
}

static bool check_implicit_defaults(Program *program, const Symbol *symbol, Diagnostic *diag)
{
    if (symbol->record->check == DEFAULTS_CHECKED) {
        return true;
    }
    RecordPath path = {0};
    bool ok = visit_record(&path, symbol, diag);
    symbol->record->check = DEFAULTS_VISITING;
    while (ok && path.count) {
        RecordWalk *walk = &path.data[path.count - 1];
        RecordDefinition *record = walk->symbol->record;
        if (walk->index == record->shape->count) {
            record->check = DEFAULTS_CHECKED;
            --path.count;
            continue;
        }
        const Function *fn = program->functions.data[record->default_functions[walk->index++]];
        const Field *field = fn->default_syntax;
        if (field->value->kind != AST_DEFAULT) {
            continue;
        }
        const Symbol *nested = record_symbol(program, fn->result);
        if (nested && nested->record->check == DEFAULTS_VISITING) {
            diagnostic_set(diag, &fn->module->source, field->value->span, "BL2002",
                           "recursive implicit default for field '%.*s'", (int)field->name.length, field->name.data);
            diag->help = "Use an empty collection or an any field for the recursive link.";
            ok = false;
        } else if (nested && nested->record->check == DEFAULTS_UNCHECKED) {
            nested->record->check = DEFAULTS_VISITING;
            ok = visit_record(&path, nested, diag);
        }
    }
    free(path.data);
    return ok;
}

static bool register_factory(Program *program, Module *module, const Node *node, Diagnostic *diag)
{
    Text owner_name = node->as.function.owner;
    Text name = node->as.function.name;
    Span span = node->as.function.name_span;
    const Symbol *owner = module_symbol(module, owner_name);
    if (!owner || !owner->record) {
        diagnostic_set(diag, &module->source, node->as.function.owner_span, "BL2002",
                       "a static factory requires a named dictionary declared in this module");
        return false;
    }
    if (node->as.function.exported && !owner->exported) {
        diagnostic_set(diag, &module->source, node->as.function.owner_span, "BL2002",
                       "export the named dictionary before exporting its factory");
        return false;
    }
    if (record_factory(owner->record, name)) {
        diagnostic_set(diag, &module->source, span, "BL2002", "duplicate factory '%.*s'",
                       (int)name.length, name.data);
        return false;
    }
    RecordFactory *factory = arena_alloc(&program->arena, sizeof *factory);
    size_t length = owner_name.length + 1 + name.length;
    char *qualified = arena_alloc(&program->arena, length);
    if (!factory || !qualified) {
        diagnostic_set(diag, &module->source, span, "BL0001", "cannot allocate static factory");
        return false;
    }
    uint32_t function = add_function(program, module, node, diag);
    if (function == NO_INDEX) {
        return false;
    }
    memcpy(qualified, owner_name.data, owner_name.length);
    qualified[owner_name.length] = '.';
    memcpy(qualified + owner_name.length + 1, name.data, name.length);
    program->functions.data[function]->name = (Text){qualified, length};
    *factory = (RecordFactory){.name = name, .span = span, .function = function,
        .exported = node->as.function.exported, .next = owner->record->factories};
    owner->record->factories = factory;
    if (!program->analyze) {
        return true;
    }
    return program_reference(program, diag, (SemanticReference){.source = &module->source,
        .span = node->as.function.owner_span, .target = &module->source, .target_span = owner->span,
        .name = owner_name, .type = owner->type, .kind = SEMANTIC_TYPE, .callable = NO_INDEX,
        .exported = owner->exported}) &&
        program_reference(program, diag, (SemanticReference){.source = &module->source,
            .span = span, .target = &module->source, .target_span = span, .name = name, .type = TYPE_FN,
            .kind = SEMANTIC_FUNCTION, .factory_owner = owner->type, .callable = function,
            .declaration = true, .exported = factory->exported});
}

static bool register_module(Program *program, Module *module, Diagnostic *diag)
{
    module->global_first = (uint32_t)program->globals.count;
    module->initializer = add_function(program, module, NULL, diag);
    if (module->initializer == NO_INDEX) {
        return false;
    }
    for (const Node *node = module->statements; node; node = node->next) {
        bool function = node->kind == AST_FN;
        if (!function && node->kind != AST_DECLARATION) {
            continue;
        }
        if (function && node->as.function.receiver) {
            continue;
        }
        if (function && node->as.function.owner.length) {
            if (!register_factory(program, module, node, diag) && !recover_error(program, diag)) {
                return false;
            }
            continue;
        }
        if (!function && (node->as.declaration.initializer->kind == AST_ENUM_DEFINITION ||
                          node->as.declaration.initializer->kind == AST_RECORD_DEFINITION)) {
            continue;
        }
        Text name = function ? node->as.function.name : node->as.declaration.name;
        Span span = function ? node->as.function.name_span : node->as.declaration.name_span;
        if (module_symbol(module, name)) {
            if (program->recover_analysis) continue;
            diagnostic_set(diag, &module->source, span, "BL2002", "duplicate declaration of '%.*s'",
                           (int)name.length, name.data);
            return false;
        }
        Symbol *symbol = arena_alloc(&program->arena, sizeof *symbol);
        if (!symbol || program->globals.count >= NO_INDEX) {
            diagnostic_set(diag, &module->source, span, "BL0001", "cannot allocate another global");
            return false;
        }
        symbol->name = name;
        symbol->span = span;
        symbol->module = module;
        symbol->type = function ? TYPE_FN : resolve_type(program, module, diag, node->as.declaration.type);
        if (diag->code) {
            return false;
        }
        symbol->constant = function || node->as.declaration.constant;
        symbol->exported = function ? node->as.function.exported : node->as.declaration.exported;
        symbol->function = function ? add_function(program, module, node, diag) : NO_INDEX;
        if (function && symbol->function == NO_INDEX) {
            if (recover_error(program, diag)) continue;
            return false;
        }
        symbol->global = (uint32_t)program->globals.count;
        if (!VECTOR_PUSH(&program->globals, symbol)) {
            diagnostic_set(diag, &module->source, span, "BL0001", "out of memory");
            return false;
        }
        symbol->next = module->symbols;
        module->symbols = symbol;
        if (!symbol_definition(program, diag, symbol)) {
            return false;
        }
    }
    module->global_count = (uint32_t)program->globals.count - module->global_first;
    return true;
}

typedef struct {
    Type type;
    RecordMethod method;
} ReceiverDeclaration;

static int compare_receivers(const void *left, const void *right)
{
    const ReceiverDeclaration *a = left, *b = right;
    if (a->type != b->type) return a->type < b->type ? -1 : 1;
    return record_method_name_order(a->method.name, b->method.name);
}

static bool register_receivers(Program *program, Module *module, Diagnostic *diag)
{
    struct {
        ReceiverDeclaration *data;
        size_t count, capacity;
    } declarations = {0};
    bool ok = true;
    for (const Node *node = module->statements; node && ok; node = node->next) {
        if (node->kind != AST_FN || !node->as.function.receiver) continue;
        uint32_t index = add_function(program, module, node, diag);
        if (index == NO_INDEX) {
            ok = false;
            break;
        }
        Function *fn = program->functions.data[index];
        const ParameterInfo *receiver = fn->parameters;
        const Symbol *owner = record_symbol(program, receiver->type);
        if (!owner || owner->module != module) {
            diagnostic_set(diag, &module->source, receiver->span, "BL2001",
                           "a receiver requires a named dictionary declared in this module");
            ok = false;
        } else if (node->as.function.exported && !owner->exported) {
            diagnostic_set(diag, &module->source, receiver->span, "BL2002",
                           "export the named dictionary before exporting its receiver method");
            ok = false;
        } else if (!VECTOR_PUSH(&declarations, ((ReceiverDeclaration){
                       receiver->type, {fn->name, index, node->as.function.exported}}))) {
            diagnostic_set(diag, &module->source, node->span, "BL0001", "cannot allocate receiver methods");
            ok = false;
        } else if (program->analyze) {
            Span span = node->as.function.name_span;
            ok = program_reference(program, diag, (SemanticReference){.source = &module->source,
                .span = span, .target = &module->source, .target_span = span, .name = fn->name, .type = TYPE_FN,
                .receiver_type = owner->type, .kind = SEMANTIC_FUNCTION, .callable = index,
                .receiver_method = true, .declaration = true, .exported = node->as.function.exported});
        }
    }
    if (ok && declarations.count > 1) {
        qsort(declarations.data, declarations.count, sizeof *declarations.data, compare_receivers);
    }
    for (size_t first = 0; ok && first < declarations.count;) {
        Type type = declarations.data[first].type;
        size_t end = first + 1;
        while (end < declarations.count && declarations.data[end].type == type) ++end;
        RecordShape *shape = types_shape(&program->types, type);
        size_t count = end - first;
        shape->methods = arena_alloc(&program->types.arena, count * sizeof *shape->methods);
        if (!shape->methods) {
            diagnostic_set(diag, &module->source, (Span){0}, "BL0001", "cannot allocate receiver method table");
            ok = false;
            break;
        }
        shape->method_count = count;
        for (size_t i = first; i < end; ++i) {
            RecordMethod method = declarations.data[i].method;
            if (i > first && text_equal(method.name, declarations.data[i - 1].method.name)) {
                const Function *fn = program->functions.data[method.function];
                diagnostic_set(diag, &module->source, fn->declaration->as.function.name_span, "BL2002",
                               "duplicate receiver method '%.*s'", (int)method.name.length, method.name.data);
                ok = false;
                break;
            }
            shape->methods[i - first] = method;
        }
        first = end;
    }
    free(declarations.data);
    return ok;
}

static bool check_receiver_fields(Program *program, Diagnostic *diag)
{
    for (size_t i = program->borrowed_types; i < program->types.count; ++i) {
        const RecordShape *shape = program->types.data[i].shape;
        if (!shape) continue;
        for (size_t j = 0; j < shape->method_count; ++j) {
            const RecordMethod *method = &shape->methods[j];
            if (record_field(shape, method->name) != SIZE_MAX) {
                const Function *fn = program->functions.data[method->function];
                diagnostic_set(diag, &fn->module->source, fn->declaration->as.function.name_span, "BL2002",
                               "receiver method '%.*s' conflicts with a named dictionary field",
                               (int)method->name.length, method->name.data);
                return false;
            }
        }
    }
    return true;
}

static bool compile_function(Program *program, Function *fn, Diagnostic *diag, Compiler *parent)
{
    if (fn->compiled) {
        return true;
    }
    fn->compiled = true;
    Compiler c = {.program = program, .fn = fn, .diag = diag, .parent = parent};
    if (fn->default_syntax) {
        uint32_t slot = reg(&c, fn->span);
        Expr value = compile_expected(&c, fn->default_syntax->value, slot, fn->result);
        if (!require_type(&c, fn->span, TYPE_ANY, value)) {
            return false;
        }
        if (fn->default_field->type == TYPE_INFER) {
            fn->result = type_is_number(value.type) ? TYPE_NUMBER : value.type;
            fn->default_field->type = fn->result;
        }
        if (!require_type(&c, fn->span, fn->result, value)) {
            return false;
        }
        instruction(&c, fn->span, OP_RETURN, slot, 0, 0);
        return !diag->code;
    }
    const Node *body = fn->declaration ? fn->declaration->as.function.body : fn->module->statements;
    const Parameter *p = fn->declaration ? fn->declaration->as.function.parameters : NULL;
    for (uint32_t i = 0; i < fn->parameter_count; ++i) {
        reg(&c, fn->parameters[i].span);
    }
    uint32_t required = fn->parameter_count - fn->default_count;
    for (uint32_t i = 0; i < required; ++i, p = p->next) {
        const ParameterInfo *param = &fn->parameters[i];
        if (!add_local(&c, param->name, param->span, param->type, i, false)) {
            return false;
        }
    }
    if (fn->local_name) {
        Span span = fn->declaration->as.function.name_span;
        uint32_t slot = reg(&c, span);
        instruction(&c, span, OP_SELF, slot, 0, 0);
        instruction(&c, span, OP_BIND, slot, slot, TYPE_FN);
        if (!add_local(&c, fn->name, span, TYPE_FN, slot, true)) {
            return false;
        }
        local_callable(&c, fn->index);
    }
    for (uint32_t i = required; i < fn->parameter_count; ++i, p = p->next) {
        const ParameterInfo *param = &fn->parameters[i];
        const Node *value = p->default_value;
        c.pending_defaults = p;
        uint32_t skip = instruction(&c, (Span){value->span.start, value->span.start}, OP_JUMP_BOUND, i, 0, 0);
        uint32_t mark = c.next_reg;
        uint32_t temporary = reg(&c, value->span);
        Expr result = compile_expected(&c, value, temporary, param->type);
        if (!require_type(&c, value->span, param->type, result)) {
            diagnostic_note(diag, &fn->module->source, param->span, "while checking this parameter's default");
            return false;
        }
        instruction(&c, value->span, OP_BIND_DEFAULT, i, temporary, 0);
        c.next_reg = mark;
        patch(&c, skip, next_ip(&c));
        c.pending_defaults = NULL;
        if (!add_local(&c, param->name, param->span, param->type, i, false)) {
            return false;
        }
    }
    if (fn->default_count) {
        Span span = {fn->span.start, fn->span.start};
        instruction(&c, span, OP_END_DEFAULTS, 0, 0, 0);
    }
    if (!compile_statements(&c, body, !fn->declaration)) {
        return false;
    }
    instruction(&c, (Span){fn->span.end, fn->span.end}, OP_RETURN, NO_INDEX, 0, 0);
    return !diag->code;
}

bool program_compile_modules(Program *program, Diagnostic *diag)
{
    for (size_t i = program->borrowed_order; i < program->order.count; ++i) {
        Module *module = program->order.data[i];
        if (!register_enums(program, module, diag) || !register_records(program, module, diag)) {
            return false;
        }
    }
    for (size_t i = program->borrowed_order; i < program->order.count; ++i) {
        if (!register_module(program, program->order.data[i], diag)) {
            return false;
        }
    }
    for (size_t i = program->borrowed_order; i < program->order.count; ++i) {
        if (!register_receivers(program, program->order.data[i], diag)) return false;
    }
    if (!expand_records(program, diag) || !check_receiver_fields(program, diag)) return false;
    for (size_t i = program->borrowed_functions; i < program->functions.count; ++i) {
        Function *fn = program->functions.data[i];
        if (fn->default_syntax && !compile_function(program, fn, diag, NULL)) {
            if (!recover_error(program, diag)) return false;
            fn->result = TYPE_ANY;
        }
    }
    for (size_t i = program->borrowed_order; i < program->order.count; ++i) {
        for (const Symbol *symbol = program->order.data[i]->symbols; symbol; symbol = symbol->next) {
            RecordDefinition *record = symbol->record;
            if (!record || (!record->includes_fields && !program->analyze)) continue;
            for (size_t j = 0; j < record->shape->count; ++j) {
                const Function *origin = program->functions.data[record->default_functions[j]];
                RecordField *field = &record->shape->fields[j];
                // Included fields share the original default function, including its inferred type.
                field->type = origin->result;
                if (program->analyze && origin->default_field == field &&
                    !program_reference(program, diag, (SemanticReference){.source = &origin->module->source,
                        .span = origin->default_syntax->span, .target = &origin->module->source,
                        .target_span = origin->default_syntax->span, .name = origin->name, .type = origin->result,
                        .receiver_type = symbol->type, .kind = SEMANTIC_MEMBER, .callable = NO_INDEX,
                        .declaration = true, .exported = symbol->exported, .record_field = true})) {
                    return false;
                }
            }
        }
    }
    types_finalize_records(&program->types, program->borrowed_types);
    for (size_t i = program->borrowed_order; i < program->order.count; ++i) {
        Module *module = program->order.data[i];
        if (!compile_function(program, program->functions.data[module->initializer], diag, NULL)) {
            return false;
        }
    }
    for (size_t i = program->borrowed_functions; i < program->functions.count; ++i) {
        Function *fn = program->functions.data[i];
        if (fn->declaration && !compile_function(program, fn, diag, NULL) && !recover_error(program, diag)) {
            return false;
        }
        if (program->recover_analysis) continue;
        BytecodeLimits limits = {
            .functions = (uint32_t)program->functions.count,
            .globals = (uint32_t)program->globals.count,
            .constants = (uint32_t)program->constants.count,
            .types = &program->types,
            .function_data = program->functions.data,
            .initializer = !fn->declaration && !fn->default_syntax,
        };
        if (!bytecode_validate(fn, limits, diag)) {
            return false;
        }
    }
    return program->recover_analysis || program_prepare_lifecycles(program, diag);
}

bool program_compile(Program *program, Diagnostic *diag)
{
    return !program->recover_analysis && program_compile_modules(program, diag) && program_entry_callbacks(program, false, diag);
}
