#include "debug_expression.h"
#include "crash_report.h"
#include "editor.h"
#include "paths.h"
#include "value_display.h"
#include "vm.h"

#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    RUN_CONTINUE, RUN_ENTRY, RUN_PAUSE, RUN_STEP_IN, RUN_STEP_OVER, RUN_STEP_OUT,
} RunMode;

typedef struct {
    char *path;
    size_t line;
    uint32_t id;
    DebugExpression condition;
    bool verified;
} Breakpoint;

typedef struct {
    Breakpoint *data;
    size_t count;
    size_t capacity;
} Breakpoints;

typedef enum { REF_LOCAL, REF_CAPTURED, REF_GLOBAL, REF_COLLECTION, REF_PROPERTIES } ScopeKind;

typedef struct {
    ScopeKind kind;
    uint64_t frame;
    const Module *module;
    Value value;
} VariableRef;

typedef struct {
    VariableRef *data;
    size_t count;
    size_t capacity;
} VariableRefs;

typedef struct {
    int64_t seq;
    Text command;
    Heap *heap;
    Value arguments;
} Request;

typedef struct {
    const Source *source;
    size_t line;
    uint64_t thread;
    uint64_t frame;
    size_t depth;
    uint32_t ip;
    size_t offset;
} StopLocation;

typedef struct {
    Program program;
    VmOptions options;
    Vm *vm;
    Breakpoints breakpoints;
    VariableRefs variables;
    char *buffer;
    char *crash_path;
    size_t buffer_capacity;
    int64_t seq;
    uint32_t breakpoint_id;
    uint64_t polls;
    RunMode mode;
    StopLocation previous;
    StopLocation paused;
    const Diagnostic *exception;
    char *error_path;
    SourcePosition error_position;
    long error_offset;
    bool initialized;
    bool launched;
    bool configured;
    bool paused_now;
    bool connection_open;
    bool terminating;
    bool lines_zero_based;
    bool columns_zero_based;
    bool break_on_unhandled;
    bool exception_reported;
} Debugger;

enum { BREAKPOINT_LIMIT = 2048, VARIABLE_LIMIT = 4096, PAGE_LIMIT = 256 };

static bool command_is(const Request *request, const char *command)
{
    return text_equal(request->command, text_from_cstr(command));
}

static void begin_response(Debugger *debugger, const Request *request, bool ok, WireOutput *out)
{
    wire_raw(out, "{\"seq\":");
    wire_int(out, ++debugger->seq);
    wire_raw(out, ",\"type\":\"response\",\"request_seq\":");
    wire_int(out, request->seq);
    wire_raw(out, ok ? ",\"success\":true,\"command\":" : ",\"success\":false,\"command\":");
    wire_string(out, request->command);
}

static bool respond(Debugger *debugger, const Request *request, const char *error)
{
    WireOutput out = {0};
    begin_response(debugger, request, !error, &out);
    if (error) {
        wire_raw(&out, ",\"message\":");
        wire_cstr(&out, error);
    }
    wire_raw(&out, "}");
    return wire_send(stdout, &out);
}

static void begin_event(Debugger *debugger, WireOutput *out, const char *event)
{
    wire_raw(out, "{\"seq\":");
    wire_int(out, ++debugger->seq);
    wire_raw(out, ",\"type\":\"event\",\"event\":");
    wire_cstr(out, event);
}

static bool emit(Debugger *debugger, const char *event)
{
    WireOutput out = {0};
    begin_event(debugger, &out, event);
    wire_raw(&out, "}");
    return wire_send(stdout, &out);
}

static bool message_output(Debugger *debugger, const char *category, Text text)
{
    WireOutput out = {0};
    begin_event(debugger, &out, "output");
    wire_raw(&out, ",\"body\":{\"category\":");
    wire_cstr(&out, category);
    wire_raw(&out, ",\"output\":");
    wire_string(&out, text);
    wire_raw(&out, "}}");
    return wire_send(stdout, &out);
}

static char *owned_text(Text text)
{
    if (!text.length || memchr(text.data, '\0', text.length)) {
        return NULL;
    }
    char *result = malloc(text.length + 1);
    if (result) {
        memcpy(result, text.data, text.length);
        result[text.length] = '\0';
    }
    return result;
}

static uint64_t request_id(const Request *request, const char *name)
{
    int64_t value;
    return value_as_integer(wire_get(request->heap, request->arguments, name), &value) && value > 0 ?
           (uint64_t)value : 0;
}

static bool executable_instruction(const Function *fn, size_t ip)
{
    Opcode op = (Opcode)fn->instructions.data[ip].op;
    Span span = fn->spans.data[ip];
    return span.start < span.end && op != OP_SCOPE_ENTER && op != OP_SCOPE_EXIT &&
           op != OP_DEFER_END && op != OP_JUMP_UNWIND;
}

static bool executable_line(const Program *program, const char *path, size_t line)
{
    for (size_t i = 0; i < program->functions.count; ++i) {
        const Function *fn = program->functions.data[i];
        const Source *source = &fn->module->source;
        if (strcmp(source->path, path) != 0) {
            continue;
        }
        for (size_t ip = 0; ip < fn->spans.count; ++ip) {
            if (executable_instruction(fn, ip) && source_position(source, fn->spans.data[ip].start).line == line) {
                return true;
            }
        }
    }
    return false;
}

static const Program *debug_program(const Debugger *debugger)
{
    return debugger->vm ? vm_debug_program(debugger->vm) : &debugger->program;
}

static void breakpoint_destroy(Breakpoint *breakpoint)
{
    debug_expression_destroy(&breakpoint->condition);
    free(breakpoint->path);
}

static void clear_file_breakpoints(Debugger *debugger, const char *path)
{
    size_t kept = 0;
    for (size_t i = 0; i < debugger->breakpoints.count; ++i) {
        Breakpoint *breakpoint = &debugger->breakpoints.data[i];
        if (strcmp(breakpoint->path, path) == 0) {
            breakpoint_destroy(breakpoint);
        } else {
            debugger->breakpoints.data[kept++] = *breakpoint;
        }
    }
    debugger->breakpoints.count = kept;
}

static bool set_breakpoints(Debugger *debugger, const Request *request)
{
    Value source = wire_get(request->heap, request->arguments, "source");
    char *name = owned_text(wire_text(wire_get(request->heap, source, "path")));
    char *path = name ? path_real(name, false) : NULL;
    free(name);
    Value array = wire_get(request->heap, request->arguments, "breakpoints");
    size_t count = wire_count(request->heap, array);
    if (!path || count > BREAKPOINT_LIMIT) {
        free(path);
        return respond(debugger, request, "breakpoints require a local source path and at most 2048 entries");
    }
    clear_file_breakpoints(debugger, path);
    const Program *program = debug_program(debugger);
    bool loaded = false;
    for (const Module *module = program->modules; module; module = module->next) {
        if (strcmp(module->source.path, path) == 0) {
            loaded = true;
            break;
        }
    }
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"breakpoints\":[");
    for (size_t i = 0; i < count; ++i) {
        Value fields = wire_at(request->heap, array, i);
        int64_t line = -1;
        value_as_integer(wire_get(request->heap, fields, "line"), &line);
        int64_t first = debugger->lines_zero_based ? 0 : 1;
        char error[512] = "no executable instruction on this line";
        Breakpoint breakpoint = {0};
        bool stored = false;
        if (line >= first && line <= INT32_MAX &&
            (!loaded || executable_line(program, path, (size_t)(line + debugger->lines_zero_based)))) {
            Text condition = wire_text(wire_get(request->heap, fields, "condition"));
            if (!condition.length || debug_expression_parse(condition, &breakpoint.condition, error)) {
                breakpoint.path = owned_text(text_from_cstr(path));
                breakpoint.line = (size_t)(line + debugger->lines_zero_based);
                breakpoint.id = ++debugger->breakpoint_id;
                breakpoint.verified = loaded;
                stored = breakpoint.path && debugger->breakpoints.count < BREAKPOINT_LIMIT &&
                         VECTOR_PUSH(&debugger->breakpoints, breakpoint);
                if (!stored) {
                    snprintf(error, sizeof error, "could not store another breakpoint");
                } else if (!loaded) {
                    snprintf(error, sizeof error, "waiting for source to load");
                }
            }
        }
        wire_raw(&out, i ? ",{\"verified\":" : "{\"verified\":");
        wire_raw(&out, stored && breakpoint.verified ? "true" : "false");
        if (line >= first && line <= INT32_MAX) {
            wire_raw(&out, ",\"line\":");
            wire_int(&out, line);
        }
        if (stored) {
            wire_raw(&out, ",\"id\":");
            wire_int(&out, breakpoint.id);
        }
        if (!stored || !breakpoint.verified) {
            wire_raw(&out, ",\"message\":");
            wire_cstr(&out, error);
        }
        if (!stored) {
            breakpoint_destroy(&breakpoint);
        }
        wire_raw(&out, "}");
    }
    free(path);
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static void write_location(Debugger *debugger, WireOutput *out, const Source *source, SourcePosition location)
{
    wire_raw(out, ",\"source\":{\"path\":");
    wire_cstr(out, source->path);
    wire_raw(out, ",\"name\":");
    wire_string(out, path_basename(source->path));
    wire_raw(out, "},\"line\":");
    wire_int(out, (int64_t)(location.line - debugger->lines_zero_based));
    wire_raw(out, ",\"column\":");
    wire_int(out, (int64_t)(location.utf16_column - debugger->columns_zero_based));
}

static bool launch_failure(Debugger *debugger, const Request *request, const Diagnostic *last)
{
    const Diagnostics *errors = &debugger->program.import_errors;
    char *first = NULL;
    bool ok = true;
    for (size_t i = 0; ok && i <= errors->count; ++i) {
        const Diagnostic *diag = i < errors->count ? &errors->data[i] : last;
        if (!diag->source || !diag->code) continue;
        SourcePosition position = source_position(diag->source, diag->span.start);
        char *message = wire_diagnostic_message(diag, position, true);
        if (!message) break;
        WireOutput out = {0};
        begin_event(debugger, &out, "output");
        wire_raw(&out, ",\"body\":{\"category\":\"stderr\",\"output\":");
        wire_cstr(&out, message);
        write_location(debugger, &out, diag->source, position);
        wire_raw(&out, "}}");
        ok = wire_send(stdout, &out);
        if (!first) {
            message[strlen(message) - 1] = '\0';
            first = message;
        } else {
            free(message);
        }
    }
    ok = ok && respond(debugger, request, first ? first : last->code ? last->message : "cannot load Blit program");
    free(first);
    return ok;
}

static bool launch(Debugger *debugger, const Request *request)
{
    if (debugger->launched) {
        return respond(debugger, request, "this debugger session already launched a script");
    }
    char *path = owned_text(wire_text(wire_get(request->heap, request->arguments, "program")));
    char *root = owned_text(wire_text(wire_get(request->heap, request->arguments, "cwd")));
    if (!path) {
        free(root);
        return respond(debugger, request, "launch requires a program path");
    }
    char *entry = NULL;
    const char *failure = root ? path_project(root, text_from_cstr(path), &entry) : NULL;
    if (failure) {
        free(path);
        free(root);
        return respond(debugger, request, failure);
    }
    Diagnostic diag = {0};
    debugger->program.debug_info = true;
    debugger->program.collect_import_errors = true;
    bool ok = program_load(&debugger->program, entry ? entry : path, root, &diag) &&
              program_compile(&debugger->program, &diag);
    free(entry);
    free(path);
    free(root);
    if (!ok) {
        bool sent = launch_failure(debugger, request, &diag);
        program_destroy(&debugger->program);
        return sent;
    }
    Value args = wire_get(request->heap, request->arguments, "args");
    size_t count = wire_count(request->heap, args);
    char **arguments = count ? calloc(count, sizeof *arguments) : NULL;
    if (count && !arguments) {
        program_destroy(&debugger->program);
        return respond(debugger, request, "cannot allocate script arguments");
    }
    for (size_t i = 0; i < count; ++i) {
        Value arg = wire_at(request->heap, args, i);
        Text text = wire_text(arg);
        arguments[i] = value_type(arg) == TYPE_STRING ?
            (text.length ? owned_text(text) : calloc(1, 1)) : NULL;
        if (!arguments[i]) {
            for (size_t j = 0; j < i; ++j) {
                free(arguments[j]);
            }
            free(arguments);
            program_destroy(&debugger->program);
            return respond(debugger, request, "script arguments must be strings without zero bytes");
        }
    }
    debugger->options.argument_count = count;
    debugger->options.arguments = arguments;
    debugger->options.debug_memory = true;
    debugger->crash_path = owned_text(wire_text(wire_get(request->heap, request->arguments, "crashReport")));
    Value stop = wire_get(request->heap, request->arguments, "stopOnEntry");
    debugger->mode = stop.kind == VALUE_BOOL && stop.as.boolean ? RUN_ENTRY : RUN_CONTINUE;
    Value virtual_time = wire_get(request->heap, request->arguments, "virtualTime");
    debugger->options.virtual_time = virtual_time.kind == VALUE_BOOL && virtual_time.as.boolean;
    debugger->launched = true;
    return respond(debugger, request, NULL) && emit(debugger, "initialized");
}

static bool initialize(Debugger *debugger, const Request *request)
{
    if (debugger->initialized) {
        return respond(debugger, request, "the debugger is already initialized");
    }
    Value lines = wire_get(request->heap, request->arguments, "linesStartAt1");
    Value columns = wire_get(request->heap, request->arguments, "columnsStartAt1");
    debugger->lines_zero_based = lines.kind == VALUE_BOOL && !lines.as.boolean;
    debugger->columns_zero_based = columns.kind == VALUE_BOOL && !columns.as.boolean;
    debugger->initialized = true;
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"supportsConfigurationDoneRequest\":true,"
                   "\"supportsConditionalBreakpoints\":true,\"supportsEvaluateForHovers\":true,"
                   "\"supportsTerminateRequest\":true,\"supportsLoadedSourcesRequest\":true,"
                   "\"supportsExceptionInfoRequest\":true,\"exceptionBreakpointFilters\":["
                   "{\"filter\":\"unhandled\",\"label\":\"Unhandled Blit error\",\"default\":false}]}}");
    return wire_send(stdout, &out);
}

static bool loaded_sources(Debugger *debugger, const Request *request)
{
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"sources\":[");
    bool first = true;
    for (const Module *module = debug_program(debugger)->modules; module; module = module->next) {
        wire_raw(&out, first ? "{\"path\":" : ",{\"path\":");
        wire_cstr(&out, module->source.path);
        wire_raw(&out, ",\"name\":");
        wire_string(&out, path_basename(module->source.path));
        wire_raw(&out, "}");
        first = false;
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static bool list_threads(Debugger *debugger, const Request *request)
{
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"threads\":[");
    DebugThread thread;
    size_t cursor = 0;
    bool first = true;
    while (debugger->vm && vm_debug_thread(debugger->vm, &cursor, &thread)) {
        wire_raw(&out, first ? "{\"id\":" : ",{\"id\":");
        wire_int(&out, (int64_t)thread.id);
        char name[100];
        snprintf(name, sizeof name, "Coroutine #%" PRIu64 " (%s)", thread.id, thread.state);
        wire_raw(&out, ",\"name\":");
        wire_cstr(&out, name);
        wire_raw(&out, "}");
        first = false;
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static bool stack_trace(Debugger *debugger, const Request *request)
{
    uint64_t thread = request_id(request, "threadId");
    uint64_t start = request_id(request, "startFrame");
    uint64_t levels = request_id(request, "levels");
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"stackFrames\":[");
    DebugFrame frame;
    size_t depth = 0;
    if (vm_debug_stack(debugger->vm, thread, 0, &frame)) {
        depth = frame.depth;
    }
    size_t shown = 0;
    for (uint64_t i = start; i < depth && (!levels || shown < levels); ++i) {
        if (!vm_debug_stack(debugger->vm, thread, (size_t)i, &frame)) {
            break;
        }
        const Source *source = &frame.function->module->source;
        size_t offset = frame.span.start;
        if (debugger->exception && frame.id == debugger->paused.frame && debugger->exception->source) {
            source = debugger->exception->source;
            offset = debugger->exception->span.start;
        }
        SourcePosition location = source_position(source, offset);
        wire_raw(&out, shown ? ",{\"id\":" : "{\"id\":");
        wire_int(&out, (int64_t)frame.id);
        wire_raw(&out, ",\"name\":");
        Text name = frame.function->name.length ? frame.function->name : text_from_cstr("<closure>");
        if (frame.scene) {
            char suffix[40];
            snprintf(suffix, sizeof suffix, " (scene #%" PRIu64 ")", frame.scene);
            StringBuilder label = {0};
            out.failed |= !string_builder_append(&label, name) ||
                          !string_builder_append(&label, text_from_cstr(suffix));
            Value text = string_builder_finish(&label);
            wire_string(&out, value_string_text(text));
            value_release(text);
        } else {
            wire_string(&out, name);
        }
        write_location(debugger, &out, source, location);
        wire_raw(&out, "}");
        ++shown;
    }
    wire_raw(&out, "],\"totalFrames\":");
    wire_int(&out, (int64_t)depth);
    wire_raw(&out, "}}");
    return wire_send(stdout, &out);
}

static size_t variable_reference(Debugger *debugger, VariableRef reference)
{
    for (size_t i = 0; i < debugger->variables.count; ++i) {
        const VariableRef *previous = &debugger->variables.data[i];
        if (previous->kind == reference.kind && previous->frame == reference.frame &&
            previous->module == reference.module &&
            (reference.kind < REF_COLLECTION || value_equal(previous->value, reference.value))) {
            return i + 1;
        }
    }
    if (debugger->variables.count == VARIABLE_LIMIT || !VECTOR_PUSH(&debugger->variables, reference)) {
        return 0;
    }
    return debugger->variables.count;
}

static bool scopes(Debugger *debugger, const Request *request)
{
    uint64_t frame = request_id(request, "frameId");
    const Module *module = frame ? vm_debug_frame_module(debugger->vm, frame) : NULL;
    if (!module) {
        return respond(debugger, request, "scopes require a frame ID from stackTrace");
    }
    static const char *const scope_names[] = {"Locals", "Captured", "Globals"};
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"scopes\":[");
    for (size_t i = 0; i < sizeof scope_names / sizeof *scope_names; ++i) {
        wire_raw(&out, i ? ",{\"name\":" : "{\"name\":");
        wire_cstr(&out, scope_names[i]);
        wire_raw(&out, ",\"expensive\":false,\"variablesReference\":");
        wire_int(&out, (int64_t)variable_reference(debugger, (VariableRef){.kind = (ScopeKind)i, .frame = frame}));
        wire_raw(&out, "}");
    }
    for (const Import *import = module->imports; import; import = import->next) {
        if (import->module && import->module->global_count) {
            wire_raw(&out, ",{\"name\":");
            wire_string(&out, import->alias);
            wire_raw(&out, ",\"expensive\":false,\"variablesReference\":");
            size_t reference = variable_reference(debugger, (VariableRef){.kind = REF_GLOBAL, .frame = frame,
                                                                         .module = import->module});
            wire_int(&out, (int64_t)reference);
            wire_raw(&out, "}");
        }
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static void wire_value_display(WireOutput *out, Heap *heap, Value value, Text suffix)
{
    if (!value_is_managed(value) && value.kind != VALUE_ENUM) {
        char buffer[VALUE_FORMAT_CAPACITY];
        wire_string(out, value_format(value, buffer));
        return;
    }
    StringBuilder preview = {0};
    out->failed |= !value_display_append(heap, &preview, value) || !string_builder_append(&preview, suffix);
    Value text = string_builder_finish(&preview);
    wire_string(out, value_string_text(text));
    value_release(text);
}

static size_t property_count(const ResourceInfo *info)
{
    size_t count = 0;
    while (count < sizeof info->fields / sizeof *info->fields && info->fields[count].name) {
        ++count;
    }
    return count;
}

static void describe_value(Debugger *debugger, WireOutput *out, Value value, Type type,
                           bool evaluation, bool owned_by_collection)
{
    Heap *heap = vm_debug_heap(debugger->vm);
    HeapAllocation allocation;
    bool live = heap_reference_live(heap, value) &&
                heap_live_allocation(heap, value.as.object.handle.index, &allocation);
    bool collection = value.kind == VALUE_ARRAY || value.kind == VALUE_DICT;
    bool owned = live && (owned_by_collection || (value.as.object.claim && value.as.object.claim == allocation.claim));
    wire_raw(out, evaluation ? "\"result\":" : "\"value\":");
    if (value.kind == VALUE_VOID) {
        wire_cstr(out, "<uninitialized>");
    } else if (live && !collection) {
        char buffer[VALUE_FORMAT_CAPACITY];
        snprintf(buffer, sizeof buffer, "%s [%u:%u] (%s)", type_name(value_type(value)), allocation.handle.index,
                 allocation.handle.generation, owned ? "owner" : "borrow");
        wire_cstr(out, buffer);
    } else {
        Text suffix = live ? text_from_cstr(owned ? " (owner)" : " (borrow)") : (Text){0};
        wire_value_display(out, heap, value, suffix);
    }
    wire_raw(out, ",\"type\":");
    wire_cstr(out, types_name(&heap->types, type == TYPE_INFER ? value_type(value) : type));
    size_t reference = 0;
    ResourceInfo info;
    if (live && collection) {
        reference = variable_reference(debugger, (VariableRef){.kind = REF_COLLECTION, .value = value});
        size_t count;
        if (heap_count(heap, value, &count) == HEAP_OK) {
            wire_raw(out, value.kind == VALUE_ARRAY ? ",\"indexedVariables\":" : ",\"namedVariables\":");
            wire_int(out, (int64_t)count);
        }
    } else if (vm_debug_properties(debugger->vm, value, &info)) {
        reference = variable_reference(debugger, (VariableRef){.kind = REF_PROPERTIES, .value = value});
        wire_raw(out, ",\"namedVariables\":");
        wire_int(out, (int64_t)property_count(&info));
    }
    wire_raw(out, ",\"variablesReference\":");
    wire_int(out, (int64_t)reference);
}

static bool variables(Debugger *debugger, const Request *request)
{
    uint64_t handle = request_id(request, "variablesReference");
    if (!handle || handle > debugger->variables.count) {
        return respond(debugger, request, "invalid variables reference for this stop");
    }
    uint64_t start = request_id(request, "start");
    uint64_t limit = request_id(request, "count");
    if (!limit || limit > PAGE_LIMIT) {
        limit = PAGE_LIMIT;
    }
    VariableRef ref = debugger->variables.data[handle - 1];
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"variables\":[");
    size_t index = 0, shown = 0;
    if (ref.kind == REF_COLLECTION) {
        Heap *heap = vm_debug_heap(debugger->vm);
        size_t count;
        if (heap_count(heap, ref.value, &count) == HEAP_OK) {
            for (uint64_t i = start; i < count && shown < limit; ++i) {
                HeapEntry entry;
                if (!heap_inspect_entry(heap, ref.value, (size_t)i, &entry)) {
                    break;
                }
                wire_raw(&out, shown ? ",{\"name\":" : "{\"name\":");
                wire_value_display(&out, heap, entry.key, (Text){0});
                wire_raw(&out, ",");
                describe_value(debugger, &out, entry.value, entry.field_type, false, entry.owned);
                wire_raw(&out, "}");
                ++shown;
            }
        }
    } else if (ref.kind == REF_PROPERTIES) {
        ResourceInfo info;
        if (vm_debug_properties(debugger->vm, ref.value, &info)) {
            size_t count = property_count(&info);
            for (uint64_t i = start; i < count && shown < limit; ++i) {
                const ResourceField *field = &info.fields[i];
                wire_raw(&out, shown++ ? ",{\"name\":" : "{\"name\":");
                wire_cstr(&out, field->name);
                wire_raw(&out, ",");
                describe_value(debugger, &out, field->value, TYPE_INFER, false, false);
                wire_raw(&out, "}");
            }
        }
    } else {
        DebugVariable variable;
        for (size_t seen = 0; shown < limit &&
             vm_debug_variable(debugger->vm, ref.frame, (DebugScope)ref.kind, ref.module, &index, &variable); ++seen) {
            if (seen < start) {
                continue;
            }
            wire_raw(&out, shown ? ",{\"name\":" : "{\"name\":");
            wire_string(&out, variable.name);
            wire_raw(&out, ",");
            describe_value(debugger, &out, variable.value, variable.type, false, false);
            wire_raw(&out, "}");
            ++shown;
        }
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static bool evaluate(Debugger *debugger, const Request *request)
{
    Text text = wire_text(wire_get(request->heap, request->arguments, "expression"));
    DebugExpression expression = {0};
    char message[512];
    if (!debug_expression_parse(text, &expression, message)) {
        return respond(debugger, request, message);
    }
    uint64_t id = request_id(request, "frameId");
    Value value;
    const char *error = debug_expression_eval(&expression, debugger->vm, id ? id : debugger->paused.frame, &value);
    bool ok;
    if (error) {
        ok = respond(debugger, request, error);
    } else {
        WireOutput out = {0};
        begin_response(debugger, request, true, &out);
        wire_raw(&out, ",\"body\":{");
        describe_value(debugger, &out, value, value_type(value), true, false);
        wire_raw(&out, "}}");
        ok = wire_send(stdout, &out);
        value_release(value);
    }
    debug_expression_destroy(&expression);
    return ok;
}

static void handle_json(WireOutput *out, ObjectHandle handle)
{
    if (!handle.generation) {
        wire_raw(out, "null");
        return;
    }
    wire_raw(out, "{\"index\":");
    wire_int(out, handle.index);
    wire_raw(out, ",\"generation\":");
    wire_int(out, handle.generation);
    wire_raw(out, "}");
}

static void site_json(WireOutput *out, AllocationSite site)
{
    if (!site.source) {
        wire_raw(out, "null");
        return;
    }
    SourcePosition position = source_position(site.source, site.span.start);
    wire_raw(out, "{\"path\":");
    wire_cstr(out, site.source->path);
    wire_raw(out, ",\"line\":");
    wire_int(out, (int64_t)position.line);
    wire_raw(out, ",\"column\":");
    wire_int(out, (int64_t)position.column);
    wire_raw(out, "}");
}

static void allocation_json(WireOutput *out, Heap *live_heap, HeapAllocation allocation)
{
    wire_raw(out, "{\"handle\":");
    handle_json(out, allocation.handle);
    wire_raw(out, ",\"owner\":");
    handle_json(out, allocation.owner);
    wire_raw(out, ",\"rootClaim\":");
    wire_int(out, (int64_t)allocation.claim);
    wire_raw(out, ",\"rootFrame\":");
    wire_int(out, (int64_t)allocation.root.frame);
    wire_raw(out, ",\"rootSlot\":");
    if (allocation.root.slot == UNBOUND_ROOT) {
        wire_raw(out, "null");
    } else {
        wire_int(out, allocation.root.slot);
    }
    wire_raw(out, ",\"type\":");
    wire_cstr(out, type_name(value_type((Value){.kind = allocation.kind})));
    wire_raw(out, ",\"trackedBytes\":");
    wire_int(out, (int64_t)allocation.tracked_bytes);
    Value collection = {.kind = allocation.kind, .as.object.handle = allocation.handle};
    size_t size;
    if (live_heap && heap_count(live_heap, collection, &size) == HEAP_OK) {
        wire_raw(out, ",\"collectionSize\":");
        wire_int(out, (int64_t)size);
    }
    wire_raw(out, ",\"allocated\":");
    site_json(out, allocation.allocated);
    wire_raw(out, ",\"released\":");
    site_json(out, allocation.released);
    wire_raw(out, "}");
}

static bool ownership(Debugger *debugger, const Request *request)
{
    Heap *heap = vm_debug_heap(debugger->vm);
    HeapUsage usage = heap_usage(heap);
    uint64_t start = request_id(request, "start");
    uint64_t history = request_id(request, "releasedStart");
    uint64_t limit = request_id(request, "count");
    if (!limit || limit > PAGE_LIMIT) {
        limit = PAGE_LIMIT;
    }
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"liveCount\":");
    wire_int(&out, (int64_t)usage.allocations);
    wire_raw(&out, ",\"resourceCount\":");
    wire_int(&out, (int64_t)usage.resources);
    wire_raw(&out, ",\"trackedBytes\":");
    wire_int(&out, usage.bytes > INT64_MAX ? INT64_MAX : (int64_t)usage.bytes);
    wire_raw(&out, ",\"releasedCount\":");
    wire_int(&out, (int64_t)heap->history_count);
    wire_raw(&out, heap->history_incomplete ? ",\"historyComplete\":false" : ",\"historyComplete\":true");
    wire_raw(&out, ",\"live\":[");
    size_t seen = 0, shown = 0;
    for (size_t i = 0; i < heap->count && shown < limit; ++i) {
        HeapAllocation allocation;
        if (heap_live_allocation(heap, i, &allocation) && seen++ >= start) {
            if (shown++) {
                wire_raw(&out, ",");
            }
            allocation_json(&out, heap, allocation);
        }
    }
    wire_raw(&out, "],\"released\":[");
    for (uint64_t i = history; i < heap->history_count && i - history < limit; ++i) {
        HeapAllocation allocation;
        if (heap_released_allocation(heap, (size_t)i, &allocation)) {
            if (i != history) {
                wire_raw(&out, ",");
            }
            allocation_json(&out, NULL, allocation);
        }
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static bool running_command(Debugger *debugger, const Request *request, RunMode mode)
{
    if (!debugger->paused_now) {
        return respond(debugger, request, "program must be stopped to continue or step");
    }
    uint64_t thread = request_id(request, "threadId");
    DebugFrame selected;
    if (mode != RUN_CONTINUE && thread && thread != debugger->paused.thread) {
        if (!vm_debug_stack(debugger->vm, thread, 0, &selected)) {
            return respond(debugger, request, "thread is unavailable");
        }
        const Source *source = &selected.function->module->source;
        debugger->paused = (StopLocation){source, source_position(source, selected.span.start).line,
            selected.thread, selected.id, selected.depth, selected.instruction, selected.span.start};
    }
    debugger->mode = mode;
    debugger->paused_now = false;
    debugger->variables.count = 0;
    if (mode != RUN_CONTINUE) {
        return respond(debugger, request, NULL);
    }
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"allThreadsContinued\":true}}");
    return wire_send(stdout, &out);
}

static bool exception_info(Debugger *debugger, const Request *request)
{
    const Diagnostic *diag = debugger->exception;
    if (!diag || !debugger->paused_now) {
        return respond(debugger, request, "no unhandled error at this stop");
    }
    WireOutput out = {0};
    begin_response(debugger, request, true, &out);
    wire_raw(&out, ",\"body\":{\"breakMode\":\"unhandled\",\"exceptionId\":");
    wire_cstr(&out, diag->code);
    wire_raw(&out, ",\"description\":");
    wire_cstr(&out, diag->message);
    if (diag->native_operation.data) {
        wire_raw(&out, ",\"details\":{\"typeName\":");
        wire_string(&out, diag->native_operation);
        wire_raw(&out, "}");
    }
    wire_raw(&out, "}}");
    return wire_send(stdout, &out);
}

static bool dispatch(Debugger *debugger, const Request *request)
{
    if (command_is(request, "disconnect")) {
        debugger->paused_now = false;
        debugger->terminating = true;
        bool ok = respond(debugger, request, NULL);
        debugger->connection_open = false;
        return ok;
    }
    if (command_is(request, "initialize")) {
        return initialize(debugger, request);
    }
    if (!debugger->initialized) {
        return respond(debugger, request, "initialize the debugger before using it");
    }
    if (command_is(request, "launch")) {
        return launch(debugger, request);
    }
    if (command_is(request, "setBreakpoints")) {
        return set_breakpoints(debugger, request);
    }
    if (command_is(request, "setExceptionBreakpoints")) {
        Value filters = wire_get(request->heap, request->arguments, "filters");
        debugger->break_on_unhandled = false;
        for (size_t i = 0; i < wire_count(request->heap, filters); ++i) {
            debugger->break_on_unhandled |= text_equal(wire_text(wire_at(request->heap, filters, i)),
                                                      text_from_cstr("unhandled"));
        }
        return respond(debugger, request, NULL);
    }
    if (command_is(request, "exceptionInfo")) {
        return exception_info(debugger, request);
    }
    if (command_is(request, "configurationDone")) {
        if (!debugger->launched) {
            return respond(debugger, request, "launch a program before completing configuration");
        }
        debugger->configured = true;
        return respond(debugger, request, NULL);
    }
    if (command_is(request, "loadedSources")) {
        return loaded_sources(debugger, request);
    }
    if (command_is(request, "threads")) {
        return list_threads(debugger, request);
    }
    if (command_is(request, "terminate")) {
        debugger->paused_now = false;
        debugger->terminating = true;
        return respond(debugger, request, NULL);
    }
    if (command_is(request, "pause")) {
        if (!debugger->vm || debugger->paused_now) {
            return respond(debugger, request, "pause requires a running Blit program");
        }
        debugger->mode = RUN_PAUSE;
        return respond(debugger, request, NULL);
    }
    if (command_is(request, "continue")) {
        return running_command(debugger, request, RUN_CONTINUE);
    }
    if (command_is(request, "stepIn")) {
        return running_command(debugger, request, RUN_STEP_IN);
    }
    if (command_is(request, "next")) {
        return running_command(debugger, request, RUN_STEP_OVER);
    }
    if (command_is(request, "stepOut")) {
        return running_command(debugger, request, RUN_STEP_OUT);
    }
    if (command_is(request, "stackTrace") || command_is(request, "scopes") ||
        command_is(request, "variables") || command_is(request, "evaluate") ||
        command_is(request, "blit/ownership")) {
        if (!debugger->vm || !debugger->paused_now) {
            return respond(debugger, request, "inspection requires a stopped program");
        }
        if (command_is(request, "stackTrace")) {
            return stack_trace(debugger, request);
        }
        if (command_is(request, "scopes")) {
            return scopes(debugger, request);
        }
        if (command_is(request, "variables")) {
            return variables(debugger, request);
        }
        if (command_is(request, "evaluate")) {
            return evaluate(debugger, request);
        }
        return ownership(debugger, request);
    }
    return respond(debugger, request, "unsupported debug command");
}

static bool read_request(Debugger *debugger)
{
    Text body;
    WireStatus status = wire_read(stdin, &debugger->buffer, &debugger->buffer_capacity, &body);
    if (status != WIRE_MESSAGE) {
        debugger->connection_open = false;
        return false;
    }
    Heap heap = {0};
    Value message;
    size_t offset;
    const char *malformed = json_parse(&heap, body, 0, (AllocationSite){0}, &message, &offset);
    bool ok = false;
    if (!malformed) {
        Text type = wire_text(wire_get(&heap, message, "type"));
        Request request = {.heap = &heap, .command = wire_text(wire_get(&heap, message, "command")),
                           .arguments = wire_get(&heap, message, "arguments")};
        ok = text_equal(type, text_from_cstr("request")) && request.command.length &&
             value_as_integer(wire_get(&heap, message, "seq"), &request.seq) && request.seq > 0 &&
             dispatch(debugger, &request);
        value_release(message);
    }
    heap_destroy(&heap);
    if (!ok) {
        debugger->connection_open = false;
    }
    return ok;
}

static bool same_stop_line(StopLocation a, StopLocation b)
{
    return a.source == b.source && a.frame == b.frame && a.thread == b.thread && a.line == b.line;
}

static size_t line_from(const Source *source, size_t offset, const StopLocation *known)
{
    if (!known || known->source != source || !source->data) {
        return source_position(source, offset).line;
    }
    if (offset > source->length) offset = source->length;
    size_t at = known->offset < source->length ? known->offset : source->length;
    bool backward = offset < at;
    size_t begin = backward ? offset : at;
    size_t end = backward ? at : offset;
    size_t breaks = 0;
    for (size_t i = begin; i < end; ++i) {
        breaks += source->data[i] == '\n';
    }
    return backward ? known->line - breaks : known->line + breaks;
}

static uint32_t hit_breakpoint(Debugger *debugger, StopLocation location)
{
    for (size_t i = 0; i < debugger->breakpoints.count; ++i) {
        Breakpoint *breakpoint = &debugger->breakpoints.data[i];
        if (breakpoint->line != location.line || strcmp(breakpoint->path, location.source->path) != 0) {
            continue;
        }
        if (!breakpoint->verified) {
            breakpoint->verified = true;
            WireOutput out = {0};
            begin_event(debugger, &out, "breakpoint");
            wire_raw(&out, ",\"body\":{\"reason\":\"changed\",\"breakpoint\":{\"verified\":true,\"id\":");
            wire_int(&out, breakpoint->id);
            wire_raw(&out, ",\"line\":");
            wire_int(&out, (int64_t)(breakpoint->line - debugger->lines_zero_based));
            wire_raw(&out, "}}}");
            if (!wire_send(stdout, &out)) {
                debugger->connection_open = false;
                return 0;
            }
        }
        if (!breakpoint->condition.expression) {
            return breakpoint->id;
        }
        Value result;
        const char *error = debug_expression_eval(&breakpoint->condition, debugger->vm, location.frame, &result);
        if (!error && result.kind == VALUE_BOOL && result.as.boolean) {
            return breakpoint->id;
        }
        if (error || result.kind != VALUE_BOOL) {
            if (!error) value_release(result);
            char message[640];
            snprintf(message, sizeof message, "Breakpoint %u: %s\n", breakpoint->id,
                     error ? error : "condition must return bool");
            if (!message_output(debugger, "console", text_from_cstr(message))) {
                debugger->connection_open = false;
                return 0;
            }
        }
    }
    return 0;
}

static bool stop(Debugger *debugger, const char *reason, StopLocation location, uint32_t breakpoint)
{
    debugger->paused = location;
    debugger->paused_now = true;
    debugger->mode = RUN_CONTINUE;
    WireOutput out = {0};
    begin_event(debugger, &out, "stopped");
    wire_raw(&out, ",\"body\":{\"reason\":");
    wire_cstr(&out, reason);
    wire_raw(&out, ",\"allThreadsStopped\":true,\"threadId\":");
    wire_int(&out, (int64_t)location.thread);
    if (breakpoint) {
        wire_raw(&out, ",\"hitBreakpointIds\":[");
        wire_int(&out, breakpoint);
        wire_raw(&out, "]");
    }
    wire_raw(&out, "}}");
    if (!wire_send(stdout, &out)) {
        debugger->connection_open = false;
        return false;
    }
    while (debugger->paused_now && debugger->connection_open) {
        if (!read_request(debugger)) {
            break;
        }
    }
    return debugger->connection_open && !debugger->terminating;
}

static bool checkpoint(void *context, Vm *vm, bool idle)
{
    Debugger *debugger = context;
    debugger->vm = vm;
    if ((idle || (++debugger->polls & 255u) == 1) && wire_waiting(stdin)) {
        if (!read_request(debugger)) {
            return false;
        }
    }
    if (!debugger->connection_open || debugger->terminating) {
        return false;
    }
    DebugFrame frame;
    if (!vm_debug_current(vm, idle, &frame) || (!frame.executable && debugger->mode != RUN_PAUSE)) {
        return true;
    }
    const Source *source = &frame.function->module->source;
    const StopLocation *previous = debugger->previous.frame == frame.id ? &debugger->previous : NULL;
    size_t line = line_from(source, frame.span.start, previous);
    StopLocation location = {source, line, frame.thread, frame.id, frame.depth, frame.instruction, frame.span.start};
    bool changed = !same_stop_line(location, debugger->previous) || location.ip < debugger->previous.ip;
    bool call_return = frame.instruction && debugger->previous.thread == frame.thread &&
        debugger->previous.depth > frame.depth &&
        line_from(source, frame.function->spans.data[frame.instruction - 1].start, &location) == line;
    debugger->previous = location;
    if (debugger->mode == RUN_PAUSE) {
        return stop(debugger, "pause", location, 0);
    }
    if (!changed) {
        return true;
    }
    uint32_t breakpoint = call_return ? 0 : hit_breakpoint(debugger, location);
    if (breakpoint) {
        return stop(debugger, "breakpoint", location, breakpoint);
    }
    if (debugger->mode == RUN_ENTRY && frame.function->module == debugger->program.entry) {
        return stop(debugger, "entry", location, 0);
    }
    if (!same_stop_line(location, debugger->paused)) {
        bool same_thread = location.thread == debugger->paused.thread;
        bool step = debugger->mode == RUN_STEP_IN ||
                    (debugger->mode == RUN_STEP_OVER && same_thread && location.depth <= debugger->paused.depth) ||
                    (debugger->mode == RUN_STEP_OUT && same_thread && location.depth < debugger->paused.depth);
        if (step) {
            return stop(debugger, "step", location, 0);
        }
    }
    return debugger->connection_open;
}

static bool script_output(void *context, Text text)
{
    Debugger *debugger = context;
    if (!debugger->connection_open || debugger->terminating) {
        return true;
    }
    const size_t chunk = 32768;
    while (text.length) {
        size_t length = text.length < chunk ? text.length : chunk;
        while (length < text.length && ((unsigned char)text.data[length] & 0xc0) == 0x80) {
            ++length;
        }
        if (!message_output(debugger, "stdout", (Text){text.data, length})) {
            debugger->connection_open = false;
            return false;
        }
        text.data += length;
        text.length -= length;
    }
    return true;
}

static void script_failure(void *context, Vm *vm, const Diagnostic *diag)
{
    Debugger *debugger = context;
    DebugFrame frame;
    if (!diag->code || !debugger->connection_open || debugger->terminating || debugger->exception_reported ||
        !debugger->break_on_unhandled || !vm_debug_current(vm, true, &frame)) {
        return;
    }
    debugger->vm = vm;
    debugger->exception = diag;
    debugger->exception_reported = true;
    const Source *source = diag->source ? diag->source : &frame.function->module->source;
    size_t offset = diag->source ? diag->span.start : frame.span.start;
    size_t line = source_position(source, offset).line;
    StopLocation location = {source, line, frame.thread, frame.id, frame.depth, frame.instruction, offset};
    stop(debugger, "exception", location, 0);
    debugger->exception = NULL;
}

// The VM releases scene sources before the adapter drains stderr. Mark
// the primary line while the original UTF-16 position is still available.
static void script_report(void *context, FILE *stream, const Diagnostic *diag)
{
    Debugger *debugger = context;
    debugger->error_offset = ftell(stream);
    debugger->error_path = owned_text(text_from_cstr(diag->source->path));
    debugger->error_position = source_position(diag->source, diag->span.start);
}

static bool debug_run(Debugger *debugger)
{
    FILE *errors = tmpfile();
    if (!errors) {
        message_output(debugger, "stderr", text_from_cstr("cannot create a debug diagnostic stream\n"));
        return false;
    }
    VmDebugger hooks = {.context = debugger, .checkpoint = checkpoint, .output = script_output,
                        .failure = script_failure, .report = script_report};
    debugger->options.debugger = &hooks;
    const char *failure = debugger->crash_path ? crash_report_begin(debugger->crash_path) : NULL;
    debugger->options.crash_report = debugger->crash_path && !failure;
    int status = EXIT_FAILURE;
    if (failure) {
        fprintf(errors, "cannot open crash report: %s\n", failure);
    } else {
        status = vm_run_source(&debugger->program, errors, errors, &debugger->options);
        if (debugger->options.crash_report && !crash_report_finish(status)) {
            fputs("could not finish crash report\n", errors);
            status = EXIT_FAILURE;
        }
    }
    debugger->options.debugger = NULL;
    debugger->vm = NULL;
    bool ok = debugger->connection_open;
    if (ok && !fseek(errors, 0, SEEK_SET)) {
        char line[2048];
        while (ok) {
            bool located = debugger->error_path && debugger->error_offset >= 0 &&
                           ftell(errors) == debugger->error_offset;
            if (!fgets(line, sizeof line, errors)) break;
            if (located) {
                Source source = {.path = debugger->error_path};
                WireOutput event = {0};
                begin_event(debugger, &event, "output");
                wire_raw(&event, ",\"body\":{\"category\":\"stderr\",\"output\":");
                wire_cstr(&event, line);
                write_location(debugger, &event, &source, debugger->error_position);
                wire_raw(&event, "}}");
                ok = wire_send(stdout, &event);
            } else {
                ok = message_output(debugger, "stderr", text_from_cstr(line));
            }
        }
    }
    free(debugger->error_path);
    debugger->error_path = NULL;
    fclose(errors);
    if (!ok) {
        return false;
    }
    WireOutput out = {0};
    begin_event(debugger, &out, "exited");
    wire_raw(&out, ",\"body\":{\"exitCode\":");
    wire_int(&out, status);
    wire_raw(&out, "}}");
    return wire_send(stdout, &out) && emit(debugger, "terminated");
}

int blit_cli(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        fputs("Usage: blitdbg [--stdio]\nStart the Blit Debug Adapter Protocol server.\n", stdout);
        return EXIT_SUCCESS;
    }
    if (argc != 1 && (argc != 2 || strcmp(argv[1], "--stdio") != 0)) {
        fputs("Usage: blitdbg [--stdio]\n", stderr);
        return 2;
    }
    if (!wire_binary_stdio() || setvbuf(stdin, NULL, _IONBF, 0)) {
        fputs("cannot configure debugger streams\n", stderr);
        return EXIT_FAILURE;
    }
    Debugger debugger = {.connection_open = true};
    bool ran = false;
    while (debugger.connection_open && read_request(&debugger)) {
        if (debugger.configured && !ran && !debugger.terminating) {
            ran = true;
            if (!debug_run(&debugger)) {
                break;
            }
        }
    }
    for (size_t i = 0; i < debugger.breakpoints.count; ++i) {
        breakpoint_destroy(&debugger.breakpoints.data[i]);
    }
    for (size_t i = 0; i < debugger.options.argument_count; ++i) {
        free(debugger.options.arguments[i]);
    }
    free(debugger.options.arguments);
    free(debugger.breakpoints.data);
    free(debugger.variables.data);
    free(debugger.crash_path);
    free(debugger.buffer);
    program_destroy(&debugger.program);
    return debugger.terminating || ran ? EXIT_SUCCESS : EXIT_FAILURE;
}
