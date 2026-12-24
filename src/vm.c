#include "texture_font_asset.h"
#include "ui_asset.h"
#include "vm.h"
#include "jit.h"
#include "crash_report.h"
#include "profiler.h"
#include "string_value.h"
#include "text_library.h"
#include "value_display.h"
#include "heap.h"
#include "resource.h"
#include "checked_binary.h"
#include "preload.h"
#include "asset_watch.h"
#include "closure.h"
#include "runtime_clock.h"
#include "input.h"
#include "input_trace.h"
#include "input_config.h"
#include "game_clock.h"
#include "blit_signal.h"
#include "math_library.h"
#include "game_value.h"
#include "geometry.h"
#include "grid.h"
#include "spatial.h"
#include "noise.h"
#include "easing.h"
#include "paths.h"
#include "binary.h"
#include "json.h"
#include "save.h"
#include "compression.h"
#include "archive.h"
#include "vfs.h"
#include "xpack.h"
#include "steam.h"
#include "date.h"
#include "platform.h"
#include "graphics.h"
#include "draw_geometry.h"
#include "debug_draw.h"
#include "image.h"
#include "camera.h"
#include "font_internal.h"
#include "text_layout.h"
#include "text_draw.h"
#include "palette.h"
#include "native_dialog.h"
#include "physics.h"
#include "audio.h"
#include "tilemap.h"
#include "tile_import.h"
#include "tile_collision.h"
#include "tile_navigation.h"
#include "tile_world.h"
#include "pathfinding.h"
#include "particles.h"
#include "ui_registry.h"
#include "ui_blueprint_runtime.h"
#include "ui_contract.h"
#include "blit_defs.h"
#include "ui_blueprint_author.h"
#include "ui_blueprint_project.h"
#include "ui_workspace.h"
#include "ui_theme_document.h"
#include "ui_file_dialog.h"
#include "ui_input.h"
#ifdef BLIT_ENABLE_LOCALE
#include "localization.h"
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    Value value;
    Type type;
    bool bound;
    uint64_t scope;
    Cell *cell;
} Slot;

typedef struct {
    const Module *module;
    const Symbol *callbacks[SCENE_CALLBACK_COUNT];
    Slot *globals;
    ObjectHandle *connections;
    size_t connection_count;
    size_t connection_capacity;
    uint64_t id;
    int64_t layer;
    bool active;
    bool visible;
    bool input_enabled;
    bool entered;
    bool was_active;
    bool retiring;
} Scene;

typedef struct {
    const Function *fn;
    Scene *scene;
    size_t base;
    size_t iteration_base;
    size_t scope_base;
    uint64_t id;
    uint32_t ip;
    uint32_t destination;
    Value self;
    bool requires_result;
} Frame;

typedef struct {
    int64_t next;
    int64_t stop;
    uint32_t token;
    bool active;
    uint64_t scope;
} Iteration;

typedef struct {
    uint64_t id;
    size_t iterators;
    size_t defer_base;
    uint32_t handler;
    uint32_t destination;
    bool catches;
    bool cells;
} Scope;

typedef struct {
    Scope *data;
    size_t count;
    size_t capacity;
} Scopes;

typedef struct {
    Frame *data;
    size_t count;
    size_t capacity;
} Frames;

typedef struct {
    DiagnosticFrame *data;
    size_t count;
    size_t capacity;
} Trace;

typedef struct {
    Value callable;
    size_t capture_base;
    uint32_t operand;
    uint32_t origin;
    bool block;
} Deferred;

typedef struct {
    Deferred *data;
    size_t count;
    size_t capacity;
} Defers;

typedef struct {
    Diagnostic diag;
    Value exception;
    Trace trace;
} Failure;

typedef struct {
    uint64_t self_ns;
    uint64_t children_ns;
    bool recorded;
} ProfileCall;

typedef struct {
    const Scene **data;
    size_t count;
    size_t capacity;
} SceneContexts;

typedef struct {
    NetPeerRef peer;
    FileBytes reply;
    uint32_t id;
    uint32_t destination;
    unsigned channel;
    const char *failure;
} RpcWait;

typedef struct Fiber {
    Slot *registers;
    size_t register_count;
    size_t register_capacity;
    ProfileCall *profile_calls;
    size_t profile_capacity;
    Iteration *iterations;
    size_t iteration_count;
    size_t iteration_capacity;
    Frames frames;
    Scopes scopes;
    Defers defers;
    Values captures;
    Trace trace;
    Trace origin;
    SceneContexts launch_scenes;
    Value exception;
    Value result;
    uint64_t result_frame;
    uint64_t debug_id;
    uint64_t wake;
    int64_t wait_tick;
    long double scaled_deadline;
    ObjectHandle wait_signal;
    DialogProcess *dialog;
    NativeId dialog_operation;
    uint32_t dialog_destination;
    RpcWait rpc;
    Diagnostic diag;
    bool waiting;
    bool scaled_wait;
    struct Fiber *active_next;
    struct Fiber **active_link;
} Fiber;

typedef struct {
    Fiber **data;
    size_t count;
    size_t capacity;
} Fibers;

typedef struct {
    ObjectHandle *data;
    size_t count;
    size_t capacity;
} ActiveTimers;

typedef enum { PHASE_UPDATE, PHASE_FIXED, PHASE_DRAW, PHASE_COUNT } TimedPhase;

typedef struct {
    uint64_t elapsed[PHASE_COUNT];
    unsigned measured;
    unsigned unavailable;
} PhaseTimes;

typedef struct {
    HeapMetrics heap, heap_start;
    PhysicsMetrics physics, physics_start;
    RenderMetrics render, render_start;
    PhaseTimes current, last;
    uint64_t epoch;
    uint64_t last_present_ns, frame_ns, frames;
    uint64_t tilemap_draws, tilemap_backgrounds, tilemap_items, tilemap_cpu_ns, tilemap_timed;
    bool enabled;
    bool has_present;
} RuntimeStats;

typedef struct {
    uint64_t started;
    uint64_t epoch;
    bool valid;
} CpuMark;

typedef struct {
    char action[65];
    char context[65];
    char steam_action[65];
    int64_t player;
    int64_t controller;
} SteamInputMap;

typedef enum {
    MODULE_WAITING, MODULE_INITIALIZING, MODULE_READY, MODULE_FAILED,
    MODULE_ENTERING, MODULE_EXITING, MODULE_EXITED,
} ModuleState;

typedef struct {
    const Module **data;
    size_t count, capacity;
} InitializedModules;

struct Vm {
    const Program *program;
    Program scene_program;
    XPacks xpacks;
    SteamRuntime steam;
    SteamInputMap *steam_actions;
    size_t steam_action_count, steam_action_capacity;
    bool steam_input_active;
    const VmOptions *options;
    Slot *globals;
    size_t globals_capacity;
    uint8_t *module_states;
    size_t module_capacity;
    InitializedModules initialized_modules;
    Scene **scenes;
    size_t scene_count;
    size_t scene_capacity;
    bool scene_dispatch;
    bool scene_sort;
    bool scene_shutdown;
    bool dispatching_tasks;
    bool network_started;
    bool internet_started;
    bool monitor_video_started;
    VideoEvents video_events;
    WebRuntime *web;
    PreloadService *preloads;
    AssetWatches watches;
#ifdef BLIT_ENABLE_LOCALE
    Localization localization;
    ObjectHandle *localized_nodes;
    size_t localized_count;
    size_t localized_capacity;
#endif
    uint64_t last_frame;
    uint64_t last_scope;
    uint64_t last_debug_thread;
    Fiber *profile_fiber;
    size_t profile_depth;
    uint64_t profile_started;
    bool profile_timed;
    RuntimeStats stats;
    Jit jit;
    const NativeModule *aot;
    bool jit_enabled;
    Heap heap;
    Vfs vfs;
    HostProcesses host_processes;
    SDL_Process *instance;
    Graphics *graphics;
    Input *input;
    InputTrace input_trace;
    AssetCache asset_cache;
    ImageCache images;
    FontStore fonts;
    ObjectHandle active_camera;
    RandomState random;
    Fiber *fiber;
    Fiber *foreground;
    Fiber *active_fibers;
    Fibers pending;
    ActiveTimers timers;
    unsigned startup_depth;
    unsigned cleanup_depth;
    unsigned lifecycle_depth;
    unsigned lifecycle_debug_depth;
    Fiber lifecycle_fiber;
    Scene *retiring_scene;
    unsigned collection_callback_depth;
    unsigned rpc_callback_depth;
    unsigned rpc_waiting;
    uint32_t last_rpc_id;
    unsigned dispatch_depth;
    bool virtual_time;
    bool exit_requested;
    bool debugger_stopped;
    bool automatic_frames;
#ifdef __EMSCRIPTEN__
    bool browser_frames;
#endif
    int exit_code;
    uint64_t clock;
    uint64_t last_present;
    GameClock game_clock;
    PhysicsSimulation physics;
    AnimationSystem animations;
    TweenSystem tweens;
    ParticleSystem particles;
    UiInteraction ui;
    UiPickerMode color_picker_mode;
    Fiber ui_drag_fiber;
    bool ui_drag_callback;
    bool ui_row_building;
    ObjectHandle ui_binding_row;
    HeapMutationGuard *ui_binding_guard;
    SoundCache sounds;
    Audio *audio;
    Frame test_origin;
    Value test_callback;
    bool test_running;
    bool dispatching_physics;
    bool dispatching_audio;
    bool dispatching_animation;
    bool dispatching_tweens;
    FILE *output;
    FILE *errors;
};

enum { MAX_CALL_DEPTH = 1024 };

#define FRAME_NANOSECONDS UINT64_C(16666667)

static const SignalInfo timer_finished = {.name = {"finished", 8}};
static const ParameterInfo tween_completion_reason = {.name = {"reason", 6}, .type = TYPE_TWEEN_STATE};
static const ParameterInfo audio_completion_reason = {.name = {"reason", 6}, .type = TYPE_AUDIO_FINISH_REASON};
static const SignalInfo audio_finished = {.name = {"finished", 8}, .parameters = &audio_completion_reason, .count = 1};
static const SignalInfo tween_finished_info = {.name = {"finished", 8}, .parameters = &tween_completion_reason, .count = 1};
static const ParameterInfo animation_event_parameters[] = {
    {.name = {"tag", 3}, .type = TYPE_STRING}, {.name = {"frame", 5}, .type = TYPE_INT},
};
static const SignalInfo animation_event_info = {.name = {"event", 5}, .parameters = animation_event_parameters, .count = 2};
static const SignalInfo animation_finished_info = {.name = {"finished", 8}};

static void run_deferred(Vm *vm, Frame frame, Deferred deferred);
static bool execute_guarded(Vm *vm, size_t minimum_frames, size_t catch_floor, bool block);
static bool spawn_function(Vm *vm, Frame caller, Value value, const Function *fn,
                           CallSite site, uint32_t destination, const Value *captured);
static bool invoke_signal(Vm *vm, Frame caller, BoundSignalMethod method, CallSite site,
                          uint32_t destination, const Value *captured);
static Cell *frame_capture(const Frame *frame, uint32_t index);
static bool own_image(Vm *vm, const Frame *frame, Image *image, Value *result);
static bool valid_utf8(Text text);
static bool ui_node_member_value(Vm *vm, const Frame *frame, Value node, Value member, Value *result);
static bool execute_fixed_native(Vm *vm, const Frame *frame, NativeId id, const Slot *args,
                                 Value *result, bool awaited, const Value *receiver);
static bool native_text(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result);
static bool dispatch_native_signal(Vm *vm, Fiber *origin, Frame caller, ObjectHandle handle, CallSite site,
                                    const Value *arguments);
static Failure dispose_fiber(Vm *vm, Fiber *fiber);
static void discard_failure(Failure failure);
static void record_fiber_origin(Fiber *child, const Fiber *parent);
static bool invoke(Vm *vm, Frame caller, Value value, CallSite site, uint32_t destination,
                   const Value *captured, bool awaited);
static bool native_scene(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result);
static bool native_xpack(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result);
static bool native_steam(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result);
static bool scene_phase(Vm *vm, Frame caller, Lifecycle role, double seconds);
static const Frame *find_live_frame(Vm *vm, uint64_t id, const Fiber **owner);

static Scene *find_scene(const Vm *vm, uint64_t id)
{
    for (size_t i = 0; id && i < vm->scene_count; ++i) {
        if (vm->scenes[i] && vm->scenes[i]->id == id) {
            return vm->scenes[i];
        }
    }
    return NULL;
}

static bool scene_input_enabled(const Frame *frame)
{
    return !frame->scene || frame->scene->input_enabled;
}

static Slot *global_slot(Vm *vm, const Frame *frame, uint32_t index, uint64_t *owner)
{
    const Scene *scene = frame->scene;
    if (scene && index >= scene->module->global_first &&
        index - scene->module->global_first < scene->module->global_count) {
        *owner = scene->id;
        return &scene->globals[index - scene->module->global_first];
    }
    *owner = 0;
    return &vm->globals[index];
}

static Value read_live_root(void *context, RootLocation root)
{
    Vm *vm = context;
    const Slot *slot = NULL;
    if (!root.scope && !root.frame && root.slot < vm->globals_capacity) {
        slot = &vm->globals[root.slot];
    } else if (!root.scope) {
        const Scene *scene = find_scene(vm, root.frame);
        if (scene && root.slot >= scene->module->global_first &&
            root.slot - scene->module->global_first < scene->module->global_count) {
            slot = &scene->globals[root.slot - scene->module->global_first];
        }
    } else {
        const Fiber *fiber;
        const Frame *frame = find_live_frame(vm, root.frame, &fiber);
        if (frame && root.slot < frame->fn->register_count) {
            for (size_t i = fiber->scopes.count; i > frame->scope_base; --i) {
                if (fiber->scopes.data[i - 1].id == root.scope) {
                    slot = &fiber->registers[frame->base + root.slot];
                    break;
                }
            }
        }
    }
    if (!slot || !slot->bound || slot->scope != root.scope) {
        return (Value){.kind = VALUE_NIL};
    }
    return slot->cell ? slot->cell->value : slot->value;
}

static bool vm_error(Vm *vm, const Frame *frame, Span span, const char *code, const char *format, ...)
{
    char message[512];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    diagnostic_set(&vm->fiber->diag, frame ? &frame->fn->module->source : NULL, span, code, "%s", message);
    return false;
}

static Span active_span(const Frame *frame)
{
    return frame->ip ? frame->fn->spans.data[frame->ip - 1] : frame->fn->span;
}

static DiagnosticFrame describe_frame(const Frame *frame, bool async_origin)
{
    return (DiagnosticFrame){&frame->fn->module->source, active_span(frame), frame->fn->name, async_origin};
}

static bool runtime_error(Vm *vm, const Frame *frame, const char *message)
{
    return vm_error(vm, frame, active_span(frame), "BL5001", "%s", message);
}

static bool raise_string(Vm *vm, const Frame *frame, Value message)
{
    if (value_type(message) != TYPE_STRING) {
        return runtime_error(vm, frame, "throw requires a string");
    }
    value_retain(message);
    value_release(vm->fiber->exception);
    vm->fiber->exception = message;
    Text text = value_string_text(message);
    int length = text.length < 496 ? (int)text.length : 496;
    return vm_error(vm, frame, active_span(frame), "BL5001", "%.*s", length, text.data);
}

static bool check_heap(Vm *vm, const Frame *frame, Span span, HeapStatus status)
{
    if (status == HEAP_OK) {
        return true;
    }
    if (vm->fiber->diag.code) return false;
    vm_error(vm, frame, span, status == HEAP_NO_MEMORY ? "BL0001" : "BL5001", "%s",
             heap_status_message(status));
    if (status == HEAP_STALE) heap_note_stale(&vm->heap, &vm->fiber->diag);
    if (status == HEAP_BORROWED) heap_note_borrowed_release(&vm->heap, &vm->fiber->diag);
    return false;
}

static Slot *get_register(Vm *vm, const Frame *frame, uint32_t index)
{
    return &vm->fiber->registers[frame->base + index];
}

static Scope *active_scope(Vm *vm)
{
    return &vm->fiber->scopes.data[vm->fiber->scopes.count - 1];
}

static void save_trace(Vm *vm)
{
    if (vm->fiber->trace.data || !vm->fiber->frames.count) {
        return;
    }
    size_t outer = vm->fiber->origin.count;
    size_t inner = vm->fiber->frames.count;
    vm->fiber->trace.data = malloc((outer + inner) * sizeof *vm->fiber->trace.data);
    if (vm->fiber->trace.data) {
        if (outer) {
            memcpy(vm->fiber->trace.data, vm->fiber->origin.data, outer * sizeof *vm->fiber->trace.data);
        }
        for (size_t i = 0; i < inner; ++i) {
            vm->fiber->trace.data[outer + i] = describe_frame(&vm->fiber->frames.data[i], false);
        }
        vm->fiber->trace.count = outer + inner;
    }
}

static Failure take_failure(Vm *vm)
{
    Failure failure = {vm->fiber->diag, vm->fiber->exception, vm->fiber->trace};
    vm->fiber->diag = (Diagnostic){0};
    vm->fiber->exception = (Value){.kind = VALUE_VOID};
    vm->fiber->trace = (Trace){0};
    return failure;
}

static void restore_failure(Vm *vm, Failure failure)
{
    value_release(vm->fiber->exception);
    free(vm->fiber->trace.data);
    vm->fiber->diag = failure.diag;
    vm->fiber->exception = failure.exception;
    vm->fiber->trace = failure.trace;
}

static Value read_value(Vm *vm, const Frame *frame, uint32_t index)
{
    const Slot *slot = get_register(vm, frame, index);
    return slot->cell ? slot->cell->value : slot->value;
}

static void release_slot(Slot *slot)
{
    if (slot->cell) {
        cell_close(slot->cell);
        cell_release(slot->cell);
    } else {
        value_release(slot->value);
    }
}

static void write_value(Vm *vm, const Frame *frame, uint32_t index, Value value)
{
    Slot *slot = get_register(vm, frame, index);
    // Numeric values store their payload inline and have no reference count.
    if (!(value.kind >= VALUE_BYTE && value.kind <= VALUE_FLOAT)) {
        value_retain(value);
    }
    if (slot->cell || !(slot->value.kind >= VALUE_BYTE && slot->value.kind <= VALUE_FLOAT)) {
        release_slot(slot);
    }
    *slot = (Slot){.value = value};
}

static bool store_cell(Vm *vm, const Frame *frame, Span span, Cell *cell, Value value)
{
    if (!check_heap(vm, frame, span, heap_check(&vm->heap, value))) {
        return false;
    }
    Value cast;
    const char *failure = heap_coerce(&vm->heap, value, cell->type, &cast);
    if (failure) {
        return vm_error(vm, frame, span, "BL5001", "expected %s, got %s: %s",
                        types_name(&vm->heap.types, cell->type), type_name(value_type(value)), failure);
    }
    failure = cell_check_assignment(cell, cast);
    if (failure) {
        return vm_error(vm, frame, span, "BL5001", "%s", failure);
    }
    if (cell->open) {
        if (!check_heap(vm, frame, span, heap_bind(&vm->heap, cell->location, cell->value, cast, &cast))) {
            return false;
        }
    } else {
        cast = heap_borrow(cast);
    }
    value_retain(cast);
    value_release(cell->value);
    cell->value = cast;
    return true;
}

static bool initialize_slot(Vm *vm, const Frame *frame, Span span, Slot *slot, Type type, Value value,
                            const RootLocation *location)
{
    if (value.kind == VALUE_PENDING) {
        return vm_error(vm, frame, span, "BL5001", "await a function to use its suspended result");
    }
    if (type == TYPE_INFER) {
        if (!check_heap(vm, frame, span, heap_value_type(&vm->heap, value, &type))) {
            return false;
        }
        if (type == TYPE_VOID) {
            return vm_error(vm, frame, span, "BL5001", "cannot infer a value type from void");
        }
    }
    Value cast;
    const char *failure = heap_coerce(&vm->heap, value, type, &cast);
    if (failure) {
        if (!check_heap(vm, frame, span, heap_check(&vm->heap, value))) {
            return false;
        }
        Type actual = value_type(value);
        heap_value_type(&vm->heap, value, &actual);
        return vm_error(vm, frame, span, "BL5001", "expected %s, got %s: %s",
                        types_name(&vm->heap.types, type), types_name(&vm->heap.types, actual), failure);
    }
    if (location && !check_heap(vm, frame, span,
                                heap_bind(&vm->heap, *location, slot->value, cast, &cast))) {
        return false;
    }
    value_retain(cast);
    value_release(slot->value);
    const Scope *scope = vm->fiber->scopes.count ? active_scope(vm) : NULL;
    *slot = (Slot){.value = cast, .type = type, .bound = true,
                   .scope = location ? location->scope : scope ? scope->id : 0};
    if (location && location->frame != frame->id) {
        return check_heap(vm, frame, span, heap_lifecycle_complete(&vm->heap, cast));
    }
    return true;
}

static void profile_switch(Vm *vm, Fiber *fiber, size_t depth)
{
    if (vm->profile_fiber == fiber && vm->profile_depth == depth) {
        return;
    }
    uint64_t now = 0;
    bool timed = profiler_cpu(vm->options->profile, &now);
    if (timed && vm->profile_timed && now >= vm->profile_started) {
        vm->profile_fiber->profile_calls[vm->profile_depth - 1].self_ns += now - vm->profile_started;
    }
    vm->profile_fiber = fiber;
    vm->profile_depth = depth;
    vm->profile_started = now;
    vm->profile_timed = timed && fiber && depth && depth <= fiber->profile_capacity &&
                        fiber->profile_calls[depth - 1].recorded;
}

static void profile_push(Vm *vm, const Function *fn)
{
    Fiber *fiber = vm->fiber;
    size_t count = fiber->frames.count;
    Profiler *profile = vm->options->profile;
    size_t previous = fiber->profile_capacity;
    if (!reserve(&fiber->profile_calls, &fiber->profile_capacity, count, sizeof *fiber->profile_calls)) {
        profile->complete = false;
        return;
    }
    if (fiber->profile_capacity > previous) {
        memset(fiber->profile_calls + previous, 0,
               (fiber->profile_capacity - previous) * sizeof *fiber->profile_calls);
    }
    fiber->profile_calls[count - 1] = (ProfileCall){.recorded = profiler_enter(profile, fn)};
}

static void profile_pop(Vm *vm, const Frame *frame)
{
    Fiber *fiber = vm->fiber;
    size_t depth = fiber->frames.count;
    if (vm->profile_fiber == fiber && vm->profile_depth == depth) {
        profile_switch(vm, NULL, 0);
    }
    if (depth <= fiber->profile_capacity) {
        ProfileCall call = fiber->profile_calls[depth - 1];
        if (call.recorded) {
            profiler_leave(vm->options->profile, frame->fn->index, call.self_ns, call.children_ns);
            if (depth > 1 && fiber->profile_calls[depth - 2].recorded) {
                fiber->profile_calls[depth - 2].children_ns += call.self_ns + call.children_ns;
            }
        }
    }
}

static bool push_frame(Vm *vm, const Function *fn, uint32_t destination, const Frame *caller)
{
    Span span = caller ? active_span(caller) : fn->span;
    if (vm->fiber->frames.count >= MAX_CALL_DEPTH) {
        return vm_error(vm, caller, span, "BL5001", "call depth exceeds %d frames", MAX_CALL_DEPTH);
    }
    if (vm->last_frame == UINT64_MAX) {
        return vm_error(vm, caller, span, "BL5001", "frame identity limit exceeded");
    }
    if (fn->register_count > SIZE_MAX - vm->fiber->register_count ||
        fn->iterations.count > SIZE_MAX - vm->fiber->iteration_count) {
        return vm_error(vm, caller, span, "BL0001", "frame storage size overflow");
    }
    size_t required = vm->fiber->register_count + fn->register_count;
    size_t iterations = vm->fiber->iteration_count + fn->iterations.count;
    Frame frame = {.fn = fn, .scene = caller ? caller->scene : NULL,
                   .base = vm->fiber->register_count, .iteration_base = vm->fiber->iteration_count,
                   .scope_base = vm->fiber->scopes.count, .id = ++vm->last_frame,
                   .destination = destination};
    if (vm->last_scope == UINT64_MAX || vm->fiber->scopes.count == SIZE_MAX) {
        return vm_error(vm, caller, span, "BL5001", "scope identity limit exceeded");
    }
    if (!reserve(&vm->fiber->registers, &vm->fiber->register_capacity, required, sizeof *vm->fiber->registers) ||
        !reserve(&vm->fiber->iterations, &vm->fiber->iteration_capacity, iterations, sizeof *vm->fiber->iterations) ||
        !reserve(&vm->fiber->scopes.data, &vm->fiber->scopes.capacity, vm->fiber->scopes.count + 1, sizeof *vm->fiber->scopes.data) ||
        !VECTOR_PUSH(&vm->fiber->frames, frame)) {
        return vm_error(vm, caller, span, "BL0001", "out of memory");
    }
    if (vm->fiber->frames.count == 1) {
        Fiber *fiber = vm->fiber;
        fiber->active_next = vm->active_fibers;
        fiber->active_link = &vm->active_fibers;
        if (fiber->active_next) {
            fiber->active_next->active_link = &fiber->active_next;
        }
        vm->active_fibers = fiber;
    }
    if (fn->register_count) {
        memset(vm->fiber->registers + vm->fiber->register_count, 0, (size_t)fn->register_count * sizeof(Slot));
    }
    if (fn->iterations.count) {
        memset(vm->fiber->iterations + vm->fiber->iteration_count, 0, fn->iterations.count * sizeof *vm->fiber->iterations);
    }
    vm->fiber->register_count = required;
    vm->fiber->iteration_count = iterations;
    vm->fiber->scopes.data[vm->fiber->scopes.count++] = (Scope){.id = ++vm->last_scope, .defer_base = vm->fiber->defers.count};
    if (vm->options->debugger && !vm->fiber->debug_id) {
        vm->fiber->debug_id = ++vm->last_debug_thread;
    }
    if (vm->options->profile) {
        profile_push(vm, fn);
    }
    return true;
}

static bool push_scope(Vm *vm, const Frame *frame)
{
    if (vm->last_scope == UINT64_MAX) {
        return runtime_error(vm, frame, "scope identity limit exceeded");
    }
    Scope scope = {.id = ++vm->last_scope, .defer_base = vm->fiber->defers.count};
    return VECTOR_PUSH(&vm->fiber->scopes, scope) ||
        vm_error(vm, frame, active_span(frame), "BL0001", "out of memory");
}

static bool pop_scope(Vm *vm, Frame frame, bool unwinding)
{
    Scope scope = *active_scope(vm);
    if (scope.iterators) {
        for (size_t i = frame.iteration_base; i < vm->fiber->iteration_count; ++i) {
            Iteration *iterator = &vm->fiber->iterations[i];
            if (iterator->scope == scope.id) {
                if (iterator->token) {
                    heap_iterator_close(&vm->heap, iterator->token);
                }
                *iterator = (Iteration){0};
            }
        }
        active_scope(vm)->iterators = 0;
    }
    if (vm->fiber->defers.count > scope.defer_base) {
        Failure first = take_failure(vm);
        while (vm->fiber->defers.count > scope.defer_base) {
            run_deferred(vm, frame, vm->fiber->defers.data[--vm->fiber->defers.count]);
            if (vm->fiber->diag.code) {
                if (!first.diag.code) {
                    first = take_failure(vm);
                } else {
                    restore_failure(vm, (Failure){0});
                }
            }
        }
        restore_failure(vm, first);
    }
    if (!unwinding && vm->fiber->diag.code && scope.catches) {
        return false;
    }
    if (scope.cells) {
        for (uint32_t i = 0; i < frame.fn->register_count; ++i) {
            Cell *cell = get_register(vm, &frame, i)->cell;
            if (cell && cell->location.scope == scope.id) {
                cell_close(cell);
            }
        }
    }
    if (unwinding || vm->fiber->diag.code) {
        if (vm->heap.debug) {
            vm->heap.current_site = (AllocationSite){&frame.fn->module->source, active_span(&frame)};
        }
        heap_unwind_scope(&vm->heap, scope.id);
    }
    --vm->fiber->scopes.count;
    return !vm->fiber->diag.code;
}

static void pop_frame(Vm *vm, bool unwinding)
{
    Frame frame = vm->fiber->frames.data[vm->fiber->frames.count - 1];
    while (vm->fiber->scopes.count > frame.scope_base) {
        pop_scope(vm, frame, unwinding);
    }
    vm->fiber->iteration_count = frame.iteration_base;
    if (unwinding) {
        heap_unwind(&vm->heap, frame.id);
    }
    for (size_t i = frame.base; i < vm->fiber->register_count; ++i) {
        release_slot(&vm->fiber->registers[i]);
    }
    value_release(frame.self);
    vm->fiber->register_count = frame.base;
    if (vm->options->profile) {
        profile_pop(vm, &frame);
    }
    if (!--vm->fiber->frames.count) {
        Fiber *fiber = vm->fiber;
        *fiber->active_link = fiber->active_next;
        if (fiber->active_next) {
            fiber->active_next->active_link = fiber->active_link;
        }
        fiber->active_next = NULL;
        fiber->active_link = NULL;
    }
}

typedef enum { ARGUMENT_SHARE, ARGUMENT_BORROW, ARGUMENT_INSPECT, ARGUMENT_RELEASE } ArgumentAccess;

static bool bind_arguments(Vm *vm, const Frame *caller, CallSite site, const ParameterInfo *params,
                           uint32_t minimum, uint32_t maximum, Slot *destination, ArgumentAccess access,
                           const Value *captured)
{
    if (site.count < minimum || site.count > maximum) {
        return runtime_error(vm, caller, "wrong number of arguments");
    }
    uint32_t positional = 0;
    for (uint32_t i = 0; i < site.count; ++i) {
        CallArgument arg = site.arguments[i];
        uint32_t index;
        if (arg.name.length) {
            for (index = 0; index < maximum; ++index) {
                if (text_equal(params[index].name, arg.name)) {
                    break;
                }
            }
            if (index == maximum) {
                return vm_error(vm, caller, arg.span, "BL5001", "unknown argument '%.*s'",
                                (int)arg.name.length, arg.name.data);
            }
        } else {
            index = positional++;
        }
        if (destination[index].bound) {
            return vm_error(vm, caller, arg.span, "BL5001", "argument '%.*s' already supplied",
                            (int)params[index].name.length, params[index].name.data);
        }
        Value argument = captured ? captured[i] : read_value(vm, caller, arg.reg);
        if ((access == ARGUMENT_INSPECT || access == ARGUMENT_RELEASE) && value_is_managed(argument)) {
            Value ref = access == ARGUMENT_INSPECT ? heap_borrow(argument) : argument;
            destination[index] = (Slot){.value = ref, .type = TYPE_ANY, .bound = true};
            continue;
        }
        if (access == ARGUMENT_BORROW && value_is_managed(argument) && argument.as.object.claim) {
            heap_note_temporary_borrow(&vm->heap, argument, caller->id,
                                       (AllocationSite){&caller->fn->module->source, arg.span});
        }
        if (!initialize_slot(vm, caller, arg.span, &destination[index], params[index].type,
                             access == ARGUMENT_BORROW ? heap_borrow(argument) : argument, NULL)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < minimum; ++i) {
        if (!destination[i].bound) {
            return vm_error(vm, caller, active_span(caller), "BL5001", "missing argument '%.*s'",
                            (int)params[i].name.length, params[i].name.data);
        }
    }
    return true;
}

static bool native_print(Vm *vm, const Frame *caller, CallSite site, const Value *captured)
{
    for (uint32_t i = 0; i < site.count; ++i) {
        CallArgument arg = site.arguments[i];
        if (arg.name.length) {
            return vm_error(vm, caller, arg.span, "BL5001", "print accepts positional arguments only");
        }
        Value value = captured ? captured[i] : read_value(vm, caller, arg.reg);
        if (value.kind == VALUE_VOID) {
            return vm_error(vm, caller, arg.span, "BL5001", "cannot print void");
        }
        if (value.kind == VALUE_PENDING) {
            return vm_error(vm, caller, arg.span, "BL5001", "await a function to use its suspended result");
        }
        if (!check_heap(vm, caller, arg.span, heap_check(&vm->heap, value))) {
            return false;
        }
    }
    const VmDebugger *debugger = vm->options->debugger;
    if (debugger && debugger->output) {
        StringBuilder output = {0};
        bool ok = true;
        for (uint32_t i = 0; ok && i < site.count; ++i) {
            Value value = captured ? captured[i] : read_value(vm, caller, site.arguments[i].reg);
            ok = (!i || string_builder_append(&output, text_from_cstr(" "))) &&
                 value_display_append(&vm->heap, &output, value);
        }
        if (ok && string_builder_append(&output, text_from_cstr("\n"))) {
            ok = debugger->output(debugger->context, string_text(output.string));
        } else {
            ok = false;
        }
        string_builder_destroy(&output);
        return ok || runtime_error(vm, caller, "failed to write debugger output");
    }
    for (uint32_t i = 0; i < site.count; ++i) {
        Value value = captured ? captured[i] : read_value(vm, caller, site.arguments[i].reg);
        if ((i && fputc(' ', vm->output) == EOF) ||
            !value_display_write(&vm->heap, vm->output, value)) {
            return runtime_error(vm, caller, "failed to write script output");
        }
    }
    return fputc('\n', vm->output) != EOF ||
        runtime_error(vm, caller, "failed to write script output");
}

static bool array_index(Value value, size_t *result)
{
    int64_t integer;
    if (!value_as_integer(value, &integer) || integer < 0 || (uint64_t)integer > SIZE_MAX) {
        return false;
    }
    *result = (size_t)integer;
    return true;
}

static Value bind_object_method(Value receiver, NativeId method)
{
    return (Value){VALUE_OBJECT_METHOD, {.object_method = {
        .handle = receiver.as.object.handle, .native = method, .receiver = receiver.kind}}};
}

static Value bind_enum_method(EnumValue enumeration, NativeId method)
{
    return (Value){VALUE_ENUM_METHOD, {.enum_method = {enumeration, method}}};
}

static bool bind_record_method(Vm *vm, const Frame *frame, Value value, const RecordMethod *method, Value *result)
{
    const Function *fn = vm->program->functions.data[method->function];
    if (!method->exported && fn->module != frame->fn->module) {
        Text name = method->name;
        return vm_error(vm, frame, active_span(frame), "BL5001", "receiver method '%.*s' is private",
                        (int)name.length, name.data);
    }
    uint64_t scene = frame->scene && frame->scene->module == fn->module ? frame->scene->id : 0;
    *result = (Value){VALUE_RECORD_METHOD, {.record_method = {value.as.object.handle, fn->index, scene}}};
    return true;
}

static bool index_value(Vm *vm, const Frame *frame, Value value, Value index, const Value *fallback, Value *result)
{
    Span span = active_span(frame);
    if (value.kind == VALUE_ARRAY) {
        size_t position;
        if (!array_index(index, &position)) {
            return runtime_error(vm, frame, "array index must be a nonnegative exact integer");
        }
        HeapStatus status = heap_array_get(&vm->heap, value, position, result);
        if (fallback && status == HEAP_BOUNDS) {
            *result = *fallback;
        } else if (!check_heap(vm, frame, span, status)) {
            return false;
        }
        value_retain(*result);
        return true;
    }
    if (value.kind == VALUE_DICT) {
        HeapStatus status = heap_dict_get_or(&vm->heap, value, index, fallback, result);
        if (status == HEAP_UNKNOWN_FIELD && value_type(index) == TYPE_STRING) {
            Text name = value_string_text(index);
            Type nominal;
            if (!check_heap(vm, frame, span, heap_record_type(&vm->heap, value, &nominal))) return false;
            const RecordShape *shape = types_shape(&vm->heap.types, nominal);
            const RecordMethod *method = shape ? record_method(shape, name) : NULL;
            if (method) return bind_record_method(vm, frame, value, method, result);
            return vm_error(vm, frame, span, "BL5001", "unknown named dictionary field '%.*s'",
                            (int)(name.length > 160 ? 160 : name.length), name.data);
        }
        if (!check_heap(vm, frame, span, status)) {
            return false;
        }
        value_retain(*result);
        return true;
    }
    if (value.kind == VALUE_TILE_ROOM) {
        size_t number;
        Value map, data;
        if (!check_heap(vm, frame, span, heap_get_tile_room(&vm->heap, value, &number, &map, &data))) {
            return false;
        }
        if (value_type(index) == TYPE_STRING) {
            const Value members[] = {
                [TILE_ROOM_MAP] = map, [TILE_ROOM_DATA] = data, [TILE_ROOM_INDEX] = value_integer((int64_t)number),
            };
            Text name = value_string_text(index);
            for (size_t i = 0; i < sizeof members / sizeof *members; ++i) {
                if (text_equal(name, native_member_at(TYPE_TILE_ROOM, i).name)) {
                    *result = members[i];
                    return true;
                }
            }
        }
        return runtime_error(vm, frame, "unknown tile room property");
    }
    if (value.kind == VALUE_SIGNAL) {
        if (!heap_signal(&vm->heap, value.as.object.handle)) {
            return runtime_error(vm, frame, "signal was destroyed");
        }
        if (value_type(index) != TYPE_STRING) {
            return runtime_error(vm, frame, "signal methods require a string name");
        }
        SignalMethod method;
        if (!native_signal_method(value_string_text(index), &method)) {
            return runtime_error(vm, frame, "unknown signal method");
        }
        *result = (Value){VALUE_SIGNAL_METHOD, {.signal_method = {value.as.object.handle, method}}};
        return true;
    }
    if (value.kind == VALUE_RANDOM_GENERATOR) {
        if (!heap_generator(&vm->heap, value.as.object.handle)) {
            return runtime_error(vm, frame, "random generator was destroyed");
        }
        if (value_type(index) != TYPE_STRING) {
            return runtime_error(vm, frame, "random generator methods require a string name");
        }
        Text name = value_string_text(index);
        for (uint32_t id = NATIVE_RANDOM_SEED; id <= NATIVE_RANDOM_SHUFFLE; ++id) {
            if (text_equal(name, natives[id].name)) {
                *result = bind_object_method(value, (NativeId)id);
                return true;
            }
        }
        return runtime_error(vm, frame, "unknown random generator method");
    }
    if (value.kind == VALUE_CHECKED_BINARY) {
        if (!check_heap(vm, frame, span, heap_check(&vm->heap, value))) {
            return false;
        }
        NativeId method = value_type(index) == TYPE_STRING ? native_method(TYPE_CHECKED_BINARY, value_string_text(index)) :
                          NATIVE_COUNT;
        if (method == NATIVE_COUNT) {
            return runtime_error(vm, frame, "unknown checked binary method");
        }
        *result = bind_object_method(value, method);
        return true;
    }
    if (game_value_type(value_type(value))) {
        if (value_type(index) != TYPE_STRING) {
            return runtime_error(vm, frame, "game value members require a string name");
        }
        const char *failure = game_member(value, value_string_text(index), result);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (value.kind == VALUE_DATE) {
        int64_t component;
        if (value_type(index) != TYPE_STRING || !date_component(value.as.date, value_string_text(index), &component)) {
            return runtime_error(vm, frame, "unknown date component");
        }
        *result = value_integer(component);
        return true;
    }
    if (value.kind == VALUE_TIMER) {
        TimerState *timer = heap_timer(&vm->heap, value.as.object.handle);
        if (!timer) {
            return runtime_error(vm, frame, "timer was destroyed");
        }
        TimerMember member;
        if (value_type(index) != TYPE_STRING || !native_timer_member(value_string_text(index), &member)) {
            return runtime_error(vm, frame, "unknown timer property");
        }
        switch (member) {
        case TIMER_FINISHED: *result = (Value){VALUE_SIGNAL, {.object = {.handle = timer->finished}}}; break;
        case TIMER_DURATION: *result = (Value){VALUE_FLOAT, {.decimal = (double)timer->period / 1.0e9}}; break;
        case TIMER_RUNNING: *result = value_bool(timer->running); break;
        case TIMER_REPEAT: *result = value_bool(timer->repeating); break;
        case TIMER_UNSCALED: *result = value_bool(!timer->scaled); break;
        }
        return true;
    }
    if (value.kind == VALUE_UI_NODE) {
        Text key = value_type(index) == TYPE_STRING ? value_string_text(index) : (Text){0};
        bool named = text_equal(key, text_from_cstr("nodes"));
        if (named || text_equal(key, text_from_cstr("refs"))) {
            if (!check_heap(vm, frame, span, heap_check(&vm->heap, value))) return false;
            *result = (Value){.kind = named ? VALUE_UI_NODES : VALUE_UI_REFS, .as.object.handle = value.as.object.handle};
            return true;
        }
        return ui_node_member_value(vm, frame, value, index, result);
    }
    if (value.kind == VALUE_UI_REFS || value.kind == VALUE_UI_NODES) {
        if (!check_heap(vm, frame, span, heap_check(&vm->heap, value))) return false;
        bool named = value.kind == VALUE_UI_NODES;
        if (value_type(index) != TYPE_STRING)
            return runtime_error(vm, frame, named ? "UI node names must be strings" : "UI reference names must be strings");
        UiNode *node = heap_ui_node(&vm->heap, value.as.object.handle);
        ObjectHandle handle;
        Text name = value_string_text(index);
        bool ambiguous = false;
        bool found = named ? ui_blueprint_node_named(node, name, &handle, &ambiguous) :
                             ui_blueprint_node_ref(node, name, &handle);
        if (!found && named)
            return vm_error(vm, frame, span, "BL5001", ambiguous ? "ambiguous UI blueprint node '%.*s'" :
                            "unknown UI blueprint node '%.*s'", (int)name.length, name.data);
        if (!found)
            return vm_error(vm, frame, span, "BL5001", "unknown UI reference '%.*s'", (int)name.length, name.data);
        *result = (Value){.kind = VALUE_UI_NODE, .as.object.handle = handle};
        return check_heap(vm, frame, span, heap_check(&vm->heap, *result));
    }
    if (value_type(value) != TYPE_STRING) {
        return runtime_error(vm, frame, "indexing requires a collection or string");
    }
    bool allocation_failed;
    const char *failure = string_index(value, index, fallback, result, &allocation_failed);
    return !failure || vm_error(vm, frame, span, allocation_failed ? "BL0001" : "BL5001", "%s", failure);
}

static bool method_value(Vm *vm, const Frame *frame, Value value, Value index, Value *result)
{
    Type type = value_type(value);
    if (game_value_type(type) && value_type(index) == TYPE_STRING) {
        NativeId method = native_method(type, value_string_text(index));
        if (method != NATIVE_COUNT) {
            if (type == TYPE_VEC2) {
                unsigned offset = (unsigned)(method - NATIVE_VEC2_LENGTH_SQUARED);
                VectorMethod vector = (VectorMethod)(VECTOR_LENGTH_SQUARED + offset);
                *result = (Value){VALUE_VECTOR_METHOD, {.vector_method = {value.as.vec2, vector}}};
            } else if (type == TYPE_RECT) {
                unsigned offset = (unsigned)(method - NATIVE_RECT_CENTER);
                ValueKind kind = (ValueKind)(VALUE_RECT_CENTER_METHOD + offset);
                *result = (Value){kind, {.rect = value.as.rect}};
            } else {
                *result = (Value){VALUE_COLOR_METHOD, {.color_method = {value.as.color, method}}};
            }
            return true;
        }
    }
    if (value.kind == VALUE_ENUM && value_type(index) == TYPE_STRING &&
        native_method(type, value_string_text(index)) == NATIVE_ENUM_NAME) {
        *result = bind_enum_method(value.as.enumeration, NATIVE_ENUM_NAME);
        return true;
    }
    if (type == TYPE_ARRAY && value_type(index) == TYPE_STRING) {
        NativeId method = native_method(type, value_string_text(index));
        if (method != NATIVE_COUNT) {
            if (!check_heap(vm, frame, active_span(frame), heap_check(&vm->heap, value))) {
                return false;
            }
            *result = bind_object_method(value, method);
            result->as.object_method.claim = value.as.object.claim;
            return true;
        }
    }
    if (type == TYPE_STRING && value_type(index) == TYPE_STRING) {
        NativeId method = native_method(type, value_string_text(index));
        if (method != NATIVE_COUNT) {
            BoundStringMethod bound = {value_string_text(value),
                value.kind == VALUE_DYNAMIC_STRING ? value.as.dynamic_string : NULL, method};
            *result = (Value){VALUE_STRING_METHOD, {.string_method = bound}};
            value_retain(*result);
            return true;
        }
    }
    if (type == TYPE_DICT && value_type(index) == TYPE_STRING) {
        Span span = active_span(frame);
        Text name = value_string_text(index);
        Type nominal;
        if (!check_heap(vm, frame, span, heap_record_type(&vm->heap, value, &nominal))) return false;
        const RecordShape *shape = types_shape(&vm->heap.types, nominal);
        const RecordMethod *receiver_method = shape ? record_method(shape, name) : NULL;
        if (receiver_method) return bind_record_method(vm, frame, value, receiver_method, result);
        NativeId method = native_method(type, name);
        if (method != NATIVE_COUNT) {
            Value fallback = bind_object_method(value, method);
            fallback.as.object_method.claim = value.as.object.claim;
            HeapStatus status = heap_dict_get_or(&vm->heap, value, index, &fallback, result);
            if (status == HEAP_KEY_TYPE) {
                // A dictionary with non-string keys cannot shadow this name.
                *result = fallback;
            } else if (!check_heap(vm, frame, active_span(frame), status)) {
                return false;
            }
            value_retain(*result);
            return true;
        }
        if (shape) {
            HeapStatus status = heap_dict_get(&vm->heap, value, index, result);
            if (status == HEAP_UNKNOWN_FIELD) {
                return vm_error(vm, frame, span, "BL5001", "%s has no method or field '%.*s'",
                                types_name(&vm->heap.types, nominal), (int)name.length, name.data);
            }
            if (!check_heap(vm, frame, span, status)) return false;
            value_retain(*result);
            return true;
        }
    }
    return index_value(vm, frame, value, index, NULL, result);
}

static bool set_index(Vm *vm, const Frame *frame, Value collection, Value index, Value value)
{
    Span span = active_span(frame);
    if (collection.kind == VALUE_DICT) {
        return check_heap(vm, frame, span, heap_dict_set(&vm->heap, collection, index, value, TYPE_ANY));
    }
    size_t position;
    if (!array_index(index, &position)) {
        return runtime_error(vm, frame, "array index must be a nonnegative exact integer");
    }
    return check_heap(vm, frame, span, heap_array_set(&vm->heap, collection, position, value));
}

static bool write_path(Vm *vm, const Frame *frame, WritePath path, Value value)
{
    Span span = active_span(frame);
    for (uint32_t i = path.count; i; --i) {
        WriteStep step = path.steps[i - 1];
        Value receiver = read_value(vm, frame, step.receiver);
        if (step.offset) {
            return check_heap(vm, frame, span, heap_record_set(&vm->heap, receiver, step.key, value));
        }
        Value key = read_value(vm, frame, step.key);
        if (receiver.kind == VALUE_ARRAY || receiver.kind == VALUE_DICT) {
            return set_index(vm, frame, receiver, key, value);
        }
        if (!game_value_type(value_type(receiver)) || value_type(key) != TYPE_STRING) {
            return runtime_error(vm, frame, "assignment requires a collection or game value member");
        }
        const char *failure = game_member_set(receiver, value_string_text(key), value, &value);
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
    }
    if (path.constant || path.target == WRITE_TEMPORARY) {
        return runtime_error(vm, frame, path.constant ? "cannot change a constant game value" :
                                                       "game value assignment requires a writable binding");
    }
    if (path.target == WRITE_CAPTURE) {
        Cell *cell = frame_capture(frame, path.slot);
        return cell ? store_cell(vm, frame, span, cell, value) :
                      runtime_error(vm, frame, "invalid closure capture");
    }
    uint64_t owner = frame->id;
    Slot *slot = path.target == WRITE_GLOBAL ? global_slot(vm, frame, path.slot, &owner) :
                                               get_register(vm, frame, path.slot);
    if (!slot->bound) {
        return runtime_error(vm, frame, "cannot assign through an unbound variable");
    }
    if (slot->cell) {
        return store_cell(vm, frame, span, slot->cell, value);
    }
    RootLocation location = {.frame = owner, .slot = path.slot, .scope = slot->scope};
    return initialize_slot(vm, frame, span, slot, slot->type, value, &location);
}

static bool native_remove(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    if (args[1].bound == args[2].bound) {
        return runtime_error(vm, frame, "remove requires an index or a value");
    }
    Value array = args[0].value;
    Span span = active_span(frame);
    if (array.kind == VALUE_DICT) {
        if (!args[1].bound) {
            return runtime_error(vm, frame, "dictionary removal requires a key");
        }
        return check_heap(vm, frame, span,
                          heap_dict_remove(&vm->heap, array, args[1].value, frame->id, result));
    }
    size_t position;
    if (args[2].bound || value_is_managed(args[1].value)) {
        Value target = args[2].bound ? args[2].value : args[1].value;
        if (!check_heap(vm, frame, span, heap_array_find(&vm->heap, array, target, true, &position))) {
            return false;
        }
        if (position == SIZE_MAX) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
    } else if (!array_index(args[1].value, &position)) {
        return runtime_error(vm, frame, "array index must be a nonnegative exact integer");
    }
    return check_heap(vm, frame, span, heap_array_remove(&vm->heap, array, position, frame->id, result));
}

static bool scheduler_now(Vm *vm, uint64_t *now)
{
    if (vm->virtual_time) {
        *now = vm->clock;
    } else if (!runtime_clock_now(now)) {
        return false;
    }
    asset_cache_collect(&vm->asset_cache, *now);
    return game_clock_observe(&vm->game_clock, *now);
}

static void service_asset_watches(Vm *vm, uint64_t now)
{
    if (vm->watches.count) {
        asset_watch_poll(&vm->watches, &vm->vfs, &vm->heap, &vm->images, &vm->sounds, &vm->preloads, now, vm->virtual_time);
    }
}

static bool schedule_wait(Vm *vm, const Frame *frame, uint64_t duration, bool scaled)
{
    if (vm->cleanup_depth) {
        return runtime_error(vm, frame, "deferred code cannot await");
    }
    uint64_t now;
    if (!scheduler_now(vm, &now) || (!scaled && now > UINT64_MAX - duration)) {
        return runtime_error(vm, frame, "wait deadline is outside the scheduler clock range");
    }
    Fiber *fiber = vm->fiber;
    fiber->wait_signal = (ObjectHandle){0};
    fiber->scaled_wait = scaled;
    if (scaled) {
        fiber->scaled_deadline = vm->game_clock.elapsed + duration;
        if (!isfinite(fiber->scaled_deadline)) {
            return runtime_error(vm, frame, "wait deadline is outside the scheduler clock range");
        }
    } else {
        fiber->wake = now + duration;
    }
    fiber->waiting = true;
    return true;
}

static bool schedule_frame(Vm *vm, const Frame *frame)
{
    if (!vm->automatic_frames) {
        return schedule_wait(vm, frame, FRAME_NANOSECONDS, false);
    }
    if (vm->game_clock.ticks == INT64_MAX) {
        return runtime_error(vm, frame, "frame count exceeds the scheduler clock range");
    }
    vm->fiber->waiting = true;
    vm->fiber->scaled_wait = false;
    vm->fiber->wake = 0;
    vm->fiber->wait_tick = vm->game_clock.ticks + 1;
    return true;
}

enum { DIALOG_POLL_NANOSECONDS = 10000000 };

static bool valid_dialog_text(Text text, size_t limit)
{
    return text.length <= limit && (!text.length || (!memchr(text.data, '\0', text.length) && valid_utf8(text)));
}

static bool native_instance(Vm *vm, const Frame *frame, NativeId id, const Slot *args, Value *result)
{
    if (id == NATIVE_SYSTEM_STOP_INSTANCE) {
        instance_stop(&vm->instance);
        return true;
    }
    if (id == NATIVE_SYSTEM_INSTANCE_STATUS) {
        int status;
        *result = (Value){.kind = VALUE_NIL};
        if (vm->instance && !instance_poll(vm->instance, &status)) return true;
        if (vm->instance) {
            instance_stop(&vm->instance);
            *result = value_integer(status);
        }
        return true;
    }
    if (vm->instance) return runtime_error(vm, frame, "stop the running instance before starting another");
    if (vm->virtual_time) return runtime_error(vm, frame, "starting an instance requires a real clock");
    const Program *program = vm->program;
    const char *entry = vm->options->base_archive ? NULL : program->entry->source.path;
    if (!vm->options->base_archive && (program->from_image || !entry)) {
        return runtime_error(vm, frame, "starting an instance requires source or a packaged executable");
    }
    size_t count = 0;
    Span span = active_span(frame);
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[0].value, &count))) return false;
    if (count > 64) return runtime_error(vm, frame, "starting an instance accepts at most 64 arguments");
    char *arguments[64] = {0};
    bool ok = true;
    for (size_t i = 0; ok && i < count; ++i) {
        Value item;
        ok = check_heap(vm, frame, span, heap_array_get(&vm->heap, args[0].value, i, &item));
        if (!ok) break;
        Text text = value_string_text(item);
        if (value_type(item) != TYPE_STRING || !valid_dialog_text(text, 16384)) {
            ok = runtime_error(vm, frame, "instance arguments must be UTF-8 strings without zero bytes");
            break;
        }
        arguments[i] = malloc(text.length + 1);
        if (!arguments[i]) {
            ok = runtime_error(vm, frame, "out of memory preparing instance arguments");
            break;
        }
        if (text.length) memcpy(arguments[i], text.data, text.length);
        arguments[i][text.length] = '\0';
    }
    if (ok) {
        char error[256];
        vm->instance = instance_start(entry, program->root, arguments, count, error, sizeof error);
        if (!vm->instance) ok = vm_error(vm, frame, span, "BL5001", "system.start_instance: %s", error);
    }
    for (size_t i = 0; i < count; ++i) free(arguments[i]);
    return ok;
}

static bool native_dialog(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, bool awaited)
{
    const char *name = natives[operation].name.data;
    Span span = active_span(frame);
    if (!awaited || vm->virtual_time) {
        return vm_error(vm, frame, span, "BL5001", "system.%s requires %s", name,
                        awaited ? "a real desktop session and clock" : "await");
    }
    static const char *const titles[] = {"Open file", "Save file", "Choose folder", "Message", "Confirm"};
    DialogKind kind = (DialogKind)(operation - NATIVE_SYSTEM_OPEN_FILE);
    DialogOptions options = {.kind = kind, .title = text_from_cstr(titles[kind])};
    if (kind <= DIALOG_OPEN_FOLDER) {
        if (args[0].bound) {
            options.title = value_string_text(args[0].value);
        }
        if (args[1].bound) {
            options.body = value_string_text(args[1].value);
        }
        if (kind != DIALOG_OPEN_FOLDER && args[2].bound) {
            options.filter = value_string_text(args[2].value);
            options.pattern = args[3].bound ? value_string_text(args[3].value) : text_from_cstr("*");
        } else if (kind != DIALOG_OPEN_FOLDER && args[3].bound) {
            return vm_error(vm, frame, span, "BL5001", "system.%s requires a filter name with a pattern", name);
        }
    } else {
        options.body = value_string_text(args[0].value);
        if (args[1].bound) {
            options.title = value_string_text(args[1].value);
        }
    }
    if (!valid_dialog_text(options.title, 1024) || !valid_dialog_text(options.body, 16384) ||
        !valid_dialog_text(options.filter, 255) || !valid_dialog_text(options.pattern, 1024)) {
        return vm_error(vm, frame, span, "BL5001", "system.%s arguments exceed the text limit or contain invalid UTF-8 or zero bytes", name);
    }
    DialogProcess *dialog;
    char error[256];
    if (!dialog_start(&options, &dialog, error, sizeof error)) {
        return vm_error(vm, frame, span, "BL5001", "system.%s: %s", name, error);
    }
    if (!schedule_wait(vm, frame, DIALOG_POLL_NANOSECONDS, false)) {
        dialog_destroy(dialog);
        return false;
    }
    vm->fiber->dialog = dialog;
    vm->fiber->dialog_operation = operation;
    return true;
}

static bool native_create(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    Text kind = value_string_text(args[0].value);
    size_t size = 0;
    if (args[1].bound && !array_index(args[1].value, &size)) {
        return runtime_error(vm, frame, "collection size must be a nonnegative exact integer");
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status;
    if (text_equal(kind, text_from_cstr("array"))) {
        status = heap_make_array(&vm->heap, TYPE_ANY, 0, frame->id, site, result);
        if (status == HEAP_OK) {
            status = heap_array_reserve(&vm->heap, *result, size);
            if (status != HEAP_OK) {
                heap_free(&vm->heap, *result);
            }
        }
    } else if (text_equal(kind, text_from_cstr("dict"))) {
        status = heap_make_dict(&vm->heap, TYPE_ANY, TYPE_ANY, false, frame->id, site, result);
        if (status == HEAP_OK) {
            status = heap_dict_reserve(&vm->heap, *result, size);
            if (status != HEAP_OK) {
                heap_free(&vm->heap, *result);
            }
        }
    } else {
        Type element = TYPE_INFER;
        if (kind.length > 7 && memcmp(kind.data, "array[", 6) == 0 &&
            kind.data[kind.length - 1] == ']') {
            Text name = {kind.data + 6, kind.length - 7};
            for (Type type = TYPE_BYTE; type <= TYPE_FLOAT; ++type) {
                if (text_equal(name, text_from_cstr(type_name(type)))) {
                    element = type;
                    break;
                }
            }
        }
        if (element == TYPE_INFER) {
            return runtime_error(vm, frame, "create requires array, dict, or a packed numeric array type");
        }
        status = heap_make_array(&vm->heap, element, size, frame->id, site, result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_random(Vm *vm, const Frame *frame, NativeId operation, const Slot *args,
                          RandomState *state, Value *result)
{
    Span span = active_span(frame);
    switch (operation) {
    case NATIVE_RANDOM_SEED:
        *state = random_seed((uint64_t)args[0].value.as.integer);
        return true;
    case NATIVE_RANDOM_INT: {
        int64_t minimum = args[0].value.as.integer, maximum = args[1].value.as.integer;
        if (minimum > maximum) {
            return runtime_error(vm, frame, "random.int requires minimum <= maximum");
        }
        *result = value_integer(random_integer(state, minimum, maximum));
        return true;
    }
    case NATIVE_RANDOM_FLOAT: {
        if (args[0].bound != args[1].bound) {
            return runtime_error(vm, frame, "random.float needs both bounds or neither");
        }
        double minimum = args[0].bound ? args[0].value.as.decimal : 0.0;
        double maximum = args[1].bound ? args[1].value.as.decimal : 1.0;
        if (!(minimum < maximum)) {
            return runtime_error(vm, frame, "random.float requires minimum < maximum");
        }
        double fraction = random_fraction(state);
        double value = signbit(minimum) == signbit(maximum) ?
            fma(fraction, maximum - minimum, minimum) : (1.0 - fraction) * minimum + fraction * maximum;
        if (value >= maximum) {
            value = nextafter(maximum, minimum);
        }
        *result = (Value){VALUE_FLOAT, {.decimal = value}};
        return true;
    }
    case NATIVE_RANDOM_CHOOSE: case NATIVE_RANDOM_SHUFFLE: {
        Value array = args[0].value;
        size_t count;
        if (!check_heap(vm, frame, span, heap_count(&vm->heap, array, &count))) {
            return false;
        }
        if (operation == NATIVE_RANDOM_CHOOSE) {
            if (!count) {
                *result = (Value){.kind = VALUE_NIL};
                return true;
            }
            size_t index = (size_t)random_below(state, count);
            if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, array, index, result))) {
                return false;
            }
            value_retain(*result);
            return true;
        }
        if (count > 1 && heap_array_swap(&vm->heap, array, 0, 0) == HEAP_ITERATING) {
            return runtime_error(vm, frame, "cannot shuffle an array during iteration");
        }
        while (count > 1) {
            size_t index = (size_t)random_below(state, count);
            if (!check_heap(vm, frame, span, heap_array_swap(&vm->heap, array, --count, index))) {
                return false;
            }
        }
        return true;
    }
    case NATIVE_RANDOM_CREATE: {
        uint64_t seed = args[0].bound ? (uint64_t)args[0].value.as.integer : random_next(state);
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span,
                          heap_make_generator(&vm->heap, random_seed(seed), frame->id, site, result));
    }
    default: return runtime_error(vm, frame, "invalid random operation");
    }
}

static bool owned_string(Vm *vm, const Frame *frame, Text text, Value *result)
{
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, text)) {
        return runtime_error(vm, frame, "out of memory copying string");
    }
    *result = string_builder_finish(&builder);
    return true;
}

static bool valid_utf8(Text text)
{
    for (size_t i = 0; i < text.length;) {
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width) {
            return false;
        }
        i += width;
    }
    return true;
}

static bool native_path(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Text input = value_string_text(args[0].value);
    char *path = NULL;
    const char *failure;
    if (operation == NATIVE_PATH_JOIN) {
        failure = path_join(input, value_string_text(args[1].value), &path);
    } else if (operation == NATIVE_PATH_RESOLVE) {
        failure = path_project(vm->program->root, input, &path);
    } else {
        failure = path_normalize(input, &path);
    }
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    Text output = text_from_cstr(path);
    switch (operation) {
    case NATIVE_PATH_BASENAME: output = path_basename(path); break;
    case NATIVE_PATH_DIRNAME: output = path_dirname(path); break;
    case NATIVE_PATH_EXTENSION: output = path_extension(path); break;
    case NATIVE_PATH_IS_ABSOLUTE:
        *result = value_bool(path_root_length(path) != 0);
        free(path);
        return true;
    default: break;
    }
    bool copied = owned_string(vm, frame, output, result);
    free(path);
    return copied;
}

static bool file_operation_error(Vm *vm, const Frame *frame, NativeId operation, const char *path, int error)
{
    const char *message = error == EILSEQ ? "invalid UTF-8" : error == EFBIG ? "file size or read limit exceeded" :
                          error == EROFS ? "mounted archive paths are read-only" :
                          error == EBADF ? "file mode does not allow this operation" : strerror(error);
    const char *module = operation <= NATIVE_FS_USERDATA ? "fs" :
                         operation <= NATIVE_BINARY_LOAD || operation == NATIVE_BINARY_LOAD_CHECKED ||
                         operation == NATIVE_CHECKED_SAVE ? "binary" :
                         operation == NATIVE_INPUT_SAVE_BINDINGS || operation == NATIVE_INPUT_LOAD_BINDINGS ? "input" :
                         operation >= NATIVE_IMAGE_CREATE && operation <= NATIVE_IMAGE_PALETTE ? "image" :
                         operation >= NATIVE_FONT_DEFAULT && operation <= NATIVE_FONT_MEASURE ? "font" : "archive";
    if (path) {
        return vm_error(vm, frame, active_span(frame), "BL5001", "%s.%s '%s': %s",
                        module, natives[operation].name.data, path, message);
    }
    return vm_error(vm, frame, active_span(frame), "BL5001", "%s.%s: %s",
                    module, natives[operation].name.data, message);
}

static bool native_bytes(Vm *vm, const Frame *frame, FileBytes bytes, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_take_bytes(&vm->heap, bytes.data, bytes.count, bytes.capacity, frame->id, site, result);
    if (status != HEAP_OK) {
        free(bytes.data);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_file_handle(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    FileStream *file = NULL;
    if (!check_heap(vm, frame, span, heap_get_file(&vm->heap, args[0].value, &file))) {
        return false;
    }
    int failure;
    switch (operation) {
    case NATIVE_FS_READ: {
        int64_t requested = args[1].bound ? args[1].value.as.integer : (int64_t)FILE_READ_LIMIT;
        if (requested < 0 || requested > (int64_t)FILE_READ_LIMIT) {
            return runtime_error(vm, frame, "fs.read size must be within 0..268435456 bytes");
        }
        FileBytes bytes;
        failure = file_read(file, (size_t)requested, !args[1].bound, &bytes);
        if (!failure) {
            return native_bytes(vm, frame, bytes, result);
        }
        break;
    }
    case NATIVE_FS_WRITE: {
        uint8_t *data;
        size_t size;
        if (!check_heap(vm, frame, span, heap_bytes(&vm->heap, args[1].value, &data, &size))) {
            return false;
        }
        failure = file_write(file, data, size);
        if (!failure) {
            *result = value_integer((int64_t)size);
        }
        break;
    }
    case NATIVE_FS_SEEK: {
        static const int origins[FILE_ORIGIN_COUNT] = {
            [FILE_ORIGIN_START] = SEEK_SET, [FILE_ORIGIN_CURRENT] = SEEK_CUR, [FILE_ORIGIN_END] = SEEK_END,
        };
        FileOrigin origin = args[2].bound ? (FileOrigin)args[2].value.as.enumeration.integer : FILE_ORIGIN_START;
        failure = file_seek(file, args[1].value.as.integer, origins[origin]);
        break;
    }
    case NATIVE_FS_TELL: {
        int64_t position;
        failure = file_tell(file, &position);
        if (!failure) {
            *result = value_integer(position);
        }
        break;
    }
    default: failure = file_flush(file); break;
    }
    return !failure || file_operation_error(vm, frame, operation, NULL, failure);
}

static bool named_values(Vm *vm, const Frame *frame, const char *const *fields, const Value *values,
                         size_t count, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_dict(&vm->heap, TYPE_STRING, TYPE_ANY, false, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    for (size_t i = 0; i < count; ++i) {
        Value key = value_string(text_from_cstr(fields[i]));
        status = heap_dict_insert(&vm->heap, *result, key, values[i], TYPE_INFER, false);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, *result);
            return check_heap(vm, frame, span, status);
        }
    }
    return true;
}

static CpuMark begin_measurement(const RuntimeStats *stats)
{
    CpuMark mark = {0};
    if (stats->enabled) {
        mark.epoch = stats->epoch;
        mark.valid = runtime_clock_thread_cpu(&mark.started);
    }
    return mark;
}

static bool end_measurement(const RuntimeStats *stats, CpuMark mark, uint64_t *elapsed)
{
    uint64_t now;
    if (!mark.valid || mark.epoch != stats->epoch || !runtime_clock_thread_cpu(&now) || now < mark.started) {
        return false;
    }
    *elapsed = now - mark.started;
    return true;
}

static void measure_phase(RuntimeStats *stats, CpuMark mark, TimedPhase phase)
{
    uint64_t elapsed;
    if (end_measurement(stats, mark, &elapsed)) {
        stats->current.elapsed[phase] += elapsed;
        stats->current.measured |= 1u << phase;
    } else if (mark.epoch && mark.epoch == stats->epoch) {
        stats->current.unavailable |= 1u << phase;
    }
}

static void measure_tilemap(RuntimeStats *stats, CpuMark mark, bool background, size_t items)
{
    if (!stats->enabled) {
        return;
    }
    stats->tilemap_draws += !background;
    stats->tilemap_backgrounds += background;
    stats->tilemap_items += items;
    uint64_t elapsed;
    if (end_measurement(stats, mark, &elapsed)) {
        stats->tilemap_cpu_ns += elapsed;
        ++stats->tilemap_timed;
    }
}

static void measure_present(RuntimeStats *stats)
{
    if (!stats->enabled) {
        return;
    }
    uint64_t now;
    bool valid = runtime_clock_now(&now);
    stats->frame_ns = valid && stats->has_present && now > stats->last_present_ns ? now - stats->last_present_ns : 0;
    stats->has_present = valid;
    stats->last_present_ns = valid ? now : 0;
    stats->last = stats->current;
    stats->current = (PhaseTimes){0};
    ++stats->frames;
}

static void runtime_measure(Vm *vm, bool enabled)
{
    RuntimeStats *stats = &vm->stats;
    if (stats->enabled == enabled) {
        return;
    }
    uint64_t epoch = stats->epoch + 1;
    *stats = (RuntimeStats){.enabled = enabled, .epoch = epoch};
    Profiler *profile = vm->options->profile;
    vm->heap.metrics = profile ? &profile->heap : enabled ? &stats->heap : NULL;
    vm->physics.metrics = profile ? &profile->physics : enabled ? &stats->physics : NULL;
    if (enabled) {
        stats->heap_start = *vm->heap.metrics;
        stats->physics_start = *vm->physics.metrics;
        if (profile) {
            stats->render_start = profile->render;
        }
    }
    graphics_render_metrics(vm->graphics, profile ? &profile->render : enabled ? &stats->render : NULL);
}

static Value stat_count(uint64_t count)
{
    return value_integer(count > INT64_MAX ? INT64_MAX : (int64_t)count);
}

static Value stat_number(double value, bool available)
{
    return available ? (Value){VALUE_FLOAT, {.decimal = value}} : (Value){.kind = VALUE_NIL};
}

static Value phase_time(const PhaseTimes *times, TimedPhase phase)
{
    return stat_number((double)times->elapsed[phase] / 1e9, ((times->measured & ~times->unavailable) & (1u << phase)) != 0);
}

static bool runtime_snapshot(Vm *vm, const Frame *frame, Value *result)
{
    const RuntimeStats *stats = &vm->stats;
    HeapUsage heap = heap_usage(&vm->heap);
    AtlasUsage atlas = graphics_atlas_usage(vm->graphics);
    size_t voices = audio_voice_count(vm->audio);
    HeapMetrics heap_metrics = stats->enabled ? *vm->heap.metrics : (HeapMetrics){0};
    PhysicsMetrics physics = stats->enabled ? *vm->physics.metrics : (PhysicsMetrics){0};
    uint64_t physics_steps = physics.steps - stats->physics_start.steps;
    bool physics_timed = physics.timed_steps > stats->physics_start.timed_steps &&
                         physics.timed_steps - stats->physics_start.timed_steps == physics_steps;
    const Profiler *profile = vm->options->profile;
    RenderMetrics empty = {0};
    const RenderMetrics *render = !stats->enabled ? &empty : profile ? &profile->render : &stats->render;
    const RenderMetrics *start = &stats->render_start;
    static const char *const keys[] = {
        "measuring", "frames", "fps", "frame_time", "update_time", "fixed_update_time", "draw_submission_time", "gpu_time",
        "draw_calls", "batches", "texture_switches", "vertex_uploads", "texture_uploads", "gpu_upload_bytes",
        "atlas_pages", "atlas_used_pixels", "atlas_capacity_pixels", "atlas_occupancy", "atlas_bytes", "atlas_reclaims",
        "active_resources", "active_voices", "managed_allocations", "managed_bytes", "allocations", "releases",
        "physics_steps", "physics_time", "tilemap_draws", "tilemap_backgrounds", "tilemap_items", "tilemap_time",
    };
    const Value values[] = {
        value_bool(stats->enabled), stat_count(stats->frames),
        stat_number(stats->frame_ns ? 1e9 / (double)stats->frame_ns : 0, stats->frame_ns != 0),
        stat_number((double)stats->frame_ns / 1e9, stats->frame_ns != 0),
        phase_time(&stats->last, PHASE_UPDATE), phase_time(&stats->last, PHASE_FIXED), phase_time(&stats->last, PHASE_DRAW),
        {.kind = VALUE_NIL},
        stat_count(render->draw_calls - start->draw_calls), stat_count(render->batches - start->batches),
        stat_count(render->texture_switches - start->texture_switches),
        stat_count(render->vertex_uploads - start->vertex_uploads), stat_count(render->texture_uploads - start->texture_uploads),
        stat_count(render->upload_bytes - start->upload_bytes),
        stat_count(atlas.pages), stat_count(atlas.used_pixels), stat_count(atlas.capacity_pixels),
        stat_number(atlas.capacity_pixels ? (double)atlas.used_pixels / (double)atlas.capacity_pixels : 0,
                    atlas.capacity_pixels != 0),
        stat_count(atlas.capacity_pixels * 4), stat_count(graphics_atlas_reclaims(vm->graphics)),
        stat_count(heap.resources + voices), stat_count(voices),
        stat_count(heap.allocations), stat_count(heap.bytes), stat_count(heap_metrics.allocations - stats->heap_start.allocations),
        stat_count(heap_metrics.releases - stats->heap_start.releases),
        stat_count(physics_steps), stat_number((double)(physics.cpu_ns - stats->physics_start.cpu_ns) / 1e9, physics_timed),
        stat_count(stats->tilemap_draws), stat_count(stats->tilemap_backgrounds), stat_count(stats->tilemap_items),
        stat_number((double)stats->tilemap_cpu_ns / 1e9,
                    stats->tilemap_timed && stats->tilemap_timed == stats->tilemap_draws + stats->tilemap_backgrounds),
    };
    _Static_assert(sizeof keys / sizeof keys[0] == sizeof values / sizeof values[0], "runtime statistics fields");
    return named_values(vm, frame, keys, values, sizeof keys / sizeof keys[0], result);
}

static bool native_resource_info(Vm *vm, const Frame *frame, Value value, Value *result)
{
    ResourceInfo info;
    if (!resource_info(&vm->heap, vm->audio, value, &info)) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    enum { RESOURCE_FIELDS = sizeof info.fields / sizeof info.fields[0], FIELD_LIMIT = 4 + RESOURCE_FIELDS };
    const char *fields[FIELD_LIMIT] = {"kind"};
    Value values[FIELD_LIMIT] = {value_string(text_from_cstr(type_name(value_type(value))))};
    size_t count = 1;
    bool ok = true;
    for (size_t i = 0; i < RESOURCE_FIELDS && info.fields[i].name; ++i) {
        Value field = info.fields[i].value;
        if (field.kind == VALUE_STRING &&
            !owned_string(vm, frame, value_string_text(field), &field)) {
            ok = false;
            break;
        }
        fields[count] = info.fields[i].name;
        values[count++] = field;
    }
    AssetWatchInfo watch;
    if (ok && asset_watch_info(&vm->watches, value, &watch)) {
        fields[count] = "reload_state";
        values[count++] = value_string(text_from_cstr(watch.pending ? "pending" : watch.error[0] ? "failed" : "ready"));
        fields[count] = "reloads";
        values[count++] = stat_count(watch.reloads);
        Value error = {.kind = VALUE_NIL};
        ok = !watch.error[0] || owned_string(vm, frame, text_from_cstr(watch.error), &error);
        fields[count] = "reload_error";
        values[count++] = error;
    }
    if (ok) {
        ok = named_values(vm, frame, fields, values, count, result);
    }
    for (size_t i = 0; i < count; ++i) {
        value_release(values[i]);
    }
    return ok;
}

static bool native_resource_watch(Vm *vm, const Frame *frame, const Slot *args)
{
    if (vm->program->from_image) {
        return runtime_error(vm, frame, "asset watches require development execution from source");
    }
    char *path;
    const char *error = path_project(vm->program->root, value_string_text(args[1].value), &path);
    if (!error) {
        error = asset_watch_add(&vm->watches, &vm->vfs, &vm->heap, args[0].value, path);
        if (error) {
            free(path);
        }
    }
    return !error || runtime_error(vm, frame, error);
}

static bool prepare_preload_sources(Vm *vm, const Frame *frame, PreloadSource *sources, Value paths,
                                    size_t count, PreloadKind kind)
{
    for (size_t i = 0; i < count; ++i) {
        Value name;
        if (!check_heap(vm, frame, active_span(frame), heap_array_get(&vm->heap, paths, i, &name))) {
            return false;
        }
        if (value_type(name) != TYPE_STRING) {
            return runtime_error(vm, frame, "preload entries must be asset paths");
        }
        char *path;
        const char *error = path_project(vm->program->root, value_string_text(name), &path);
        if (error) {
            return runtime_error(vm, frame, error);
        }
        sources[i].kind = kind;
        sources[i].error = vfs_pin_file(&vm->vfs, path, &sources[i].file);
        free(path);
    }
    return true;
}

static bool native_preload(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    size_t images = 0, sounds = 0;
    if ((args[0].bound && !check_heap(vm, frame, span, heap_count(&vm->heap, args[0].value, &images))) ||
        (args[1].bound && !check_heap(vm, frame, span, heap_count(&vm->heap, args[1].value, &sounds)))) {
        return false;
    }
    if (images > PRELOAD_REQUEST_LIMIT || sounds > PRELOAD_REQUEST_LIMIT - images) {
        return runtime_error(vm, frame, "preload batch exceeds the request limit");
    }
    size_t total = images + sounds;
    PreloadSource *sources = total ? calloc(total, sizeof *sources) : NULL;
    if (total && !sources) {
        return runtime_error(vm, frame, "out of memory allocating preload sources");
    }
    bool ok = (!images || prepare_preload_sources(vm, frame, sources, args[0].value, images, PRELOAD_IMAGE)) &&
              (!sounds || prepare_preload_sources(vm, frame, sources + images, args[1].value, sounds, PRELOAD_SOUND));
    PreloadBatch *batch = NULL;
    const char *error = ok ? preload_create(sources, total, &batch) : NULL;
    for (size_t i = 0; i < total; ++i) {
        vfs_release_source(&sources[i].file);
    }
    free(sources);
    if (!ok) {
        return false;
    }
    if (error) {
        return runtime_error(vm, frame, error);
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_preload_batch(&vm->heap, batch, frame->id, site, result);
    if (status != HEAP_OK) {
        preload_cancel(batch);
        return check_heap(vm, frame, span, status);
    }
    error = preload_start(&vm->preloads, batch, vm->options->virtual_time);
    if (error) {
        heap_free(&vm->heap, *result);
        return runtime_error(vm, frame, error);
    }
    return true;
}

static bool native_take_preloaded(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    PreloadBatch *batch;
    if (!check_heap(vm, frame, span, heap_get_preload_batch(&vm->heap, args[0].value, &batch))) {
        return false;
    }
    size_t index;
    if (!array_index(args[1].value, &index)) {
        return runtime_error(vm, frame, "preload request index must be nonnegative");
    }
    PreloadState state;
    PreloadedAsset asset;
    const char *error = preload_result(batch, index, &state, &asset);
    if (error) {
        return vm_error(vm, frame, span, "BL5001", "resource.take_preloaded: %s", error);
    }
    if (state == PRELOAD_TAKEN) {
        return runtime_error(vm, frame, "preload result has already been taken");
    }
    if (state == PRELOAD_PENDING) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = asset.kind == PRELOAD_SOUND ? heap_make_sound(&vm->heap, asset.sound, frame->id, site, result) :
                        heap_make_image(&vm->heap, asset.image, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    if (asset.kind == PRELOAD_SOUND) {
        audio_publish_preloaded(&vm->sounds, asset.sound);
    } else {
        image_publish_preloaded(&vm->images, asset.image, asset.hash);
    }
    preload_consume(batch, index);
    return true;
}

static bool fs_result_info(Vm *vm, const Frame *frame, const FileInfo *info, Value *result)
{
    const char *fields[] = {"kind", "size", "modified"};
    const Value values[] = {{VALUE_ENUM, {.enumeration = {TYPE_FILE_KIND, info->kind}}},
                            value_integer(info->size), value_integer(info->modified)};
    return named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, result);
}

static bool native_string_list(Vm *vm, const Frame *frame, const FileNames *names, const char *invalid, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, names->count);
    for (size_t i = 0; status == HEAP_OK && i < names->count; ++i) {
        Text name = text_from_cstr(names->data[i]);
        Value text;
        if (!valid_utf8(name)) {
            heap_free(&vm->heap, *result);
            return runtime_error(vm, frame, invalid);
        }
        if (!owned_string(vm, frame, name, &text)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, text, false);
        value_release(text);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_file_path(Vm *vm, const Frame *frame, NativeId operation, const Slot *args,
                             const char *path, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    int failure;
    if (operation == NATIVE_FS_OPEN) {
        FileMode mode = args[1].bound ? (FileMode)args[1].value.as.enumeration.integer : FILE_MODE_READ;
        FileStream file;
        failure = vfs_open(&vm->vfs, path, mode, &file);
        if (failure) {
            return file_operation_error(vm, frame, operation, path, failure);
        }
        HeapStatus status = heap_make_file(&vm->heap, file, frame->id, site, result);
        if (status != HEAP_OK) {
            file_close(&file);
        }
        return check_heap(vm, frame, span, status);
    }
    if (operation == NATIVE_FS_READ_TEXT || operation == NATIVE_FS_READ_BYTES) {
        FileStream file;
        FileBytes bytes = {0};
        failure = vfs_open(&vm->vfs, path, FILE_MODE_READ, &file);
        if (!failure) {
            failure = file_read(&file, FILE_READ_LIMIT, true, &bytes);
            int close_error = file_close(&file);
            if (!failure) {
                failure = close_error;
            }
        }
        if (!failure && operation == NATIVE_FS_READ_BYTES) {
            return native_bytes(vm, frame, bytes, result);
        }
        Text text = {(const char *)bytes.data, bytes.count};
        if (!failure && !valid_utf8(text)) {
            failure = EILSEQ;
        }
        bool ok = failure ? file_operation_error(vm, frame, operation, path, failure) :
                            owned_string(vm, frame, text, result);
        free(bytes.data);
        return ok;
    }
    if (operation >= NATIVE_FS_WRITE_TEXT && operation <= NATIVE_FS_APPEND_BYTES) {
        const uint8_t *data;
        size_t size;
        if (operation == NATIVE_FS_WRITE_TEXT || operation == NATIVE_FS_APPEND_TEXT) {
            Text text = value_string_text(args[1].value);
            data = (const uint8_t *)text.data;
            size = text.length;
        } else {
            uint8_t *packed;
            if (!check_heap(vm, frame, span, heap_bytes(&vm->heap, args[1].value, &packed, &size))) {
                return false;
            }
            data = packed;
        }
        FileMode mode = operation == NATIVE_FS_WRITE_TEXT || operation == NATIVE_FS_WRITE_BYTES ?
                        FILE_MODE_WRITE : FILE_MODE_APPEND;
        FileStream file;
        failure = vfs_open(&vm->vfs, path, mode, &file);
        if (!failure) {
            failure = file_write(&file, data, size);
            int close_error = file_close(&file);
            if (!failure) {
                failure = close_error;
            }
        }
        return !failure || file_operation_error(vm, frame, operation, path, failure);
    }
    switch (operation) {
    case NATIVE_FS_EXISTS: case NATIVE_FS_INFO: {
        FileInfo info;
        failure = vfs_info(&vm->vfs, path, &info);
        if (failure == ENOENT || failure == ENOTDIR) {
            *result = operation == NATIVE_FS_EXISTS ? value_bool(false) : (Value){.kind = VALUE_NIL};
            return true;
        }
        if (!failure) {
            if (operation == NATIVE_FS_INFO) {
                return fs_result_info(vm, frame, &info, result);
            }
            *result = value_bool(true);
            return true;
        }
        break;
    }
    case NATIVE_FS_LIST: {
        FileNames names = {0};
        failure = vfs_list(&vm->vfs, path, &names);
        if (!failure) {
            bool ok = native_string_list(vm, frame, &names, "fs.list encountered a filename with invalid UTF-8", result);
            file_names_destroy(&names);
            return ok;
        }
        break;
    }
    case NATIVE_FS_MKDIR:
        failure = vfs_writable(&vm->vfs, path) ? file_mkdir(path, args[1].bound && args[1].value.as.boolean) : EROFS;
        break;
    case NATIVE_FS_REMOVE:
        failure = vfs_writable(&vm->vfs, path) ? file_remove(path) : EROFS;
        break;
    case NATIVE_FS_COPY: case NATIVE_FS_MOVE: {
        char *destination = NULL;
        const char *error = path_project(vm->program->root, value_string_text(args[1].value), &destination);
        if (error) {
            return runtime_error(vm, frame, error);
        }
        if (!vfs_writable(&vm->vfs, destination)) {
            bool ok = file_operation_error(vm, frame, operation, destination, EROFS);
            free(destination);
            return ok;
        }
        if (operation == NATIVE_FS_MOVE) {
            failure = vfs_writable(&vm->vfs, path) ? file_move(path, destination) : EROFS;
        } else {
            FileStream source;
            failure = vfs_open(&vm->vfs, path, FILE_MODE_READ, &source);
            if (!failure) {
                failure = file_copy(&source, destination);
            }
        }
        free(destination);
        break;
    }
    default: return runtime_error(vm, frame, "invalid filesystem operation");
    }
    return !failure || file_operation_error(vm, frame, operation, path, failure);
}

static bool native_fs(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation >= NATIVE_FS_READ && operation <= NATIVE_FS_FLUSH) {
        return native_file_handle(vm, frame, operation, args, result);
    }
    Text input = value_string_text(args[0].value);
    char *path = NULL;
    if (operation == NATIVE_FS_USERDATA) {
        int failure = file_userdata(input, &path);
        if (failure) {
            return failure == EINVAL ? runtime_error(vm, frame, "invalid userdata game identifier") :
                                       file_operation_error(vm, frame, operation, NULL, failure);
        }
        failure = vfs_writable(&vm->vfs, path) ? file_mkdir(path, true) : EROFS;
        bool ok = failure ? file_operation_error(vm, frame, operation, path, failure) :
                            owned_string(vm, frame, text_from_cstr(path), result);
        free(path);
        return ok;
    }
    const char *failure = path_project(vm->program->root, input, &path);
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    bool ok = native_file_path(vm, frame, operation, args, path, result);
    free(path);
    return ok;
}

static bool native_binary(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    if (operation == NATIVE_BINARY_CREATE) {
        int64_t length = args[0].bound ? args[0].value.as.integer : 0;
        if (length < 0 || (uint64_t)length > SIZE_MAX) {
            return runtime_error(vm, frame, "binary buffer size is out of range");
        }
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span,
                          heap_make_array(&vm->heap, TYPE_BYTE, (size_t)length, frame->id, site, result));
    }
    uint8_t *data;
    size_t count;
    if (!check_heap(vm, frame, span, heap_bytes(&vm->heap, args[0].value, &data, &count))) {
        return false;
    }
    unsigned endian_slot = operation >= NATIVE_BINARY_WRITE_U8 ? 3 : 2;
    bool little = !args[endian_slot].bound || args[endian_slot].value.as.enumeration.integer == BINARY_LITTLE;
    const char *failure = binary_access(operation, data, count, args[1].value.as.integer,
                                        little, args[2].value, result);
    return !failure || runtime_error(vm, frame, failure);
}

static bool decode_save(Vm *vm, const Frame *frame, NativeId operation, const uint8_t *data,
                        size_t size, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t offset;
    const char *failure = save_decode(vm->program, &vm->heap, data, size, frame->id, site, result, &offset);
    return !failure || vm_error(vm, frame, span, "BL5001", "binary.%s at byte %zu: %s",
                                natives[operation].name.data, offset, failure);
}

static bool native_save(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_BINARY_DECODE) {
        uint8_t *data;
        size_t size;
        return check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, args[0].value, &data, &size)) &&
               decode_save(vm, frame, operation, data, size, result);
    }
    if (operation == NATIVE_BINARY_ENCODE) {
        FileBytes bytes;
        const char *failure = save_encode(vm->program, &vm->heap, args[0].value,
                                          args[1].bound && args[1].value.as.boolean, &bytes);
        return failure ? runtime_error(vm, frame, failure) : native_bytes(vm, frame, bytes, result);
    }
    char *path = NULL;
    const char *failure = path_project(vm->program->root, value_string_text(args[0].value), &path);
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    FileBytes bytes = {0};
    int file_error = 0;
    bool ok = true;
    if (operation == NATIVE_BINARY_SAVE) {
        if (!vfs_writable(&vm->vfs, path)) {
            file_error = EROFS;
        } else {
            failure = save_encode(vm->program, &vm->heap, args[1].value,
                                  args[2].bound && args[2].value.as.boolean, &bytes);
            if (failure) {
                ok = runtime_error(vm, frame, failure);
            } else {
                file_error = file_replace_bytes(path, bytes.data, bytes.count);
            }
        }
    } else {
        FileStream file;
        file_error = vfs_open(&vm->vfs, path, FILE_MODE_READ, &file);
        if (!file_error) {
            file_error = file_read(&file, SAVE_SIZE_LIMIT, true, &bytes);
            int close_error = file_close(&file);
            if (!file_error) {
                file_error = close_error;
            }
        }
        if (!file_error) {
            ok = decode_save(vm, frame, operation, bytes.data, bytes.count, result);
        }
    }
    if (file_error) {
        ok = file_operation_error(vm, frame, operation, path, file_error);
    }
    free(bytes.data);
    free(path);
    return ok;
}

static bool own_checked_binary(Vm *vm, const Frame *frame, CheckedBinary *buffer, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_checked_binary(&vm->heap, buffer, frame->id, site, result);
    if (status != HEAP_OK) {
        checked_binary_destroy(buffer);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_checked_file(Vm *vm, const Frame *frame, NativeId operation, CheckedBinary *buffer,
                                const Slot *args, Value *result)
{
    char *path;
    const char *error = path_project(vm->program->root, value_string_text(args[0].value), &path);
    if (error) {
        return runtime_error(vm, frame, error);
    }
    bool saving = operation == NATIVE_CHECKED_SAVE;
    FileBytes bytes = {0};
    int failure = 0;
    if (saving) {
        if (!vfs_writable(&vm->vfs, path)) {
            failure = EROFS;
        } else {
            error = checked_binary_encode(buffer, !args[1].bound || args[1].value.as.boolean,
                                          !args[2].bound || args[2].value.as.boolean, &bytes);
            if (!error) {
                failure = file_replace_bytes(path, bytes.data, bytes.count);
            }
        }
    } else {
        FileStream stream;
        failure = vfs_open(&vm->vfs, path, FILE_MODE_READ, &stream);
        if (!failure) {
            failure = file_read(&stream, CHECKED_BINARY_FILE_LIMIT, true, &bytes);
            int closed = file_close(&stream);
            if (!failure) {
                failure = closed;
            }
        }
        if (!failure) {
            error = checked_binary_decode(&bytes, &buffer);
        }
    }
    free(bytes.data);
    bool ok = failure ? file_operation_error(vm, frame, operation, path, failure) :
              error ? runtime_error(vm, frame, error) : saving || own_checked_binary(vm, frame, buffer, result);
    free(path);
    return ok;
}

static bool checked_field_info(Vm *vm, const Frame *frame, CheckedField field, Value *result)
{
    const char *names[] = {"offset", "size", "count", "type", "endian"};
    const Value values[] = {value_integer(field.offset), value_integer(field.size), value_integer(field.count),
        value_string(checked_binary_field_type(field)),
        {VALUE_ENUM, {.enumeration = {TYPE_BINARY_ENDIAN, checked_binary_field_endian(field)}}}};
    return named_values(vm, frame, names, values, sizeof names / sizeof *names, result);
}

static bool checked_layout_info(Vm *vm, const Frame *frame, const CheckedBinary *buffer, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t count = checked_binary_runs(buffer);
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value field;
        if (!checked_field_info(vm, frame, *checked_binary_run(buffer, i), &field)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, field, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, field);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_checked_match(Vm *vm, const Frame *frame, const CheckedBinary *buffer, const Slot *args, Value *result)
{
    CheckedBinary *other;
    if (!check_heap(vm, frame, active_span(frame), heap_get_checked_binary(&vm->heap, args[0].value, &other))) {
        return false;
    }
    size_t offset = 0, other_offset = 0, size = 0;
    if ((args[1].bound && !array_index(args[1].value, &offset)) ||
        (args[2].bound && !array_index(args[2].value, &other_offset)) ||
        (args[3].bound && !array_index(args[3].value, &size))) {
        return runtime_error(vm, frame, "checked binary layout offsets and length must be nonnegative integers");
    }
    if (!args[3].bound) {
        if (offset > checked_binary_size(buffer) || other_offset > checked_binary_size(other) ||
            checked_binary_size(buffer) - offset != checked_binary_size(other) - other_offset) {
            *result = value_bool(false);
            return true;
        }
        size = checked_binary_size(buffer) - offset;
    }
    *result = value_bool(checked_binary_layout(buffer, offset, other, other_offset, size));
    return true;
}

static bool native_checked_variable(Vm *vm, const Frame *frame, NativeId id, CheckedBinary *buffer,
                                    size_t offset, const Slot *args, Value *result)
{
    bool text = id == NATIVE_CHECKED_READ_TEXT || id == NATIVE_CHECKED_WRITE_TEXT;
    CheckedVariable kind = text ? CHECKED_BINARY_TEXT : CHECKED_BINARY_BYTES;
    if (id == NATIVE_CHECKED_WRITE_TEXT || id == NATIVE_CHECKED_WRITE_BYTES) {
        Text value;
        if (text) {
            value = value_string_text(args[1].value);
        } else {
            uint8_t *bytes;
            if (!check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, args[1].value, &bytes, &value.length))) {
                return false;
            }
            value.data = (const char *)bytes;
        }
        const char *error = checked_binary_write_variable(buffer, kind, offset, (const uint8_t *)value.data, value.length);
        return !error || runtime_error(vm, frame, error);
    }
    const uint8_t *data;
    size_t size;
    const char *error = checked_binary_read_variable(buffer, kind, offset, &data, &size);
    if (error) {
        return runtime_error(vm, frame, error);
    }
    if (text) {
        return owned_string(vm, frame, (Text){(const char *)data, size}, result);
    }
    uint8_t *copy = size ? malloc(size) : NULL;
    if (size && !copy) {
        return runtime_error(vm, frame, "out of memory copying checked binary bytes");
    }
    if (size) {
        memcpy(copy, data, size);
    }
    return native_bytes(vm, frame, (FileBytes){copy, size, size}, result);
}

static bool native_checked_binary(Vm *vm, const Frame *frame, NativeId id, const Slot *args,
                                  const Value *receiver, Value *result)
{
    CheckedBinary *buffer;
    if (id == NATIVE_BINARY_CHECKED) {
        size_t size = 0;
        if (args[0].bound && !array_index(args[0].value, &size)) {
            return runtime_error(vm, frame, "checked binary size out of range");
        }
        const char *error = checked_binary_create(size, &buffer);
        return error ? runtime_error(vm, frame, error) : own_checked_binary(vm, frame, buffer, result);
    }
    if (id == NATIVE_BINARY_LOAD_CHECKED) {
        return native_checked_file(vm, frame, id, NULL, args, result);
    }
    if (!receiver) {
        return runtime_error(vm, frame, "checked binary method requires a receiver");
    }
    if (!check_heap(vm, frame, active_span(frame), heap_get_checked_binary(&vm->heap, *receiver, &buffer))) {
        return false;
    }
    switch (id) {
    case NATIVE_CHECKED_SIZE:
        *result = value_integer((int64_t)checked_binary_size(buffer));
        return true;
    case NATIVE_CHECKED_LAYOUT: return checked_layout_info(vm, frame, buffer, result);
    case NATIVE_CHECKED_MATCHES_LAYOUT: return native_checked_match(vm, frame, buffer, args, result);
    case NATIVE_CHECKED_RAW: {
        FileBytes bytes;
        const char *error = checked_binary_raw(buffer, &bytes);
        return error ? runtime_error(vm, frame, error) : native_bytes(vm, frame, bytes, result);
    }
    case NATIVE_CHECKED_SAVE: return native_checked_file(vm, frame, id, buffer, args, result);
    default: break;
    }
    size_t offset;
    if (!array_index(args[0].value, &offset)) {
        return runtime_error(vm, frame, "checked binary offset must be a nonnegative integer");
    }
    if (id == NATIVE_CHECKED_FIELD) {
        CheckedField field;
        if (checked_binary_field(buffer, offset, &field)) {
            return checked_field_info(vm, frame, field, result);
        }
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    if (id >= NATIVE_CHECKED_READ_BYTES && id <= NATIVE_CHECKED_WRITE_TEXT) {
        return native_checked_variable(vm, frame, id, buffer, offset, args, result);
    }
    bool write = id >= NATIVE_CHECKED_WRITE_U8;
    BinaryPrimitive kind = (BinaryPrimitive)(id - (write ? NATIVE_CHECKED_WRITE_U8 : NATIVE_CHECKED_READ_U8));
    const Slot *endian = &args[write ? 2 : 1];
    bool little = !endian->bound || endian->value.as.enumeration.integer == BINARY_LITTLE;
    Value input = write ? args[1].value : (Value){0};
    const char *error = checked_binary_number(buffer, kind, offset, little, write ? &input : result, write);
    return !error || runtime_error(vm, frame, error);
}

static bool native_compression(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    uint8_t *data;
    size_t count;
    if (!check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, args[0].value, &data, &count))) {
        return false;
    }
    bool encoding = operation == NATIVE_COMPRESS_ENCODE;
    CompressionFormat format = args[1].bound ? (CompressionFormat)args[1].value.as.enumeration.integer :
                               encoding ? COMPRESSION_ZSTD : COMPRESSION_AUTO;
    FileBytes output;
    const char *failure;
    if (encoding) {
        int64_t level = args[2].bound ? args[2].value.as.integer : 0;
        failure = compression_encode(format, data, count, level, !args[2].bound, COMPRESSION_LIMIT, &output);
    } else {
        int64_t limit = args[2].bound ? args[2].value.as.integer : (int64_t)COMPRESSION_LIMIT;
        if (limit < 0 || limit > (int64_t)COMPRESSION_LIMIT) {
            return runtime_error(vm, frame, "decompression limit must be within 0..268435456 bytes");
        }
        failure = compression_decode(format, data, count, (size_t)limit, &output);
    }
    return failure ? runtime_error(vm, frame, failure) : native_bytes(vm, frame, output, result);
}

static bool native_archive_key(Vm *vm, const Frame *frame, const Slot *arg, uint8_t **key)
{
    *key = NULL;
    if (arg->bound) {
        size_t size;
        if (!check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, arg->value, key, &size))) {
            return false;
        }
        if (size != ARCHIVE_KEY_LENGTH) {
            return runtime_error(vm, frame, "archive key must contain exactly 32 bytes");
        }
    }
    return true;
}

static bool native_archive_open(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    bool writing = operation == NATIVE_ARCHIVE_CREATE;
    uint8_t *key;
    if (!native_archive_key(vm, frame, &args[writing ? 3 : 1], &key)) {
        return false;
    }
    char *path = NULL;
    const char *failure = path_project(vm->program->root, value_string_text(args[0].value), &path);
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    Archive *archive = NULL;
    if (writing) {
        if (!vfs_writable(&vm->vfs, path)) {
            bool ok = file_operation_error(vm, frame, operation, path, EROFS);
            free(path);
            return ok;
        }
        CompressionFormat format = args[1].bound ? (CompressionFormat)args[1].value.as.enumeration.integer :
                                                  COMPRESSION_ZSTD;
        int64_t level = args[2].bound ? args[2].value.as.integer : 0;
        failure = archive_create(path, format, level, !args[2].bound, key, &archive);
    } else {
        FileStream source;
        int error = vfs_open(&vm->vfs, path, FILE_MODE_READ, &source);
        if (error) {
            bool ok = file_operation_error(vm, frame, operation, path, error);
            free(path);
            return ok;
        }
        failure = archive_open(&source, key, &archive);
    }
    free(path);
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_archive(&vm->heap, archive, frame->id, site, result);
    if (status != HEAP_OK) {
        archive_release(archive);
    }
    return check_heap(vm, frame, span, status);
}

static bool archive_listing(Vm *vm, const Frame *frame, const Archive *archive, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    size_t count = archive_count(archive);
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value name;
        if (!owned_string(vm, frame, archive_name(archive, i), &name)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, name, false);
        value_release(name);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_archive(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_ARCHIVE_CREATE || operation == NATIVE_ARCHIVE_OPEN) {
        return native_archive_open(vm, frame, operation, args, result);
    }
    if (operation == NATIVE_ARCHIVE_UNMOUNT) {
        int64_t id = args[0].value.as.integer;
        if (xpack_find(&vm->xpacks, id)) {
            return runtime_error(vm, frame, "use xpack.unmount to unmount an expansion pack");
        }
        return vfs_unmount(&vm->vfs, id) || runtime_error(vm, frame, "unknown archive mount id");
    }
    Span span = active_span(frame);
    Archive *archive;
    if (!check_heap(vm, frame, span, heap_get_archive(&vm->heap, args[0].value, &archive))) {
        return false;
    }
    const char *failure;
    if (operation == NATIVE_ARCHIVE_FINISH) {
        const char *destination = archive_destination(archive);
        if (destination && !vfs_writable(&vm->vfs, destination)) {
            return file_operation_error(vm, frame, operation, destination, EROFS);
        }
        failure = archive_finish(archive);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (operation == NATIVE_ARCHIVE_MOUNT) {
        int64_t id;
        failure = vfs_mount(&vm->vfs, archive, value_string_text(args[1].value),
                            args[2].bound && args[2].value.as.boolean, &id);
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
        *result = value_integer(id);
        return true;
    }
    if (operation >= NATIVE_ARCHIVE_LIST && !archive_ready(archive)) {
        return runtime_error(vm, frame, "archive must be finalized or opened before reading");
    }
    if (operation == NATIVE_ARCHIVE_LIST) {
        return archive_listing(vm, frame, archive, result);
    }
    Text name = value_string_text(args[1].value);
    switch (operation) {
    case NATIVE_ARCHIVE_ADD: {
        uint8_t *bytes;
        size_t size;
        if (!check_heap(vm, frame, span, heap_bytes(&vm->heap, args[2].value, &bytes, &size))) {
            return false;
        }
        failure = archive_add(archive, name, bytes, size);
        break;
    }
    case NATIVE_ARCHIVE_ADD_FILE: {
        FileStream *file;
        if (!check_heap(vm, frame, span, heap_get_file(&vm->heap, args[2].value, &file))) {
            return false;
        }
        failure = archive_add_stream(archive, name, file);
        break;
    }
    case NATIVE_ARCHIVE_INFO: {
        FileInfo info;
        if (archive_info(archive, name, &info)) {
            return fs_result_info(vm, frame, &info, result);
        }
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_ARCHIVE_READ: {
        int64_t offset = args[2].bound ? args[2].value.as.integer : 0;
        int64_t size = args[3].bound ? args[3].value.as.integer : (int64_t)FILE_READ_LIMIT;
        if (offset < 0 || size < 0 || size > (int64_t)FILE_READ_LIMIT) {
            return runtime_error(vm, frame, "archive read offset or size is outside the allowed range");
        }
        FileBytes bytes;
        failure = archive_read(archive, name, (uint64_t)offset, (size_t)size, !args[3].bound, &bytes);
        if (!failure) {
            return native_bytes(vm, frame, bytes, result);
        }
        break;
    }
    case NATIVE_ARCHIVE_STREAM: {
        ArchiveStream *stream;
        failure = archive_stream(archive, name, &stream);
        if (!failure) {
            FileStream file = {.archive = stream, .mode = FILE_MODE_READ};
            AllocationSite site = {&frame->fn->module->source, span};
            HeapStatus status = heap_make_file(&vm->heap, file, frame->id, site, result);
            if (status != HEAP_OK) {
                file_close(&file);
            }
            return check_heap(vm, frame, span, status);
        }
        break;
    }
    default: return runtime_error(vm, frame, "invalid archive operation");
    }
    return !failure || runtime_error(vm, frame, failure);
}

static int64_t optional_integer(Slot value)
{
    return value.bound ? value.value.as.integer : 0;
}

static Text optional_text(Slot value, const char *fallback)
{
    return value.bound ? value_string_text(value.value) : text_from_cstr(fallback);
}

static bool native_date(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    DateValue date;
    const char *failure;
    switch (operation) {
    case NATIVE_DATE_NOW:
        failure = date_now(optional_text(args[0], "local"), &date);
        break;
    case NATIVE_DATE_FROM_TIMESTAMP:
        failure = date_from_timestamp(args[0].value.as.integer, optional_text(args[1], "utc"), &date);
        break;
    case NATIVE_DATE_TIMESTAMP:
        *result = value_integer(args[0].value.as.date.timestamp);
        return true;
    case NATIVE_DATE_CREATE: {
        DateParts parts = {args[0].value.as.integer, args[1].value.as.integer, args[2].value.as.integer,
                           optional_integer(args[3]), optional_integer(args[4]), optional_integer(args[5])};
        failure = date_create(parts, optional_text(args[6], "utc"), &date);
        break;
    }
    case NATIVE_DATE_PARSE:
        failure = date_parse(value_string_text(args[0].value), optional_text(args[1], "YYYY-MM-DD"),
                             optional_text(args[2], "utc"), &date);
        break;
    case NATIVE_DATE_FORMAT:
        failure = date_format(args[0].value.as.date, optional_text(args[1], "YYYY-MM-DD"), result);
        return !failure || runtime_error(vm, frame, failure);
    case NATIVE_DATE_TIMEZONE:
        failure = date_from_timestamp(args[0].value.as.date.timestamp, value_string_text(args[1].value), &date);
        break;
    case NATIVE_DATE_ADD:
        failure = date_add(args[0].value.as.date, optional_integer(args[1]), optional_integer(args[2]),
                           optional_integer(args[3]), optional_integer(args[4]), &date);
        break;
    case NATIVE_DATE_DIFF:
        *result = value_integer(args[0].value.as.date.timestamp - args[1].value.as.date.timestamp);
        return true;
    case NATIVE_DATE_LEAP: case NATIVE_DATE_MONTH_DAYS: {
        int64_t year = args[0].value.as.integer;
        if (year < 1 || year > 9999) {
            return runtime_error(vm, frame, "calendar year must be within 1..9999");
        }
        if (operation == NATIVE_DATE_LEAP) {
            *result = value_bool(date_leap_year(year));
        } else {
            int days = date_month_days(year, args[1].value.as.integer);
            if (!days) {
                return runtime_error(vm, frame, "calendar month must be within 1..12");
            }
            *result = value_integer(days);
        }
        return true;
    }
    default: return runtime_error(vm, frame, "invalid date operation");
    }
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    *result = (Value){VALUE_DATE, {.date = date}};
    return true;
}

static bool native_clock(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return runtime_error(vm, frame, "cannot read scheduler clock");
    }
    GameClock *clock = &vm->game_clock;
    if (operation == NATIVE_TIME_SET_SCALE) {
        double rate = args[0].value.as.decimal;
        if (rate < 0.0 || !isfinite(rate)) {
            return runtime_error(vm, frame, "time scale must be finite and nonnegative");
        }
        clock->scale = rate;
        return true;
    }
    if (operation == NATIVE_TIME_TICKS) {
        *result = value_integer(clock->ticks);
        return true;
    }
    double value;
    switch (operation) {
    case NATIVE_TIME_DELTA: value = (double)(clock->delta / 1.0e9L); break;
    case NATIVE_TIME_UNSCALED_DELTA: value = (double)clock->unscaled_delta / 1.0e9; break;
    case NATIVE_TIME_ELAPSED: value = (double)(clock->elapsed / 1.0e9L); break;
    case NATIVE_TIME_UNSCALED_ELAPSED: value = (double)(now - clock->origin) / 1.0e9; break;
    case NATIVE_TIME_FPS: value = clock->unscaled_delta ? 1.0e9 / (double)clock->unscaled_delta : 0.0; break;
    default: value = clock->scale; break;
    }
    if (!isfinite(value)) {
        return runtime_error(vm, frame, "time value is outside the finite binary64 range");
    }
    *result = (Value){VALUE_FLOAT, {.decimal = value}};
    return true;
}

static bool native_timer(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    if (operation == NATIVE_TIME_TIMER) {
        TimerState timer = {.repeating = args[1].bound && args[1].value.as.boolean,
                            .scaled = !args[2].bound || !args[2].value.as.boolean};
        if (!game_clock_duration(args[0].value.as.decimal, &timer.period) || (!timer.period && timer.repeating)) {
            return runtime_error(vm, frame, "timer duration is out of range or zero for a repeating timer");
        }
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span, heap_make_timer(&vm->heap, timer, &timer_finished, frame->id, site, result));
    }
    ObjectHandle handle = args[0].value.as.object.handle;
    TimerState *timer = heap_timer(&vm->heap, handle);
    if (!timer) {
        return runtime_error(vm, frame, "timer was destroyed");
    }
    if (operation == NATIVE_TIME_STOP) {
        timer->running = false;
        return true;
    }
    if (operation == NATIVE_TIME_REPEAT) {
        if (!timer->period && args[1].value.as.boolean) {
            return runtime_error(vm, frame, "a repeating timer needs a positive duration");
        }
        timer->repeating = args[1].value.as.boolean;
        return true;
    }
    uint64_t period = timer->period;
    if ((args[1].bound && !game_clock_duration(args[1].value.as.decimal, &period)) || (!period && timer->repeating)) {
        return runtime_error(vm, frame, "timer duration is out of range or zero for a repeating timer");
    }
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return runtime_error(vm, frame, "cannot read scheduler clock");
    }
    long double deadline = game_clock_elapsed(&vm->game_clock, timer->scaled) + period;
    if (!isfinite(deadline)) {
        return runtime_error(vm, frame, "timer deadline is outside the scheduler clock range");
    }
    if (!timer->queued && !VECTOR_PUSH(&vm->timers, handle)) {
        return runtime_error(vm, frame, "out of memory scheduling timer");
    }
    timer->queued = true;
    timer->running = true;
    timer->period = period;
    timer->deadline = deadline;
    return true;
}

static bool platform_error(Vm *vm, const Frame *frame, NativeId operation, int error)
{
    const char *message = error == ENOTSUP ? "desktop service is unavailable" :
                          error == EFBIG ? "clipboard exceeds the text size limit" :
                          error == EILSEQ ? "clipboard is not valid Unicode text" : strerror(error);
    return vm_error(vm, frame, active_span(frame), "BL5001", "system.%s: %s", natives[operation].name.data, message);
}

static bool native_system_features(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    FeatureTags tags = vm->options->features;
    Text host;
    if (!tags.count) {
        host = platform_tag(platform_id());
        tags = (FeatureTags){&host, 1};
    }
    if (operation == NATIVE_SYSTEM_HAS_FEATURE) {
        Text query = value_string_text(args[0].value);
        size_t i = 0;
        while (i < tags.count && !text_equal(query, tags.data[i])) {
            ++i;
        }
        *result = value_bool(i < tags.count);
        return true;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, tags.count);
    for (size_t i = 0; status == HEAP_OK && i < tags.count; ++i) {
        status = heap_array_add(&vm->heap, *result, value_string(tags.data[i]), false);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_system(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    switch (operation) {
    case NATIVE_SYSTEM_PLATFORM:
        *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_PLATFORM_ID, platform_id()}}};
        return true;
    case NATIVE_SYSTEM_ARCH:
        *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_ARCHITECTURE_ID, platform_architecture()}}};
        return true;
    case NATIVE_SYSTEM_CPU: {
        int64_t count = platform_cpu_count();
        if (count <= 0) {
            return runtime_error(vm, frame, "cannot query the logical processor count");
        }
        *result = value_integer(count);
        return true;
    }
    case NATIVE_SYSTEM_MEMORY: {
        HostMemory memory;
        if (!platform_memory(&memory)) {
            return runtime_error(vm, frame, "cannot query physical memory");
        }
        const char *names[] = {"total", "available"};
        Value values[] = {value_integer(memory.total), value_integer(memory.available)};
        return named_values(vm, frame, names, values, 2, result);
    }
    case NATIVE_SYSTEM_LANGUAGE: {
        char *language = platform_language();
        if (!language) {
            return runtime_error(vm, frame, "cannot query the preferred language");
        }
        bool ok = owned_string(vm, frame, text_from_cstr(language), result);
        free(language);
        return ok;
    }
    case NATIVE_SYSTEM_ARGUMENTS: {
        FileNames names = {.data = vm->options->arguments, .count = vm->options->argument_count};
        return native_string_list(vm, frame, &names, "system.arguments received invalid UTF-8", result);
    }
    case NATIVE_SYSTEM_BATTERY: {
        HostBattery battery;
        if (!platform_battery(&battery)) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        const char *names[] = {"percent", "charging"};
        Value values[] = {value_integer(battery.percentage), value_bool(battery.charging)};
        return named_values(vm, frame, names, values, 2, result);
    }
    case NATIVE_SYSTEM_GET_CLIPBOARD: {
        FileBytes bytes = {0};
        bool has_text;
        int failure = platform_clipboard_read(&bytes, &has_text);
        if (failure) {
            return platform_error(vm, frame, operation, failure);
        }
        if (!has_text) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        Text text = {(const char *)bytes.data, bytes.count};
        bool ok = valid_utf8(text) ? owned_string(vm, frame, text, result) :
                                   platform_error(vm, frame, operation, EILSEQ);
        free(bytes.data);
        return ok;
    }
    case NATIVE_SYSTEM_SET_CLIPBOARD: {
        int failure = platform_clipboard_write(value_string_text(args[0].value));
        return !failure || platform_error(vm, frame, operation, failure);
    }
    case NATIVE_SYSTEM_OPEN_URL: case NATIVE_SYSTEM_OPEN_FOLDER: {
        Text input = value_string_text(args[0].value);
        char *target = NULL;
        bool directory = operation == NATIVE_SYSTEM_OPEN_FOLDER;
        if (directory) {
            const char *failure = path_project(vm->program->root, input, &target);
            if (failure) {
                return runtime_error(vm, frame, failure);
            }
            FileInfo info;
            int status = vfs_writable(&vm->vfs, target) ? file_info(target, &info) : ENOTSUP;
            if (status || info.kind != FILE_DIRECTORY) {
                free(target);
                return platform_error(vm, frame, operation, status ? status : ENOTDIR);
            }
        } else {
            if (!platform_url(input)) {
                return runtime_error(vm, frame, "system.open_url requires an absolute URL without whitespace");
            }
            target = path_combine("", input);
            if (!target) {
                return runtime_error(vm, frame, "out of memory copying URL");
            }
        }
        int failure = platform_open(&vm->host_processes, target, directory);
        free(target);
        return !failure || platform_error(vm, frame, operation, failure);
    }
    case NATIVE_SYSTEM_EXIT: {
        if (vm->options->test) {
            return runtime_error(vm, frame, "system.exit is unavailable during blit test");
        }
        int64_t code = optional_integer(args[0]);
        if (code < 0 || code > 255) {
            return runtime_error(vm, frame, "exit status must be within 0..255");
        }
        if (!vm->exit_requested) {
            vm->exit_requested = true;
            vm->exit_code = (int)code;
        }
        return true;
    }
    case NATIVE_SYSTEM_NOTIFY: {
        const char *failure = graphics_notify(vm->graphics, args[0].bound && args[0].value.as.boolean);
        return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "system.notify: %s", failure);
    }
    case NATIVE_SYSTEM_SCREENSHOT: {
        Image *image;
        const char *failure = graphics_screenshot(vm->graphics, &image);
        return failure ? vm_error(vm, frame, active_span(frame), "BL5001", "system.screenshot: %s", failure)
                       : own_image(vm, frame, image, result);
    }
    default: return runtime_error(vm, frame, "invalid system operation");
    }
}

static bool nonnegative_int_pair(const Slot *args, int *width, int *height)
{
    int64_t w = args[0].value.as.integer;
    int64_t h = args[1].value.as.integer;
    if (w < 0 || h < 0 || w > INT_MAX || h > INT_MAX) {
        return false;
    }
    *width = (int)w;
    *height = (int)h;
    return true;
}

static char *window_title_text(Slot arg)
{
    Text title = arg.bound ? value_string_text(arg.value) : text_from_cstr("Blit");
    return valid_utf8(title) && !memchr(title.data, 0, title.length) ? path_combine("", title) : NULL;
}

static SDL_DisplayID monitor_id(Value value)
{
    int64_t id = value.as.integer;
    return id > 0 && (uint64_t)id <= UINT32_MAX ? (SDL_DisplayID)id : 0;
}

static const char *poll_platform(Vm *vm, bool *open)
{
    bool video = vm->monitor_video_started || graphics_is_open(vm->graphics);
    if (!video) {
        vm->video_events.monitors.count = 0;
        vm->video_events.window.count = 0;
    }
    VideoEvents *events = video ? &vm->video_events : NULL;
    if (vm->input_trace.mode == INPUT_TRACE_OFF) {
        return graphics_poll(vm->graphics, vm->input, events, open);
    }
    uint64_t now = 0;
    if (vm->input_trace.mode == INPUT_TRACE_RECORD && !scheduler_now(vm, &now)) {
        return "cannot read input recording clock";
    }
    return graphics_poll_traced(vm->graphics, vm->input, events, open, &vm->input_trace, now);
}

static const char *vm_mouse(Vm *vm, Vec2 *point)
{
    if (vm->input_trace.mode == INPUT_TRACE_REPLAY) {
        *point = vm->input_trace.has_position ? vm->input_trace.position : (Vec2){0};
        return NULL;
    }
    return graphics_mouse(vm->graphics, point);
}

static Value monitor_measurement(float value)
{
    return isfinite(value) && value > 0 ? (Value){VALUE_FLOAT, {.decimal = value}} : (Value){.kind = VALUE_NIL};
}

static Value monitor_rect(SDL_Rect bounds)
{
    return (Value){VALUE_RECT, {.rect = {bounds.x, bounds.y, bounds.w, bounds.h}}};
}

static Value monitor_resolution(const SDL_DisplayMode *mode)
{
    if (!mode || mode->w <= 0 || mode->h <= 0 || !isfinite(mode->pixel_density) || mode->pixel_density <= 0) {
        return (Value){.kind = VALUE_NIL};
    }
    return value_vec2(round(mode->w * (double)mode->pixel_density), round(mode->h * (double)mode->pixel_density));
}

static bool monitor_list(Vm *vm, const Frame *frame, NativeId operation, Value *result)
{
    int count = 0;
    SDL_DisplayID *ids = vm->monitor_video_started ? SDL_GetDisplays(&count) : NULL;
    if (operation == NATIVE_MONITOR_COUNT) {
        SDL_free(ids);
        *result = value_integer(count);
        return true;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_INT, 0, frame->id, site, result);
    if (status == HEAP_OK) {
        status = heap_array_reserve(&vm->heap, *result, (size_t)count);
        for (int i = 0; status == HEAP_OK && i < count; ++i) {
            status = heap_array_add(&vm->heap, *result, value_integer(ids[i]), false);
        }
        if (status != HEAP_OK) {
            heap_free(&vm->heap, *result);
        }
    }
    SDL_free(ids);
    return check_heap(vm, frame, span, status);
}

static bool monitor_modes(Vm *vm, const Frame *frame, SDL_DisplayID id, Value *result)
{
    int count;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(id, &count);
    if (!modes) {
        return true;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        SDL_free(modes);
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, (size_t)count);
    for (int i = 0; status == HEAP_OK && i < count; ++i) {
        const SDL_DisplayMode *mode = modes[i];
        const Value nil = {.kind = VALUE_NIL};
        static const char *const keys[] = {
            "width", "height", "size", "refresh_rate", "refresh_numerator", "refresh_denominator", "pixel_density",
        };
        Value values[] = {value_integer(mode->w), value_integer(mode->h), monitor_resolution(mode),
                          monitor_measurement(mode->refresh_rate),
                          mode->refresh_rate_numerator > 0 ? value_integer(mode->refresh_rate_numerator) : nil,
                          mode->refresh_rate_denominator > 0 ? value_integer(mode->refresh_rate_denominator) : nil,
                          monitor_measurement(mode->pixel_density)};
        Value item;
        if (!named_values(vm, frame, keys, values, sizeof values / sizeof *values, &item)) {
            heap_free(&vm->heap, *result);
            SDL_free(modes);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, item, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, item);
        }
    }
    SDL_free(modes);
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool monitor_info(Vm *vm, const Frame *frame, SDL_DisplayID id, Value *result)
{
    const Value nil = {.kind = VALUE_NIL};
    Value name = nil;
    const char *label = SDL_GetDisplayName(id);
    if (label && !owned_string(vm, frame, text_from_cstr(label), &name)) {
        return false;
    }
    SDL_Rect bounds, usable;
    bool has_bounds = SDL_GetDisplayBounds(id, &bounds);
    bool has_usable = SDL_GetDisplayUsableBounds(id, &usable);
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(id);
    SDL_PropertiesID properties = SDL_GetDisplayProperties(id);
    bool has_hdr = properties && SDL_HasProperty(properties, SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN);
    SDL_DisplayOrientation orientation = SDL_GetCurrentDisplayOrientation(id);
    static const char *const keys[] = {
        "id", "name", "primary", "position", "size", "desktop_size", "bounds", "usable_bounds",
        "refresh_rate", "scale", "pixel_density", "orientation", "hdr", "manufacturer", "model", "physical_size_mm",
    };
    const Value values[] = {
        value_integer(id), name, value_bool(id == SDL_GetPrimaryDisplay()),
        has_bounds ? value_vec2(bounds.x, bounds.y) : nil, monitor_resolution(mode),
        has_bounds ? value_vec2(bounds.w, bounds.h) : nil,
        has_bounds ? monitor_rect(bounds) : nil, has_usable ? monitor_rect(usable) : nil,
        mode ? monitor_measurement(mode->refresh_rate) : nil, monitor_measurement(SDL_GetDisplayContentScale(id)),
        mode ? monitor_measurement(mode->pixel_density) : nil, {VALUE_ENUM, {.enumeration = {TYPE_MONITOR_ORIENTATION, orientation}}},
        has_hdr ? value_bool(SDL_GetBooleanProperty(properties, SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false)) : nil,
        nil, nil, nil,
    };
    bool ok = named_values(vm, frame, keys, values, sizeof values / sizeof *values, result);
    value_release(name);
    return ok;
}

static bool monitor_events(Vm *vm, const Frame *frame, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    const MonitorChanges *changes = &vm->video_events.monitors;
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, changes->count);
    for (size_t i = 0; status == HEAP_OK && i < changes->count; ++i) {
        const MonitorChange change = changes->data[i];
        static const char *const keys[] = {"kind", "id"};
        Value values[] = {{VALUE_ENUM, {.enumeration = {TYPE_MONITOR_EVENT_KIND, change.kind}}},
                          value_integer(change.id)};
        Value item;
        if (!named_values(vm, frame, keys, values, sizeof values / sizeof *values, &item)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, item, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, item);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_monitor(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (!vm->monitor_video_started) {
        vm->monitor_video_started = graphics_start_video();
    }
    if (operation == NATIVE_MONITOR_COUNT || operation == NATIVE_MONITOR_LIST) {
        return monitor_list(vm, frame, operation, result);
    }
    if (operation == NATIVE_MONITOR_POLL) {
        *result = value_bool(vm->monitor_video_started);
        if (vm->monitor_video_started && !vm->automatic_frames) {
            bool open;
            const char *failure = poll_platform(vm, &open);
            return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "monitor.poll: %s", failure);
        }
        return true;
    }
    if (operation == NATIVE_MONITOR_EVENTS) {
        return monitor_events(vm, frame, result);
    }
    *result = (Value){.kind = VALUE_NIL};
    if (operation == NATIVE_MONITOR_PRIMARY) {
        SDL_DisplayID primary = vm->monitor_video_started ? SDL_GetPrimaryDisplay() : 0;
        if (primary) {
            *result = value_integer(primary);
        }
        return true;
    }
    SDL_DisplayID id = monitor_id(args[0].value);
    bool connected = vm->monitor_video_started && id && SDL_GetDesktopDisplayMode(id);
    if (operation == NATIVE_MONITOR_CONNECTED) {
        *result = value_bool(connected);
    }
    if (!connected || operation == NATIVE_MONITOR_CONNECTED) {
        return true;
    }
    switch (operation) {
    case NATIVE_MONITOR_NAME: {
        const char *label = SDL_GetDisplayName(id);
        return !label || owned_string(vm, frame, text_from_cstr(label), result);
    }
    case NATIVE_MONITOR_POSITION: case NATIVE_MONITOR_BOUNDS: case NATIVE_MONITOR_USABLE_BOUNDS: {
        SDL_Rect bounds;
        bool ok = operation == NATIVE_MONITOR_USABLE_BOUNDS ? SDL_GetDisplayUsableBounds(id, &bounds)
                                                           : SDL_GetDisplayBounds(id, &bounds);
        if (ok) {
            *result = operation == NATIVE_MONITOR_POSITION ? value_vec2(bounds.x, bounds.y)
                                                          : monitor_rect(bounds);
        }
        return true;
    }
    case NATIVE_MONITOR_SIZE: case NATIVE_MONITOR_REFRESH_RATE: {
        const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(id);
        if (mode) {
            *result = operation == NATIVE_MONITOR_SIZE ? monitor_resolution(mode) : monitor_measurement(mode->refresh_rate);
        }
        return true;
    }
    case NATIVE_MONITOR_SCALE:
        *result = monitor_measurement(SDL_GetDisplayContentScale(id));
        return true;
    case NATIVE_MONITOR_MODES: return monitor_modes(vm, frame, id, result);
    case NATIVE_MONITOR_INFO: return monitor_info(vm, frame, id, result);
    default: return runtime_error(vm, frame, "invalid monitor operation");
    }
}

static ViewportMode window_scale(const Slot *scale, bool version_3)
{
    ViewportMode mode = scale->bound ? (ViewportMode)scale->value.as.enumeration.integer : VIEWPORT_FIT;
    return version_3 && mode == VIEWPORT_PIXEL_PERFECT ? VIEWPORT_V3_PIXEL_PERFECT : mode;
}

static bool window_create(Vm *vm, const Frame *frame, const Slot *args, bool version_3)
{
    if (!input_create(&vm->input)) {
        return runtime_error(vm, frame, "out of memory initializing window input");
    }
    WindowConfig config = {
        .mode = window_scale(&args[5], version_3),
        .hidden = args[6].bound && args[6].value.as.boolean,
        .resizable = !args[7].bound || args[7].value.as.boolean,
        .high_dpi = !args[8].bound || args[8].value.as.boolean,
        .vsync = !args[9].bound || args[9].value.as.boolean,
        .has_filter = args[10].bound,
        .filter = args[10].bound ? (ViewportFilter)args[10].value.as.enumeration.integer : VIEWPORT_FILTER_NEAREST,
    };
    if (!nonnegative_int_pair(args, &config.width, &config.height) ||
        !nonnegative_int_pair((Slot[]){args[3].bound ? args[3] : args[0], args[4].bound ? args[4] : args[1]},
                          &config.logical_width, &config.logical_height)) {
        return runtime_error(vm, frame, "window dimensions exceed the supported range");
    }
    char *title = window_title_text(args[2]);
    if (!title) {
        return runtime_error(vm, frame, "cannot copy window title, expected UTF-8 without zero bytes");
    }
    config.title = title;
    char failure[256];
    bool opened = graphics_open(&vm->graphics, &config, failure, sizeof failure);
    free(title);
    if (!opened) {
        return vm_error(vm, frame, active_span(frame), "BL5001", "window.create: %s", failure);
    }
    vm->last_present = 0;
    vm->stats.has_present = false;
    vm->stats.frame_ns = 0;
    vm->stats.current = vm->stats.last = (PhaseTimes){0};
    Profiler *profile = vm->options->profile;
    graphics_render_metrics(vm->graphics, profile ? &profile->render : vm->stats.enabled ? &vm->stats.render : NULL);
    if (profile) {
        graphics_metrics(vm->graphics, &profile->graphics);
        profiler_begin_window(profile, vm->graphics);
    }
    return true;
}

static bool window_present(Vm *vm, const Frame *frame, bool manual)
{
    bool pace = true;
#ifdef __EMSCRIPTEN__
    pace = !vm->browser_frames;
    if (manual && !vm->virtual_time) {
        runtime_clock_wait_frame();
    }
#endif
    uint64_t interval = graphics_frame_interval(vm->graphics);
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return runtime_error(vm, frame, "cannot read frame clock");
    }
    if (pace && interval && vm->last_present && !vm->virtual_time && now - vm->last_present < interval) {
        if (interval > UINT64_MAX - vm->last_present || !runtime_clock_sleep_until(vm->last_present + interval) ||
            !scheduler_now(vm, &now)) {
            return runtime_error(vm, frame, "cannot wait on frame clock");
        }
    }
    CpuMark mark = begin_measurement(&vm->stats);
    const char *failure = graphics_present(vm->graphics);
    if (failure) {
        return vm_error(vm, frame, active_span(frame), "BL5001", "window.present: %s", failure);
    }
    vm->last_present = now;
    measure_phase(&vm->stats, mark, PHASE_DRAW);
    measure_present(&vm->stats);
    if (vm->options->profile) {
        profiler_frame(vm->options->profile, vm->graphics, &vm->heap);
    }
    if (manual) {
        interval = interval ? interval : FRAME_NANOSECONDS;
        if (vm->virtual_time) {
            if (interval > UINT64_MAX - vm->clock) {
                return runtime_error(vm, frame, "frame clock range exceeded");
            }
            vm->clock += interval;
        }
        if (!scheduler_now(vm, &now)) {
            return runtime_error(vm, frame, "cannot read frame clock");
        }
        game_clock_frame(&vm->game_clock);
        service_asset_watches(vm, now);
    }
    return true;
}

static bool window_mode_request(Graphics *graphics, const Slot *args)
{
    WindowMode mode = (WindowMode)args[0].value.as.enumeration.integer;
    SDL_DisplayID display = args[1].bound ? monitor_id(args[1].value) : 0;
    if ((args[1].bound && (!display || mode == WINDOW_MODE_WINDOWED)) ||
        (mode != WINDOW_MODE_FULLSCREEN && (args[2].bound || args[3].bound || args[4].bound))) {
        return false;
    }
    int width = 0, height = 0;
    if (args[2].bound || args[3].bound) {
        if (!args[2].bound || !args[3].bound || !nonnegative_int_pair(args + 2, &width, &height) || !width || !height) {
            return false;
        }
    }
    double rate = args[4].bound ? args[4].value.as.decimal : 0.0;
    if (args[4].bound && !(rate >= FLT_TRUE_MIN && rate <= FLT_MAX)) {
        return false;
    }
    return graphics_set_mode(graphics, mode, display, width, height, (float)rate);
}

static bool window_events(Vm *vm, const Frame *frame, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t count = vm->video_events.window.count;
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        const WindowChange *change = &vm->video_events.window.data[i];
        const Value nil = {.kind = VALUE_NIL};
        bool resized = change->kind == WINDOW_RESIZED || change->kind == WINDOW_PIXEL_SIZE_CHANGED;
        static const char *const keys[] = {"kind", "size", "id"};
        const Value values[] = {
            {VALUE_ENUM, {.enumeration = {TYPE_WINDOW_EVENT_KIND, change->kind}}},
            resized ? value_vec2(change->width, change->height) : nil,
            change->id ? value_integer(change->id) : nil,
        };
        Value item;
        if (!named_values(vm, frame, keys, values, sizeof values / sizeof *values, &item)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, item, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, item);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_window(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Graphics *graphics = vm->graphics;
    const char *failure = NULL;
    switch (operation) {
    case NATIVE_WINDOW_CREATE: case NATIVE_V3_WINDOW_CREATE:
        if (vm->options->test) {
            return runtime_error(vm, frame, "window.create is unavailable during headless blit test");
        }
        return window_create(vm, frame, args, operation == NATIVE_V3_WINDOW_CREATE);
    case NATIVE_WINDOW_CLOSE: {
        failure = graphics_close(graphics);
        const char *close_input = input_window_closed(vm->input);
        if (!failure) {
            failure = close_input;
        }
        break;
    }
    case NATIVE_WINDOW_IS_OPEN: *result = value_bool(graphics_is_open(graphics)); return true;
    case NATIVE_WINDOW_POLL: {
        bool open = graphics_is_open(graphics);
        if (!vm->automatic_frames) {
            failure = poll_platform(vm, &open);
        }
        *result = value_bool(open);
        break;
    }
    case NATIVE_WINDOW_PRESENT:
        if (vm->automatic_frames) {
            return runtime_error(vm, frame, "window.present is reserved for manual loops");
        }
        return window_present(vm, frame, true);
    case NATIVE_WINDOW_SIZE: case NATIVE_WINDOW_PIXEL_SIZE: case NATIVE_WINDOW_MOUSE: {
        if (operation == NATIVE_WINDOW_MOUSE && !scene_input_enabled(frame)) {
            *result = value_vec2(0, 0);
            return true;
        }
        Vec2 point;
        failure = operation == NATIVE_WINDOW_MOUSE ? vm_mouse(vm, &point)
            : graphics_window_size(graphics, operation == NATIVE_WINDOW_PIXEL_SIZE, &point);
        if (!failure) {
            *result = value_vec2(point.x, point.y);
        }
        break;
    }
    case NATIVE_WINDOW_LOGICAL_SIZE: case NATIVE_WINDOW_VIEWPORT: case NATIVE_WINDOW_TO_LOGICAL:
    case NATIVE_WINDOW_TO_PIXELS: case NATIVE_WINDOW_CONTAINS: {
        Viewport viewport;
        failure = graphics_viewport(graphics, &viewport);
        if (failure) {
            break;
        }
        if (operation == NATIVE_WINDOW_VIEWPORT) {
            *result = (Value){VALUE_RECT, {.rect = viewport.frame}};
        } else if (operation == NATIVE_WINDOW_CONTAINS) {
            *result = value_bool(viewport_contains(&viewport, args[0].value.as.vec2));
        } else {
            Vec2 point = operation == NATIVE_WINDOW_LOGICAL_SIZE ?
                (Vec2){viewport.logical_width, viewport.logical_height} : operation == NATIVE_WINDOW_TO_LOGICAL ?
                viewport_from_pixels(&viewport, args[0].value.as.vec2) :
                viewport_to_pixels(&viewport, args[0].value.as.vec2);
            if (!isfinite(point.x) || !isfinite(point.y)) {
                return runtime_error(vm, frame, "viewport coordinate exceeds the supported range");
            }
            *result = value_vec2(point.x, point.y);
        }
        break;
    }
    case NATIVE_WINDOW_SET_VIEWPORT: case NATIVE_V3_WINDOW_SET_VIEWPORT: case NATIVE_WINDOW_RESIZE:
    case NATIVE_WINDOW_SET_MINIMUM_SIZE: case NATIVE_WINDOW_SET_MAXIMUM_SIZE: {
        int width, height;
        if (!nonnegative_int_pair(args, &width, &height)) {
            return runtime_error(vm, frame, "window dimensions exceed the supported range");
        }
        if (operation == NATIVE_WINDOW_SET_VIEWPORT || operation == NATIVE_V3_WINDOW_SET_VIEWPORT) {
            ViewportMode mode = window_scale(&args[2], operation == NATIVE_V3_WINDOW_SET_VIEWPORT);
            failure = graphics_set_viewport(graphics, width, height, mode);
            if (!failure && args[3].bound &&
                !graphics_set_viewport_filter(graphics, (ViewportFilter)args[3].value.as.enumeration.integer)) {
                failure = "invalid viewport filter";
            }
        } else if (operation == NATIVE_WINDOW_RESIZE) {
            failure = graphics_resize(graphics, width, height);
        } else {
            failure = graphics_set_size_limit(graphics, operation == NATIVE_WINDOW_SET_MAXIMUM_SIZE, width, height);
        }
        break;
    }
    case NATIVE_WINDOW_SET_TITLE: {
        char *title = window_title_text(args[0]);
        if (!title) {
            return runtime_error(vm, frame, "cannot copy window title, expected UTF-8 without zero bytes");
        }
        failure = graphics_set_title(graphics, title);
        free(title);
        break;
    }
    case NATIVE_WINDOW_SET_FULLSCREEN:
        *result = value_bool(!graphics_set_fullscreen(graphics, args[0].value.as.boolean));
        return true;
    case NATIVE_WINDOW_SET_BORDERLESS:
        *result = value_bool(!graphics_set_borderless(graphics, args[0].value.as.boolean));
        return true;
    case NATIVE_WINDOW_SET_VSYNC:
        *result = value_bool(!graphics_set_vsync(graphics, args[0].value.as.boolean));
        return true;
    case NATIVE_WINDOW_MONITOR: {
        uint32_t id = graphics_monitor(graphics);
        *result = id ? value_integer(id) : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_WINDOW_SET_MONITOR: {
        SDL_DisplayID id = monitor_id(args[0].value);
        *result = value_bool(id && !graphics_set_monitor(graphics, id));
        return true;
    }
    case NATIVE_WINDOW_SET_LETTERBOX: failure = graphics_set_letterbox(graphics, args[0].value.as.color); break;
    case NATIVE_WINDOW_SET_FPS_CAP: failure = graphics_set_fps_cap(graphics, args[0].value.as.decimal); break;
    case NATIVE_WINDOW_SET_ICON: {
        Image *image;
        if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, args[0].value, &image))) {
            return false;
        }
        *result = value_bool(!graphics_icon(graphics, image));
        return true;
    }
    case NATIVE_WINDOW_FOCUSED: case NATIVE_WINDOW_MINIMIZED: case NATIVE_WINDOW_MAXIMIZED: {
        SDL_WindowFlags flag = operation == NATIVE_WINDOW_FOCUSED ? SDL_WINDOW_INPUT_FOCUS :
                               operation == NATIVE_WINDOW_MINIMIZED ? SDL_WINDOW_MINIMIZED : SDL_WINDOW_MAXIMIZED;
        *result = value_bool((graphics_window_flags(graphics) & flag) != 0);
        return true;
    }
    case NATIVE_WINDOW_POSITION: {
        Vec2 point;
        *result = graphics_window_position(graphics, &point) ? value_vec2(point.x, point.y) : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_WINDOW_SET_POSITION:
        *result = value_bool(graphics_set_position(graphics, args[0].value.as.vec2));
        return true;
    case NATIVE_WINDOW_MINIMIZE: case NATIVE_WINDOW_MAXIMIZE: case NATIVE_WINDOW_RESTORE:
        *result = value_bool(graphics_window_request(graphics, (WindowRequest)(operation - NATIVE_WINDOW_MINIMIZE)));
        return true;
    case NATIVE_WINDOW_GET_MODE: {
        WindowMode mode;
        *result = graphics_window_mode(graphics, &mode) ? (Value){VALUE_ENUM, {.enumeration = {TYPE_WINDOW_MODE, mode}}}
                                                       : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_WINDOW_SET_MODE:
        *result = value_bool(window_mode_request(graphics, args));
        return true;
    case NATIVE_WINDOW_DEFER_CLOSE:
        *result = value_bool(graphics_defer_close(graphics, args[0].value.as.boolean));
        return true;
    case NATIVE_WINDOW_EVENTS: return window_events(vm, frame, result);
    case NATIVE_WINDOW_GET_FILTER: {
        ViewportFilter filter;
        *result = graphics_viewport_filter(graphics, &filter) ? (Value){VALUE_ENUM, {.enumeration = {TYPE_WINDOW_FILTER, filter}}}
                                                              : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_WINDOW_SET_FILTER:
        *result = value_bool(graphics_set_viewport_filter(graphics, (ViewportFilter)args[0].value.as.enumeration.integer));
        return true;
    case NATIVE_WINDOW_GET_SCALE: case NATIVE_WINDOW_GET_VSYNC: case NATIVE_WINDOW_GET_FPS_CAP: {
        WindowPresentation presentation;
        if (!graphics_window_presentation(graphics, &presentation)) {
            *result = (Value){.kind = VALUE_NIL};
        } else if (operation == NATIVE_WINDOW_GET_SCALE) {
            *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_WINDOW_SCALE, presentation.scale}}};
        } else if (operation == NATIVE_WINDOW_GET_VSYNC) {
            *result = value_bool(presentation.vsync);
        } else {
            *result = (Value){VALUE_FLOAT, {.decimal = presentation.fps_cap}};
        }
        return true;
    }
    case NATIVE_WINDOW_VIEWPORT_SCALE: {
        Viewport viewport;
        *result = graphics_is_open(graphics) && !graphics_viewport(graphics, &viewport) ?
                  value_vec2(viewport.scale.x, viewport.scale.y) : (Value){.kind = VALUE_NIL};
        return true;
    }
    default: return runtime_error(vm, frame, "invalid window operation");
    }
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "window.%s: %s",
                                natives[operation].name.data, failure);
}

static bool apply_draw_camera(Vm *vm, const Frame *frame)
{
    const char *failure = graphics_set_camera(vm->graphics, heap_camera(&vm->heap, vm->active_camera));
    return !failure || runtime_error(vm, frame, failure);
}

static bool native_draw(Vm *vm, const Frame *frame, NativeId operation, const Slot *args)
{
    if (!apply_draw_camera(vm, frame)) {
        return false;
    }
    Graphics *graphics = vm->graphics;
    const char *failure;
    switch (operation) {
    case NATIVE_DRAW_CLEAR: failure = graphics_clear(graphics, args[0].value.as.color); break;
    case NATIVE_DRAW_PIXEL: failure = draw_pixel(graphics, args[0].value.as.vec2, args[1].value.as.color); break;
    case NATIVE_DRAW_LINE:
        failure = draw_line(graphics, args[0].value.as.vec2, args[1].value.as.vec2,
                            args[3].bound ? args[3].value.as.decimal : 1, args[2].value.as.color);
        break;
    case NATIVE_DRAW_RECT:
        failure = draw_rect(graphics, args[0].value.as.rect, !args[2].bound || args[2].value.as.boolean,
                            args[3].bound ? args[3].value.as.decimal : 1, args[1].value.as.color);
        break;
    case NATIVE_DRAW_TRIANGLE:
        failure = draw_triangle(graphics, args[0].value.as.vec2, args[1].value.as.vec2, args[2].value.as.vec2,
                                !args[4].bound || args[4].value.as.boolean,
                                args[5].bound ? args[5].value.as.decimal : 1, args[3].value.as.color);
        break;
    case NATIVE_DRAW_CIRCLE:
        failure = draw_circle(graphics, args[0].value.as.vec2, args[1].value.as.decimal,
                              !args[3].bound || args[3].value.as.boolean,
                              args[4].bound ? args[4].value.as.decimal : 1, args[2].value.as.color);
        break;
    case NATIVE_DRAW_BLIT: {
        SpriteDraw options = {
            .position = args[1].value.as.vec2,
            .has_region = args[2].bound,
            .region = args[2].bound ? args[2].value.as.rect : (Rect){0},
            .scale = args[3].bound ? args[3].value.as.vec2 : (Vec2){1, 1},
            .rotation = args[4].bound ? args[4].value.as.decimal : 0,
            .origin = args[5].bound ? args[5].value.as.vec2 : (Vec2){0, 0},
            .tint = args[6].bound ? args[6].value.as.color : UINT32_MAX,
            .linear = args[7].bound && args[7].value.as.boolean,
            .has_filter = args[7].bound,
        };
        if (args[0].value.kind == VALUE_CANVAS) {
            Canvas *canvas;
            if (!check_heap(vm, frame, active_span(frame), heap_get_canvas(&vm->heap, args[0].value, &canvas))) {
                return false;
            }
            failure = graphics_blit_canvas(graphics, canvas, &options);
        } else if (args[0].value.kind == VALUE_IMAGE) {
            Image *image;
            if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, args[0].value, &image))) {
                return false;
            }
            failure = graphics_blit_image(graphics, image, &options);
        } else if (args[0].value.kind == VALUE_ANIMATOR) {
            Animator *player;
            if (!check_heap(vm, frame, active_span(frame), heap_get_animator(&vm->heap, args[0].value, &player))) {
                return false;
            }
            Image *image = animation_image(player);
            failure = image ? graphics_blit_image(graphics, image, &options) :
                      animation_editable(animation_definition(player)) ? NULL : "animation instance has no selected clip";
        } else {
            return runtime_error(vm, frame, "draw.blit expects an image, canvas or animation instance");
        }
        break;
    }
    case NATIVE_DRAW_TARGET: {
        Canvas *canvas = NULL;
        if (args[0].value.kind != VALUE_NIL) {
            if (args[0].value.kind != VALUE_CANVAS) {
                return runtime_error(vm, frame, "draw.target expects a canvas or nil");
            }
            if (!check_heap(vm, frame, active_span(frame), heap_get_canvas(&vm->heap, args[0].value, &canvas))) {
                return false;
            }
        }
        failure = graphics_set_target(graphics, canvas);
        break;
    }
    case NATIVE_DRAW_CAMERA:
        if (args[0].value.kind == VALUE_NIL) {
            vm->active_camera = (ObjectHandle){0};
            return true;
        }
        if (args[0].value.kind != VALUE_CAMERA) {
            return runtime_error(vm, frame, "draw.camera expects a camera or nil");
        }
        if (!check_heap(vm, frame, active_span(frame), heap_check(&vm->heap, args[0].value))) {
            return false;
        }
        vm->active_camera = args[0].value.as.object.handle;
        return true;
    case NATIVE_DRAW_TEXT: return native_text(vm, frame, operation, args, NULL);
    default: return runtime_error(vm, frame, "invalid drawing operation");
    }
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "draw.%s: %s",
                                natives[operation].name.data, failure);
}

static bool image_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "image.%s: %s",
                                natives[operation].name.data, failure);
}

static bool own_image(Vm *vm, const Frame *frame, Image *image, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_image(&vm->heap, image, frame->id, site, result);
    if (status != HEAP_OK) {
        image_destroy(image);
    }
    return check_heap(vm, frame, span, status);
}

static bool read_resource(Vm *vm, const Frame *frame, NativeId operation, const char *path, size_t limit, FileBytes *bytes)
{
    int failure = vfs_read_file(&vm->vfs, path, limit, bytes);
    return !failure || file_operation_error(vm, frame, operation, path, failure);
}

static bool image_produce(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    const char *failure = NULL;
    Image *image = NULL;
    if (operation == NATIVE_IMAGE_LOAD) {
        char *path;
        failure = path_project(vm->program->root, value_string_text(args[0].value), &path);
        if (failure) {
            return image_failure(vm, frame, operation, failure);
        }
        FileBytes bytes = {0};
        bool ok = read_resource(vm, frame, operation, path, IMAGE_FILE_LIMIT, &bytes);
        free(path);
        if (ok) {
            failure = image_load(&vm->images, bytes, &image);
        }
        free(bytes.data);
        if (!ok) {
            return false;
        }
    } else if (operation == NATIVE_IMAGE_DECODE) {
        FileBytes bytes = {0};
        if (!check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, args[0].value, &bytes.data, &bytes.count))) {
            return false;
        }
        failure = image_load(&vm->images, bytes, &image);
    } else {
        int width, height;
        if (!nonnegative_int_pair(args, &width, &height)) {
            return image_failure(vm, frame, operation, "image dimensions exceed the supported range");
        }
        if (operation == NATIVE_IMAGE_CREATE) {
            failure = image_create(width, height, args[2].bound ? args[2].value.as.color : 0, &image);
        } else {
            uint8_t *bytes;
            size_t size;
            if (!check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, args[2].value, &bytes, &size))) {
                return false;
            }
            failure = image_from_pixels(width, height, bytes, size, &image);
        }
    }
    return image_failure(vm, frame, operation, failure) && own_image(vm, frame, image, result);
}

static bool image_emit(Vm *vm, const Frame *frame, NativeId operation, Image *image, const Slot *args, Value *result)
{
    int64_t quality = args[2].bound ? args[2].value.as.integer : 90;
    if (quality < 1 || quality > 100) {
        return image_failure(vm, frame, operation, "image quality must be within 1..100");
    }
    ImageFormat format;
    char *path = NULL;
    if (operation == NATIVE_IMAGE_SAVE) {
        const char *failure = path_project(vm->program->root, value_string_text(args[1].value), &path);
        if (failure) {
            return image_failure(vm, frame, operation, failure);
        }
        if (!vfs_writable(&vm->vfs, path)) {
            file_operation_error(vm, frame, operation, path, EROFS);
            free(path);
            return false;
        }
        if (!image_format(path_extension(path), &format)) {
            free(path);
            return image_failure(vm, frame, operation, "expected PNG, JPEG, BMP, or WebP format");
        }
    } else {
        format = (ImageFormat)args[1].value.as.enumeration.integer;
    }
    FileBytes bytes;
    const char *failure = image_encode(image, format, (int)quality, !args[3].bound || args[3].value.as.boolean, &bytes);
    if (failure) {
        free(path);
        return image_failure(vm, frame, operation, failure);
    }
    if (!path) {
        return native_bytes(vm, frame, bytes, result);
    }
    int status = file_replace_bytes(path, bytes.data, bytes.count);
    bool ok = !status || file_operation_error(vm, frame, operation, path, status);
    free(bytes.data);
    free(path);
    return ok;
}

static bool own_colors(Vm *vm, const Frame *frame, const uint32_t *colors, size_t count, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_COLOR, 0, frame->id, site, result);
    if (status == HEAP_OK) {
        status = heap_array_reserve(&vm->heap, *result, count);
        for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
            status = heap_array_add(&vm->heap, *result, (Value){VALUE_COLOR, {.color = colors[i]}}, false);
        }
        if (status != HEAP_OK) {
            heap_free(&vm->heap, *result);
        }
    }
    return check_heap(vm, frame, span, status);
}

static bool image_colors(Vm *vm, const Frame *frame, NativeId operation, Image *image, const Slot *args, Value *result)
{
    int64_t limit = args[1].bound ? args[1].value.as.integer : 256;
    uint32_t *colors = NULL;
    size_t count;
    const char *failure = limit < 1 || limit > 65536 ? "palette color limit must be within 1..65536" :
                          image_palette(image, (size_t)limit, &colors, &count);
    const char *module = operation == NATIVE_IMAGE_PALETTE ? "image" : "blit";
    bool ok = failure ? vm_error(vm, frame, active_span(frame), "BL5001", "%s.palette: %s", module, failure) :
                       own_colors(vm, frame, colors, count, result);
    free(colors);
    return ok;
}

static bool native_image(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation <= NATIVE_IMAGE_FROM_PIXELS) {
        return image_produce(vm, frame, operation, args, result);
    }
    Image *image;
    if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, args[0].value, &image))) {
        return false;
    }
    const char *failure = NULL;
    Image *transformed = NULL;
    switch (operation) {
    case NATIVE_IMAGE_SAVE: case NATIVE_IMAGE_ENCODE: return image_emit(vm, frame, operation, image, args, result);
    case NATIVE_IMAGE_COPY: failure = image_clone(image, &transformed); break;
    case NATIVE_IMAGE_SIZE: {
        ImageView view = image_view(image);
        *result = value_vec2(view.width, view.height);
        return true;
    }
    case NATIVE_IMAGE_PIXELS: {
        FileBytes bytes;
        failure = image_copy_pixels(image, &bytes);
        return image_failure(vm, frame, operation, failure) && native_bytes(vm, frame, bytes, result);
    }
    case NATIVE_IMAGE_GET_PIXEL: case NATIVE_IMAGE_SET_PIXEL: case NATIVE_IMAGE_FLOOD_FILL: {
        int x, y;
        if (!nonnegative_int_pair(args + 1, &x, &y)) {
            return image_failure(vm, frame, operation, "image pixel is out of bounds");
        }
        if (operation == NATIVE_IMAGE_GET_PIXEL) {
            uint32_t color;
            failure = image_get_pixel(image, x, y, &color);
            if (!failure) {
                *result = (Value){VALUE_COLOR, {.color = color}};
            }
        } else if (operation == NATIVE_IMAGE_SET_PIXEL) {
            failure = image_set_pixel(image, x, y, args[3].value.as.color);
        } else {
            size_t count;
            failure = image_flood_fill(image, x, y, args[3].value.as.color, &count);
            *result = value_integer((int64_t)count);
        }
        break;
    }
    case NATIVE_IMAGE_FILL: failure = image_fill(image, args[1].value.as.color); break;
    case NATIVE_IMAGE_REPLACE_COLOR: {
        size_t count;
        failure = image_replace_color(image, args[1].value.as.color, args[2].value.as.color, &count);
        *result = value_integer((int64_t)count);
        break;
    }
    case NATIVE_IMAGE_SLICE: case NATIVE_IMAGE_CROP: case NATIVE_IMAGE_RESIZE: {
        bool resize = operation == NATIVE_IMAGE_RESIZE;
        int x, y, width, height;
        if (!nonnegative_int_pair(args + (resize ? 1 : 3), &width, &height) ||
            (!resize && !nonnegative_int_pair(args + 1, &x, &y))) {
            return image_failure(vm, frame, operation, "image region exceeds the supported range");
        }
        if (resize) {
            failure = image_resize(image, width, height, args[3].bound && args[3].value.as.boolean, &transformed);
        } else if (operation == NATIVE_IMAGE_SLICE) {
            failure = image_slice(image, x, y, width, height, &transformed);
        } else {
            failure = image_crop(image, x, y, width, height, &transformed);
        }
        break;
    }
    case NATIVE_IMAGE_ROTATE:
        failure = image_rotate(image, args[1].value.as.decimal, args[2].bound && args[2].value.as.boolean, &transformed);
        break;
    case NATIVE_IMAGE_FLIP:
        failure = image_flip(image, !args[1].bound || args[1].value.as.boolean,
                             args[2].bound && args[2].value.as.boolean, &transformed);
        break;
    case NATIVE_IMAGE_PALETTE: return image_colors(vm, frame, operation, image, args, result);
    default: return runtime_error(vm, frame, "invalid image operation");
    }
    return image_failure(vm, frame, operation, failure) && (!transformed || own_image(vm, frame, transformed, result));
}

static bool native_canvas(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    Canvas *canvas;
    if (operation == NATIVE_CANVAS_CREATE) {
        if (vm->options->test) {
            return runtime_error(vm, frame, "canvas.create is unavailable during headless blit test");
        }
        int width, height;
        if (!nonnegative_int_pair(args, &width, &height)) {
            return runtime_error(vm, frame, "canvas dimensions exceed the supported range");
        }
        char error[256];
        if (!canvas_create(&vm->graphics, width, height, args[2].bound && args[2].value.as.boolean,
                           &canvas, error, sizeof error)) {
            return vm_error(vm, frame, span, "BL5001", "canvas.create: %s", error);
        }
        graphics_render_metrics(vm->graphics, vm->stats.enabled ? &vm->stats.render : NULL);
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_canvas(&vm->heap, canvas, frame->id, site, result);
        if (status != HEAP_OK) {
            canvas_destroy(canvas);
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_canvas(&vm->heap, args[0].value, &canvas))) {
        return false;
    }
    const char *failure;
    switch (operation) {
    case NATIVE_CANVAS_SIZE: {
        Vec2 size = canvas_size(canvas);
        *result = value_vec2(size.x, size.y);
        return true;
    }
    case NATIVE_CANVAS_RESIZE: {
        int width, height;
        if (!nonnegative_int_pair(args + 1, &width, &height)) {
            return runtime_error(vm, frame, "canvas dimensions exceed the supported range");
        }
        failure = canvas_resize(canvas, width, height);
        break;
    }
    case NATIVE_CANVAS_SET_FILTER:
        canvas_set_filter(canvas, args[1].value.as.boolean);
        return true;
    case NATIVE_CANVAS_TO_IMAGE: {
        Image *image;
        failure = canvas_to_image(canvas, &image);
        if (!failure) {
            return own_image(vm, frame, image, result);
        }
        break;
    }
    default: return runtime_error(vm, frame, "invalid canvas operation");
    }
    return !failure || vm_error(vm, frame, span, "BL5001", "canvas.%s: %s", natives[operation].name.data, failure);
}

static bool native_camera_map(Vm *vm, const Frame *frame, NativeId operation,
                              const Camera *camera, const Slot *args, Value *result)
{
    Vec2 point, size;
    if (operation == NATIVE_CAMERA_MOUSE) {
        if (!scene_input_enabled(frame)) {
            *result = value_vec2(0, 0);
            return true;
        }
        Viewport viewport;
        const char *failure = graphics_viewport(vm->graphics, &viewport);
        if (!failure) {
            failure = vm_mouse(vm, &point);
        }
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
        size = (Vec2){viewport.logical_width, viewport.logical_height};
    } else {
        point = args[1].value.as.vec2;
        if (args[2].bound) {
            size = args[2].value.as.vec2;
        } else if (!graphics_target_size(vm->graphics, &size)) {
            return runtime_error(vm, frame, "camera conversion requires a target size or an active drawing surface");
        }
    }
    CameraTransform transform;
    if (!camera_transform(camera, size, &transform)) {
        return runtime_error(vm, frame, "invalid camera target size");
    }
    Vec2 mapped = operation == NATIVE_CAMERA_WORLD_TO_SCREEN ? camera_world_to_screen(&transform, point)
                                                            : camera_screen_to_world(&transform, point);
    if (!isfinite(mapped.x) || !isfinite(mapped.y)) {
        return runtime_error(vm, frame, "camera coordinate exceeds the supported range");
    }
    *result = value_vec2(mapped.x, mapped.y);
    return true;
}

static bool native_camera(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    if (operation == NATIVE_CAMERA_CREATE) {
        Camera new_camera;
        camera_init(&new_camera);
        new_camera.pixel_snap = args[4].bound && args[4].value.as.boolean;
        if ((args[0].bound && !camera_set_position(&new_camera, args[0].value.as.vec2)) ||
            (args[1].bound && !camera_set_zoom(&new_camera, args[1].value.as.decimal)) ||
            (args[2].bound && !camera_set_rotation(&new_camera, args[2].value.as.decimal)) ||
            (args[3].bound && !camera_set_offset(&new_camera, args[3].value.as.vec2)) ||
            (args[5].bound && !camera_set_smoothing(&new_camera, args[5].value.as.decimal))) {
            return runtime_error(vm, frame, "camera.create received a value outside the supported range");
        }
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span, heap_make_camera(&vm->heap, &new_camera, frame->id, site, result));
    }
    Camera *camera;
    if (!check_heap(vm, frame, span, heap_get_camera(&vm->heap, args[0].value, &camera))) {
        return false;
    }
    bool ok;
    switch (operation) {
    case NATIVE_CAMERA_POSITION: *result = value_vec2(camera->position.x, camera->position.y); return true;
    case NATIVE_CAMERA_OFFSET: *result = value_vec2(camera->offset.x, camera->offset.y); return true;
    case NATIVE_CAMERA_ZOOM: *result = (Value){VALUE_FLOAT, {.decimal = camera->zoom}}; return true;
    case NATIVE_CAMERA_ROTATION: *result = (Value){VALUE_FLOAT, {.decimal = camera->rotation}}; return true;
    case NATIVE_CAMERA_SET_POSITION: ok = camera_set_position(camera, args[1].value.as.vec2); break;
    case NATIVE_CAMERA_SET_OFFSET: ok = camera_set_offset(camera, args[1].value.as.vec2); break;
    case NATIVE_CAMERA_SET_ZOOM: ok = camera_set_zoom(camera, args[1].value.as.decimal); break;
    case NATIVE_CAMERA_SET_ROTATION: ok = camera_set_rotation(camera, args[1].value.as.decimal); break;
    case NATIVE_CAMERA_SET_SMOOTHING: ok = camera_set_smoothing(camera, args[1].value.as.decimal); break;
    case NATIVE_CAMERA_SET_PIXEL_SNAP: camera->pixel_snap = args[1].value.as.boolean; return true;
    case NATIVE_CAMERA_SET_BOUNDS:
        if (!args[1].bound || args[1].value.kind == VALUE_NIL) {
            return camera_set_bounds(camera, NULL);
        }
        if (args[1].value.kind != VALUE_RECT) {
            return runtime_error(vm, frame, "camera bounds require a rectangle or nil");
        }
        ok = camera_set_bounds(camera, &args[1].value.as.rect);
        break;
    case NATIVE_CAMERA_FOLLOW: ok = camera_follow(camera, args[1].value.as.vec2); break;
    case NATIVE_CAMERA_SHAKE:
        ok = camera_shake(camera, args[1].value.as.decimal, args[2].value.as.decimal,
                          args[3].bound ? args[3].value.as.decimal : 18);
        break;
    case NATIVE_CAMERA_UPDATE: ok = camera_update(camera, args[1].value.as.decimal); break;
    case NATIVE_CAMERA_WORLD_TO_SCREEN: case NATIVE_CAMERA_SCREEN_TO_WORLD: case NATIVE_CAMERA_MOUSE:
        return native_camera_map(vm, frame, operation, camera, args, result);
    default: return runtime_error(vm, frame, "invalid camera operation");
    }
    return ok || vm_error(vm, frame, span, "BL5001", "camera.%s received a value outside the supported range",
                          natives[operation].name.data);
}

typedef struct {
    Text text;
    Value flattened;
    TextColorRun *data;
    size_t count;
    size_t capacity;
} StyledText;

static void destroy_styled_text(StyledText *styled)
{
    value_release(styled->flattened);
    free(styled->data);
}

static bool append_style(Vm *vm, const Frame *frame, StyledText *styled, StringBuilder *builder,
                         Value part, TextColorCursor *cursor, size_t *bytes)
{
    TextColorRun run = {.inherited = true};
    Value text = part;
    Span span = active_span(frame);
    if (part.kind == VALUE_DICT) {
        Value provided;
        HeapStatus status = heap_dict_get(&vm->heap, part, value_string(text_from_cstr("text")), &text);
        if (status == HEAP_OK) {
            status = heap_dict_get(&vm->heap, part, value_string(text_from_cstr("color")), &provided);
        }
        if (!check_heap(vm, frame, span, status)) {
            return false;
        }
        if (provided.kind == VALUE_COLOR) {
            run.color = provided.as.color;
            run.inherited = false;
        } else if (provided.kind != VALUE_NIL) {
            return runtime_error(vm, frame, "text run color requires a color value");
        }
    }
    if (value_type(text) != TYPE_STRING) {
        return runtime_error(vm, frame, "text runs require strings or dictionaries containing text");
    }
    Text chunk = value_string_text(text);
    if (chunk.length > 4 * 1024 * 1024 - *bytes) {
        return runtime_error(vm, frame, "text input exceeds the layout limit");
    }
    bool changed;
    if (!text_color_run(cursor, chunk, &run, &changed)) {
        return runtime_error(vm, frame, "text run contains invalid UTF-8");
    }
    if (changed && !VECTOR_PUSH(styled, run)) {
        return runtime_error(vm, frame, "out of memory storing text styles");
    }
    *bytes += chunk.length;
    return string_builder_append(builder, chunk) || runtime_error(vm, frame, "out of memory joining text runs");
}

static bool styled_text(Vm *vm, const Frame *frame, Value input, StyledText *result)
{
    if (value_type(input) == TYPE_STRING) {
        result->text = value_string_text(input);
        return true;
    }
    if (input.kind != VALUE_ARRAY) {
        return runtime_error(vm, frame, "text requires a string or an array of styled runs");
    }
    Span span = active_span(frame);
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, input, &count))) {
        return false;
    }
    StringBuilder builder = {0};
    TextColorCursor cursor = {.last.inherited = true};
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        Value part;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, input, i, &part)) ||
            !append_style(vm, frame, result, &builder, part, &cursor, &bytes)) {
            string_builder_destroy(&builder);
            return false;
        }
    }
    result->flattened = string_builder_finish(&builder);
    result->text = value_string_text(result->flattened);
    return true;
}

static bool native_text(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    bool drawing = operation == NATIVE_DRAW_TEXT;
    const Slot *layout_args = args + (drawing ? 3 : 1);
    const char *operation_name = drawing ? "draw.text" : "font.measure";
    Font *font;
    const char *failure = NULL;
    if (!layout_args[0].bound || layout_args[0].value.kind == VALUE_NIL) {
        failure = font_builtin(&vm->fonts, &font);
    } else if (layout_args[0].value.kind != VALUE_FONT) {
        failure = "font option requires a font or nil";
    } else if (!check_heap(vm, frame, active_span(frame), heap_get_font(&vm->heap, layout_args[0].value, &font))) {
        return false;
    }
    TextLayoutOptions options = {
        .size = layout_args[1].bound ? layout_args[1].value.as.decimal : 0,
        .wrap = layout_args[2].bound ? layout_args[2].value.as.decimal : 0,
        .align = layout_args[3].bound ? (TextAlign)layout_args[3].value.as.enumeration.integer : TEXT_ALIGN_LEFT,
        .spacing = layout_args[4].bound ? layout_args[4].value.as.decimal : 0,
        .line_spacing = layout_args[5].bound ? layout_args[5].value.as.decimal : 0,
        .direction = layout_args[6].bound ? (TextDirection)layout_args[6].value.as.enumeration.integer : TEXT_DIRECTION_AUTO,
    };
    uint32_t color = drawing && args[2].bound ? args[2].value.as.color : UINT32_MAX;
    StyledText styled = {0};
    if (!failure && !styled_text(vm, frame, args[0].value, &styled)) {
        destroy_styled_text(&styled);
        return false;
    }
    TextLayout layout = {0};
    if (!failure) {
        failure = text_layout(font, styled.text, &options, &layout);
    }
    if (!failure && drawing) {
        double outline = args[10].bound ? args[10].value.as.decimal : 0;
        uint32_t outline_color = args[11].bound ? args[11].value.as.color : UINT32_C(0x000000ff);
        Vec2 shadow = args[12].bound ? args[12].value.as.vec2 : (Vec2){0, 0};
        uint32_t shadow_color = args[13].bound ? args[13].value.as.color : UINT32_C(0x0000009f);
        int64_t visible = args[14].bound ? args[14].value.as.integer : INT64_MAX;
        bool sdf = args[15].bound && args[15].value.as.boolean;
        Vec2 origin = args[1].value.as.vec2, target;
        if (!graphics_target_size(vm->graphics, &target)) {
            failure = "no window or canvas is available";
        } else if (!(outline >= 0 && outline <= 16 && fabs(shadow.x) <= 1e6 && fabs(shadow.y) <= 1e6 && visible >= 0)) {
            failure = "text outline, shadow, or visible character count exceeds the supported range";
        } else {
            if (shadow.x != 0 || shadow.y != 0) {
                Vec2 position = {origin.x + shadow.x, origin.y + shadow.y};
                failure = text_draw_styled(vm->graphics, &layout, position, shadow_color, NULL, 0,
                                           UINT32_MAX, (uint64_t)visible, 0, sdf);
            }
            if (!failure && outline > 0) {
                failure = text_draw_styled(vm->graphics, &layout, origin, outline_color, NULL, 0,
                                           UINT32_MAX, (uint64_t)visible, outline, false);
            }
            if (!failure) {
                failure = text_draw_styled(vm->graphics, &layout, origin, color, styled.data, styled.count,
                                           UINT32_MAX, (uint64_t)visible, 0, sdf);
            }
        }
    } else if (!failure) {
        *result = value_vec2(layout.width, layout.height);
    }
    text_layout_destroy(&layout);
    destroy_styled_text(&styled);
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "%s: %s", operation_name, failure);
}

typedef struct {
    Heap *heap;
    Value array;
} FontCells;

static const char *append_font_cell(void *context, Rect bounds, int band_top, int band_height)
{
    (void)band_top;
    (void)band_height;
    FontCells *cells = context;
    if (heap_array_add(cells->heap, cells->array, (Value){VALUE_RECT, {.rect = bounds}}, false) != HEAP_OK)
        return "out of memory storing texture font cells";
    return NULL;
}

static bool native_font(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_FONT_MEASURE) {
        return native_text(vm, frame, operation, args, result);
    }
    Span span = active_span(frame);
    if (operation == NATIVE_FONT_TEXTURE_CELLS) {
        Image *image;
        if (!check_heap(vm, frame, span, heap_get_image(&vm->heap, args[0].value, &image))) return false;
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_array(&vm->heap, TYPE_RECT, 0, frame->id, site, result);
        if (status != HEAP_OK) return check_heap(vm, frame, span, status);
        FontCells cells = {&vm->heap, *result};
        const char *error = font_texture_visit(image, append_font_cell, &cells);
        if (error) {
            heap_free(&vm->heap, *result);
            return runtime_error(vm, frame, error);
        }
        return true;
    }
    const char *failure = NULL;
    Font *produced = NULL;
    bool from_image = operation == NATIVE_FONT_FROM_IMAGE || operation == NATIVE_LEGACY_FONT_FROM_IMAGE;
    bool legacy_texture = operation == NATIVE_LEGACY_FONT_CREATE || operation == NATIVE_LEGACY_FONT_FROM_IMAGE;
    if (operation == NATIVE_FONT_DEFAULT) {
        failure = font_default(&vm->fonts, &produced);
    } else if (operation == NATIVE_FONT_LOAD || operation == NATIVE_FONT_CREATE || from_image || legacy_texture) {
        Image *sheet = NULL;
        bool owned_sheet = false;
        if (from_image) {
            if (!check_heap(vm, frame, span, heap_get_image(&vm->heap, args[0].value, &sheet))) {
                return false;
            }
        } else {
            char *path;
            failure = path_project(vm->program->root, value_string_text(args[0].value), &path);
            if (!failure && operation == NATIVE_FONT_LOAD && texture_font_asset_path(text_from_cstr(path))) {
                int64_t index = args[1].bound ? args[1].value.as.integer : 0;
                failure = index ? "texture font has only one face" :
                    texture_font_asset_load(&vm->vfs, &vm->images, &vm->fonts, path, NULL, &produced);
                free(path);
            } else if (!failure) {
                FileBytes bytes = {0};
                size_t limit = operation == NATIVE_FONT_LOAD ? FONT_FILE_LIMIT : IMAGE_FILE_LIMIT;
                bool ok = read_resource(vm, frame, operation, path, limit, &bytes);
                free(path);
                if (!ok) {
                    free(bytes.data);
                    return false;
                }
                if (operation == NATIVE_FONT_LOAD) {
                    int64_t index = args[1].bound ? args[1].value.as.integer : 0;
                    if (index < 0 || index > 65535) {
                        free(bytes.data);
                        failure = "font face index must be within 0..65535";
                    } else {
                        failure = font_load(&vm->fonts, bytes, (unsigned)index, &produced);
                    }
                } else {
                    failure = image_load(&vm->images, bytes, &sheet);
                    owned_sheet = !failure;
                    free(bytes.data);
                }
            }
        }
        if (!failure && sheet) {
            TextureFontOptions options = {
                .spacing = args[2].bound ? args[2].value.as.decimal : 1,
                .line_spacing = args[3].bound ? args[3].value.as.decimal : 2,
                .legacy_space_width = legacy_texture ? (args[4].bound ? args[4].value.as.decimal : 4) : 0,
            };
            failure = legacy_texture && !(options.legacy_space_width > 0) ? "invalid glyph order or texture font spacing" :
                font_texture(&vm->fonts, sheet, value_string_text(args[1].value), options, &produced);
        }
        if (owned_sheet) {
            image_destroy(sheet);
        }
    } else {
        Font *font;
        if (!check_heap(vm, frame, span, heap_get_font(&vm->heap, args[0].value, &font))) {
            return false;
        }
        if (operation == NATIVE_FONT_COPY) {
            failure = font_clone(font, &produced);
        } else if (operation == NATIVE_FONT_HAS_GLYPH) {
            bool available;
            failure = font_has_glyph(font, value_string_text(args[1].value), &available);
            if (!failure) {
                *result = value_bool(available);
            }
        } else if (operation == NATIVE_FONT_METRICS) {
            FontMetrics metrics;
            failure = font_query_metrics(font, args[1].bound ? args[1].value.as.decimal : 0, &metrics);
            if (!failure) {
                const char *names[] = {"ascent", "descent", "line_height"};
                const Value values[] = {{VALUE_FLOAT, {.decimal = metrics.ascent}},
                                        {VALUE_FLOAT, {.decimal = metrics.descent}},
                                        {VALUE_FLOAT, {.decimal = metrics.advance}}};
                return named_values(vm, frame, names, values, 3, result);
            }
        } else {
            Font *fallback;
            if (!check_heap(vm, frame, span, heap_get_font(&vm->heap, args[1].value, &fallback))) {
                return false;
            }
            failure = font_add_fallback(font, fallback);
        }
    }
    if (failure) {
        return vm_error(vm, frame, span, "BL5001", "font.%s: %s", natives[operation].name.data, failure);
    }
    if (!produced) {
        return true;
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_font(&vm->heap, produced, frame->id, site, result);
    if (status != HEAP_OK) {
        font_destroy(produced);
    }
    return check_heap(vm, frame, span, status);
}

static bool clip_points(Vm *vm, const Frame *frame, Value array, Vec2 *points, size_t *count)
{
    Span span = active_span(frame);
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, array, count))) {
        return false;
    }
    if (*count < 3 || *count > 512) {
        return runtime_error(vm, frame, "blit.push_polygon requires 3..512 points");
    }
    for (size_t i = 0; i < *count; ++i) {
        Value point;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, array, i, &point))) {
            return false;
        }
        if (point.kind != VALUE_VEC2) {
            return runtime_error(vm, frame, "blit.push_polygon requires vec2 points");
        }
        points[i] = point.as.vec2;
    }
    return true;
}

static bool texture_filter(Graphics *graphics, TextureSource source, const Slot *linear)
{
    return linear->bound ? linear->value.as.boolean : graphics_source_linear(graphics, source);
}

static bool native_blit(Vm *vm, const Frame *frame, NativeId operation, const Slot *args)
{
    Graphics *graphics = vm->graphics;
    ClipSpec spec = {0};
    Image *snapshot = NULL;
    const char *failure = NULL;
    Vec2 points[512];
    switch (operation) {
    case NATIVE_BLIT_PUSH_RECT:
        spec.kind = CLIP_RECTANGLE;
        spec.bounds = args[0].value.as.rect;
        spec.feather = args[1].bound ? args[1].value.as.decimal : 0;
        spec.subtract = args[2].bound && args[2].value.as.boolean;
        break;
    case NATIVE_BLIT_PUSH_CIRCLE:
        spec.kind = CLIP_CIRCLE;
        spec.center = args[0].value.as.vec2;
        spec.radius = args[1].value.as.decimal;
        spec.feather = args[2].bound ? args[2].value.as.decimal : 0;
        spec.subtract = args[3].bound && args[3].value.as.boolean;
        break;
    case NATIVE_BLIT_PUSH_POLYGON:
        if (!clip_points(vm, frame, args[0].value, points, &spec.count)) {
            return false;
        }
        spec.kind = CLIP_POLYGON;
        spec.vertices = points;
        spec.feather = args[1].bound ? args[1].value.as.decimal : 0;
        spec.subtract = args[2].bound && args[2].value.as.boolean;
        break;
    case NATIVE_BLIT_PUSH_MASK: {
        spec.kind = CLIP_IMAGE;
        spec.center = args[1].value.as.vec2;
        spec.scale = args[2].bound ? args[2].value.as.vec2 : (Vec2){1, 1};
        spec.rotation = args[3].bound ? args[3].value.as.decimal : 0;
        spec.mode = args[4].bound ? (MaskMode)args[4].value.as.enumeration.integer : MASK_ALPHA;
        spec.opacity = args[5].bound ? args[5].value.as.decimal : 1;
        spec.key = args[6].bound ? args[6].value.as.color : UINT32_MAX;
        spec.subtract = args[7].bound && args[7].value.as.boolean;
        Image *source;
        TextureSource filtering = {0};
        if (args[0].value.kind == VALUE_IMAGE) {
            if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, args[0].value, &source))) {
                return false;
            }
        } else if (args[0].value.kind == VALUE_CANVAS) {
            Canvas *canvas;
            if (!check_heap(vm, frame, active_span(frame), heap_get_canvas(&vm->heap, args[0].value, &canvas))) {
                return false;
            }
            failure = canvas_to_image(canvas, &snapshot);
            filtering.canvas = canvas;
            source = snapshot;
        } else {
            return runtime_error(vm, frame, "blit.push_mask expects an image or canvas");
        }
        if (!failure) {
            spec.image = image_view(source);
            spec.linear = texture_filter(graphics, filtering, &args[8]);
        }
        break;
    }
    case NATIVE_BLIT_POP_CLIP: failure = graphics_pop_clip(graphics); break;
    case NATIVE_BLIT_CLEAR_CLIPS: failure = graphics_clear_clips(graphics); break;
    default: return runtime_error(vm, frame, "invalid blit operation");
    }
    if (!failure && operation <= NATIVE_BLIT_PUSH_MASK) {
        failure = graphics_push_clip(graphics, &spec);
    }
    image_destroy(snapshot);
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "blit.%s: %s",
                                natives[operation].name.data, failure);
}

static bool palette_argument(Vm *vm, const Frame *frame, Value value, uint32_t *colors, size_t *count)
{
    Span span = active_span(frame);
    if (value.kind != VALUE_ARRAY) {
        return runtime_error(vm, frame, "expected a palette array");
    }
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, value, count))) {
        return false;
    }
    if (*count == 0 || *count > PALETTE_LIMIT) {
        return runtime_error(vm, frame, "expected a palette of 1..256 colors");
    }
    for (size_t i = 0; i < *count; ++i) {
        Value color;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, value, i, &color))) {
            return false;
        }
        if (color.kind != VALUE_COLOR) {
            return runtime_error(vm, frame, "palette arrays require color values");
        }
        colors[i] = color.as.color;
    }
    return true;
}

static bool native_palette(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    uint32_t first[PALETTE_LIMIT], second[PALETTE_LIMIT];
    size_t count, other;
    Span span = active_span(frame);
    if (operation == NATIVE_BLIT_PALETTE_LERP) {
        if (!palette_argument(vm, frame, args[0].value, first, &count) ||
            !palette_argument(vm, frame, args[1].value, second, &other)) {
            return false;
        }
        double amount = args[2].value.as.decimal;
        if (count != other || !(amount >= 0 && amount <= 1)) {
            return runtime_error(vm, frame, "palette interpolation requires equal lengths and an amount from 0 through 1");
        }
        for (size_t i = 0; i < count; ++i) {
            first[i] = palette_lerp(first[i], second[i], amount);
        }
        return own_colors(vm, frame, first, count, result);
    }
    Image *source, *output = NULL;
    if (!check_heap(vm, frame, span, heap_get_image(&vm->heap, args[0].value, &source))) {
        return false;
    }
    const char *failure;
    switch (operation) {
    case NATIVE_BLIT_PALETTE:
        return image_colors(vm, frame, operation, source, args, result);
    case NATIVE_BLIT_PALETTE_REPLACE:
        first[0] = args[1].value.as.color;
        second[0] = args[2].value.as.color;
        failure = palette_swap(source, first, second, 1, &output);
        break;
    case NATIVE_BLIT_PALETTE_SWAP:
        if (!palette_argument(vm, frame, args[1].value, first, &count) ||
            !palette_argument(vm, frame, args[2].value, second, &other)) {
            return false;
        }
        failure = count == other ? palette_swap(source, first, second, count, &output) :
                                  "source and destination palettes must have equal lengths";
        break;
    case NATIVE_BLIT_PALETTE_CYCLE:
        if (!palette_argument(vm, frame, args[1].value, first, &count)) {
            return false;
        }
        failure = palette_cycle(source, first, count, args[2].bound ? args[2].value.as.integer : 1, &output);
        break;
    case NATIVE_BLIT_QUANTIZE: {
        const uint32_t *colors = first;
        Value palette = args[1].value;
        int64_t limit;
        if (value_as_integer(palette, &limit)) {
            if (limit < 1 || limit > PALETTE_LIMIT) {
                return runtime_error(vm, frame, "quantization color count must be within 1..256");
            }
            colors = NULL;
            count = (size_t)limit;
        } else if (!palette_argument(vm, frame, palette, first, &count)) {
            return false;
        }
        failure = palette_quantize(source, colors, count, args[2].bound && args[2].value.as.boolean, &output);
        break;
    }
    default: return runtime_error(vm, frame, "invalid palette operation");
    }
    return failure ? vm_error(vm, frame, span, "BL5001", "blit.%s: %s", natives[operation].name.data, failure) :
                     own_image(vm, frame, output, result);
}

static bool texture_source(Vm *vm, const Frame *frame, Value value, TextureSource *source)
{
    Span span = active_span(frame);
    if (value.kind == VALUE_IMAGE) {
        return check_heap(vm, frame, span, heap_get_image(&vm->heap, value, &source->image));
    }
    if (value.kind == VALUE_CANVAS) {
        return check_heap(vm, frame, span, heap_get_canvas(&vm->heap, value, &source->canvas));
    }
    return runtime_error(vm, frame, "effect source must be an image or canvas");
}

static bool texture_point(Vm *vm, const Frame *frame, Value array, size_t index, Vec2 *point)
{
    Value value;
    if (!check_heap(vm, frame, active_span(frame), heap_array_get(&vm->heap, array, index, &value))) {
        return false;
    }
    if (value.kind != VALUE_VEC2) {
        return runtime_error(vm, frame, "texture vertices require vec2 positions and UVs");
    }
    *point = value.as.vec2;
    return true;
}

static bool texture_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "blit.%s: %s",
                                natives[operation].name.data, failure);
}

static bool texture_geometry(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, TextureSource source)
{
    Value positions = args[1].value;
    Span span = active_span(frame);
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, positions, &count))) {
        return false;
    }
    bool mesh = operation == NATIVE_BLIT_MESH;
    TextureDraw options = {.mode = TEXTURE_PLAIN, .tint = UINT32_MAX};
    size_t limit = mesh ? 32766 : 4;
    options.linear = texture_filter(vm->graphics, source, &args[mesh ? 3 : 2]);
    if (args[mesh ? 4 : 3].bound) {
        options.tint = args[mesh ? 4 : 3].value.as.color;
    }
    TexturePoint quad[6];
    TexturePoint *vertices = NULL;
    if (mesh) {
        Value coordinates = args[2].value;
        size_t uv_count;
        if (!check_heap(vm, frame, span, heap_count(&vm->heap, coordinates, &uv_count))) {
            return false;
        }
        if (count != uv_count || !count || count > limit || count % 3) {
            return texture_failure(vm, frame, operation, "mesh requires 3..32766 paired vertices in complete triangles");
        }
        vertices = malloc(count * sizeof *vertices);
        if (!vertices) {
            return runtime_error(vm, frame, "out of memory storing mesh vertices");
        }
        for (size_t i = 0; i < count; ++i) {
            vertices[i].weight = 1;
            if (!texture_point(vm, frame, positions, i, &vertices[i].position) ||
                !texture_point(vm, frame, coordinates, i, &vertices[i].uv)) {
                free(vertices);
                return false;
            }
        }
        options.points = vertices;
        options.count = count;
    } else {
        if (count != limit) {
            return texture_failure(vm, frame, operation, "quad requires four positions in perimeter order");
        }
        Vec2 corners[4];
        for (size_t i = 0; i < 4; ++i) {
            if (!texture_point(vm, frame, positions, i, &corners[i])) {
                return false;
            }
        }
        const char *failure = texture_quad(corners, operation == NATIVE_BLIT_PERSPECTIVE, quad);
        if (failure) {
            return texture_failure(vm, frame, operation, failure);
        }
        options.points = quad;
        options.count = sizeof quad / sizeof quad[0];
    }
    const char *failure = graphics_draw_texture(vm->graphics, source, (TextureSource){0}, &options);
    free(vertices);
    return texture_failure(vm, frame, operation, failure);
}

static bool texture_vector(Vec2 point)
{
    return fabs(point.x) <= 1e6 && fabs(point.y) <= 1e6;
}

static void texture_color(uint32_t color, float *endpoint, bool premultiply)
{
    endpoint[3] = (float)(color & 255) / 255.0f;
    float scale = premultiply ? endpoint[3] : 1.0f;
    for (unsigned i = 0; i < 3; ++i) {
        endpoint[i] = (float)(color >> (24 - 8 * i) & 255) / 255.0f * scale;
    }
}

static bool native_texture(Vm *vm, const Frame *frame, NativeId operation, const Slot *args)
{
    if (!apply_draw_camera(vm, frame)) {
        return false;
    }
    TextureSource source = {0}, map = {0};
    if (operation != NATIVE_BLIT_GRADIENT && !texture_source(vm, frame, args[0].value, &source)) {
        return false;
    }
    if (operation >= NATIVE_BLIT_QUAD && operation <= NATIVE_BLIT_MESH) {
        return texture_geometry(vm, frame, operation, args, source);
    }
    TextureDraw options = {.tint = UINT32_MAX};
    size_t bounds_index = operation == NATIVE_BLIT_GRADIENT ? 0 : operation == NATIVE_BLIT_DISPLACE ? 2 : 1;
    options.bounds = args[bounds_index].value.as.rect;
    float *a = options.parameters[0], *b = options.parameters[1];
    switch (operation) {
    case NATIVE_BLIT_GRADIENT: {
        Vec2 start = args[3].bound ? args[3].value.as.vec2 : (Vec2){0, 0};
        Vec2 end = args[4].bound ? args[4].value.as.vec2 : (Vec2){1, 0};
        double dx = end.x - start.x, dy = end.y - start.y;
        if (!(texture_vector(start) && texture_vector(end) && hypot(dx, dy) >= 1e-6)) {
            return texture_failure(vm, frame, operation, "gradient requires two distinct finite endpoints");
        }
        options.mode = TEXTURE_GRADIENT;
        a[0] = (float)start.x; a[1] = (float)start.y; a[2] = (float)dx; a[3] = (float)dy;
        texture_color(args[1].value.as.color, b, true);
        texture_color(args[2].value.as.color, options.parameters[2], true);
        break;
    }
    case NATIVE_BLIT_REPEAT: {
        Vec2 scale = args[2].bound ? args[2].value.as.vec2 : (Vec2){1, 1};
        Vec2 offset = args[3].bound ? args[3].value.as.vec2 : (Vec2){0, 0};
        if (!texture_vector(scale) || !texture_vector(offset) || fabs(scale.x) < 1e-6 || fabs(scale.y) < 1e-6) {
            return texture_failure(vm, frame, operation, "repeat requires a finite, nonzero scale and finite offset");
        }
        options.mode = TEXTURE_REPEAT;
        options.linear = texture_filter(vm->graphics, source, &args[4]);
        a[0] = (float)scale.x; a[1] = (float)scale.y; a[2] = (float)offset.x; a[3] = (float)offset.y;
        break;
    }
    case NATIVE_BLIT_NINEPATCH: {
        double borders[4];
        for (size_t i = 0; i < 4; ++i) {
            int64_t border = args[i + 2].value.as.integer;
            if (border < 0 || border > 16384) {
                return texture_failure(vm, frame, operation, "ninepatch borders must be within 0..16384");
            }
            borders[i] = (double)border;
        }
        PatchDraw draw = {.bounds = options.bounds, .tint = options.tint, .linear = texture_filter(vm->graphics, source, &args[6])};
        const char *failure = graphics_draw_legacy_ninepatch(vm->graphics, source,
            (Rect){borders[0], borders[1], borders[2], borders[3]}, &draw);
        return texture_failure(vm, frame, operation, failure);
    }
    case NATIVE_BLIT_WAVE: {
        Vec2 amplitude = args[2].value.as.vec2;
        double wavelength = args[3].value.as.decimal;
        double phase = args[4].bound ? args[4].value.as.decimal : 0;
        if (!texture_vector(amplitude) || !(wavelength >= 1e-5 && wavelength <= 1e6) || !isfinite(phase)) {
            return texture_failure(vm, frame, operation, "wave requires finite amplitude and phase and positive wavelength");
        }
        options.mode = TEXTURE_WAVE;
        options.linear = texture_filter(vm->graphics, source, &args[5]);
        a[0] = (float)amplitude.x; a[1] = (float)amplitude.y;
        a[2] = (float)wavelength; a[3] = (float)fmod(phase, 1);
        break;
    }
    case NATIVE_BLIT_DISTORT:
    case NATIVE_BLIT_DISPLACE: {
        bool mapped = operation == NATIVE_BLIT_DISPLACE;
        if (mapped && !texture_source(vm, frame, args[1].value, &map)) {
            return false;
        }
        Vec2 strength = args[mapped ? 3 : 2].value.as.vec2;
        if (!texture_vector(strength)) {
            return texture_failure(vm, frame, operation, "invalid distortion strength");
        }
        const Slot *filter = &args[mapped ? 4 : 3];
        options.mode = mapped ? TEXTURE_DISPLACE : TEXTURE_DISTORT;
        options.linear = texture_filter(vm->graphics, source, filter);
        options.map_linear = !mapped || !args[5].bound || args[5].value.as.boolean;
        a[0] = (float)strength.x; a[1] = (float)strength.y;
        break;
    }
    case NATIVE_BLIT_MODE7: {
        Vec2 origin = args[2].value.as.vec2;
        double height = args[3].value.as.decimal;
        double angle = args[4].bound ? args[4].value.as.decimal : 0;
        double horizon = args[5].bound ? args[5].value.as.decimal : 0;
        double focal = args[6].bound ? args[6].value.as.decimal : 0;
        if (!texture_vector(origin) || !isfinite(angle) || !(height > 0 && height <= 1e6) ||
            !(horizon >= 0 && horizon < 1) || !(focal >= 0 && focal <= 1e6)) {
            return texture_failure(vm, frame, operation, "invalid Mode 7 projection parameters");
        }
        double radians = fmod(angle, 360) * (3.14159265358979323846 / 180);
        options.mode = TEXTURE_MODE7;
        options.linear = texture_filter(vm->graphics, source, &args[7]);
        a[0] = (float)origin.x; a[1] = (float)origin.y; a[2] = (float)height; a[3] = (float)horizon;
        b[0] = (float)(focal > 0 ? focal : fmax(0.001, options.bounds.height * 0.5));
        b[1] = (float)cos(radians); b[2] = (float)sin(radians);
        break;
    }
    default: return runtime_error(vm, frame, "invalid texture operation");
    }
    return texture_failure(vm, frame, operation, graphics_draw_texture(vm->graphics, source, map, &options));
}

static bool configure_tone(Vm *vm, const Frame *frame, NativeId operation, Value value, TextureDraw *options)
{
    options->mode = TEXTURE_TONE;
    for (size_t i = 0; i < 4; ++i) {
        options->parameters[0][i] = 1;
        options->parameters[1][i] = 1;
    }
    if (operation == NATIVE_BLIT_CHANNEL_MASK) {
        texture_color(value.as.color, options->parameters[1], false);
    } else if (operation == NATIVE_BLIT_HUE) {
        if (!isfinite(value.as.decimal)) {
            return texture_failure(vm, frame, operation, "hue rotation must be finite");
        }
        double angle = fmod(value.as.decimal, 360) * (3.14159265358979323846 / 180);
        options->parameters[0][3] = (float)cos(angle);
        options->parameters[2][0] = (float)sin(angle);
    } else {
        double amount = value.as.decimal;
        if (!(amount >= 0 && amount <= 64)) {
            return texture_failure(vm, frame, operation, "tone multiplier must be between 0 and 64");
        }
        options->parameters[0][operation - NATIVE_BLIT_BRIGHTNESS] = (float)amount;
    }
    return true;
}

static bool native_texture_filter(Vm *vm, const Frame *frame, NativeId operation, const Slot *args)
{
    if (operation == NATIVE_BLIT_TRAIL) {
        double retention = args[0].bound ? args[0].value.as.decimal : 0.85;
        const char *failure = retention >= 0 && retention <= 1 ? graphics_trail(vm->graphics, retention) :
                               "retention must be between 0 and 1";
        return texture_failure(vm, frame, operation, failure);
    }
    if (!apply_draw_camera(vm, frame)) {
        return false;
    }
    TextureSource source = {0};
    if (!texture_source(vm, frame, args[0].value, &source)) {
        return false;
    }
    Rect bounds = args[1].value.as.rect;
    TextureDraw options = {
        .bounds = bounds, .tint = UINT32_MAX, .linear = graphics_source_linear(vm->graphics, source),
    };
    float *a = options.parameters[0];
    switch (operation) {
    case NATIVE_BLIT_PIXELATE: {
        Vec2 block = args[2].bound ? args[2].value.as.vec2 : (Vec2){2, 2};
        if (!(block.x >= 1 && block.y >= 1 && block.x <= 16384 && block.y <= 16384)) {
            return texture_failure(vm, frame, operation, "pixel block dimensions must be in 1..16384");
        }
        options.mode = TEXTURE_PIXELATE;
        options.linear = texture_filter(vm->graphics, source, &args[3]);
        a[0] = (float)block.x;
        a[1] = (float)block.y;
        break;
    }
    case NATIVE_BLIT_DISSOLVE: {
        double amount = args[2].value.as.decimal, edge = args[4].bound ? args[4].value.as.decimal : 0;
        if (!(amount >= 0 && amount <= 1 && edge >= 0 && edge <= 1)) {
            return texture_failure(vm, frame, operation, "dissolve amount and edge must be within 0..1");
        }
        uint32_t seed = args[3].bound ? (uint32_t)args[3].value.as.integer : 0;
        options.mode = TEXTURE_DISSOLVE;
        a[0] = (float)amount;
        a[1] = (float)edge;
        a[2] = (float)(seed & 65535);
        a[3] = (float)(seed >> 16);
        texture_color(args[5].bound ? args[5].value.as.color : UINT32_C(0xffcc66ff), options.parameters[1], false);
        break;
    }
    case NATIVE_BLIT_DITHER: {
        int64_t levels = args[2].bound ? args[2].value.as.integer : 2;
        double strength = args[3].bound ? args[3].value.as.decimal : 1;
        if (levels < 2 || levels > 256 || !(strength >= 0 && strength <= 1)) {
            return texture_failure(vm, frame, operation, "dither needs 2..256 levels and strength within 0..1");
        }
        options.mode = TEXTURE_DITHER;
        a[0] = (float)(levels - 1);
        a[1] = (float)strength;
        break;
    }
    case NATIVE_BLIT_BRIGHTNESS: case NATIVE_BLIT_CONTRAST: case NATIVE_BLIT_SATURATION:
    case NATIVE_BLIT_HUE: case NATIVE_BLIT_CHANNEL_MASK:
        if (!configure_tone(vm, frame, operation, args[2].value, &options)) {
            return false;
        }
        break;
    case NATIVE_BLIT_OUTLINE: {
        int64_t radius = args[3].bound ? args[3].value.as.integer : 1;
        if (radius < 1 || radius > 12) {
            return texture_failure(vm, frame, operation, "outline radius must be within 1..12 source pixels");
        }
        bool inner = args[4].bound && args[4].value.as.boolean;
        Vec2 size = graphics_source_size(source);
        double xpad = inner ? 0 : (double)radius * bounds.width / size.x;
        double ypad = inner ? 0 : (double)radius * bounds.height / size.y;
        options.mode = TEXTURE_OUTLINE;
        options.tint = args[2].value.as.color;
        options.bounds = (Rect){bounds.x - xpad, bounds.y - ypad, bounds.width + 2 * xpad, bounds.height + 2 * ypad};
        a[0] = (float)radius;
        a[1] = inner;
        a[2] = inner ? 0 : (float)radius;
        break;
    }
    case NATIVE_BLIT_BLUR: case NATIVE_BLIT_SHADOW: {
        bool shadow = operation == NATIVE_BLIT_SHADOW;
        const Slot *radius_arg = &args[shadow ? 3 : 2];
        int64_t radius = radius_arg->bound ? radius_arg->value.as.integer : 3;
        Vec2 offset = shadow ? (args[2].bound ? args[2].value.as.vec2 : (Vec2){3, 3}) : (Vec2){0, 0};
        if (radius < 0 || radius > 32 || !texture_vector(offset)) {
            return texture_failure(vm, frame, operation, "blur requires radius within 0..32 and a finite offset");
        }
        uint32_t tint = shadow ? (args[4].bound ? args[4].value.as.color : UINT32_C(0x00000080)) : UINT32_MAX;
        return texture_failure(vm, frame, operation,
                               graphics_blur_texture(vm->graphics, source, bounds, (int)radius, offset, shadow, tint));
    }
    default: return runtime_error(vm, frame, "invalid texture filter");
    }
    return texture_failure(vm, frame, operation, graphics_draw_texture(vm->graphics, source, (TextureSource){0}, &options));
}

static bool physics_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "physics.%s: %s",
                                natives[operation].name.data, failure);
}

static bool physics_select_world(Vm *vm, const Frame *frame, NativeId operation, const Slot *arg, PhysicsWorld **world)
{
    if (!arg->bound || arg->value.kind == VALUE_NIL) {
        return physics_failure(vm, frame, operation, physics_world_default(&vm->physics, world));
    }
    return check_heap(vm, frame, active_span(frame), heap_get_physics_world(&vm->heap, arg->value, world));
}

static Value physics_body_value(ObjectHandle body)
{
    return (Value){VALUE_PHYSICS_BODY, {.object = {.handle = body}}};
}

static bool dispatch_physics_contacts(Vm *vm, Frame caller)
{
    if (vm->dispatching_physics) {
        return true;
    }
    vm->dispatching_physics = true;
    bool ok = true;
    Span span = active_span(&caller);
    CallArgument parameters[] = {{.span = span}, {.span = span}};
    CallSite site = {parameters, sizeof parameters / sizeof parameters[0]};
    for (size_t i = 0; ok && i < vm->physics.contact_count && !vm->exit_requested; ++i) {
        PhysicsContact contact = vm->physics.contacts[i];
        Value values[] = {physics_body_value(contact.other), value_bool(contact.sensor)};
        PhysicsBody *other;
        if (heap_get_physics_body(&vm->heap, values[0], &other) == HEAP_OK && physics_body_is_live(other)) {
            ok = dispatch_native_signal(vm, vm->fiber, caller, contact.signal, site, values);
        }
    }
    vm->physics.contact_count = 0;
    vm->dispatching_physics = false;
    return ok;
}

static bool native_physics_world(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    PhysicsWorld *world = NULL;
    if (operation == NATIVE_PHYSICS_WORLD) {
        Vec2 gravity = args[0].bound ? args[0].value.as.vec2 : (Vec2){0, 980};
        double scale = args[1].bound ? args[1].value.as.decimal : 100;
        bool automatic = !args[2].bound || args[2].value.as.boolean;
        if (!physics_failure(vm, frame, operation, physics_world_create(&vm->physics, gravity, scale, automatic, &world))) {
            return false;
        }
        HeapStatus status = heap_make_physics_world(&vm->heap, world, frame->id, site, result);
        if (status != HEAP_OK) {
            physics_world_destroy(world);
        }
        return check_heap(vm, frame, span, status);
    }
    size_t index = operation == NATIVE_PHYSICS_CREATE ? 2 : operation == NATIVE_PHYSICS_GRAVITY ? 0 : 1;
    if (!physics_select_world(vm, frame, operation, &args[index], &world)) {
        return false;
    }
    if (operation == NATIVE_PHYSICS_CREATE) {
        PhysicsBodyOptions options = {
            .position = args[1].value.as.vec2,
            .rotation = args[3].bound ? args[3].value.as.decimal : 0,
            .velocity = args[4].bound ? args[4].value.as.vec2 : (Vec2){0},
            .fixed_rotation = args[5].bound && args[5].value.as.boolean,
            .continuous = args[6].bound && args[6].value.as.boolean,
        };
        PhysicsBody *body = NULL;
        PhysicsBodyKind kind = (PhysicsBodyKind)args[0].value.as.enumeration.integer;
        if (!physics_failure(vm, frame, operation, physics_body_create(world, kind, &options, &body))) {
            return false;
        }
        HeapStatus status = heap_make_physics_body(&vm->heap, body, frame->id, site, result);
        if (status != HEAP_OK) {
            physics_body_destroy(body);
        } else {
            physics_body_bind(body, result->as.object.handle);
        }
        return check_heap(vm, frame, span, status);
    }
    if (operation == NATIVE_PHYSICS_STEP) {
        double seconds = args[0].bound ? args[0].value.as.decimal : 1.0 / 60;
        return physics_failure(vm, frame, operation, physics_world_step(world, seconds)) &&
               dispatch_physics_contacts(vm, *frame);
    }
    bool set = operation == NATIVE_PHYSICS_SET_GRAVITY;
    Vec2 gravity = set ? args[0].value.as.vec2 : (Vec2){0};
    const char *failure = physics_world_gravity(world, &gravity, set);
    if (!failure && !set) {
        *result = value_vec2(gravity.x, gravity.y);
    }
    return physics_failure(vm, frame, operation, failure);
}

static bool physics_shape_points(Vm *vm, const Frame *frame, Value list, size_t minimum, size_t maximum,
                                 Vec2 **points, size_t *count)
{
    Span span = active_span(frame);
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, list, count))) {
        return false;
    }
    if (*count < minimum || *count > maximum) {
        return vm_error(vm, frame, span, "BL5001", "shape requires %zu..%zu vertices", minimum, maximum);
    }
    Vec2 *vertices = malloc(*count * sizeof *vertices);
    if (!vertices) {
        return vm_error(vm, frame, span, "BL0001", "out of memory reading collision shape");
    }
    for (size_t i = 0; i < *count; ++i) {
        Value point;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, list, i, &point))) {
            free(vertices);
            return false;
        }
        if (point.kind != VALUE_VEC2) {
            free(vertices);
            return runtime_error(vm, frame, "shape vertices must be vec2 values");
        }
        vertices[i] = point.as.vec2;
    }
    *points = vertices;
    return true;
}

static bool native_physics_shape(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, PhysicsBody *body)
{
    PhysicsShapeOptions options = {.kind = (PhysicsShapeKind)(operation - NATIVE_PHYSICS_ADD_RECT)};
    const Slot *material = NULL;
    Vec2 *vertices = NULL;
    switch (operation) {
    case NATIVE_PHYSICS_ADD_RECT:
        options.size = args[1].value.as.vec2;
        options.center = args[2].bound ? args[2].value.as.vec2 : (Vec2){0};
        options.angle = args[3].bound ? args[3].value.as.decimal : 0;
        material = args + 4;
        break;
    case NATIVE_PHYSICS_ADD_CIRCLE:
        options.radius = args[1].value.as.decimal;
        options.center = args[2].bound ? args[2].value.as.vec2 : (Vec2){0};
        material = args + 3;
        break;
    case NATIVE_PHYSICS_ADD_CAPSULE:
    case NATIVE_PHYSICS_ADD_LINE:
        options.center = args[1].value.as.vec2;
        options.size = args[2].value.as.vec2;
        if (operation == NATIVE_PHYSICS_ADD_CAPSULE) {
            options.radius = args[3].value.as.decimal;
            material = args + 4;
        } else {
            material = args + 3;
        }
        break;
    case NATIVE_PHYSICS_ADD_POLYGON:
    case NATIVE_PHYSICS_ADD_CHAIN: {
        bool chain = operation == NATIVE_PHYSICS_ADD_CHAIN;
        options.loop = chain && args[2].bound && args[2].value.as.boolean;
        if (!physics_shape_points(vm, frame, args[1].value, chain && !options.loop ? 2 : 3, chain ? 4096 : 8,
                                  &vertices, &options.count)) {
            return false;
        }
        options.points = vertices;
        material = args + 2;
        break;
    }
    default: return runtime_error(vm, frame, "invalid shape operation");
    }
    bool chain = operation == NATIVE_PHYSICS_ADD_CHAIN;
    options.sensor = !chain && material[5].bound && material[5].value.as.boolean;
    options.density = !chain && material[0].bound ? material[0].value.as.decimal : options.sensor ? 0 : 1;
    options.friction = material[1].bound ? material[1].value.as.decimal : 0.6;
    options.bounce = material[2].bound ? material[2].value.as.decimal : 0;
    options.layer = material[3].bound ? (uint64_t)material[3].value.as.integer : 1;
    options.mask = material[4].bound ? (uint64_t)material[4].value.as.integer : UINT64_MAX;
    const char *failure = physics_body_add_shape(body, &options);
    free(vertices);
    return physics_failure(vm, frame, operation, failure);
}

static bool native_physics(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation <= NATIVE_PHYSICS_CREATE) {
        return native_physics_world(vm, frame, operation, args, result);
    }
    PhysicsBody *body;
    if (!check_heap(vm, frame, active_span(frame), heap_get_physics_body(&vm->heap, args[0].value, &body))) {
        return false;
    }
    if (operation >= NATIVE_PHYSICS_ADD_RECT) {
        return native_physics_shape(vm, frame, operation, args, body);
    }
    if (operation == NATIVE_PHYSICS_APPLY_FORCE || operation == NATIVE_PHYSICS_APPLY_IMPULSE) {
        const Vec2 *point = args[2].bound ? &args[2].value.as.vec2 : NULL;
        const char *failure = physics_body_apply(body, args[1].value.as.vec2, point, operation == NATIVE_PHYSICS_APPLY_IMPULSE);
        return physics_failure(vm, frame, operation, failure);
    }
    unsigned index = (unsigned)(operation - NATIVE_PHYSICS_POSITION);
    PhysicsBodyProperty property = (PhysicsBodyProperty)(index / 2);
    bool set = index % 2 != 0;
    const char *failure;
    if (property <= PHYSICS_VELOCITY) {
        Vec2 value = set ? args[1].value.as.vec2 : (Vec2){0};
        failure = physics_body_vector(body, property, &value, set);
        if (!failure && !set) {
            *result = value_vec2(value.x, value.y);
        }
    } else {
        double value = set ? args[1].value.as.decimal : 0;
        failure = physics_body_scalar(body, property, &value, set);
        if (!failure && !set) {
            *result = (Value){VALUE_FLOAT, {.decimal = value}};
        }
    }
    return physics_failure(vm, frame, operation, failure);
}

static bool physics_overlap_values(Vm *vm, const Frame *frame, const ObjectHandle *bodies, size_t count, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_PHYSICS_BODY, 0, frame->id, site, result);
    if (status == HEAP_OK) {
        status = heap_array_reserve(&vm->heap, *result, count);
        for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
            status = heap_array_add(&vm->heap, *result, physics_body_value(bodies[i]), false);
        }
        if (status != HEAP_OK) {
            heap_free(&vm->heap, *result);
        }
    }
    return check_heap(vm, frame, span, status);
}

static bool native_physics_query(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    PhysicsQuery query = {.mask = UINT64_MAX, .overlap = operation >= NATIVE_PHYSICS_OVERLAP_RECT};
    size_t used = 0;
    switch (operation) {
    case NATIVE_PHYSICS_RAYCAST: {
        query.kind = PHYSICS_QUERY_RAY;
        query.position = args[0].value.as.vec2;
        Vec2 end = args[1].value.as.vec2;
        query.motion = (Vec2){end.x - query.position.x, end.y - query.position.y};
        used = 2;
        break;
    }
    case NATIVE_PHYSICS_CAST_RECT: case NATIVE_PHYSICS_OVERLAP_RECT: {
        query.kind = PHYSICS_QUERY_RECT;
        Rect bounds = args[0].value.as.rect;
        query.position = (Vec2){bounds.x, bounds.y};
        query.size = (Vec2){bounds.width, bounds.height};
        used = 1;
        break;
    }
    case NATIVE_PHYSICS_CAST_CIRCLE: case NATIVE_PHYSICS_OVERLAP_CIRCLE:
        query.kind = PHYSICS_QUERY_CIRCLE;
        query.position = args[0].value.as.vec2;
        query.radius = args[1].value.as.decimal;
        used = 2;
        break;
    case NATIVE_PHYSICS_CAST_CAPSULE: case NATIVE_PHYSICS_OVERLAP_CAPSULE: {
        query.kind = PHYSICS_QUERY_CAPSULE;
        query.position = args[0].value.as.vec2;
        Vec2 end = args[1].value.as.vec2;
        query.size = (Vec2){end.x - query.position.x, end.y - query.position.y};
        query.radius = args[2].value.as.decimal;
        used = 3;
        break;
    }
    default: return runtime_error(vm, frame, "invalid physics query");
    }
    if (!query.overlap && query.kind != PHYSICS_QUERY_RAY) {
        query.motion = args[used++].value.as.vec2;
    }
    PhysicsWorld *world;
    if (!physics_select_world(vm, frame, operation, &args[used], &world)) {
        return false;
    }
    if (args[used + 1].bound) {
        query.mask = (uint64_t)args[used + 1].value.as.integer;
    }
    query.sensors = args[used + 2].bound && args[used + 2].value.as.boolean;
    const Slot *ignore = &args[used + 3];
    if (ignore->bound && ignore->value.kind != VALUE_NIL &&
        !check_heap(vm, frame, active_span(frame), heap_get_physics_body(&vm->heap, ignore->value, &query.ignore))) {
        return false;
    }
    PhysicsHit hit;
    const ObjectHandle *overlaps = NULL;
    size_t count = 0;
    if (!physics_failure(vm, frame, operation, physics_query(world, &query, &hit, &overlaps, &count))) {
        return false;
    }
    if (query.overlap) {
        return physics_overlap_values(vm, frame, overlaps, count, result);
    }
    if (!hit.body.generation) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    static const char *const keys[] = {"body", "point", "normal", "fraction"};
    Value values[] = {physics_body_value(hit.body), value_vec2(hit.point.x, hit.point.y),
                      value_vec2(hit.normal.x, hit.normal.y), {VALUE_FLOAT, {.decimal = hit.fraction}}};
    return named_values(vm, frame, keys, values, sizeof values / sizeof values[0], result);
}

static bool native_physics_joint(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    PhysicsJoint *joint = NULL;
    if (operation == NATIVE_PHYSICS_JOINT) {
        PhysicsBody *first, *second;
        if (!check_heap(vm, frame, span, heap_get_physics_body(&vm->heap, args[1].value, &first)) ||
            !check_heap(vm, frame, span, heap_get_physics_body(&vm->heap, args[2].value, &second))) {
            return false;
        }
        PhysicsJointOptions options = {
            .anchor = args[3].bound ? &args[3].value.as.vec2 : NULL,
            .second_anchor = args[4].bound ? &args[4].value.as.vec2 : NULL,
            .axis = args[5].bound ? args[5].value.as.vec2 : (Vec2){1, 0},
            .limits = args[6].bound ? &args[6].value.as.vec2 : NULL,
            .length = args[7].bound ? args[7].value.as.decimal : 0,
            .frequency = args[8].bound ? args[8].value.as.decimal : 0,
            .damping = args[9].bound ? args[9].value.as.decimal : 0.7,
            .motor_speed = args[10].bound ? args[10].value.as.decimal : 0,
            .motor_effort = args[11].bound ? args[11].value.as.decimal : 0,
            .collide = args[12].bound && args[12].value.as.boolean,
        };
        PhysicsJointKind kind = (PhysicsJointKind)args[0].value.as.enumeration.integer;
        if (!physics_failure(vm, frame, operation, physics_joint_create(kind, first, second, &options, &joint))) {
            return false;
        }
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_physics_joint(&vm->heap, joint, frame->id, site, result);
        if (status != HEAP_OK) {
            physics_joint_destroy(joint);
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_physics_joint(&vm->heap, args[0].value, &joint))) {
        return false;
    }
    const char *failure;
    if (operation == NATIVE_PHYSICS_JOINT_FORCE) {
        Vec2 force;
        failure = physics_joint_force(joint, &force);
        if (!failure) {
            *result = value_vec2(force.x, force.y);
        }
    } else {
        bool set = operation == NATIVE_PHYSICS_SET_JOINT_LENGTH;
        double value = set ? args[1].value.as.decimal : 0;
        failure = operation == NATIVE_PHYSICS_JOINT_TORQUE ? physics_joint_torque(joint, &value) :
                  physics_joint_length(joint, &value, set);
        if (!failure && !set) {
            *result = (Value){VALUE_FLOAT, {.decimal = value}};
        }
    }
    return physics_failure(vm, frame, operation, failure);
}

static bool native_physics_move(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    PhysicsBody *body;
    if (!check_heap(vm, frame, active_span(frame), heap_get_physics_body(&vm->heap, args[0].value, &body))) {
        return false;
    }
    int64_t slides = args[5].bound ? args[5].value.as.integer : 4;
    if (slides < 1 || slides > 16) {
        return physics_failure(vm, frame, NATIVE_PHYSICS_MOVE_AND_SLIDE, "slide count must be within 1..16");
    }
    PhysicsMoveOptions options = {
        .motion = args[1].value.as.vec2,
        .up = args[2].bound ? args[2].value.as.vec2 : (Vec2){0, -1},
        .floor_angle = args[3].bound ? args[3].value.as.decimal : 50,
        .snap = args[4].bound ? args[4].value.as.decimal : 2,
        .slides = (int)slides,
    };
    PhysicsMoveResult movement;
    if (!physics_failure(vm, frame, NATIVE_PHYSICS_MOVE_AND_SLIDE, physics_move_and_slide(body, &options, &movement))) {
        return false;
    }
    static const char *const keys[] = {"position", "motion", "on_floor", "on_wall", "on_ceiling", "floor", "floor_normal"};
    Value floor = movement.floor.generation ? physics_body_value(movement.floor) : (Value){.kind = VALUE_NIL};
    Value values[] = {
        value_vec2(movement.position.x, movement.position.y), value_vec2(movement.motion.x, movement.motion.y),
        value_bool(movement.floor.generation != 0), value_bool(movement.on_wall), value_bool(movement.on_ceiling),
        floor, value_vec2(movement.floor_normal.x, movement.floor_normal.y),
    };
    return named_values(vm, frame, keys, values, sizeof values / sizeof values[0], result);
}

static bool audio_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "audio.%s: %s", natives[operation].name.data, failure);
}

static bool dispatch_audio_finishes(Vm *vm, Fiber *origin, Frame caller)
{
    if (vm->dispatching_audio) {
        return true;
    }
    vm->dispatching_audio = true;
    CallArgument parameter = {.span = active_span(&caller)};
    CallSite site = {&parameter, 1};
    AudioCompletion completion;
    bool ok = true;
    size_t index = 0;
    while (ok && !vm->exit_requested && audio_take_completion(vm->audio, &index, &completion)) {
        Value reason = (Value){VALUE_ENUM, {.enumeration = {TYPE_AUDIO_FINISH_REASON, completion.reason}}};
        ok = dispatch_native_signal(vm, origin, caller, completion.signal.as.object.handle, site, &reason);
        heap_free(&vm->heap, completion.signal);
    }
    vm->dispatching_audio = false;
    return ok;
}

static bool ensure_audio(Vm *vm, const Frame *frame, NativeId operation, bool offline)
{
    char error[256];
    Profiler *profile = vm->options->profile;
    AudioMetrics *metrics = profile && profile->audio_counter ? &profile->audio : NULL;
    return audio_open(&vm->audio, offline, metrics, error, sizeof error) || audio_failure(vm, frame, operation, error);
}

static bool native_sound(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    FileBytes bytes = {0};
    Span span = active_span(frame);
    Sound *sound = NULL;
    const char *failure = NULL;
    if (operation != NATIVE_AUDIO_DECODE) {
        char *path;
        failure = path_project(vm->program->root, value_string_text(args[0].value), &path);
        if (failure) {
            return audio_failure(vm, frame, operation, failure);
        }
        if (operation == NATIVE_AUDIO_STREAM) {
            failure = audio_sound_stream(&vm->sounds, &vm->vfs, path, &sound);
        } else if (read_resource(vm, frame, operation, path, AUDIO_INPUT_LIMIT, &bytes)) {
            failure = audio_sound_decode(&vm->sounds, bytes, &sound);
            free(bytes.data);
        }
        free(path);
        if (!sound && !failure) {
            return false;
        }
    } else {
        if (!check_heap(vm, frame, span, heap_bytes(&vm->heap, args[0].value, &bytes.data, &bytes.count))) {
            return false;
        }
        failure = audio_sound_decode(&vm->sounds, bytes, &sound);
    }
    if (!audio_failure(vm, frame, operation, failure)) {
        return false;
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_sound(&vm->heap, sound, frame->id, site, result);
    if (status != HEAP_OK) {
        audio_sound_destroy(sound);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_audio_render(Vm *vm, const Frame *frame, int64_t frames, Value *result)
{
    if (frames < 1 || frames > 480000) {
        return audio_failure(vm, frame, NATIVE_AUDIO_RENDER, "offline audio render requires 1..480000 frames");
    }
    if (!vm->audio && !ensure_audio(vm, frame, NATIVE_AUDIO_RENDER, true)) {
        return false;
    }
    float *pcm;
    const char *failure = audio_render(vm->audio, (size_t)frames, &pcm);
    if (!audio_failure(vm, frame, NATIVE_AUDIO_RENDER, failure)) {
        return false;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t samples = (size_t)frames * AUDIO_CHANNELS;
    HeapStatus status = heap_make_array(&vm->heap, TYPE_FLOAT, samples, frame->id, site, result);
    if (status == HEAP_OK) {
        for (size_t i = 0; status == HEAP_OK && i < samples; ++i) {
            status = heap_array_set(&vm->heap, *result, i, (Value){VALUE_FLOAT, {.decimal = pcm[i]}});
        }
        if (status != HEAP_OK) {
            heap_free(&vm->heap, *result);
        }
    }
    free(pcm);
    if (!check_heap(vm, frame, span, status)) {
        return false;
    }
    if (!dispatch_audio_finishes(vm, vm->fiber, *frame)) {
        heap_free(&vm->heap, *result);
        return false;
    }
    return true;
}

static bool native_audio_voice(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    ObjectHandle handle = args[0].value.as.object.handle;
    const char *failure;
    switch (operation) {
    case NATIVE_AUDIO_ALIVE:
        *result = value_bool(audio_voice_alive(vm->audio, handle));
        return true;
    case NATIVE_AUDIO_PLAYING:
        *result = value_bool(audio_voice_playing(vm->audio, handle));
        return true;
    case NATIVE_AUDIO_PAUSE: case NATIVE_AUDIO_RESUME:
        failure = audio_voice_pause(vm->audio, handle, operation == NATIVE_AUDIO_PAUSE);
        break;
    case NATIVE_AUDIO_STOP:
        failure = audio_voice_stop(vm->audio, handle);
        return audio_failure(vm, frame, operation, failure) && dispatch_audio_finishes(vm, vm->fiber, *frame);
    case NATIVE_AUDIO_VOLUME: case NATIVE_AUDIO_PITCH: case NATIVE_AUDIO_PAN: case NATIVE_AUDIO_SEEK:
        failure = audio_voice_set(vm->audio, handle, (AudioProperty)(operation - NATIVE_AUDIO_VOLUME),
                                  args[1].value.as.decimal);
        break;
    case NATIVE_AUDIO_CURSOR: {
        double seconds;
        failure = audio_voice_cursor(vm->audio, handle, &seconds);
        if (!failure) {
            *result = (Value){VALUE_FLOAT, {.decimal = seconds}};
        }
        break;
    }
    case NATIVE_AUDIO_LOOP:
        failure = audio_voice_repeat(vm->audio, handle, args[1].value.as.boolean);
        break;
    case NATIVE_AUDIO_FADE:
        failure = audio_voice_fade(vm->audio, handle, args[1].value.as.decimal, args[2].value.as.decimal);
        break;
    case NATIVE_AUDIO_SPATIAL:
        failure = audio_voice_spatial(vm->audio, handle, args[1].value.as.vec2,
                                      args[2].bound ? args[2].value.as.decimal : 32,
                                      args[3].bound ? args[3].value.as.decimal : 512);
        break;
    default: return runtime_error(vm, frame, "invalid audio voice operation");
    }
    return audio_failure(vm, frame, operation, failure);
}

static bool native_audio_bus(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (!vm->audio && !ensure_audio(vm, frame, operation, false)) {
        return false;
    }
    Text bus = value_string_text(args[0].value);
    const char *failure;
    switch (operation) {
    case NATIVE_AUDIO_BUS_CREATE:
        failure = audio_bus_create(vm->audio, bus, args[1].bound ? value_string_text(args[1].value) : text_from_cstr("Master"));
        break;
    case NATIVE_AUDIO_BUS_REMOVE:
        failure = audio_bus_remove(vm->audio, bus);
        break;
    case NATIVE_AUDIO_BUS_RENAME:
        failure = audio_bus_rename(vm->audio, bus, value_string_text(args[1].value));
        break;
    case NATIVE_AUDIO_BUS_ROUTE:
        failure = audio_bus_route(vm->audio, bus, value_string_text(args[1].value));
        break;
    case NATIVE_AUDIO_BUS_PARENT: {
        Text parent;
        failure = audio_bus_parent(vm->audio, bus, &parent);
        if (failure) {
            break;
        }
        if (!parent.data) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        return owned_string(vm, frame, parent, result);
    }
    case NATIVE_AUDIO_BUS_VOLUME: case NATIVE_AUDIO_BUS_MUTE: case NATIVE_AUDIO_BUS_SOLO: {
        AudioBusProperty property = (AudioBusProperty)(operation - NATIVE_AUDIO_BUS_VOLUME);
        double value = property == AUDIO_BUS_VOLUME ? args[1].value.as.decimal : args[1].value.as.boolean;
        failure = audio_bus_set(vm->audio, bus, property, value);
        break;
    }
    default:
        return runtime_error(vm, frame, "invalid audio bus operation");
    }
    return audio_failure(vm, frame, operation, failure);
}

static double audio_option(const Slot *arg, double fallback)
{
    return arg->bound ? arg->value.as.decimal : fallback;
}

static bool native_audio_effect(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (!vm->audio && !ensure_audio(vm, frame, operation, false)) {
        return false;
    }
    Text bus = value_string_text(args[0].value);
    AudioEffectOptions options;
    switch (operation) {
    case NATIVE_AUDIO_BUS_DELAY:
        options = (AudioEffectOptions){.kind = AUDIO_EFFECT_DELAY, .delay = {
            .seconds = audio_option(args + 1, 0.25), .wet = audio_option(args + 2, 0.5), .dry = audio_option(args + 3, 1),
        }};
        break;
    case NATIVE_AUDIO_BUS_ECHO:
        options = (AudioEffectOptions){.kind = AUDIO_EFFECT_DELAY, .delay = {
            .seconds = audio_option(args + 1, 0.25), .feedback = audio_option(args + 2, 0.35),
            .wet = audio_option(args + 3, 0.5), .dry = audio_option(args + 4, 1),
        }};
        break;
    case NATIVE_AUDIO_BUS_REVERB:
        options = (AudioEffectOptions){.kind = AUDIO_EFFECT_REVERB, .reverb = {
            .room = audio_option(args + 1, 0.5), .damping = audio_option(args + 2, 0.5), .width = audio_option(args + 3, 1),
            .wet = audio_option(args + 4, 0.3), .dry = audio_option(args + 5, 1),
        }};
        break;
    case NATIVE_AUDIO_BUS_FILTER: {
        AudioEffectKind kind = (AudioEffectKind)args[1].value.as.enumeration.integer;
        options = (AudioEffectOptions){.kind = kind, .filter = {
            .hertz = args[2].value.as.decimal, .order = args[3].bound ? args[3].value.as.integer : 2,
        }};
        break;
    }
    case NATIVE_AUDIO_BUS_EQ:
        options = (AudioEffectOptions){.kind = AUDIO_EFFECT_EQ, .filter = {
            .hertz = args[1].value.as.decimal, .gain_db = args[2].value.as.decimal, .q = audio_option(args + 3, 0.707),
        }};
        break;
    case NATIVE_AUDIO_BUS_COMPRESSOR:
        options = (AudioEffectOptions){.kind = AUDIO_EFFECT_COMPRESSOR, .dynamics = {
            .threshold_db = audio_option(args + 1, -12), .ratio = audio_option(args + 2, 4),
            .attack = audio_option(args + 3, 0.01), .release = audio_option(args + 4, 0.1),
            .makeup_db = audio_option(args + 5, 0),
        }};
        break;
    case NATIVE_AUDIO_BUS_LIMITER:
        options = (AudioEffectOptions){.kind = AUDIO_EFFECT_LIMITER, .dynamics = {
            .threshold_db = audio_option(args + 1, -0.5), .ratio = 1, .release = audio_option(args + 2, 0.05),
        }};
        break;
    case NATIVE_AUDIO_BUS_EFFECT_REMOVE:
        return audio_failure(vm, frame, operation, audio_effect_remove(vm->audio, bus, args[1].value.as.integer));
    case NATIVE_AUDIO_BUS_EFFECT_MOVE:
        return audio_failure(vm, frame, operation, audio_effect_move(vm->audio, bus, args[1].value.as.integer,
                                                                   args[2].value.as.integer));
    case NATIVE_AUDIO_BUS_EFFECT_CLEAR:
        return audio_failure(vm, frame, operation, audio_effect_clear(vm->audio, bus));
    default:
        return runtime_error(vm, frame, "invalid audio effect operation");
    }
    int64_t id;
    if (!audio_failure(vm, frame, operation, audio_effect_add(vm->audio, bus, &options, &id))) {
        return false;
    }
    *result = value_integer(id);
    return true;
}

static bool native_audio(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation >= NATIVE_AUDIO_ALIVE && operation <= NATIVE_AUDIO_SPATIAL) {
        return native_audio_voice(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_AUDIO_BUS_CREATE && operation <= NATIVE_AUDIO_BUS_SOLO) {
        return native_audio_bus(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_AUDIO_BUS_DELAY && operation <= NATIVE_AUDIO_BUS_EFFECT_CLEAR) {
        return native_audio_effect(vm, frame, operation, args, result);
    }
    switch (operation) {
    case NATIVE_AUDIO_START:
        return ensure_audio(vm, frame, operation, args[0].bound && args[0].value.as.boolean);
    case NATIVE_AUDIO_BACKEND: {
        const char *backend = audio_backend(vm->audio);
        *result = backend ? value_string(text_from_cstr(backend)) : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_AUDIO_LOAD: case NATIVE_AUDIO_DECODE: case NATIVE_AUDIO_STREAM:
        return native_sound(vm, frame, operation, args, result);
    case NATIVE_AUDIO_LENGTH: case NATIVE_AUDIO_PLAY: {
        Sound *sound;
        if (!check_heap(vm, frame, active_span(frame), heap_get_sound(&vm->heap, args[0].value, &sound))) {
            return false;
        }
        if (operation == NATIVE_AUDIO_LENGTH) {
            *result = (Value){VALUE_FLOAT, {.decimal = audio_sound_length(sound)}};
            return true;
        }
        if (!vm->audio && !ensure_audio(vm, frame, operation, false)) {
            return false;
        }
        AudioPlay play = {
            .bus = args[7].bound ? value_string_text(args[7].value) : (Text){0},
            .volume = args[1].bound ? args[1].value.as.decimal : 1,
            .pitch = args[2].bound ? args[2].value.as.decimal : 1,
            .pan = args[3].bound ? args[3].value.as.decimal : 0,
            .loop = args[4].bound && args[4].value.as.boolean,
            .loop_start = args[5].bound ? args[5].value.as.decimal : 0,
            .loop_end = args[6].bound ? args[6].value.as.decimal : audio_sound_length(sound),
            .custom_loop = args[5].bound || args[6].bound,
        };
        ObjectHandle handle;
        if (!audio_failure(vm, frame, operation, audio_play(vm->audio, sound, &play, &handle))) {
            return false;
        }
        *result = (Value){VALUE_VOICE, {.object = {.handle = handle}}};
        return true;
    }
    case NATIVE_AUDIO_LISTENER:
        return (vm->audio || ensure_audio(vm, frame, operation, false)) &&
               audio_failure(vm, frame, operation, audio_listener(vm->audio, args[0].value.as.vec2));
    case NATIVE_AUDIO_FINISHED: {
        ObjectHandle voice = args[0].value.as.object.handle;
        Value signal;
        if (!audio_voice_finished(vm->audio, voice, &signal)) {
            return audio_failure(vm, frame, operation, "audio voice has expired");
        }
        if (signal.kind != VALUE_SIGNAL) {
            Span span = active_span(frame);
            AllocationSite site = {&frame->fn->module->source, span};
            if (!check_heap(vm, frame, span, heap_make_signal(&vm->heap, &audio_finished, 0, site, &signal))) {
                return false;
            }
            audio_voice_bind_finished(vm->audio, voice, signal);
        }
        *result = heap_borrow(signal);
        return true;
    }
    case NATIVE_AUDIO_CROSSFADE: {
        const char *failure = audio_crossfade(vm->audio, args[0].value.as.object.handle,
                                             args[1].value.as.object.handle, args[2].value.as.decimal);
        return audio_failure(vm, frame, operation, failure) && dispatch_audio_finishes(vm, vm->fiber, *frame);
    }
    case NATIVE_AUDIO_ROUTE:
        return audio_failure(vm, frame, operation, audio_voice_route(vm->audio, args[0].value.as.object.handle,
                                                                    value_string_text(args[1].value)));
    case NATIVE_AUDIO_VOICE_BUS: {
        Text name;
        const char *failure = audio_voice_bus(vm->audio, args[0].value.as.object.handle, &name);
        return audio_failure(vm, frame, operation, failure) && owned_string(vm, frame, name, result);
    }
    case NATIVE_AUDIO_RENDER:
        return native_audio_render(vm, frame, args[0].value.as.integer, result);
    default:
        return runtime_error(vm, frame, "invalid audio operation");
    }
}

static bool input_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "input.%s: %s", natives[operation].name.data, failure);
}

static bool input_gamepad_list(Vm *vm, const Frame *frame, bool changed, Value *result)
{
    size_t count = input_gamepad_count(vm->input);
    const InputPadChange *changes = changed ? input_gamepad_changes(vm->input, &count) : NULL;
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, changed ? TYPE_DICT : TYPE_INT, 0, frame->id, site, result);
    if (!check_heap(vm, frame, span, status)) {
        return false;
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value value;
        if (changed) {
            static const char *const keys[] = {"gamepad", "connected"};
            Value fields[] = {value_integer(changes[i].id), value_bool(changes[i].connected)};
            if (!named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, &value)) {
                heap_free(&vm->heap, *result);
                return false;
            }
        } else {
            value = value_integer(input_gamepad_id(vm->input, i));
        }
        status = heap_array_add(&vm->heap, *result, value, changed);
        if (status != HEAP_OK && changed) {
            heap_free(&vm->heap, value);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_input_gamepad_info(Vm *vm, const Frame *frame, int64_t id, Value *result)
{
    Text name;
    SDL_GamepadType type;
    int64_t player;
    bool rumble;
    const char *failure = input_gamepad_info(vm->input, id, &name, &type, &player, &rumble);
    if (!input_failure(vm, frame, NATIVE_INPUT_GAMEPAD_INFO, failure)) {
        return false;
    }
    static const char *const keys[] = {"name", "type", "player", "rumble"};
    Value fields[] = {{0}, {VALUE_ENUM, {.enumeration = {TYPE_GAMEPAD_TYPE, type}}},
                      value_integer(player), value_bool(rumble)};
    bool ok = owned_string(vm, frame, name, &fields[0]) &&
              named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, result);
    value_release(fields[0]);
    return ok;
}

static bool native_input_gamepad(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (!input_failure(vm, frame, operation, input_start_gamepads(vm->input))) {
        return false;
    }
    if (operation == NATIVE_INPUT_GAMEPADS || operation == NATIVE_INPUT_GAMEPAD_CHANGES) {
        return input_gamepad_list(vm, frame, operation == NATIVE_INPUT_GAMEPAD_CHANGES, result);
    }
    if (operation == NATIVE_INPUT_DEVICE || operation == NATIVE_INPUT_DEVICE_GAMEPAD) {
        SDL_JoystickID id = input_prompt_gamepad(vm->input);
        if (operation == NATIVE_INPUT_DEVICE) {
            *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_INPUT_DEVICE, id ? INPUT_GAMEPAD : INPUT_KEYBOARD_MOUSE}}};
        } else {
            *result = id ? value_integer(id) : (Value){.kind = VALUE_NIL};
        }
        return true;
    }
    int64_t id = args[0].value.as.integer;
    switch (operation) {
    case NATIVE_INPUT_GAMEPAD_DOWN: case NATIVE_INPUT_GAMEPAD_PRESSED: case NATIVE_INPUT_GAMEPAD_RELEASED: {
        bool active;
        const char *failure = input_gamepad_button(vm->input, id, value_string_text(args[1].value),
                                                 (InputQuery)(operation - NATIVE_INPUT_GAMEPAD_DOWN), &active);
        if (!input_failure(vm, frame, operation, failure)) {
            return false;
        }
        *result = value_bool(active);
        return true;
    }
    case NATIVE_INPUT_GAMEPAD_AXIS: {
        double value;
        const char *failure = input_gamepad_axis(vm->input, id, value_string_text(args[1].value),
                                               args[2].bound ? args[2].value.as.decimal : 0.2, &value);
        if (!input_failure(vm, frame, operation, failure)) {
            return false;
        }
        *result = (Value){VALUE_FLOAT, {.decimal = value}};
        return true;
    }
    case NATIVE_INPUT_GAMEPAD_STICK: {
        Vec2 value;
        const char *failure = input_gamepad_stick(vm->input, id, value_string_text(args[1].value),
                                                 args[2].bound ? args[2].value.as.decimal : 0.2, &value);
        if (!input_failure(vm, frame, operation, failure)) {
            return false;
        }
        *result = value_vec2(value.x, value.y);
        return true;
    }
    case NATIVE_INPUT_GAMEPAD_INFO: return native_input_gamepad_info(vm, frame, id, result);
    case NATIVE_INPUT_GAMEPAD_LABEL: {
        Text label;
        const char *failure = input_gamepad_label(vm->input, id, value_string_text(args[1].value), &label);
        return input_failure(vm, frame, operation, failure) && owned_string(vm, frame, label, result);
    }
    case NATIVE_INPUT_GAMEPAD_ASSIGN:
        return input_failure(vm, frame, operation, input_gamepad_assign(vm->input, id, args[1].value.as.integer));
    case NATIVE_INPUT_GAMEPAD_RUMBLE:
        return input_failure(vm, frame, operation, input_gamepad_rumble(vm->input, id, args[1].value.as.decimal,
                             args[2].value.as.decimal, args[3].bound ? args[3].value.as.decimal : 0.2));
    default:
        return runtime_error(vm, frame, "invalid gamepad operation");
    }
}

static InputActionKey input_action_key(Slot action, Slot context, Slot player)
{
    return (InputActionKey){
        .action = value_string_text(action.value),
        .context = context.bound ? value_string_text(context.value) : text_from_cstr("gameplay"),
        .player = player.bound ? player.value.as.integer : 0,
    };
}

static bool native_input_bind(Vm *vm, const Frame *frame, const Slot *args)
{
    Span span = active_span(frame);
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[1].value, &count))) {
        return false;
    }
    if (!count || count > INPUT_BINDING_LIMIT) {
        return input_failure(vm, frame, NATIVE_INPUT_BIND, "expected 1..32 bindings");
    }
    Text names[INPUT_BINDING_LIMIT];
    for (size_t i = 0; i < count; ++i) {
        Value binding;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[1].value, i, &binding))) {
            return false;
        }
        if (value_type(binding) != TYPE_STRING) {
            return input_failure(vm, frame, NATIVE_INPUT_BIND, "each input binding must be a string");
        }
        names[i] = value_string_text(binding);
    }
    const char *failure = input_bind(vm->input, input_action_key(args[0], args[2], args[3]), names, count,
                                    args[4].bound ? args[4].value.as.decimal : 0.5,
                                    args[5].bound ? args[5].value.as.decimal : 0.2);
    return input_failure(vm, frame, NATIVE_INPUT_BIND, failure);
}

static bool save_input_profile(Vm *vm, const Frame *frame, const char *path)
{
    if (!vfs_writable(&vm->vfs, path)) {
        return file_operation_error(vm, frame, NATIVE_INPUT_SAVE_BINDINGS, path, EROFS);
    }
    AllocationSite site = {&frame->fn->module->source, active_span(frame)};
    Value encoded;
    const char *failure = input_config_encode(vm->input, &vm->heap, frame->id, site, &encoded);
    if (failure) {
        return input_failure(vm, frame, NATIVE_INPUT_SAVE_BINDINGS, failure);
    }
    Text json = value_string_text(encoded);
    int status = file_replace_bytes(path, (const uint8_t *)json.data, json.length);
    value_release(encoded);
    return !status || file_operation_error(vm, frame, NATIVE_INPUT_SAVE_BINDINGS, path, status);
}

static bool load_input_profile(Vm *vm, const Frame *frame, const char *path, Value *result)
{
    FileStream file;
    int status = vfs_open(&vm->vfs, path, FILE_MODE_READ, &file);
    if (status == ENOENT || status == ENOTDIR) {
        *result = value_bool(false);
        return true;
    }
    if (status) {
        return file_operation_error(vm, frame, NATIVE_INPUT_LOAD_BINDINGS, path, status);
    }
    FileBytes bytes = {0};
    status = file_read(&file, INPUT_CONFIG_LIMIT, true, &bytes);
    int closed = file_close(&file);
    if (status || closed) {
        free(bytes.data);
        return file_operation_error(vm, frame, NATIVE_INPUT_LOAD_BINDINGS, path, status ? status : closed);
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t offset;
    Value document;
    Text json = {(const char *)bytes.data, bytes.count};
    const char *failure = json_parse(&vm->heap, json, frame->id, site, &document, &offset);
    free(bytes.data);
    if (failure) {
        return vm_error(vm, frame, span, "BL5001", "input.load_bindings: JSON byte %zu: %s", offset, failure);
    }
    failure = input_config_apply(vm->input, &vm->heap, document);
    if (value_is_managed(document)) {
        heap_free(&vm->heap, document);
    } else {
        value_release(document);
    }
    *result = value_bool(true);
    return input_failure(vm, frame, NATIVE_INPUT_LOAD_BINDINGS, failure);
}

static bool native_input_profile(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    switch (operation) {
    case NATIVE_INPUT_SAVE_BINDINGS: case NATIVE_INPUT_LOAD_BINDINGS: {
        char *path;
        const char *failure = path_project(vm->program->root, value_string_text(args[0].value), &path);
        if (failure) {
            return input_failure(vm, frame, operation, failure);
        }
        bool ok = operation == NATIVE_INPUT_SAVE_BINDINGS ? save_input_profile(vm, frame, path) :
                                                           load_input_profile(vm, frame, path, result);
        free(path);
        return ok;
    }
    case NATIVE_INPUT_CAPTURE_DEFAULTS:
        return input_failure(vm, frame, operation, input_capture_defaults(vm->input));
    case NATIVE_INPUT_RESTORE_DEFAULTS:
        return input_failure(vm, frame, operation, input_restore_defaults(vm->input));
    case NATIVE_INPUT_REBIND: {
        InputActionKey key = input_action_key(args[0], args[3], args[4]);
        return input_failure(vm, frame, operation,
            input_rebind(vm->input, key, args[1].value.as.integer, value_string_text(args[2].value)));
    }
    case NATIVE_INPUT_CAPTURE_CONTROL:
        return input_failure(vm, frame, operation, input_capture_control(vm->input,
            args[0].bound ? args[0].value.as.integer : 0, args[1].bound ? args[1].value.as.decimal : 0.6));
    case NATIVE_INPUT_NEXT_CONTROL: {
        Text picked = input_captured_control(vm->input);
        *result = (Value){.kind = VALUE_NIL};
        if (picked.length) {
            if (!owned_string(vm, frame, picked, result)) {
                return false;
            }
            input_cancel_capture(vm->input);
        }
        return true;
    }
    case NATIVE_INPUT_CANCEL_CAPTURE:
        input_cancel_capture(vm->input);
        return true;
    default:
        return runtime_error(vm, frame, "invalid input profile operation");
    }
}

static bool native_input_bindings(Vm *vm, const Frame *frame, InputActionKey key, Value *result)
{
    const Text *names;
    size_t count;
    const char *failure = input_bindings(vm->input, key, &names, &count);
    if (!input_failure(vm, frame, NATIVE_INPUT_BINDINGS, failure)) {
        return false;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    if (!check_heap(vm, frame, span, heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result))) {
        return false;
    }
    HeapStatus status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value binding;
        if (!owned_string(vm, frame, names[i], &binding)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, binding, false);
        value_release(binding);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_input_action(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    switch (operation) {
    case NATIVE_INPUT_BIND: return native_input_bind(vm, frame, args);
    case NATIVE_INPUT_UNBIND:
        return input_failure(vm, frame, operation, input_unbind(vm->input, input_action_key(args[0], args[1], args[2])));
    case NATIVE_INPUT_BINDINGS:
        return native_input_bindings(vm, frame, input_action_key(args[0], args[1], args[2]), result);
    case NATIVE_INPUT_ACTION_DOWN: case NATIVE_INPUT_ACTION_PRESSED: case NATIVE_INPUT_ACTION_RELEASED:
    case NATIVE_INPUT_ACTION_VALUE: {
        double value;
        InputQuery query = (InputQuery)(operation - NATIVE_INPUT_ACTION_DOWN);
        const char *failure = input_action(vm->input, input_action_key(args[0], args[1], args[2]), query, &value);
        if (!input_failure(vm, frame, operation, failure)) {
            return false;
        }
        *result = query == INPUT_VALUE ? (Value){VALUE_FLOAT, {.decimal = value}} : value_bool(value != 0);
        return true;
    }
    case NATIVE_INPUT_ACTION_VECTOR: {
        double values[4];
        for (size_t i = 0; i < sizeof values / sizeof *values; ++i) {
            InputActionKey key = input_action_key(args[i], args[4], args[5]);
            if (!input_failure(vm, frame, operation, input_action(vm->input, key, INPUT_VALUE, values + i))) {
                return false;
            }
        }
        double x = values[1] - values[0];
        double y = values[3] - values[2];
        double scale = fmax(1, hypot(x, y));
        *result = value_vec2(x / scale, y / scale);
        return true;
    }
    case NATIVE_INPUT_CONTEXT_ENABLE:
        return input_failure(vm, frame, operation, input_context_enable(vm->input, value_string_text(args[0].value),
                                                                      args[1].value.as.boolean));
    case NATIVE_INPUT_CONTEXT_ENABLED: {
        bool enabled;
        const char *failure = input_context_enabled(vm->input, value_string_text(args[0].value), &enabled);
        if (!input_failure(vm, frame, operation, failure)) {
            return false;
        }
        *result = value_bool(enabled);
        return true;
    }
    default:
        return runtime_error(vm, frame, "invalid input action operation");
    }
}

static bool native_input_touch(Vm *vm, const Frame *frame, bool changed, Value *result)
{
    static const char *const keys[] = {"id", "position", "delta", "pressure", "kind"};
    size_t count = input_touch_count(vm->input);
    const InputTouch *changes = changed ? input_touch_changes(vm->input, &count) : NULL;
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (!check_heap(vm, frame, span, status)) {
        return false;
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        InputTouch touch = changed ? changes[i] : input_touch_at(vm->input, i);
        Value fields[] = {value_integer(touch.id), value_vec2(touch.position.x, touch.position.y),
                          value_vec2(touch.delta.x, touch.delta.y), {VALUE_FLOAT, {.decimal = touch.pressure}},
                          {VALUE_ENUM, {.enumeration = {TYPE_TOUCH_KIND, touch.kind}}}};
        Value event;
        if (!named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, &event)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, event, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, event);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_dropped_files(Vm *vm, const Frame *frame, Value *result)
{
    size_t count;
    const Text *paths = input_dropped_files(vm->input, &count);
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result);
    if (!check_heap(vm, frame, span, status)) return false;
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value item = {0};
        if (!valid_utf8(paths[i])) continue;
        if (!owned_string(vm, frame, paths[i], &item)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, item, false);
        value_release(item);
    }
    if (status != HEAP_OK) heap_free(&vm->heap, *result);
    return check_heap(vm, frame, span, status);
}

static bool native_input_window(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    const char *failure;
    switch (operation) {
    case NATIVE_INPUT_MOUSE_CAPTURE:
        failure = graphics_mouse_capture(vm->graphics, args[0].value.as.boolean);
        break;
    case NATIVE_INPUT_MOUSE_RELATIVE:
        failure = graphics_mouse_relative(vm->graphics, args[0].value.as.boolean);
        break;
    case NATIVE_INPUT_MOUSE_WARP:
        failure = graphics_mouse_warp(vm->graphics, args[0].value.as.vec2);
        break;
    case NATIVE_INPUT_CURSOR:
        failure = graphics_cursor(vm->graphics, args[0].value.as.enumeration.integer);
        break;
    case NATIVE_INPUT_CURSOR_IMAGE: {
        Image *image;
        if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, args[0].value, &image))) {
            return false;
        }
        failure = graphics_cursor_image(vm->graphics, image, args[1].bound ? args[1].value.as.vec2 : (Vec2){0});
        break;
    }
    case NATIVE_INPUT_CURSOR_VISIBLE:
        failure = graphics_cursor_visible(vm->graphics, args[0].value.as.boolean);
        break;
    case NATIVE_INPUT_MOUSE_CONFINE: case NATIVE_INPUT_TEXT_START: {
        bool confine = operation == NATIVE_INPUT_MOUSE_CONFINE;
        const Slot *option = args + (confine ? 1 : 0);
        const Rect *area = NULL;
        if (option->bound && option->value.kind != VALUE_NIL) {
            if (option->value.kind != VALUE_RECT) {
                return input_failure(vm, frame, operation, "area must be a rectangle or nil");
            }
            area = &option->value.as.rect;
        }
        failure = confine ? graphics_mouse_confine(vm->graphics, args[0].value.as.boolean, area) :
                  graphics_text_input(vm->graphics, true, area, args[1].bound ? args[1].value.as.decimal : 0, false);
        break;
    }
    case NATIVE_INPUT_TEXT_STOP:
        failure = graphics_text_input(vm->graphics, false, NULL, 0, false);
        if (!failure) {
            input_clear_editing(vm->input);
        }
        break;
    case NATIVE_INPUT_TEXT_ACTIVE:
        *result = value_bool(graphics_text_active(vm->graphics));
        return true;
    case NATIVE_INPUT_TEXT:
        return owned_string(vm, frame, input_text(vm->input), result);
    case NATIVE_INPUT_TEXT_EDITING: {
        int64_t start, length;
        Text text = input_text_editing(vm->input, &start, &length);
        static const char *const keys[] = {"text", "start", "length"};
        Value fields[] = {{0}, value_integer(start), value_integer(length)};
        if (!owned_string(vm, frame, text, &fields[0])) {
            return false;
        }
        bool ok = named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, result);
        value_release(fields[0]);
        return ok;
    }
    case NATIVE_INPUT_TOUCHES: case NATIVE_INPUT_TOUCH_CHANGES:
        return native_input_touch(vm, frame, operation == NATIVE_INPUT_TOUCH_CHANGES, result);
    default: return runtime_error(vm, frame, "invalid window input operation");
    }
    return input_failure(vm, frame, operation, failure);
}

static bool native_input(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (!scene_input_enabled(frame)) {
        switch (operation) {
        case NATIVE_INPUT_KEY_DOWN: case NATIVE_INPUT_KEY_PRESSED: case NATIVE_INPUT_KEY_RELEASED:
        case NATIVE_INPUT_MOUSE_DOWN: case NATIVE_INPUT_MOUSE_PRESSED: case NATIVE_INPUT_MOUSE_RELEASED:
        case NATIVE_INPUT_MOUSE_CANCELED:
        case NATIVE_INPUT_ACTION_DOWN: case NATIVE_INPUT_ACTION_PRESSED: case NATIVE_INPUT_ACTION_RELEASED:
        case NATIVE_INPUT_GAMEPAD_DOWN: case NATIVE_INPUT_GAMEPAD_PRESSED: case NATIVE_INPUT_GAMEPAD_RELEASED:
        case NATIVE_INPUT_TEXT_ACTIVE:
            *result = value_bool(false);
            return true;
        case NATIVE_INPUT_ACTION_VALUE: case NATIVE_INPUT_GAMEPAD_AXIS:
            *result = (Value){VALUE_FLOAT, {.decimal = 0}};
            return true;
        case NATIVE_INPUT_MOUSE_POSITION: case NATIVE_INPUT_MOUSE_DELTA: case NATIVE_INPUT_MOUSE_WHEEL:
        case NATIVE_INPUT_ACTION_VECTOR: case NATIVE_INPUT_GAMEPAD_STICK:
            *result = value_vec2(0, 0);
            return true;
        case NATIVE_INPUT_TEXT:
            *result = value_string(text_from_cstr(""));
            return true;
        case NATIVE_INPUT_TEXT_EDITING: {
            static const char *const keys[] = {"text", "start", "length"};
            Value values[] = {value_string(text_from_cstr("")), value_integer(-1), value_integer(0)};
            return named_values(vm, frame, keys, values, sizeof values / sizeof *values, result);
        }
        case NATIVE_INPUT_TOUCHES: case NATIVE_INPUT_TOUCH_CHANGES: case NATIVE_INPUT_GAMEPAD_CHANGES: {
            Span span = active_span(frame);
            AllocationSite site = {&frame->fn->module->source, span};
            return check_heap(vm, frame, span, heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result));
        }
        case NATIVE_INPUT_TEXT_START: case NATIVE_INPUT_TEXT_STOP:
        case NATIVE_INPUT_CAPTURE_CONTROL: case NATIVE_INPUT_CANCEL_CAPTURE:
            return true;
        case NATIVE_INPUT_NEXT_CONTROL:
            *result = (Value){.kind = VALUE_NIL};
            return true;
        default:
            break;
        }
    }
    if (!input_create(&vm->input)) {
        return input_failure(vm, frame, operation, "out of memory initializing input");
    }
    if (operation >= NATIVE_INPUT_GAMEPADS && operation <= NATIVE_INPUT_GAMEPAD_RUMBLE) {
        return native_input_gamepad(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_INPUT_BIND && operation <= NATIVE_INPUT_CONTEXT_ENABLED) {
        return native_input_action(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_INPUT_SAVE_BINDINGS && operation <= NATIVE_INPUT_CANCEL_CAPTURE) {
        return native_input_profile(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_INPUT_MOUSE_CAPTURE && operation <= NATIVE_INPUT_TOUCH_CHANGES) {
        return native_input_window(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_INPUT_KEY_DOWN && operation <= NATIVE_INPUT_MOUSE_RELEASED) {
        bool down;
        Text name = value_string_text(args[0].value);
        const char *failure = operation <= NATIVE_INPUT_KEY_RELEASED ?
            input_key(vm->input, name, (InputQuery)(operation - NATIVE_INPUT_KEY_DOWN), &down) :
            input_mouse_button(vm->input, name, (InputQuery)(operation - NATIVE_INPUT_MOUSE_DOWN), &down);
        if (!input_failure(vm, frame, operation, failure)) {
            return false;
        }
        if (down && operation == NATIVE_INPUT_KEY_PRESSED && args[1].bound && args[1].value.as.boolean) {
            down = input_key_chord(vm->input, name, SDL_KMOD_CTRL | SDL_KMOD_GUI);
        }
        *result = value_bool(down);
        return true;
    }
    switch (operation) {
    case NATIVE_INPUT_POLL: {
        if (vm->automatic_frames) {
            return input_failure(vm, frame, operation, "manual polling is unavailable during automatic frames");
        }
        bool open;
        const char *failure = poll_platform(vm, &open);
        if (!failure && vm->watches.count && !graphics_is_open(vm->graphics)) {
            uint64_t now;
            if (!scheduler_now(vm, &now)) {
                return runtime_error(vm, frame, "cannot read asset watch clock");
            }
            service_asset_watches(vm, now);
        }
        return input_failure(vm, frame, operation, failure);
    }
    case NATIVE_INPUT_MOUSE_POSITION: {
        Vec2 point;
        if (!input_failure(vm, frame, operation, vm_mouse(vm, &point))) {
            return false;
        }
        *result = value_vec2(point.x, point.y);
        return true;
    }
    case NATIVE_INPUT_MOUSE_DELTA: {
        Vec2 delta = input_mouse_delta(vm->input);
        if (vm->input_trace.mode != INPUT_TRACE_REPLAY && graphics_is_open(vm->graphics)) {
            const char *failure = graphics_mouse_delta(vm->graphics, delta, &delta);
            if (!input_failure(vm, frame, operation, failure)) {
                return false;
            }
        }
        *result = value_vec2(delta.x, delta.y);
        return true;
    }
    case NATIVE_INPUT_MOUSE_WHEEL: {
        Vec2 wheel = input_mouse_wheel(vm->input);
        *result = value_vec2(wheel.x, wheel.y);
        return true;
    }
    case NATIVE_INPUT_MOUSE_CANCELED:
        *result = value_bool(input_pointer_canceled(vm->input));
        return true;
    default:
        return runtime_error(vm, frame, "invalid input operation");
    }
}

static bool animation_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "animation.%s: %s",
                                natives[operation].name.data, failure);
}

static bool dispatch_animation_notices(Vm *vm, Fiber *origin, Frame caller)
{
    if (vm->dispatching_animation) {
        return true;
    }
    vm->dispatching_animation = true;
    Span span = active_span(&caller);
    CallArgument parameters[] = {{.span = span}, {.span = span}};
    bool ok = true;
    for (size_t i = 0; ok && !vm->exit_requested && i < vm->animations.notice_count; ++i) {
        AnimationNotice notice = vm->animations.notices[i];
        if (!heap_signal(&vm->heap, notice.signal)) continue;
        Value args[] = {notice.tag, value_integer(notice.frame)};
        CallSite site = notice.tag.kind == VALUE_VOID ? (CallSite){0} : (CallSite){parameters, 2};
        ok = dispatch_native_signal(vm, origin, caller, notice.signal, site, site.count ? args : NULL);
    }
    animation_clear_notices(&vm->animations);
    vm->dispatching_animation = false;
    return ok;
}

static bool read_animation_frame(Vm *vm, const Frame *frame, const Slot *args, size_t index, double seconds,
                                 AnimationFrameSpec *result)
{
    Span span = active_span(frame);
    Value cell;
    if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[2].value, index, &cell))) {
        return false;
    }
    if (cell.kind == VALUE_RECT) {
        result->irregular = true;
        result->region = cell.as.rect;
    } else if (!value_as_integer(cell, &result->cell)) {
        return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "frames must be sheet cell integers or rectangles");
    }
    if (args[4].bound) {
        Value duration, coerced;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[4].value, index, &duration))) {
            return false;
        }
        if (value_coerce(duration, TYPE_FLOAT, &coerced)) {
            return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "frame durations must be numbers");
        }
        seconds = coerced.as.decimal;
    }
    if (!game_clock_duration(seconds, &result->duration) || !result->duration) {
        return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "frame durations must be positive seconds");
    }
    if (args[6].bound) {
        Value event;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[6].value, index, &event))) {
            return false;
        }
        if (event.kind != VALUE_NIL) {
            if (value_type(event) != TYPE_STRING) {
                return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "frame events must be strings or nil");
            }
            result->event = event;
        }
    }
    return true;
}

static bool native_animation_add(Vm *vm, const Frame *frame, AnimationDef *definition, const Slot *args)
{
    Span span = active_span(frame);
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[2].value, &count))) {
        return false;
    }
    if (!count || count > ANIMATION_FRAME_LIMIT) {
        return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "animation clip must contain 1..4096 frames");
    }
    for (size_t option = 4; option <= 6; option += 2) {
        if (args[option].bound) {
            size_t length;
            if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[option].value, &length))) {
                return false;
            }
            if (length != count) {
                return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "durations and events must have one entry per frame");
            }
        }
    }
    double fps = args[3].bound ? args[3].value.as.decimal : 12;
    if (!(fps > 0) || !isfinite(fps)) {
        return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "animation FPS must be positive and finite");
    }
    AnimationFrameSpec *frames = calloc(count, sizeof *frames);
    if (!frames) {
        return animation_failure(vm, frame, NATIVE_ANIMATION_ADD, "out of memory copying animation frames");
    }
    bool ok = true;
    for (size_t i = 0; ok && i < count; ++i) {
        ok = read_animation_frame(vm, frame, args, i, 1 / fps, frames + i);
    }
    if (ok) {
        const char *failure = animation_add(definition, value_string_text(args[1].value), frames, count,
                                            !args[5].bound || args[5].value.as.boolean);
        ok = animation_failure(vm, frame, NATIVE_ANIMATION_ADD, failure);
    }
    free(frames);
    return ok;
}

static bool native_animation_definition(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    AnimationDef *definition;
    if (operation == NATIVE_ANIMATION_CREATE) {
        Image *sheet;
        if (!check_heap(vm, frame, span, heap_get_image(&vm->heap, args[0].value, &sheet))) {
            return false;
        }
        if (args[1].bound != args[2].bound) {
            return animation_failure(vm, frame, operation, "provide both animation cell dimensions");
        }
        int64_t width = args[1].bound ? args[1].value.as.integer : 0;
        int64_t height = args[2].bound ? args[2].value.as.integer : 0;
        if (args[1].bound && (!width || !height)) {
            return animation_failure(vm, frame, operation, "animation frame must fit inside the sheet");
        }
        const char *failure = animation_create(sheet, width, height, &definition);
        if (!animation_failure(vm, frame, operation, failure)) {
            return false;
        }
        HeapStatus status = heap_make_animation(&vm->heap, definition, frame->id, site, result);
        if (status != HEAP_OK) {
            animation_release(definition);
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_animation(&vm->heap, args[0].value, &definition))) {
        return false;
    }
    if (operation == NATIVE_ANIMATION_ADD) {
        return native_animation_add(vm, frame, definition, args);
    }
    Animator *player;
    const char *failure = animation_instance(&vm->animations, definition, !args[1].bound || args[1].value.as.boolean,
                                            args[2].bound && args[2].value.as.boolean, &player);
    if (!animation_failure(vm, frame, operation, failure)) {
        return false;
    }
    HeapStatus status = heap_make_animator(&vm->heap, player, frame->id, site, result);
    if (status != HEAP_OK) {
        animation_destroy_player(player);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_animation_clips(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    const AnimationDef *definition;
    Value source = args[0].value;
    if (source.kind == VALUE_ANIMATOR) {
        Animator *player;
        if (!check_heap(vm, frame, span, heap_get_animator(&vm->heap, source, &player))) {
            return false;
        }
        definition = animation_definition(player);
    } else if (source.kind == VALUE_ANIMATION) {
        AnimationDef *owned;
        if (!check_heap(vm, frame, span, heap_get_animation(&vm->heap, source, &owned))) {
            return false;
        }
        definition = owned;
    } else {
        return animation_failure(vm, frame, operation, "expected an animation definition or playback instance");
    }
    if (operation == NATIVE_ANIMATION_HAS_CLIP) {
        Text name = value_string_text(args[1].value);
        size_t index;
        *result = value_bool(name.length && animation_clip_index(definition, name, &index));
        return true;
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    size_t count = animation_clip_count(definition);
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value item;
        if (!owned_string(vm, frame, animation_clip_name(definition, i), &item)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, item, false);
        value_release(item);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool edit_animation_definition(Vm *vm, const Frame *frame, Value source, AnimationDef **result)
{
    Span span = active_span(frame);
    if (source.kind == VALUE_ANIMATOR) {
        Animator *player;
        if (!check_heap(vm, frame, span, heap_get_animator(&vm->heap, source, &player))) return false;
        *result = animation_definition(player);
        return true;
    }
    return check_heap(vm, frame, span, heap_get_animation(&vm->heap, source, result));
}

static bool read_sequence_frame(Vm *vm, const Frame *frame, Value input, const Image *source,
                                AnimationImageSpec *spec)
{
    Span span = active_span(frame);
    spec->image = source;
    Value image = input, region = {.kind = VALUE_NIL}, duration = {.kind = VALUE_NIL}, event = {.kind = VALUE_NIL};
    if (input.kind == VALUE_RECT) {
        region = input;
        image.kind = VALUE_NIL;
    } else if (input.kind == VALUE_DICT) {
        image = ui_contract_field(&vm->heap, input, "image");
        region = ui_contract_field(&vm->heap, input, "region");
        duration = ui_contract_field(&vm->heap, input, "duration");
        event = ui_contract_field(&vm->heap, input, "event");
    }
    if (image.kind != VALUE_NIL) {
        Image *handle;
        if (!check_heap(vm, frame, span, heap_get_image(&vm->heap, image, &handle))) return false;
        spec->image = handle;
    }
    if (region.kind != VALUE_NIL) {
        if (region.kind != VALUE_RECT)
            return animation_failure(vm, frame, NATIVE_ANIMATION_SET_CLIP, "frame region must be a rectangle");
        spec->region = region.as.rect;
        spec->has_region = true;
    }
    if (duration.kind != VALUE_NIL) {
        Value number;
        if (value_coerce(duration, TYPE_FLOAT, &number) || !(number.as.decimal > 0))
            return animation_failure(vm, frame, NATIVE_ANIMATION_SET_CLIP, "frame duration must be positive seconds or nil");
        spec->duration = number.as.decimal;
    }
    if (event.kind != VALUE_NIL) spec->event = event;
    return true;
}

static bool native_sequence_set_clip(Vm *vm, const Frame *frame, AnimationDef *definition, const Slot *args)
{
    Span span = active_span(frame);
    Image *source = NULL;
    if (args[5].bound && !check_heap(vm, frame, span, heap_get_image(&vm->heap, args[5].value, &source))) return false;
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[2].value, &count))) return false;
    if (count > ANIMATION_FRAME_LIMIT)
        return animation_failure(vm, frame, NATIVE_ANIMATION_SET_CLIP, "animation clip supports at most 4096 frames");
    AnimationImageSpec *specs = count ? calloc(count, sizeof *specs) : NULL;
    if (count && !specs)
        return animation_failure(vm, frame, NATIVE_ANIMATION_SET_CLIP, "out of memory reading animation frames");
    bool ok = true;
    for (size_t i = 0; i < count && ok; ++i) {
        Value entry;
        ok = check_heap(vm, frame, span, heap_array_get(&vm->heap, args[2].value, i, &entry)) &&
             read_sequence_frame(vm, frame, entry, source, specs + i);
    }
    if (ok) {
        const char *failure = animation_set_clip(definition, value_string_text(args[1].value), specs, count,
                                                args[3].bound ? args[3].value.as.decimal : 8,
                                                !args[4].bound || args[4].value.as.boolean, &vm->game_clock);
        ok = animation_failure(vm, frame, NATIVE_ANIMATION_SET_CLIP, failure);
    }
    free(specs);
    return ok;
}

static bool native_sequence_clip_info(Vm *vm, const Frame *frame, AnimationDef *definition,
                                      NativeId operation, Text name, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t index, count;
    double fps;
    bool loop;
    if (!animation_clip_index(definition, name, &index) || !animation_clip_info(definition, index, &count, &fps, &loop))
        return animation_failure(vm, frame, operation, "animation clip does not exist");
    if (operation == NATIVE_ANIMATION_FRAME_COUNT) {
        *result = value_integer((int64_t)count);
        return true;
    }
    const char *names[] = {"fps", "loop"};
    Value values[] = {{.kind = VALUE_FLOAT, .as.decimal = fps}, value_bool(loop)};
    if (!named_values(vm, frame, names, values, 2, result)) return false;
    Value frames = {0};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, &frames);
    if (status == HEAP_OK) {
        status = heap_dict_insert(&vm->heap, *result, value_string(text_from_cstr("frames")), frames, TYPE_INFER, true);
        if (status != HEAP_OK) heap_free(&vm->heap, frames);
    }
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        AnimationImageSpec spec;
        animation_clip_frame(definition, index, i, &spec);
        Image *copy;
        const char *failure = image_clone(spec.image, &copy);
        if (failure) {
            heap_free(&vm->heap, *result);
            return animation_failure(vm, frame, operation, failure);
        }
        Value image = {0}, entry = {0};
        status = heap_make_image(&vm->heap, copy, frame->id, site, &image);
        if (status != HEAP_OK) {
            image_destroy(copy);
            break;
        }
        const char *frame_names[] = {"duration", "event"};
        Value frame_values[] = {spec.duration > 0 ? (Value){.kind = VALUE_FLOAT, .as.decimal = spec.duration} : (Value){.kind = VALUE_NIL},
            spec.event.kind == VALUE_VOID ? (Value){.kind = VALUE_NIL} : spec.event};
        if (!named_values(vm, frame, frame_names, frame_values, 2, &entry)) {
            heap_free(&vm->heap, image);
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_dict_insert(&vm->heap, entry, value_string(text_from_cstr("image")), image, TYPE_INFER, true);
        if (status != HEAP_OK) heap_free(&vm->heap, image);
        if (status == HEAP_OK) status = heap_array_add(&vm->heap, frames, entry, true);
        if (status != HEAP_OK) heap_free(&vm->heap, entry);
    }
    if (status != HEAP_OK) heap_free(&vm->heap, *result);
    return check_heap(vm, frame, span, status);
}

static bool native_animation_grid(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    Vec2 image = args[0].value.as.vec2, cell = args[1].value.as.vec2;
    Vec2 offset = args[2].bound ? args[2].value.as.vec2 : (Vec2){0};
    Vec2 spacing = args[3].bound ? args[3].value.as.vec2 : (Vec2){0};
    size_t count;
    const char *failure = animation_grid_regions(image, cell, offset, spacing, NULL, &count);
    if (!animation_failure(vm, frame, NATIVE_ANIMATION_GRID_REGIONS, failure)) return false;
    Rect *regions = count ? malloc(count * sizeof *regions) : NULL;
    if (count && !regions) return animation_failure(vm, frame, NATIVE_ANIMATION_GRID_REGIONS, "out of memory generating animation grid");
    animation_grid_regions(image, cell, offset, spacing, regions, &count);
    HeapStatus status = heap_make_array(&vm->heap, TYPE_RECT, 0, frame->id, site, result);
    if (status == HEAP_OK) {
        status = heap_array_reserve(&vm->heap, *result, count);
        for (size_t i = 0; status == HEAP_OK && i < count; ++i)
            status = heap_array_add(&vm->heap, *result, (Value){.kind = VALUE_RECT, .as.rect = regions[i]}, false);
        if (status != HEAP_OK) heap_free(&vm->heap, *result);
    }
    free(regions);
    return check_heap(vm, frame, span, status);
}

static bool native_animation_edit(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    AnimationDef *definition;
    if (operation == NATIVE_ANIMATION_SEQUENCE) {
        const char *failure = animation_sequence(&definition);
        if (!animation_failure(vm, frame, operation, failure)) return false;
        HeapStatus status = heap_make_animation(&vm->heap, definition, frame->id, site, result);
        if (status != HEAP_OK) animation_release(definition);
        return check_heap(vm, frame, span, status);
    }
    if (operation == NATIVE_ANIMATION_GRID_REGIONS) return native_animation_grid(vm, frame, args, result);
    if (operation == NATIVE_ANIMATION_CLIP_INFO || operation == NATIVE_ANIMATION_FRAME_COUNT) {
        return edit_animation_definition(vm, frame, args[0].value, &definition) &&
               native_sequence_clip_info(vm, frame, definition, operation, value_string_text(args[1].value), result);
    }
    if (operation >= NATIVE_ANIMATION_SELECT) {
        Animator *player;
        if (!check_heap(vm, frame, span, heap_get_animator(&vm->heap, args[0].value, &player))) return false;
        if (operation == NATIVE_ANIMATION_DEFINITION) {
            definition = animation_definition(player);
            animation_retain(definition);
            HeapStatus status = heap_make_animation(&vm->heap, definition, frame->id, site, result);
            if (status != HEAP_OK) animation_release(definition);
            return check_heap(vm, frame, span, status);
        }
        if (operation == NATIVE_ANIMATION_SPEED) {
            *result = (Value){.kind = VALUE_FLOAT, .as.decimal = animation_playback_speed(player)};
            return true;
        }
        uint64_t now;
        if (!scheduler_now(vm, &now)) return animation_failure(vm, frame, operation, "cannot read animation clock");
        if (operation == NATIVE_ANIMATION_SELECT)
            return animation_failure(vm, frame, operation, animation_select(player, value_string_text(args[1].value), &vm->game_clock));
        if (!check_heap(vm, frame, span, heap_get_animation(&vm->heap, args[1].value, &definition))) return false;
        return animation_failure(vm, frame, operation, animation_replace_definition(player, definition, &vm->game_clock));
    }
    if (!check_heap(vm, frame, span, heap_get_animation(&vm->heap, args[0].value, &definition))) return false;
    Text name = value_string_text(args[1].value);
    if (operation == NATIVE_ANIMATION_RENAME_CLIP)
        return animation_failure(vm, frame, operation, animation_rename_clip(definition, name, value_string_text(args[2].value)));
    if (operation == NATIVE_ANIMATION_DUPLICATE_CLIP)
        return animation_failure(vm, frame, operation, animation_duplicate_clip(definition, name, value_string_text(args[2].value)));
    uint64_t now;
    if (!scheduler_now(vm, &now)) return animation_failure(vm, frame, operation, "cannot read animation clock");
    if (operation == NATIVE_ANIMATION_DELETE_CLIP)
        return animation_failure(vm, frame, operation, animation_delete_clip(definition, name, &vm->game_clock));
    return native_sequence_set_clip(vm, frame, definition, args);
}

static bool native_animation(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation <= NATIVE_ANIMATION_INSTANCE) {
        return native_animation_definition(vm, frame, operation, args, result);
    }
    if (operation == NATIVE_ANIMATION_HAS_CLIP || operation == NATIVE_ANIMATION_CLIPS) {
        return native_animation_clips(vm, frame, operation, args, result);
    }
    Span span = active_span(frame);
    Animator *player;
    if (!check_heap(vm, frame, span, heap_get_animator(&vm->heap, args[0].value, &player))) {
        return false;
    }
    if (operation == NATIVE_ANIMATION_EVENT || operation == NATIVE_ANIMATION_FINISHED) {
        bool event = operation == NATIVE_ANIMATION_EVENT;
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_animator_signal(&vm->heap, args[0].value, event ? ANIMATION_EVENT : ANIMATION_FINISHED,
                                                 event ? &animation_event_info : &animation_finished_info, frame->id, site, result);
        return check_heap(vm, frame, span, status);
    }
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return animation_failure(vm, frame, operation, "cannot read animation clock");
    }
    const char *failure = animation_sync(player, &vm->game_clock);
    if (!animation_failure(vm, frame, operation, failure)) {
        return false;
    }
    switch (operation) {
    case NATIVE_ANIMATION_PLAY: {
        AnimationDirection direction = args[2].bound ? (AnimationDirection)args[2].value.as.enumeration.integer :
                                                       ANIMATION_FORWARD;
        failure = animation_play(player, value_string_text(args[1].value), direction, args[3].bound ? args[3].value.as.boolean : -1,
                                 !args[4].bound || args[4].value.as.boolean, &vm->game_clock);
        break;
    }
    case NATIVE_ANIMATION_PAUSE: case NATIVE_ANIMATION_RESUME:
        failure = animation_pause(player, operation == NATIVE_ANIMATION_PAUSE, &vm->game_clock);
        break;
    case NATIVE_ANIMATION_STOP: animation_stop(player); break;
    case NATIVE_ANIMATION_SET_SPEED:
        failure = animation_speed(player, args[1].value.as.decimal, &vm->game_clock);
        break;
    case NATIVE_ANIMATION_SET_FRAME: failure = animation_set_frame(player, args[1].value.as.integer); break;
    case NATIVE_ANIMATION_SET_PROGRESS: failure = animation_set_progress(player, args[1].value.as.decimal); break;
    case NATIVE_ANIMATION_PROGRESS: {
        double progress;
        *result = animation_progress(player, &progress) ? (Value){VALUE_FLOAT, {.decimal = progress}} :
                                                        (Value){.kind = VALUE_NIL};
        break;
    }
    case NATIVE_ANIMATION_CURRENT_CLIP: {
        Text name = animation_current_clip(player);
        *result = (Value){.kind = VALUE_NIL};
        if (name.length && !owned_string(vm, frame, name, result)) {
            return false;
        }
        break;
    }
    case NATIVE_ANIMATION_FRAME: case NATIVE_ANIMATION_CELL: {
        int64_t selected;
        if (!animation_frame(player, operation == NATIVE_ANIMATION_CELL, &selected)) {
            if (animation_editable(animation_definition(player))) {
                *result = operation == NATIVE_ANIMATION_FRAME ? value_integer(-1) : (Value){.kind = VALUE_NIL};
                break;
            }
            return animation_failure(vm, frame, operation, "animation instance has no selected clip");
        }
        *result = selected >= 0 ? value_integer(selected) : (Value){.kind = VALUE_NIL};
        break;
    }
    case NATIVE_ANIMATION_IS_PLAYING: case NATIVE_ANIMATION_IS_PAUSED:
        *result = value_bool(animation_state(player) == (operation == NATIVE_ANIMATION_IS_PLAYING ? ANIMATION_PLAYING : ANIMATION_PAUSED));
        break;
    case NATIVE_ANIMATION_UPDATE: failure = animation_update(player, args[1].value.as.decimal); break;
    default: return runtime_error(vm, frame, "invalid animation operation");
    }
    return animation_failure(vm, frame, operation, failure) && dispatch_animation_notices(vm, vm->fiber, *frame);
}

typedef struct {
    Vm *vm;
    Frame caller;
} TweenVm;

static bool tween_host_alive(void *context, Value target)
{
    TweenVm *runtime = context;
    return heap_check(&runtime->vm->heap, target) == HEAP_OK;
}

static bool tween_host_read(void *context, const TweenSpec *track, Value *result)
{
    TweenVm *runtime = context;
    if (!index_value(runtime->vm, &runtime->caller, track->target, track->key, NULL, result)) {
        return false;
    }
    if (!tween_values_compatible(*result, track->to)) {
        value_release(*result);
        return runtime_error(runtime->vm, &runtime->caller, "tween property no longer matches its endpoint type");
    }
    return true;
}

static bool tween_host_apply(void *context, const TweenSpec *track, Value value)
{
    TweenVm *runtime = context;
    Vm *vm = runtime->vm;
    if (vm->exit_requested) {
        return true;
    }
    if (track->kind == TWEEN_PROPERTY) {
        return set_index(vm, &runtime->caller, track->target, track->key, value);
    }
    Fiber *origin = vm->fiber;
    Fiber callback = {0};
    record_fiber_origin(&callback, origin);
    vm->fiber = &callback;
    CallArgument argument = {.span = active_span(&runtime->caller)};
    CallSite site = {&argument, 1};
    bool ok = invoke(vm, runtime->caller, track->callback, site, NO_INDEX, &value, false) && execute_guarded(vm, 0, 0, false);
    if (ok && !vm->exit_requested && callback.result.kind != VALUE_VOID) {
        if (callback.result_frame) {
            heap_unwind(&vm->heap, callback.result_frame);
        }
        ok = runtime_error(vm, &runtime->caller, "tween callback returned a value");
    }
    Failure failure = dispose_fiber(vm, &callback);
    vm->fiber = origin;
    if (!ok || failure.diag.code) {
        restore_failure(vm, failure);
        return false;
    }
    discard_failure(failure);
    return true;
}

static TweenHost tween_host(TweenVm *context)
{
    return (TweenHost){context, tween_host_alive, tween_host_read, tween_host_apply};
}

static bool tween_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "tween.%s: %s", natives[operation].name.data, failure);
}

static bool dispatch_tween_notices(Vm *vm, Fiber *origin, Frame caller)
{
    if (vm->dispatching_tweens) {
        return true;
    }
    vm->dispatching_tweens = true;
    CallArgument parameter = {.span = active_span(&caller)};
    CallSite site = {&parameter, 1};
    bool ok = true;
    for (size_t i = 0; ok && !vm->exit_requested && i < vm->tweens.notice_count; ++i) {
        TweenNotice notice = vm->tweens.notices[i];
        Value reason = (Value){VALUE_ENUM, {.enumeration = {TYPE_TWEEN_STATE, notice.state}}};
        ok = dispatch_native_signal(vm, origin, caller, notice.signal, site, &reason);
    }
    vm->tweens.notice_count = 0;
    vm->dispatching_tweens = false;
    return ok;
}

static bool own_tween(Vm *vm, const Frame *frame, Tween *tween, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_tween(&vm->heap, tween, frame->id, site, result);
    if (status != HEAP_OK) {
        tween_destroy(tween);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_tween_group(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[0].value, &count))) {
        return false;
    }
    if (!count || count > TWEEN_TRACK_LIMIT) {
        return tween_failure(vm, frame, operation, "a tween group needs 1..4096 children");
    }
    Tween **children = malloc(count * sizeof *children);
    if (!children) {
        return tween_failure(vm, frame, operation, "out of memory reading tween group");
    }
    bool ok = true;
    for (size_t i = 0; ok && i < count; ++i) {
        Value child;
        ok = check_heap(vm, frame, span, heap_array_get(&vm->heap, args[0].value, i, &child)) &&
             check_heap(vm, frame, span, heap_get_tween(&vm->heap, child, children + i));
    }
    Tween *tween;
    if (ok) {
        TweenOptions options = {!args[1].bound || args[1].value.as.boolean, args[2].bound && args[2].value.as.boolean};
        const char *failure = tween_group(&vm->tweens, children, count, operation == NATIVE_TWEEN_PARALLEL, options, &tween);
        ok = tween_failure(vm, frame, operation, failure);
    }
    free(children);
    return ok && own_tween(vm, frame, tween, result);
}

static bool native_tween_leaf(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    TweenSpec spec = {.ease = NATIVE_EASE_LINEAR};
    size_t seconds_arg = operation == NATIVE_TWEEN_PROPERTY ? 3 : operation == NATIVE_TWEEN_CALLBACK ? 2 : 0;
    if (!game_clock_duration(args[seconds_arg].value.as.decimal, &spec.duration)) {
        return tween_failure(vm, frame, operation, "invalid tween duration");
    }
    size_t options_arg = operation == NATIVE_TWEEN_WAIT ? 1 : 5;
    TweenOptions options = {!args[options_arg].bound || args[options_arg].value.as.boolean,
                            args[options_arg + 1].bound && args[options_arg + 1].value.as.boolean};
    if (operation != NATIVE_TWEEN_WAIT && args[4].bound) {
        spec.ease = (NativeId)(NATIVE_EASE_LINEAR + args[4].value.as.enumeration.integer);
    }
    if (operation == NATIVE_TWEEN_PROPERTY) {
        spec.kind = TWEEN_PROPERTY;
        spec.target = heap_borrow(args[0].value);
        spec.key = args[1].value;
        spec.to = args[2].value;
        if (spec.target.kind != VALUE_ARRAY && spec.target.kind != VALUE_DICT) {
            return tween_failure(vm, frame, operation, "tween property target must be a dictionary, record or array");
        }
        if (!index_value(vm, frame, spec.target, spec.key, NULL, &spec.from)) {
            return false;
        }
    } else if (operation == NATIVE_TWEEN_CALLBACK) {
        spec.kind = TWEEN_CALLBACK;
        spec.from = args[0].value;
        spec.to = args[1].value;
        spec.callback = args[3].value;
        if (spec.callback.kind != VALUE_FN && spec.callback.kind != VALUE_CLOSURE) {
            return tween_failure(vm, frame, operation, "tween callback must be a synchronous function with one argument and no result");
        }
        uint32_t function = value_script_function(spec.callback);
        const Function *fn = vm->program->functions.data[function];
        if (fn->may_await || fn->parameter_count != 1 || (fn->result != TYPE_VOID && !fn->implicit_result)) {
            return tween_failure(vm, frame, operation, "tween callback must be a synchronous function with one argument and no result");
        }
    } else {
        spec.kind = TWEEN_WAIT;
    }
    Tween *tween;
    const char *failure = tween_create(&vm->tweens, &spec, options, &tween);
    if (spec.kind == TWEEN_PROPERTY) {
        value_release(spec.from);
    }
    return tween_failure(vm, frame, operation, failure) && own_tween(vm, frame, tween, result);
}

static bool native_tween(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation <= NATIVE_TWEEN_WAIT) {
        return native_tween_leaf(vm, frame, operation, args, result);
    }
    if (operation <= NATIVE_TWEEN_PARALLEL) {
        return native_tween_group(vm, frame, operation, args, result);
    }
    Span span = active_span(frame);
    if (operation == NATIVE_TWEEN_FINISHED) {
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span, heap_tween_signal(&vm->heap, args[0].value, &tween_finished_info, frame->id, site, result));
    }
    Tween *tween;
    if (!check_heap(vm, frame, span, heap_get_tween(&vm->heap, args[0].value, &tween))) {
        return false;
    }
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return tween_failure(vm, frame, operation, "cannot read tween clock");
    }
    TweenVm context = {vm, *frame};
    TweenHost host = tween_host(&context);
    const char *failure = NULL;
    bool ok;
    switch (operation) {
    case NATIVE_TWEEN_PLAY: ok = tween_play(tween, &vm->game_clock, &host, &failure); break;
    case NATIVE_TWEEN_PAUSE: case NATIVE_TWEEN_RESUME: case NATIVE_TWEEN_STOP: {
        TweenState state = operation == NATIVE_TWEEN_PAUSE ? TWEEN_PAUSED :
                           operation == NATIVE_TWEEN_RESUME ? TWEEN_PLAYING : TWEEN_STOPPED;
        ok = tween_change(tween, state, &vm->game_clock, &host, &failure);
        break;
    }
    case NATIVE_TWEEN_UPDATE: ok = tween_update(tween, args[1].value.as.decimal, &host, &failure); break;
    case NATIVE_TWEEN_STATUS: case NATIVE_TWEEN_IS_PLAYING: {
        TweenState state;
        ok = tween_read_state(tween, &vm->game_clock, &host, &state, &failure);
        if (ok) {
            *result = operation == NATIVE_TWEEN_STATUS ? (Value){VALUE_ENUM, {.enumeration = {TYPE_TWEEN_STATE, state}}} :
                                                       value_bool(state == TWEEN_PLAYING);
        }
        break;
    }
    default: return runtime_error(vm, frame, "invalid tween operation");
    }
    if (!tween_failure(vm, frame, operation, failure) || !ok) {
        return false;
    }
    return dispatch_tween_notices(vm, vm->fiber, *frame);
}

static bool tilemap_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "tilemap.%s: %s",
                               natives[operation].name.data, failure);
}

static bool tilemap_resolve_layer(Vm *vm, const Frame *frame, NativeId operation, const Tilemap *map,
                                  const Slot *argument, int64_t fallback, int64_t *index)
{
    if (!argument->bound) {
        *index = fallback;
        return true;
    }
    if (value_as_integer(argument->value, index)) {
        return true;
    }
    if (value_type(argument->value) == TYPE_STRING) {
        *index = tilemap_layer_index(map, value_string_text(argument->value));
        return tilemap_failure(vm, frame, operation, *index >= 0 ? NULL : "tilemap layer name was not found");
    }
    return tilemap_failure(vm, frame, operation, "layer must be an integer index or a string name");
}

static bool debug_draw_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "debug.%s: %s",
                               natives[operation].name.data, failure);
}

static bool draw_performance(Vm *vm, const Frame *frame, Vec2 position)
{
    const RuntimeStats *stats = &vm->stats;
    const NativeId operation = NATIVE_DEBUG_DRAW_PERFORMANCE;
    if (!stats->enabled) {
        return true;
    }
    Vec2 size;
    if (!graphics_target_size(vm->graphics, &size)) {
        return debug_draw_failure(vm, frame, operation, "a window or canvas drawing target is required");
    }
    const RenderMetrics *render = vm->options->profile ? &vm->options->profile->render : &stats->render;
    HeapUsage heap = heap_usage(&vm->heap);
    char timing[64] = "Frame timing pending";
    if (stats->frame_ns) {
        double seconds = (double)stats->frame_ns / 1e9;
        snprintf(timing, sizeof timing, "%.1f FPS   %.2f ms", 1 / seconds, seconds * 1000);
    }
    char buffer[192];
    snprintf(buffer, sizeof buffer, "%s\nDraw calls  %" PRIu64 "\nManaged  %.1f KiB (%zu allocations)",
             timing, render->draw_calls - stats->render_start.draw_calls, (double)heap.bytes / 1024, heap.allocations);
    Font *font;
    const char *failure = font_builtin(&vm->fonts, &font);
    TextLayout layout = {0};
    if (!failure) {
        TextLayoutOptions options = {.size = 12};
        failure = text_layout(font, text_from_cstr(buffer), &options, &layout);
    }
    if (!failure) {
        failure = graphics_set_camera(vm->graphics, NULL);
        if (!failure) {
            Rect panel = {position.x, position.y, layout.width + 12, layout.height + 10};
            failure = draw_rect(vm->graphics, panel, true, 1, UINT32_C(0x131922ec));
            if (!failure) {
                failure = text_draw_layout(vm->graphics, &layout, (Vec2){position.x + 6, position.y + 5}, UINT32_MAX);
            }
        }
        const char *restore = graphics_set_camera(vm->graphics, heap_camera(&vm->heap, vm->active_camera));
        failure = failure ? failure : restore;
    }
    text_layout_destroy(&layout);
    return debug_draw_failure(vm, frame, operation, failure);
}

static bool native_debug_draw(Vm *vm, const Frame *frame, NativeId operation, const Slot *args)
{
    Vec2 size;
    if (!graphics_target_size(vm->graphics, &size)) {
        return debug_draw_failure(vm, frame, operation, "a window or canvas drawing target is required");
    }
    if (!apply_draw_camera(vm, frame)) {
        return false;
    }
    Span span = active_span(frame);
    const char *failure = NULL;
    if (operation == NATIVE_DEBUG_DRAW_CAMERA) {
        Camera *camera;
        if (!check_heap(vm, frame, span, heap_get_camera(&vm->heap, args[0].value, &camera))) {
            return false;
        }
        failure = debug_draw_camera(vm->graphics, camera, args[1].bound ? args[1].value.as.vec2 : size,
            args[2].bound ? args[2].value.as.color : UINT32_C(0x77d9ffff));
    } else if (operation == NATIVE_DEBUG_DRAW_ENTITIES) {
        failure = debug_draw_entities(&vm->heap, vm->graphics, args[0].value,
            args[1].bound ? args[1].value.as.vec2 : (Vec2){0},
            args[2].bound ? args[2].value.as.color : UINT32_C(0xffd75fff));
    } else {
        CameraTransform view;
        const Camera *camera = heap_camera(&vm->heap, vm->active_camera);
        if (!camera_transform(camera, size, &view)) {
            return debug_draw_failure(vm, frame, operation, "invalid drawing target dimensions");
        }
        if (operation == NATIVE_DEBUG_DRAW_NAVIGATION) {
            PathGrid *grid;
            if (!check_heap(vm, frame, span, heap_get_path_grid(&vm->heap, args[0].value, &grid))) {
                return false;
            }
            NavigationOverlay overlay = {
                .position = args[2].bound ? args[2].value.as.vec2 : (Vec2){0},
                .cell_size = args[1].value.as.vec2,
                .projection = args[3].bound ? (TilemapProjection)args[3].value.as.enumeration.integer : TILEMAP_ORTHOGONAL,
                .lines = args[4].bound ? args[4].value.as.color : UINT32_C(0x64e1a080),
                .blocked = args[5].bound ? args[5].value.as.color : UINT32_C(0xf0475480),
                .weighted = args[6].bound ? args[6].value.as.color : UINT32_C(0xffcf5680),
            };
            failure = debug_draw_navigation(vm->graphics, &view, grid, &overlay);
        } else {
            Tilemap *map;
            if (!check_heap(vm, frame, span, heap_get_tilemap(&vm->heap, args[0].value, &map))) {
                return false;
            }
            int64_t layer = -1;
            if (args[2].bound && !value_as_integer(args[2].value, &layer)) {
                if (value_type(args[2].value) != TYPE_STRING) {
                    return debug_draw_failure(vm, frame, operation, "layer must be an integer index or a string name");
                }
                layer = tilemap_layer_index(map, value_string_text(args[2].value));
                if (layer < 0) {
                    return debug_draw_failure(vm, frame, operation, "tilemap layer name was not found");
                }
            }
            failure = tilemap_draw_collision(map, vm->graphics, &view,
                args[1].bound ? args[1].value.as.vec2 : (Vec2){0}, layer,
                args[3].bound ? args[3].value.as.color : UINT32_C(0xff8578ff));
        }
    }
    return debug_draw_failure(vm, frame, operation, failure);
}

static bool own_tilemap(Vm *vm, const Frame *frame, Tilemap *map, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_tilemap(&vm->heap, map, frame->id, site, result);
    if (status != HEAP_OK) {
        tilemap_destroy(map);
    }
    return check_heap(vm, frame, span, status);
}

static bool own_path_grid(Vm *vm, const Frame *frame, PathGrid *grid, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_path_grid(&vm->heap, grid, frame->id, site, result);
    if (status != HEAP_OK) {
        path_grid_destroy(grid);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_tilemap_create(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    TilemapProjection projection = args[4].bound ? (TilemapProjection)args[4].value.as.enumeration.integer : TILEMAP_ORTHOGONAL;
    Tilemap *map = NULL;
    const char *failure = tilemap_create(args[0].value.as.integer, args[1].value.as.integer,
        args[2].value.as.integer, args[3].value.as.integer, projection,
        !args[5].bound || args[5].value.as.boolean, args[6].bound && args[6].value.as.boolean, &map);
    if (!failure) {
        int64_t layer;
        failure = tilemap_add_layer(map, (TileLayerInfo){text_from_cstr("Ground"), {0, 0}, 1, true}, &layer);
    }
    if (failure) {
        tilemap_destroy(map);
        return tilemap_failure(vm, frame, NATIVE_TILEMAP_CREATE, failure);
    }
    return own_tilemap(vm, frame, map, result);
}

typedef struct {
    const char *name;
    Value value;
} TilemapField;

static Value tilemap_text(Text text)
{
    return text.length ? value_string(text) : (Value){.kind = VALUE_NIL};
}

static bool tilemap_record(Vm *vm, const Frame *frame, const TilemapField *fields, size_t count, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_dict(&vm->heap, TYPE_STRING, TYPE_ANY, false, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_dict_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value value = fields[i].value;
        if (value.kind == VALUE_STRING && !owned_string(vm, frame, value_string_text(value), &value)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        Value name = value_string(text_from_cstr(fields[i].name));
        status = heap_dict_insert(&vm->heap, *result, name, value, TYPE_INFER, false);
        value_release(value);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool tilemap_layer_record(Vm *vm, const Frame *frame, const Tilemap *map, int64_t index,
                                TileLayerInfo info, Value *result)
{
    const TileLayerSource *source = tilemap_layer_source(map, index);
    Value nil = {.kind = VALUE_NIL};
    Value type = {VALUE_ENUM, {.enumeration = {TYPE_TILEMAP_LAYER_KIND, source->kind}}};
    const TilemapField fields[] = {
        {"name", tilemap_text(info.name)}, {"index", value_integer(index)},
        {"offset", value_vec2(info.offset.x, info.offset.y)}, {"opacity", {VALUE_FLOAT, {.decimal = info.opacity}}},
        {"visible", value_bool(info.visible)}, {"type", type}, {"kind", type},
        {"id", source->id ? value_integer(source->id) : nil}, {"iid", tilemap_text(source->iid)},
        {"definition_uid", source->definition_uid >= 0 ? value_integer(source->definition_uid) : nil},
        {"size", value_vec2(source->size.x, source->size.y)}, {"cell_size", value_vec2(source->cell_size.x, source->cell_size.y)},
        {"parallax", value_vec2(source->parallax.x, source->parallax.y)},
        {"image_path", tilemap_text(source->image_path)},
    };
    return tilemap_record(vm, frame, fields, sizeof fields / sizeof *fields, result);
}

static bool native_tilemap_layer(Vm *vm, const Frame *frame, NativeId operation, Tilemap *map,
                                const Slot *args, Value *result)
{
    const char *failure;
    int64_t index;
    TileLayerInfo info;
    if (operation == NATIVE_TILEMAP_ADD_LAYER) {
        info = (TileLayerInfo){value_string_text(args[1].value), args[3].bound ? args[3].value.as.vec2 : (Vec2){0, 0},
                               args[2].bound ? args[2].value.as.decimal : 1, !args[4].bound || args[4].value.as.boolean};
        failure = valid_utf8(info.name) ? tilemap_add_layer(map, info, &index) : "layer name must be valid UTF-8";
        if (!failure) {
            *result = value_integer(index);
        }
        return tilemap_failure(vm, frame, operation, failure);
    }
    if (!tilemap_resolve_layer(vm, frame, operation, map, args + 1, 0, &index)) {
        return false;
    }
    failure = tilemap_get_layer(map, index, &info);
    if (failure) {
        return tilemap_failure(vm, frame, operation, failure);
    }
    if (operation == NATIVE_TILEMAP_SET_LAYER) {
        if (args[2].bound) {
            info.visible = args[2].value.as.boolean;
        }
        if (args[3].bound) {
            info.opacity = args[3].value.as.decimal;
        }
        if (args[4].bound) {
            info.offset = args[4].value.as.vec2;
        }
        return tilemap_failure(vm, frame, operation, tilemap_set_layer(map, index, info));
    }
    return tilemap_layer_record(vm, frame, map, index, info, result);
}

static bool native_tilemap_tileset(Vm *vm, const Frame *frame, Tilemap *map, const Slot *args, Value *result)
{
    Image *sheet;
    if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, args[1].value, &sheet))) {
        return false;
    }
    Vec2 size = tilemap_tile_size(map);
    int64_t width = args[2].bound ? args[2].value.as.integer : (int64_t)size.x;
    int64_t height = args[3].bound ? args[3].value.as.integer : (int64_t)size.y;
    int64_t margin = args[4].bound ? args[4].value.as.integer : 0;
    int64_t spacing = args[5].bound ? args[5].value.as.integer : 0;
    if (width < 1 || height < 1 || margin < 0 || spacing < 0 || width > INT_MAX ||
        height > INT_MAX || margin > INT_MAX || spacing > INT_MAX) {
        return tilemap_failure(vm, frame, NATIVE_TILEMAP_ADD_TILESET, "invalid tileset dimensions or spacing");
    }
    TilesetLayout layout = {(int)width, (int)height, (int)margin, (int)spacing,
                            args[6].bound ? args[6].value.as.vec2 : (Vec2){0, 0}};
    int64_t first;
    const char *failure = tilemap_add_tileset(map, sheet, layout, &first);
    if (!failure) {
        *result = value_integer(first);
    }
    return tilemap_failure(vm, frame, NATIVE_TILEMAP_ADD_TILESET, failure);
}

static bool pack_tilemap_cell(Vm *vm, const Frame *frame, NativeId operation, int64_t id, const Slot *options,
                              uint32_t *result)
{
    bool flip_x = options[0].bound && options[0].value.as.boolean;
    bool flip_y = options[1].bound && options[1].value.as.boolean;
    int64_t rotation = options[2].bound ? options[2].value.as.integer : 0;
    return tilemap_pack_cell(id, flip_x, flip_y, rotation, result) ||
        tilemap_failure(vm, frame, operation, "expected a tile ID and a rotation in multiples of 90 degrees");
}

static bool native_tilemap_cells(Vm *vm, const Frame *frame, NativeId operation, Tilemap *map,
                                 const Slot *args, Value *result)
{
    int64_t x = args[1].value.as.integer, y = args[2].value.as.integer;
    if (operation == NATIVE_TILEMAP_IN_BOUNDS) {
        *result = value_bool(tilemap_in_bounds(map, x, y));
        return true;
    }
    int64_t layer;
    const Slot *selector = args + (operation == NATIVE_TILEMAP_SET ? 4 : 3);
    if (!tilemap_resolve_layer(vm, frame, operation, map, selector, 0, &layer)) {
        return false;
    }
    uint32_t cell;
    if (operation == NATIVE_TILEMAP_SET) {
        return pack_tilemap_cell(vm, frame, operation, args[3].value.as.integer, args + 5, &cell) &&
            tilemap_failure(vm, frame, operation, tilemap_set_cell(map, layer, x, y, cell));
    }
    const char *failure = tilemap_get_cell(map, layer, x, y, &cell);
    if (failure) {
        return tilemap_failure(vm, frame, operation, failure);
    }
    Value id = value_integer(cell & TILEMAP_CELL_ID);
    if (operation == NATIVE_TILEMAP_GET) {
        *result = id;
        return true;
    }
    const char *fields[] = {"tile", "flip_x", "flip_y", "diagonal"};
    const Value values[] = {id, value_bool((cell & TILEMAP_CELL_FLIP_X) != 0),
        value_bool((cell & TILEMAP_CELL_FLIP_Y) != 0), value_bool((cell & TILEMAP_CELL_DIAGONAL) != 0)};
    return named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, result);
}

static bool native_tilemap_edit(Vm *vm, const Frame *frame, NativeId operation, Tilemap *map,
                               const Slot *args, Value *result)
{
    if (operation == NATIVE_TILEMAP_RESIZE) {
        return tilemap_failure(vm, frame, operation, tilemap_resize(map, args[1].value.as.integer, args[2].value.as.integer));
    }
    const Slot *selector = args + (operation == NATIVE_TILEMAP_FILL ? 3 : 1);
    int64_t layer;
    if (operation == NATIVE_TILEMAP_CLEAR && selector->bound && selector->value.kind == VALUE_NIL) {
        layer = -1;
    } else if (!tilemap_resolve_layer(vm, frame, operation, map, selector, 0, &layer)) {
        return false;
    }
    switch (operation) {
    case NATIVE_TILEMAP_FILL: {
        uint32_t cell;
        return pack_tilemap_cell(vm, frame, operation, args[2].value.as.integer, args + 4, &cell) &&
            tilemap_failure(vm, frame, operation, tilemap_fill(map, layer, args[1].value.as.rect, cell));
    }
    case NATIVE_TILEMAP_CLEAR: {
        Value region = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
        const char *failure = region.kind == VALUE_NIL ? tilemap_clear(map, layer, NULL) :
            region.kind == VALUE_RECT ? tilemap_clear(map, layer, &region.as.rect) : "expected a rectangle or nil";
        return tilemap_failure(vm, frame, operation, failure);
    }
    case NATIVE_TILEMAP_REMOVE_LAYER:
        return tilemap_failure(vm, frame, operation, tilemap_remove_layer(map, layer));
    case NATIVE_TILEMAP_MOVE_LAYER:
        return tilemap_failure(vm, frame, operation, tilemap_move_layer(map, layer, args[2].value.as.integer));
    default: {
        Rect area;
        const char *failure = tilemap_dirty_region(map, layer, args[2].bound && args[2].value.as.boolean, &area);
        if (failure) {
            return tilemap_failure(vm, frame, operation, failure);
        }
        *result = area.width > 0 ? (Value){VALUE_RECT, {.rect = area}} : (Value){.kind = VALUE_NIL};
        return true;
    }
    }
}

static bool native_tilemap_point(Vm *vm, const Frame *frame, NativeId operation, const Tilemap *map,
                                 const Slot *args, Value *result)
{
    Vec2 point = args[1].value.as.vec2;
    if (operation == NATIVE_TILEMAP_PICK) {
        const Camera *camera = heap_camera(&vm->heap, vm->active_camera);
        Vec2 position = args[2].bound ? args[2].value.as.vec2 : (Vec2){0, 0};
        Vec2 center = {0, 0};
        if (args[3].bound) {
            camera = NULL;
            if (args[3].value.kind != VALUE_NIL) {
                Camera *selected;
                if (!check_heap(vm, frame, active_span(frame), heap_get_camera(&vm->heap, args[3].value, &selected))) {
                    return false;
                }
                camera = selected;
            }
        }
        if (camera) {
            Vec2 size;
            CameraTransform transform;
            if (!graphics_target_size(vm->graphics, &size) || !camera_transform(camera, size, &transform)) {
                return tilemap_failure(vm, frame, operation, "camera picking requires an active drawing surface");
            }
            point = camera_screen_to_world(&transform, point);
            center = camera_screen_to_world(&transform, (Vec2){size.x * 0.5, size.y * 0.5});
        }
        point.x -= position.x;
        point.y -= position.y;
        if (args[4].bound) {
            TileLayerInfo info;
            int64_t layer;
            if (!tilemap_resolve_layer(vm, frame, operation, map, args + 4, 0, &layer)) {
                return false;
            }
            const char *failure = tilemap_get_layer(map, layer, &info);
            if (failure) {
                return tilemap_failure(vm, frame, operation, failure);
            }
            point.x -= info.offset.x;
            point.y -= info.offset.y;
            if (camera) {
                Vec2 factor = tilemap_layer_source(map, layer)->parallax;
                Vec2 offset = tilemap_parallax_offset(map, factor, position, center);
                point.x -= offset.x;
                point.y -= offset.y;
            }
        }
    }
    point = operation == NATIVE_TILEMAP_TILE_TO_WORLD ? tilemap_to_world(map, point, args[2].bound && args[2].value.as.boolean)
                                                    : tilemap_from_world(map, point);
    if (!isfinite(point.x) || !isfinite(point.y)) {
        return tilemap_failure(vm, frame, operation, "tilemap coordinate must be finite");
    }
    *result = value_vec2(point.x, point.y);
    return true;
}

static bool native_tilemap_animate(Vm *vm, const Frame *frame, Tilemap *map, const Slot *args)
{
    Span span = active_span(frame);
    size_t count, durations;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[2].value, &count)) ||
        !check_heap(vm, frame, span, heap_count(&vm->heap, args[3].value, &durations))) {
        return false;
    }
    if (!count || count > 4096 || count != durations) {
        return tilemap_failure(vm, frame, NATIVE_TILEMAP_ANIMATE, "frames and durations must have the same length in 1..4096");
    }
    TileFrame *frames = malloc(count * sizeof *frames);
    if (!frames) {
        return tilemap_failure(vm, frame, NATIVE_TILEMAP_ANIMATE, "out of memory copying tile frames");
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count; ++i) {
        Value tile, seconds, decimal;
        int64_t id;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[2].value, i, &tile)) ||
            !check_heap(vm, frame, span, heap_array_get(&vm->heap, args[3].value, i, &seconds))) {
            free(frames);
            return false;
        }
        if (!value_as_integer(tile, &id) || id < 1 || id > TILEMAP_CELL_ID ||
            value_coerce(seconds, TYPE_FLOAT, &decimal) ||
            !game_clock_duration(decimal.as.decimal, &frames[i].duration) || !frames[i].duration) {
            failure = "tile frames need integer tile IDs and positive durations in seconds";
            break;
        }
        frames[i].tile = (uint32_t)id;
    }
    if (!failure) {
        failure = tilemap_animate(map, args[1].value.as.integer, frames, count);
    }
    free(frames);
    return tilemap_failure(vm, frame, NATIVE_TILEMAP_ANIMATE, failure);
}

static bool native_tilemap_collision(Vm *vm, const Frame *frame, NativeId operation, Tilemap *map,
                                     const Slot *args, Value *result)
{
    const char *failure;
    if (operation == NATIVE_TILEMAP_SET_COLLISION) {
        int64_t tile = args[1].value.as.integer;
        Value bounds = args[2].bound ? args[2].value : (Value){VALUE_RECT, {.rect = {0, 0, 1, 1}}};
        if (bounds.kind == VALUE_RECT || bounds.kind == VALUE_NIL) {
            failure = tilemap_set_collision(map, tile, bounds.kind == VALUE_RECT ? &bounds.as.rect : NULL);
        } else if (bounds.kind == VALUE_ARRAY) {
            Span span = active_span(frame);
            Vec2 points[128];
            size_t count;
            if (!check_heap(vm, frame, span, heap_count(&vm->heap, bounds, &count))) {
                return false;
            }
            if (count < 3 || count > sizeof points / sizeof *points) {
                return tilemap_failure(vm, frame, operation, "collision polygon needs 3..128 points");
            }
            for (size_t i = 0; i < count; ++i) {
                Value point;
                if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, bounds, i, &point))) {
                    return false;
                }
                if (point.kind != VALUE_VEC2) {
                    return tilemap_failure(vm, frame, operation, "collision polygon points must be vec2");
                }
                points[i] = point.as.vec2;
            }
            failure = tilemap_set_collision_polygon(map, tile, points, count);
        } else {
            failure = "collision shape must be a rectangle, an array of points or nil";
        }
        return tilemap_failure(vm, frame, operation, failure);
    }
    bool hit;
    int64_t layer;
    const Slot *selector = args + (operation == NATIVE_TILEMAP_SOLID ? 3 : 2);
    if (!tilemap_resolve_layer(vm, frame, operation, map, selector, -1, &layer)) {
        return false;
    }
    if (operation == NATIVE_TILEMAP_SOLID) {
        failure = tilemap_solid(map, layer, args[1].value.as.integer, args[2].value.as.integer, &hit);
    } else {
        failure = tilemap_hit(map, layer, args[1].value.as.vec2, &hit);
    }
    if (!failure) {
        *result = value_bool(hit);
    }
    return tilemap_failure(vm, frame, operation, failure);
}

static bool native_tilemap_properties(Vm *vm, const Frame *frame, NativeId operation, Tilemap *map,
                                      const Slot *args, Value *result)
{
    size_t index = operation == NATIVE_TILEMAP_PROPERTIES ? 1 : 2;
    int64_t tile = args[index].bound ? args[index].value.as.integer : 0;
    int64_t layer;
    if (!tilemap_resolve_layer(vm, frame, operation, map, args + index + 1, -1, &layer)) {
        return false;
    }
    const char *failure;
    if (operation == NATIVE_TILEMAP_SET_PROPERTIES) {
        Value encoded;
        failure = json_encode(&vm->heap, args[1].value, &encoded);
        if (!failure) {
            failure = tilemap_set_properties(map, layer, tile, value_string_text(encoded));
            value_release(encoded);
        }
    } else {
        Text source;
        failure = tilemap_properties(map, layer, tile, &source);
        if (!failure) {
            size_t offset;
            AllocationSite site = {&frame->fn->module->source, active_span(frame)};
            failure = json_parse(&vm->heap, source, frame->id, site, result, &offset);
        }
    }
    return tilemap_failure(vm, frame, operation, failure);
}

static bool native_tilemap_draw(Vm *vm, const Frame *frame, NativeId operation, Tilemap *map, const Slot *args)
{
    int64_t layer = -1;
    if ((operation == NATIVE_TILEMAP_DRAW && !tilemap_resolve_layer(vm, frame, operation, map, args + 2, -1, &layer)) ||
        !apply_draw_camera(vm, frame)) {
        return false;
    }
    const Camera *camera = heap_camera(&vm->heap, vm->active_camera);
    Vec2 size;
    CameraTransform transform;
    if (camera && (!graphics_target_size(vm->graphics, &size) || !camera_transform(camera, size, &transform))) {
        return tilemap_failure(vm, frame, operation, "drawing requires an active drawing surface");
    }
    Vec2 position = args[1].bound ? args[1].value.as.vec2 : (Vec2){0, 0};
    const CameraTransform *view = camera ? &transform : NULL;
    if (operation == NATIVE_TILEMAP_DRAW_BACKGROUND) {
        CpuMark mark = begin_measurement(&vm->stats);
        const char *failure = tilemap_draw_background(map, vm->graphics, view, position);
        if (!failure) {
            measure_tilemap(&vm->stats, mark, true, 0);
        }
        return tilemap_failure(vm, frame, operation, failure);
    }
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return tilemap_failure(vm, frame, operation, "cannot read the animation clock");
    }
    CpuMark mark = begin_measurement(&vm->stats);
    const char *failure = tilemap_draw(map, vm->graphics, view, position, layer, args[3].bound && args[3].value.as.boolean,
        game_clock_elapsed(&vm->game_clock, true), game_clock_elapsed(&vm->game_clock, false));
    if (!failure && (vm->stats.enabled || vm->options->profile)) {
        size_t items = tilemap_drawn(map);
        measure_tilemap(&vm->stats, mark, false, items);
        if (vm->options->profile) {
            vm->options->profile->tilemap_items += items;
        }
    }
    return tilemap_failure(vm, frame, operation, failure);
}

typedef enum { TILEMAP_LIST_LAYERS, TILEMAP_LIST_TILESETS, TILEMAP_LIST_NEIGHBORS } TilemapInfoList;

static bool tilemap_tileset_record(Vm *vm, const Frame *frame, const TileTilesetInfo *info, Value *result)
{
    Value nil = {.kind = VALUE_NIL};
    const TilesetLayout *layout = &info->layout;
    const TilemapField fields[] = {
        {"name", tilemap_text(info->name)}, {"source_path", tilemap_text(info->source_path)},
        {"image_path", tilemap_text(info->image_path)},
        {"image_size", info->image_path.length ? value_vec2(info->image_size.x, info->image_size.y) : nil},
        {"tile_size", value_vec2(layout->width, layout->height)}, {"offset", value_vec2(layout->offset.x, layout->offset.y)},
        {"margin", value_integer(layout->margin)}, {"spacing", value_integer(layout->spacing)},
        {"uid", info->uid >= 0 ? value_integer(info->uid) : nil},
        {"first_gid", info->first_gid ? value_integer(info->first_gid) : nil},
        {"first_tile", info->first_tile ? value_integer(info->first_tile) : nil},
        {"tile_count", value_integer((int64_t)info->count)},
    };
    return tilemap_record(vm, frame, fields, sizeof fields / sizeof *fields, result);
}

static bool tilemap_info_list(Vm *vm, const Frame *frame, const Tilemap *map, TilemapInfoList list, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t count;
    const TileTilesetInfo *tilesets = NULL;
    const TileNeighbor *neighbors = NULL;
    switch (list) {
    case TILEMAP_LIST_LAYERS: count = tilemap_layer_count(map); break;
    case TILEMAP_LIST_TILESETS: tilesets = tilemap_tilesets(map, &count); break;
    case TILEMAP_LIST_NEIGHBORS: neighbors = tilemap_neighbors(map, &count); break;
    default: return runtime_error(vm, frame, "invalid tilemap metadata list");
    }
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value item;
        bool ok;
        if (list == TILEMAP_LIST_LAYERS) {
            TileLayerInfo info;
            const char *failure = tilemap_get_layer(map, (int64_t)i, &info);
            ok = tilemap_failure(vm, frame, NATIVE_TILEMAP_INFO, failure) &&
                tilemap_layer_record(vm, frame, map, (int64_t)i, info, &item);
        } else if (list == TILEMAP_LIST_TILESETS) {
            ok = tilemap_tileset_record(vm, frame, tilesets + i, &item);
        } else {
            TileNeighbor neighbor = neighbors[i];
            const TilemapField fields[] = {
                {"iid", tilemap_text(neighbor.iid)}, {"direction", tilemap_text(neighbor.direction)},
                {"uid", neighbor.uid >= 0 ? value_integer(neighbor.uid) : (Value){.kind = VALUE_NIL}},
            };
            ok = tilemap_record(vm, frame, fields, sizeof fields / sizeof *fields, &item);
        }
        if (!ok) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, item, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, item);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool tilemap_attach_info(Vm *vm, const Frame *frame, Value record, const char *field, Value value)
{
    HeapStatus status = heap_dict_insert(&vm->heap, record, value_string(text_from_cstr(field)), value, TYPE_INFER, true);
    if (status != HEAP_OK) {
        heap_free(&vm->heap, value);
    }
    return check_heap(vm, frame, active_span(frame), status);
}

static bool native_tilemap_info(Vm *vm, const Frame *frame, const Tilemap *map, Value *result)
{
    const TileLevelInfo *level = tilemap_level_info(map);
    Vec2 size = tilemap_size(map), grid = tilemap_tile_size(map), pixels = tilemap_pixel_size(map);
    Value nil = {.kind = VALUE_NIL};
    const TilemapField fields[] = {
        {"identifier", tilemap_text(level->identifier)}, {"iid", tilemap_text(level->iid)}, {"name", tilemap_text(level->name)},
        {"uid", level->uid >= 0 ? value_integer(level->uid) : nil},
        {"size", value_vec2(size.x, size.y)}, {"cell_size", value_vec2(grid.x, grid.y)},
        {"pixel_size", value_vec2(pixels.x, pixels.y)},
        {"world_position", value_vec2(level->world_position.x, level->world_position.y)},
        {"world_depth", value_integer(level->world_depth)},
        {"parallax_origin", value_vec2(level->parallax_origin.x, level->parallax_origin.y)},
        {"projection", {VALUE_ENUM, {.enumeration = {TYPE_TILEMAP_PROJECTION, tilemap_projection(map)}}}},
        {"external_path", tilemap_text(level->external_path)}, {"background_path", tilemap_text(level->background_path)},
        {"background_mode", tilemap_text(level->background_mode)},
        {"background_color", level->has_background_color ? (Value){VALUE_COLOR, {.color = level->background_color}} : nil},
        {"background_position", level->background_image ?
            value_vec2(level->background_position.x, level->background_position.y) : nil},
        {"background_pivot", level->background_image ? value_vec2(level->background_pivot.x, level->background_pivot.y) : nil},
        {"background_scale", level->background_image ? value_vec2(level->background_scale.x, level->background_scale.y) : nil},
        {"background_crop", level->background_image ? (Value){VALUE_RECT, {.rect = level->background_crop}} : nil},
    };
    if (!tilemap_record(vm, frame, fields, sizeof fields / sizeof *fields, result)) {
        return false;
    }
    static const char *const names[] = {
        [TILEMAP_LIST_LAYERS] = "layers", [TILEMAP_LIST_TILESETS] = "tilesets", [TILEMAP_LIST_NEIGHBORS] = "neighbors",
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        Value collection;
        if (!tilemap_info_list(vm, frame, map, (TilemapInfoList)i, &collection) ||
            !tilemap_attach_info(vm, frame, *result, names[i], collection)) {
            heap_free(&vm->heap, *result);
            return false;
        }
    }
    Text properties;
    Value custom;
    const char *failure = tilemap_properties(map, -1, 0, &properties);
    if (!failure) {
        size_t offset;
        AllocationSite site = {&frame->fn->module->source, active_span(frame)};
        failure = json_parse(&vm->heap, properties, frame->id, site, &custom, &offset);
    }
    if (!tilemap_failure(vm, frame, NATIVE_TILEMAP_INFO, failure) ||
        !tilemap_attach_info(vm, frame, *result, "fields", custom)) {
        heap_free(&vm->heap, *result);
        return false;
    }
    return true;
}

static bool tilemap_world_record(Vm *vm, const Frame *frame, const TileWorldLevel *level, size_t index,
                                 TileImportFormat format, Value *result)
{
    Value nil = {.kind = VALUE_NIL};
    const TilemapField fields[] = {
        {"index", value_integer((int64_t)index)}, {"id", tilemap_text(level->id)},
        {"identifier", tilemap_text(level->identifier)}, {"iid", tilemap_text(level->iid)},
        {"uid", level->uid >= 0 ? value_integer(level->uid) : nil},
        {"world_identifier", tilemap_text(level->world_identifier)}, {"world_iid", tilemap_text(level->world_iid)},
        {"source_path", tilemap_text(level->file)}, {"external_path", tilemap_text(level->external)},
        {"format", {VALUE_ENUM, {.enumeration = {TYPE_TILEMAP_FORMAT, format}}}},
        {"world_position", value_vec2(level->position.x, level->position.y)},
        {"pixel_size", level->size.x > 0 && level->size.y > 0 ? value_vec2(level->size.x, level->size.y) : nil},
        {"world_depth", value_integer(level->depth)}, {"background_path", tilemap_text(level->background_path)},
        {"background_color", level->has_background_color ? (Value){VALUE_COLOR, {.color = level->background_color}} : nil},
    };
    return tilemap_record(vm, frame, fields, sizeof fields / sizeof *fields, result);
}

static bool tilemap_world_link(Vm *vm, const Frame *frame, TileWorldLink link, Value *result)
{
    Value nil = {.kind = VALUE_NIL};
    const TilemapField fields[] = {
        {"index", link.index == SIZE_MAX ? nil : value_integer((int64_t)link.index)},
        {"id", tilemap_text(link.id)}, {"iid", tilemap_text(link.iid)}, {"direction", tilemap_text(link.direction)},
        {"uid", link.uid >= 0 ? value_integer(link.uid) : nil},
    };
    return tilemap_record(vm, frame, fields, sizeof fields / sizeof *fields, result);
}

static bool tilemap_world_list(Vm *vm, const Frame *frame, NativeId operation, const TileWorld *world,
                               size_t index, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t count;
    const TileWorldLevel *levels = NULL;
    TileWorldLink *links = NULL;
    if (operation == NATIVE_TILEMAP_WORLD_LEVELS) {
        levels = tile_world_levels(world, &count);
    } else if (!tilemap_failure(vm, frame, operation, tile_world_neighbors(world, index, &links, &count))) {
        return false;
    }
    HeapStatus status = heap_make_array(&vm->heap, TYPE_DICT, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        free(links);
        return check_heap(vm, frame, span, status);
    }
    bool ok = check_heap(vm, frame, span, heap_array_reserve(&vm->heap, *result, count));
    for (size_t i = 0; ok && i < count; ++i) {
        Value item;
        ok = levels ? tilemap_world_record(vm, frame, levels + i, i, tile_world_format(world), &item) :
            tilemap_world_link(vm, frame, links[i], &item);
        if (ok && !check_heap(vm, frame, span, heap_array_add(&vm->heap, *result, item, true))) {
            heap_free(&vm->heap, item);
            ok = false;
        }
    }
    free(links);
    if (!ok) {
        heap_free(&vm->heap, *result);
    }
    return ok;
}

static bool native_tile_world(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    TileImport io = {.heap = &vm->heap, .vfs = &vm->vfs, .images = &vm->images, .frame = frame->id,
                     .site = {&frame->fn->module->source, span}};
    TileWorld *world;
    if (operation == NATIVE_TILEMAP_LOAD_WORLD) {
        if (!tilemap_failure(vm, frame, operation, tile_world_open(&io, value_string_text(args[0].value), &world))) {
            return false;
        }
        HeapStatus status = heap_make_tile_world(&vm->heap, world, frame->id, io.site, result);
        if (status != HEAP_OK) {
            tile_world_destroy(world);
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_tile_world(&vm->heap, args[0].value, &world))) {
        return false;
    }
    if (operation == NATIVE_TILEMAP_WORLD_LEVELS) {
        return tilemap_world_list(vm, frame, operation, world, 0, result);
    }
    size_t index;
    Value selector = args[1].bound ? args[1].value : value_integer(0);
    if (!tilemap_failure(vm, frame, operation, tile_world_select(world, selector, &index))) {
        return false;
    }
    if (operation == NATIVE_TILEMAP_WORLD_NEIGHBORS) {
        return tilemap_world_list(vm, frame, operation, world, index, result);
    }
    if (operation == NATIVE_TILEMAP_LOAD_LEVEL) {
        Tilemap *map;
        const char *failure = tile_world_load_level(&io, world, index, !args[2].bound || args[2].value.as.boolean,
                                                   args[3].bound && args[3].value.as.boolean, &map);
        return tilemap_failure(vm, frame, operation, failure) && own_tilemap(vm, frame, map, result);
    }
    TileWorldLevel level;
    Value source, properties;
    if (!tilemap_failure(vm, frame, operation, tile_world_details(&io, world, index, &level, &source, &properties))) {
        return false;
    }
    bool ok = tilemap_world_record(vm, frame, &level, index, tile_world_format(world), result);
    if (!ok) {
        heap_free(&vm->heap, properties);
    } else if (!tilemap_attach_info(vm, frame, *result, "fields", properties)) {
        heap_free(&vm->heap, *result);
        ok = false;
    }
    if (source.kind == VALUE_DICT) {
        heap_free(&vm->heap, source);
    }
    return ok;
}

static bool tilemap_add_room(Vm *vm, const Frame *frame, NativeId operation, TileImport *io,
                             const TileWorld *world, RoomStreamSource source, Value rooms, size_t index, Value *result)
{
    Tilemap *loaded;
    const char *failure = tile_world_load_level(io, world, index, source.automatic, source.unscaled, &loaded);
    Value map;
    if (!tilemap_failure(vm, frame, operation, failure) || !own_tilemap(vm, frame, loaded, &map)) {
        return false;
    }
    Value data;
    HeapStatus status = heap_make_dict(io->heap, TYPE_ANY, TYPE_ANY, false, io->frame, io->site, &data);
    if (status != HEAP_OK) {
        heap_free(io->heap, map);
        return check_heap(vm, frame, io->site.span, status);
    }
    Value room;
    status = heap_make_tile_room(io->heap, index, map, data, io->frame, io->site, &room);
    if (status != HEAP_OK) {
        heap_free(io->heap, data);
        heap_free(io->heap, map);
        return check_heap(vm, frame, io->site.span, status);
    }
    status = heap_dict_insert(io->heap, rooms, value_integer((int64_t)index), room, TYPE_ANY, true);
    if (status != HEAP_OK) {
        heap_free(io->heap, room);
        return check_heap(vm, frame, io->site.span, status);
    }
    *result = heap_borrow(room);
    return true;
}

static HeapStatus tilemap_remove_room(TileImport *io, Value rooms, Value key)
{
    Value nil = {.kind = VALUE_NIL};
    // Replacing the entry checks for active iterators before destroying the room.
    HeapStatus status = heap_dict_set(io->heap, rooms, key, nil, TYPE_ANY);
    return status == HEAP_OK ? heap_dict_remove(io->heap, rooms, key, io->frame, &nil) : status;
}

static bool tilemap_loaded_rooms(Vm *vm, const Frame *frame, TileImport *io, Value rooms, Value *result)
{
    size_t count = 0;
    HeapStatus status = heap_count(io->heap, rooms, &count);
    if (status == HEAP_OK) {
        status = heap_make_array(io->heap, TYPE_TILE_ROOM, 0, io->frame, io->site, result);
    }
    if (status != HEAP_OK) {
        return check_heap(vm, frame, io->site.span, status);
    }
    status = heap_array_reserve(io->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        HeapEntry entry;
        status = heap_entry(io->heap, rooms, i, &entry);
        if (status == HEAP_OK) {
            status = heap_array_add(io->heap, *result, entry.value, false);
        }
    }
    if (status != HEAP_OK) {
        heap_free(io->heap, *result);
    }
    return check_heap(vm, frame, io->site.span, status);
}

static bool tilemap_load_adjacent(Vm *vm, const Frame *frame, TileImport *io, const TileWorld *world,
                                  RoomStreamSource source, Value rooms, size_t index, Value *result)
{
    NativeId operation = NATIVE_TILEMAP_LOAD_ADJACENT;
    TileWorldLink *links;
    size_t count;
    if (!tilemap_failure(vm, frame, operation, tile_world_neighbors(world, index, &links, &count))) {
        return false;
    }
    enum { UNSEEN, RESIDENT, ADDED };
    size_t total;
    tile_world_levels(world, &total);
    unsigned char *seen = count ? calloc(total, sizeof *seen) : NULL;
    HeapStatus status = count && !seen ? HEAP_NO_MEMORY :
        heap_make_array(io->heap, TYPE_TILE_ROOM, 0, io->frame, io->site, result);
    if (status != HEAP_OK) {
        free(seen);
        free(links);
        return check_heap(vm, frame, io->site.span, status);
    }
    bool ok = check_heap(vm, frame, io->site.span, heap_array_reserve(io->heap, *result, count));
    for (size_t i = 0; ok && i < count; ++i) {
        size_t next = links[i].index;
        if (next == SIZE_MAX || next == index || seen[next] != UNSEEN) {
            continue;
        }
        Value room;
        ok = check_heap(vm, frame, io->site.span, heap_dict_get(io->heap, rooms, value_integer((int64_t)next), &room));
        if (ok && room.kind == VALUE_NIL) {
            ok = tilemap_add_room(vm, frame, operation, io, world, source, rooms, next, &room);
            if (ok) {
                seen[next] = ADDED;
            }
        } else if (ok) {
            seen[next] = RESIDENT;
        }
        if (ok) {
            ok = check_heap(vm, frame, io->site.span, heap_array_add(io->heap, *result, room, false));
        }
    }
    if (!ok) {
        heap_free(io->heap, *result);
        for (size_t i = count; i > 0; --i) {
            size_t next = links[i - 1].index;
            if (next != SIZE_MAX && seen[next] == ADDED) {
                tilemap_remove_room(io, rooms, value_integer((int64_t)next));
                seen[next] = RESIDENT;
            }
        }
    }
    free(seen);
    free(links);
    return ok;
}

static bool native_tile_room(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    TileImport io = {.heap = &vm->heap, .vfs = &vm->vfs, .images = &vm->images, .frame = frame->id,
                     .site = {&frame->fn->module->source, span}};
    RoomStreamSource source;
    Value rooms;
    TileWorld *world;
    if (operation == NATIVE_TILEMAP_ROOM_STREAM) {
        if (!check_heap(vm, frame, span, heap_get_tile_world(io.heap, args[0].value, &world))) {
            return false;
        }
        source = (RoomStreamSource){args[0].value.as.object.handle,
            !args[1].bound || args[1].value.as.boolean, args[2].bound && args[2].value.as.boolean};
        HeapStatus status = heap_make_dict(io.heap, TYPE_INT, TYPE_ANY, true, io.frame, io.site, &rooms);
        if (status == HEAP_OK) {
            status = heap_make_room_stream(io.heap, source, rooms, io.frame, io.site, result);
            if (status != HEAP_OK) {
                heap_free(io.heap, rooms);
            }
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_room_stream(io.heap, args[0].value, &source, &rooms))) {
        return false;
    }
    if (operation == NATIVE_TILEMAP_LOADED_ROOMS) {
        return tilemap_loaded_rooms(vm, frame, &io, rooms, result);
    }
    Value catalog = {VALUE_TILE_WORLD, {.object.handle = source.world}};
    Value selector = args[1].bound ? args[1].value : value_integer(0);
    size_t index;
    if (!check_heap(vm, frame, span, heap_get_tile_world(io.heap, catalog, &world)) ||
        !tilemap_failure(vm, frame, operation, tile_world_select(world, selector, &index))) {
        return false;
    }
    if (operation == NATIVE_TILEMAP_LOAD_ADJACENT) {
        return tilemap_load_adjacent(vm, frame, &io, world, source, rooms, index, result);
    }
    Value key = value_integer((int64_t)index);
    if (!check_heap(vm, frame, span, heap_dict_get(io.heap, rooms, key, result))) {
        return false;
    }
    bool resident = result->kind != VALUE_NIL;
    if (operation == NATIVE_TILEMAP_UNLOAD_ROOM) {
        *result = (Value){VALUE_BOOL, {.boolean = resident}};
        return !resident || check_heap(vm, frame, span, tilemap_remove_room(&io, rooms, key));
    }
    return resident || operation == NATIVE_TILEMAP_LOADED_ROOM ||
        tilemap_add_room(vm, frame, operation, &io, world, source, rooms, index, result);
}

static const Function *tilemap_factory(Vm *vm, const Frame *frame, NativeId operation, Value factory, size_t extra)
{
    if (factory.kind != VALUE_FN && factory.kind != VALUE_CLOSURE) {
        tilemap_failure(vm, frame, operation, "entity factory must be a Blit function");
        return NULL;
    }
    const Function *fn = vm->program->functions.data[value_script_function(factory)];
    if (!extra && (fn->may_await || fn->parameter_count != 1 || fn->result == TYPE_VOID)) {
        tilemap_failure(vm, frame, operation, "entity factory must accept one entity and return a value synchronously");
        return NULL;
    }
    if (!fn->parameter_count || fn->parameter_count - 1 != extra) {
        vm_error(vm, frame, active_span(frame), "BL5001",
                 "tilemap.%s: registration would pass %zu values, but the entity factory accepts %u (including the entity)",
                 operation == NATIVE_TILEMAP_REGISTER_ENTITY ? "register_entity" : "instantiate",
                 extra + 1, fn->parameter_count);
        return NULL;
    }
    if (fn->may_await || fn->result == TYPE_VOID) {
        tilemap_failure(vm, frame, operation, "entity factory must return a value synchronously");
        return NULL;
    }
    if (fn->parameters[0].type != TYPE_ANY && fn->parameters[0].type != TYPE_DICT) {
        tilemap_failure(vm, frame, operation, "entity factory parameter must accept a dictionary");
        return NULL;
    }
    return fn;
}

static bool tilemap_register_entity(Vm *vm, const Frame *frame, const Slot *args)
{
    Span span = active_span(frame);
    Value arguments = args[3].value;
    size_t extra = 0;
    if (args[3].bound && !check_heap(vm, frame, span, heap_count(&vm->heap, arguments, &extra))) {
        return false;
    }
    if (!value_string_text(args[1].value).length) {
        return tilemap_failure(vm, frame, NATIVE_TILEMAP_REGISTER_ENTITY, "entity identifier must be nonempty");
    }
    const Function *factory = tilemap_factory(vm, frame, NATIVE_TILEMAP_REGISTER_ENTITY, args[2].value, extra);
    if (!factory) {
        return false;
    }
    for (size_t i = 0; i < extra; ++i) {
        Value value, cast;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, arguments, i, &value))) {
            return false;
        }
        Type type = factory->parameters[i + 1].type;
        const char *failure = heap_coerce(&vm->heap, value, type, &cast);
        if (failure) {
            return vm_error(vm, frame, span, "BL5001", "tilemap.register_entity: extra argument %zu expects %s: %s",
                            i + 1, types_name(&vm->heap.types, type), failure);
        }
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = extra ? heap_dict_set_factory(&vm->heap, args[0].value, args[1].value, args[2].value,
                                                     arguments, frame->id, site) :
                                heap_dict_set(&vm->heap, args[0].value, args[1].value, args[2].value, TYPE_FN);
    return check_heap(vm, frame, span, status);
}

static bool tilemap_instantiate(Vm *vm, Frame caller, const Slot *args, uint32_t destination)
{
    Span span = active_span(&caller);
    Value identifier, factory = {.kind = VALUE_NIL}, arguments = {.kind = VALUE_NIL};
    Value key = value_string(text_from_cstr("identifier"));
    if (!check_heap(vm, &caller, span, heap_dict_get(&vm->heap, args[1].value, key, &identifier))) {
        return false;
    }
    if (identifier.kind != VALUE_NIL) {
        if (value_type(identifier) != TYPE_STRING) {
            return tilemap_failure(vm, &caller, NATIVE_TILEMAP_INSTANTIATE, "entity identifier must be a string or nil");
        }
        if (!check_heap(vm, &caller, span,
                        heap_dict_get_factory(&vm->heap, args[0].value, identifier, &factory, &arguments))) {
            return false;
        }
    }
    if (factory.kind == VALUE_NIL) {
        if (destination != NO_INDEX) {
            write_value(vm, &caller, destination, factory);
        }
        return true;
    }
    size_t extra = 0;
    if ((arguments.kind != VALUE_NIL && !check_heap(vm, &caller, span, heap_count(&vm->heap, arguments, &extra))) ||
        !tilemap_factory(vm, &caller, NATIVE_TILEMAP_INSTANTIATE, factory, extra)) {
        return false;
    }
    uint32_t count = (uint32_t)extra + 1;
    CallArgument local_args[8];
    Value local_values[8];
    CallArgument *call_args = count <= 8 ? local_args : calloc(count, sizeof *call_args);
    Value *values = count <= 8 ? local_values : calloc(count, sizeof *values);
    bool ok = call_args && values;
    if (ok) {
        values[0] = args[1].value;
        for (uint32_t i = 0; i < count && ok; ++i) {
            call_args[i] = (CallArgument){.span = span};
            if (i) {
                ok = check_heap(vm, &caller, span, heap_array_get(&vm->heap, arguments, i - 1, &values[i]));
            }
        }
        CallSite site = {.arguments = call_args, .count = count};
        ok = ok && invoke(vm, caller, factory, site, destination, values, false);
    } else {
        vm_error(vm, &caller, span, "BL0001", "cannot allocate entity factory arguments");
    }
    if (count > 8) {
        free(call_args);
        free(values);
    }
    if (!ok) {
        return false;
    }
    vm->fiber->frames.data[vm->fiber->frames.count - 1].requires_result = true;
    return true;
}

static bool native_tilemap(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation >= NATIVE_TILEMAP_LOAD_WORLD && operation <= NATIVE_TILEMAP_LOAD_LEVEL) {
        return native_tile_world(vm, frame, operation, args, result);
    }
    if (operation >= NATIVE_TILEMAP_ROOM_STREAM && operation <= NATIVE_TILEMAP_UNLOAD_ROOM) {
        return native_tile_room(vm, frame, operation, args, result);
    }
    if (operation == NATIVE_TILEMAP_REGISTER_ENTITY) {
        return tilemap_register_entity(vm, frame, args);
    }
    if (operation == NATIVE_TILEMAP_UPDATE_COLLISION) {
        TileImport io = {.heap = &vm->heap, .frame = frame->id, .site = {&frame->fn->module->source, active_span(frame)}};
        Value cell = args[1].bound ? args[1].value : (Value){.kind = VALUE_NIL};
        return tilemap_failure(vm, frame, operation, tile_collision_update(&io, args[0].value, cell));
    }
    if (operation == NATIVE_TILEMAP_UPDATE_NAVIGATION) {
        Span span = active_span(frame);
        PathGrid *grid;
        Tilemap *map;
        if (!check_heap(vm, frame, span, heap_get_path_grid(&vm->heap, args[0].value, &grid)) ||
            !check_heap(vm, frame, span, heap_get_tilemap(&vm->heap, args[1].value, &map))) {
            return false;
        }
        TileImport io = {.heap = &vm->heap, .frame = frame->id, .site = {&frame->fn->module->source, span}};
        Value rules = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
        Value region = args[3].bound ? args[3].value : (Value){.kind = VALUE_NIL};
        return tilemap_failure(vm, frame, operation, tile_navigation_update(&io, grid, map, rules, region));
    }
    if (operation == NATIVE_TILEMAP_CREATE) {
        return native_tilemap_create(vm, frame, args, result);
    }
    if (operation == NATIVE_TILEMAP_LOAD) {
        TileImport importer = {.heap = &vm->heap, .vfs = &vm->vfs, .images = &vm->images, .frame = frame->id,
                               .site = {&frame->fn->module->source, active_span(frame)}};
        Tilemap *map;
        TileImportFormat format = args[1].bound ? (TileImportFormat)args[1].value.as.enumeration.integer : TILE_IMPORT_AUTO;
        Text level = args[2].bound ? value_string_text(args[2].value) : (Text){0};
        const char *failure = tile_import_load(&importer, value_string_text(args[0].value), format, level,
            !args[3].bound || args[3].value.as.boolean, args[4].bound && args[4].value.as.boolean, &map);
        return tilemap_failure(vm, frame, operation, failure) && own_tilemap(vm, frame, map, result);
    }
    Tilemap *map;
    if (!check_heap(vm, frame, active_span(frame), heap_get_tilemap(&vm->heap, args[0].value, &map))) {
        return false;
    }
    switch (operation) {
    case NATIVE_TILEMAP_INFO: return native_tilemap_info(vm, frame, map, result);
    case NATIVE_TILEMAP_BUILD_COLLISION: {
        int64_t layer;
        if (!tilemap_resolve_layer(vm, frame, operation, map, args + 1, 0, &layer)) {
            return false;
        }
        TileImport io = {.heap = &vm->heap, .frame = frame->id, .site = {&frame->fn->module->source, active_span(frame)}};
        Vec2 position = args[3].bound ? args[3].value.as.vec2 : (Vec2){0};
        Value nil = {.kind = VALUE_NIL};
        const char *failure = tile_collision_create(&io, args[0].value, args[2].value, tilemap_layer_id(map, layer), position,
            args[4].bound ? args[4].value : nil, args[5].bound ? args[5].value : nil, result);
        return tilemap_failure(vm, frame, operation, failure);
    }
    case NATIVE_TILEMAP_BUILD_NAVIGATION: {
        TileImport io = {.heap = &vm->heap, .frame = frame->id, .site = {&frame->fn->module->source, active_span(frame)}};
        Value rules = args[1].bound ? args[1].value : (Value){.kind = VALUE_NIL};
        Value area = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
        bool diagonals = args[3].bound && args[3].value.as.boolean;
        PathCorners corners = args[4].bound ? (PathCorners)args[4].value.as.enumeration.integer : PATH_CORNERS_STRICT;
        PathGrid *grid;
        const char *failure = tile_navigation_build(&io, map, rules, area, diagonals, corners, &grid);
        return tilemap_failure(vm, frame, operation, failure) && own_path_grid(vm, frame, grid, result);
    }
    case NATIVE_TILEMAP_LAYER_INDEX: {
        int64_t index = tilemap_layer_index(map, value_string_text(args[1].value));
        *result = index >= 0 ? value_integer(index) : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_TILEMAP_SIZE: case NATIVE_TILEMAP_TILE_SIZE: case NATIVE_TILEMAP_PIXEL_SIZE: {
        Vec2 size = operation == NATIVE_TILEMAP_SIZE ? tilemap_size(map) :
                    operation == NATIVE_TILEMAP_TILE_SIZE ? tilemap_tile_size(map) : tilemap_pixel_size(map);
        *result = value_vec2(size.x, size.y);
        return true;
    }
    case NATIVE_TILEMAP_WORLD_POSITION: {
        Vec2 position = tilemap_level_info(map)->world_position;
        *result = value_vec2(position.x, position.y);
        return true;
    }
    case NATIVE_TILEMAP_BACKGROUND_COLOR: {
        const TileLevelInfo *level = tilemap_level_info(map);
        *result = level->has_background_color ? (Value){VALUE_COLOR, {.color = level->background_color}} : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_TILEMAP_BACKGROUND_IMAGE: {
        const Image *background = tilemap_level_info(map)->background_image;
        if (!background) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        Image *copy;
        const char *failure = image_clone(background, &copy);
        return tilemap_failure(vm, frame, operation, failure) && own_image(vm, frame, copy, result);
    }
    case NATIVE_TILEMAP_LAYER_COUNT: *result = value_integer((int64_t)tilemap_layer_count(map)); return true;
    case NATIVE_TILEMAP_ADD_LAYER: case NATIVE_TILEMAP_LAYER_INFO: case NATIVE_TILEMAP_SET_LAYER:
        return native_tilemap_layer(vm, frame, operation, map, args, result);
    case NATIVE_TILEMAP_ADD_TILESET: return native_tilemap_tileset(vm, frame, map, args, result);
    case NATIVE_TILEMAP_IN_BOUNDS: case NATIVE_TILEMAP_SET: case NATIVE_TILEMAP_GET: case NATIVE_TILEMAP_CELL:
        return native_tilemap_cells(vm, frame, operation, map, args, result);
    case NATIVE_TILEMAP_FILL: case NATIVE_TILEMAP_CLEAR: case NATIVE_TILEMAP_RESIZE:
    case NATIVE_TILEMAP_REMOVE_LAYER: case NATIVE_TILEMAP_MOVE_LAYER: case NATIVE_TILEMAP_DIRTY_REGION:
        return native_tilemap_edit(vm, frame, operation, map, args, result);
    case NATIVE_TILEMAP_TILE_TO_WORLD: case NATIVE_TILEMAP_WORLD_TO_TILE: case NATIVE_TILEMAP_PICK:
        return native_tilemap_point(vm, frame, operation, map, args, result);
    case NATIVE_TILEMAP_RAYCAST: {
        int64_t layer;
        if (!tilemap_resolve_layer(vm, frame, operation, map, args + 3, 0, &layer)) {
            return false;
        }
        Vec2 start = args[1].value.as.vec2, finish = args[2].value.as.vec2;
        TileRayHit hit;
        const char *failure = tilemap_raycast(map, layer, start, finish, &hit);
        if (failure) {
            return tilemap_failure(vm, frame, operation, failure);
        }
        if (!hit.tile) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        static const char *const fields[] = {"cell", "tile", "layer", "position", "fraction"};
        Value items[] = {value_vec2(hit.cell.x, hit.cell.y), value_integer(hit.tile), value_integer(layer),
            value_vec2(fma(hit.fraction, finish.x - start.x, start.x), fma(hit.fraction, finish.y - start.y, start.y)),
            {VALUE_FLOAT, {.decimal = hit.fraction}}};
        return named_values(vm, frame, fields, items, sizeof items / sizeof *items, result);
    }
    case NATIVE_TILEMAP_DRAW: case NATIVE_TILEMAP_DRAW_BACKGROUND:
        return native_tilemap_draw(vm, frame, operation, map, args);
    case NATIVE_TILEMAP_DRAWN: *result = value_integer((int64_t)tilemap_drawn(map)); return true;
    case NATIVE_TILEMAP_ANIMATE: return native_tilemap_animate(vm, frame, map, args);
    case NATIVE_TILEMAP_ADVANCE:
        return tilemap_failure(vm, frame, operation, tilemap_advance(map, args[1].value.as.decimal));
    case NATIVE_TILEMAP_SET_COLLISION: case NATIVE_TILEMAP_SOLID: case NATIVE_TILEMAP_HIT:
        return native_tilemap_collision(vm, frame, operation, map, args, result);
    case NATIVE_TILEMAP_PROPERTIES: case NATIVE_TILEMAP_SET_PROPERTIES:
        return native_tilemap_properties(vm, frame, operation, map, args, result);
    case NATIVE_TILEMAP_OBJECTS: case NATIVE_TILEMAP_ENTITIES: {
        int64_t layer;
        if (!tilemap_resolve_layer(vm, frame, operation, map, args + 1, 0, &layer)) {
            return false;
        }
        if (operation == NATIVE_TILEMAP_ENTITIES) {
            TileImport importer = {.heap = &vm->heap, .frame = frame->id,
                                   .site = {&frame->fn->module->source, active_span(frame)}};
            const char *failure = tile_import_entities(&importer, map, layer,
                args[2].bound && args[2].value.as.boolean, result);
            return tilemap_failure(vm, frame, operation, failure);
        }
        Text source;
        const char *failure = tilemap_layer_data(map, layer, &source);
        if (!failure) {
            AllocationSite site = {&frame->fn->module->source, active_span(frame)};
            size_t offset;
            failure = json_parse(&vm->heap, source, frame->id, site, result, &offset);
        }
        return tilemap_failure(vm, frame, operation, failure);
    }
    default: return runtime_error(vm, frame, "invalid tilemap operation");
    }
}

static bool pathfinding_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "pathfinding.%s: %s",
                               natives[operation].name.data, failure);
}

static const char *pathfinding_edit(Heap *heap, PathGrid *grid, Value cells, Value option, PathEditKind kind)
{
    bool weigh = kind == PATH_EDIT_WEIGHT;
    bool individual = weigh && option.kind == VALUE_ARRAY;
    Value weight = {.kind = VALUE_FLOAT, .as.decimal = 1};
    if (weigh && !individual && (value_coerce(option, TYPE_FLOAT, &weight) || !path_weight_valid(weight.as.decimal))) {
        return "path terrain weight must be in 0.000001..1000000";
    }
    if (cells.kind == VALUE_RECT) {
        return individual ? "a rectangle needs a single terrain weight" :
            path_grid_edit_rect(grid, cells.as.rect, kind, weight.as.decimal);
    }
    if (cells.kind != VALUE_ARRAY) {
        return "expected a cell array or rectangle";
    }
    size_t count;
    HeapStatus status = heap_count(heap, cells, &count);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    if (count > PATH_GRID_LIMIT) {
        return "path cell edit exceeds 4194304 entries";
    }
    if (individual) {
        size_t weights;
        status = heap_count(heap, option, &weights);
        if (status != HEAP_OK) {
            return heap_status_message(status);
        }
        if (count != weights) {
            return "expected one terrain weight for each cell";
        }
    }

    PathEdit local[64];
    PathEdit *edits = count <= sizeof local / sizeof *local ? local : malloc(count * sizeof *edits);
    if (!edits) {
        return "out of memory staging path cell edits";
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value cell;
        status = heap_array_get(heap, cells, i, &cell);
        if (status != HEAP_OK) {
            failure = heap_status_message(status);
        } else if (cell.kind != VALUE_VEC2) {
            failure = "path cell arrays must contain vec2 coordinates";
        } else {
            if (individual) {
                Value entry;
                status = heap_array_get(heap, option, i, &entry);
                if (status != HEAP_OK) {
                    failure = heap_status_message(status);
                } else if (value_coerce(entry, TYPE_FLOAT, &weight)) {
                    failure = "path terrain weights must be numbers";
                }
            }
            if (!failure) {
                edits[i] = (PathEdit){cell.as.vec2, weight.as.decimal};
            }
        }
    }
    if (!failure) {
        failure = path_grid_edit_cells(grid, edits, count, kind);
    }
    if (edits != local) {
        free(edits);
    }
    return failure;
}

static HeapStatus store_path_cells(Heap *heap, Value output, PathGrid *grid, GridPath path, bool replace)
{
    if (replace) {
        Type type;
        HeapStatus status = heap_value_type(heap, output, &type);
        if (status != HEAP_OK) {
            return status;
        }
        Type element = types_element(&heap->types, type);
        if (element != TYPE_ANY && element != TYPE_VEC2) {
            return HEAP_ELEMENT_TYPE;
        }
    }
    HeapStatus status = heap_array_reserve(heap, output, path.count);
    if (replace && status == HEAP_OK) {
        status = heap_clear(heap, output);
    }
    for (size_t i = 0; i < path.count && status == HEAP_OK; ++i) {
        Vec2 point = path_grid_cell(grid, path.cells[i]);
        status = heap_array_add(heap, output, value_vec2(point.x, point.y), false);
    }
    return status;
}

static bool native_pathfinding_search(Vm *vm, const Frame *frame, NativeId operation, const Slot *args,
                                      PathGrid *grid, Value *result)
{
    Vec2 start = args[1].value.as.vec2;
    bool collect = operation != NATIVE_PATHFINDING_COST;
    bool replace = operation == NATIVE_PATHFINDING_FIND_INTO;
    GridPath path;
    const char *failure = operation == NATIVE_PATHFINDING_REACHABLE ?
        path_grid_reachable(grid, start, args[2].value.as.decimal, &path) :
        path_grid_find(grid, start, args[2].value.as.vec2, collect, &path);
    if (failure) {
        return pathfinding_failure(vm, frame, operation, failure);
    }
    if (!collect) {
        *result = path.found ? (Value){VALUE_FLOAT, {.decimal = path.cost}} : (Value){.kind = VALUE_NIL};
        return true;
    }
    if (operation == NATIVE_PATHFINDING_FIND || replace) {
        const Slot *smooth = &args[replace ? 4 : 3];
        if (smooth->bound && smooth->value.as.boolean) {
            path_grid_smooth(grid, &path);
        }
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    if (replace) {
        *result = value_bool(path.found);
        return check_heap(vm, frame, span, store_path_cells(&vm->heap, args[3].value, grid, path, true));
    }
    HeapStatus status = heap_make_array(&vm->heap, TYPE_VEC2, 0, frame->id, site, result);
    if (status == HEAP_OK) {
        status = store_path_cells(&vm->heap, *result, grid, path, false);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, *result);
        }
    }
    return check_heap(vm, frame, span, status);
}

static bool native_pathfinding(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    PathGrid *grid;
    const char *failure = NULL;
    if (operation == NATIVE_PATHFINDING_GRID) {
        PathCorners corners = args[3].bound ? (PathCorners)args[3].value.as.enumeration.integer : PATH_CORNERS_STRICT;
        failure = path_grid_create(args[0].value.as.integer, args[1].value.as.integer,
            args[2].bound && args[2].value.as.boolean, corners, &grid);
        if (!failure) {
            return own_path_grid(vm, frame, grid, result);
        }
    } else {
        if (!check_heap(vm, frame, span, heap_get_path_grid(&vm->heap, args[0].value, &grid))) {
            return false;
        }
        if (operation == NATIVE_PATHFINDING_FIND || operation == NATIVE_PATHFINDING_COST ||
            operation == NATIVE_PATHFINDING_FIND_INTO || operation == NATIVE_PATHFINDING_REACHABLE) {
            return native_pathfinding_search(vm, frame, operation, args, grid, result);
        }
        if (operation == NATIVE_PATHFINDING_BLOCK_MANY || operation == NATIVE_PATHFINDING_SET_WEIGHTS) {
            PathEditKind kind = PATH_EDIT_WEIGHT;
            Value option = {.kind = VALUE_NIL};
            if (operation == NATIVE_PATHFINDING_BLOCK_MANY) {
                kind = !args[2].bound || args[2].value.as.boolean ? PATH_EDIT_BLOCK : PATH_EDIT_OPEN;
            } else {
                option = args[2].value;
            }
            return pathfinding_failure(vm, frame, operation, pathfinding_edit(&vm->heap, grid, args[1].value, option, kind));
        }
        Vec2 cell = operation == NATIVE_PATHFINDING_SIZE || operation == NATIVE_PATHFINDING_ORIGIN ?
                    (Vec2){0, 0} : args[1].value.as.vec2;
        switch (operation) {
        case NATIVE_PATHFINDING_ORIGIN: {
            Vec2 origin = path_grid_origin(grid);
            *result = value_vec2(origin.x, origin.y);
            break;
        }
        case NATIVE_PATHFINDING_SIZE: {
            Vec2 size = path_grid_size(grid);
            *result = value_vec2(size.x, size.y);
            break;
        }
        case NATIVE_PATHFINDING_CONTAINS: *result = value_bool(path_grid_contains(grid, cell)); break;
        case NATIVE_PATHFINDING_BLOCK:
            failure = path_grid_block(grid, cell, !args[2].bound || args[2].value.as.boolean);
            break;
        case NATIVE_PATHFINDING_BLOCKED: {
            bool blocked;
            failure = path_grid_is_blocked(grid, cell, &blocked);
            if (!failure) {
                *result = value_bool(blocked);
            }
            break;
        }
        case NATIVE_PATHFINDING_SET_WEIGHT:
            failure = path_grid_set_weight(grid, cell, args[2].value.as.decimal);
            break;
        case NATIVE_PATHFINDING_WEIGHT: {
            double weight;
            failure = path_grid_weight(grid, cell, &weight);
            if (!failure) {
                *result = (Value){VALUE_FLOAT, {.decimal = weight}};
            }
            break;
        }
        default: return runtime_error(vm, frame, "invalid pathfinding operation");
        }
    }
    return pathfinding_failure(vm, frame, operation, failure);
}

static bool particles_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "particles.%s: %s",
                               natives[operation].name.data, failure);
}

static bool native_particles_shape(Vm *vm, const Frame *frame, ParticleEmitter *emitter, const Slot *args)
{
    ParticleShape shape = (ParticleShape)args[1].value.as.enumeration.integer;
    const char *failure = NULL;
    Rect rectangle = {0};
    double radius = 0;
    Vec2 polygon[PARTICLE_POLYGON_LIMIT];
    size_t count = 0;
    Value area = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
    if (shape == PARTICLE_RECT) {
        if (area.kind != VALUE_RECT) {
            failure = "rect emission needs a rectangle";
        } else {
            rectangle = area.as.rect;
        }
    } else if (shape == PARTICLE_CIRCLE) {
        Value number;
        if (value_coerce(area, TYPE_FLOAT, &number)) {
            failure = "circle emission needs a numeric radius";
        } else {
            radius = number.as.decimal;
        }
    } else if (shape == PARTICLE_POLYGON) {
        Span span = active_span(frame);
        if (area.kind != VALUE_ARRAY) {
            failure = "polygon emission needs an array of vec2 points";
        } else if (!check_heap(vm, frame, span, heap_count(&vm->heap, area, &count))) {
            return false;
        } else if (count < 3 || count > PARTICLE_POLYGON_LIMIT) {
            failure = "particle emission polygon needs 3..128 points";
        }
        for (size_t i = 0; i < count && !failure; ++i) {
            Value point;
            if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, area, i, &point))) {
                return false;
            }
            if (point.kind != VALUE_VEC2) {
                failure = "polygon emission points must be vec2";
            } else {
                polygon[i] = point.as.vec2;
            }
        }
    } else if (area.kind != VALUE_NIL) {
        failure = "point emission takes no area";
    }
    if (!failure) {
        failure = particles_set_shape(emitter, shape, rectangle, radius, polygon, count);
    }
    return particles_failure(vm, frame, NATIVE_PARTICLES_SHAPE, failure);
}

static const char *native_particles_motion(ParticleEmitter *emitter, const Slot *args)
{
    ParticleMotion motion = particles_motion(emitter);
    Vec2 *vectors[] = {&motion.lifetime, &motion.speed, &motion.acceleration, &motion.rotation, &motion.spin};
    const size_t vector_slots[] = {1, 2, 5, 7, 8};
    double *numbers[] = {&motion.direction, &motion.spread, &motion.drag};
    const size_t number_slots[] = {3, 4, 6};
    for (size_t i = 0; i < sizeof vectors / sizeof *vectors; ++i) {
        if (args[vector_slots[i]].bound) {
            *vectors[i] = args[vector_slots[i]].value.as.vec2;
        }
    }
    for (size_t i = 0; i < sizeof numbers / sizeof *numbers; ++i) {
        if (args[number_slots[i]].bound) {
            *numbers[i] = args[number_slots[i]].value.as.decimal;
        }
    }
    return particles_set_motion(emitter, motion);
}

static const char *native_particles_style(ParticleEmitter *emitter, const Slot *args)
{
    ParticleStyle style = particles_style(emitter);
    if (args[1].bound) {
        style.primitive = (ParticlePrimitive)args[1].value.as.enumeration.integer;
    }
    if (args[2].bound) {
        style.size = args[2].value.as.vec2;
    }
    if (args[3].bound) {
        style.color = args[3].value.as.color;
    }
    if (args[4].bound) {
        style.blend = (GpuBlend)args[4].value.as.enumeration.integer;
    }
    return particles_set_style(emitter, style);
}

static bool native_particles_sprites(Vm *vm, const Frame *frame, ParticleEmitter *emitter, const Slot *args)
{
    Span span = active_span(frame);
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[1].value, &count))) {
        return false;
    }
    if (count > PARTICLE_VISUAL_LIMIT) {
        return particles_failure(vm, frame, NATIVE_PARTICLES_SPRITES, "particle emitter supports up to 256 visual sources");
    }
    ParticleVisualSpec sources[PARTICLE_VISUAL_LIMIT];
    Text clip = args[2].bound ? value_string_text(args[2].value) : (Text){0};
    for (size_t i = 0; i < count; ++i) {
        Value value;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[1].value, i, &value))) {
            return false;
        }
        ParticleVisualSpec source = {0};
        if (value.kind == VALUE_IMAGE) {
            Image *image;
            if (!check_heap(vm, frame, span, heap_get_image(&vm->heap, value, &image))) {
                return false;
            }
            source.image = image;
        } else if (value.kind == VALUE_ANIMATION) {
            if (!check_heap(vm, frame, span, heap_get_animation(&vm->heap, value, &source.animation))) {
                return false;
            }
            source.clip = clip;
        } else {
            return particles_failure(vm, frame, NATIVE_PARTICLES_SPRITES, "particle sources must be images or animation definitions");
        }
        sources[i] = source;
    }
    return particles_failure(vm, frame, NATIVE_PARTICLES_SPRITES, particles_set_visuals(emitter, sources, count));
}

static bool native_particles_curve(Vm *vm, const Frame *frame, ParticleEmitter *emitter, const Slot *args)
{
    Span span = active_span(frame);
    size_t count = 0;
    bool counted = false;
    for (size_t field = 1; field <= 3; ++field) {
        if (!args[field].bound) {
            continue;
        }
        size_t length;
        if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[field].value, &length))) {
            return false;
        }
        if (length > PARTICLE_CURVE_LIMIT || (counted && count != length)) {
            return particles_failure(vm, frame, NATIVE_PARTICLES_CURVE, "curve arrays must have equal lengths up to 64");
        }
        count = length;
        counted = true;
    }
    ParticleStop stops[PARTICLE_CURVE_LIMIT];
    for (size_t i = 0; i < count; ++i) {
        ParticleStop stop = {count > 1 ? (double)i / (double)(count - 1) : 0, 1, UINT32_MAX};
        for (size_t field = 1; field <= 3; ++field) {
            if (!args[field].bound) {
                continue;
            }
            Value item, number;
            if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[field].value, i, &item))) {
                return false;
            }
            if (field == 2 && item.kind == VALUE_COLOR) {
                stop.color = item.as.color;
            } else if (field != 2 && !value_coerce(item, TYPE_FLOAT, &number)) {
                if (field == 1) {
                    stop.size = number.as.decimal;
                } else {
                    stop.position = number.as.decimal;
                }
            } else {
                return particles_failure(vm, frame, NATIVE_PARTICLES_CURVE, "curve needs numeric sizes and positions and color values");
            }
        }
        stops[i] = stop;
    }
    return particles_failure(vm, frame, NATIVE_PARTICLES_CURVE, particles_set_curve(emitter, stops, count));
}

static bool native_particles_draw(Vm *vm, const Frame *frame, ParticleEmitter *emitter)
{
    if (!apply_draw_camera(vm, frame)) {
        return false;
    }
    const Camera *camera = heap_camera(&vm->heap, vm->active_camera);
    Vec2 size;
    CameraTransform transform;
    if (camera && (!graphics_target_size(vm->graphics, &size) || !camera_transform(camera, size, &transform))) {
        return particles_failure(vm, frame, NATIVE_PARTICLES_DRAW, "drawing requires a window or canvas target");
    }
    return particles_failure(vm, frame, NATIVE_PARTICLES_DRAW, particles_draw(emitter, vm->graphics, camera ? &transform : NULL));
}

static const char *native_particles_collision(ParticleEmitter *emitter, const Slot *args)
{
    Value bounds = args[1].bound ? args[1].value : (Value){.kind = VALUE_NIL};
    ParticleCollision collision = {.mode = bounds.kind == VALUE_NIL ? PARTICLE_COLLISION_OFF : PARTICLE_COLLISION_BOUNCE,
                                   .restitution = args[3].bound ? args[3].value.as.decimal : 1};
    if (args[2].bound) {
        collision.mode = (ParticleCollisionMode)args[2].value.as.enumeration.integer;
    }
    if (bounds.kind == VALUE_RECT) {
        collision.bounds = bounds.as.rect;
    } else if (bounds.kind != VALUE_NIL || collision.mode != PARTICLE_COLLISION_OFF) {
        return "particle collision needs a rectangle or nil to disable";
    }
    return particles_set_collision(emitter, collision);
}

static bool native_particles(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return particles_failure(vm, frame, operation, "cannot read particle clock");
    }
    Span span = active_span(frame);
    ParticleEmitter *emitter;
    if (operation == NATIVE_PARTICLES_CREATE) {
        int64_t capacity = args[0].bound ? args[0].value.as.integer : 1024;
        Vec2 position = args[1].bound ? args[1].value.as.vec2 : (Vec2){0, 0};
        uint64_t seed = args[2].bound ? (uint64_t)args[2].value.as.integer : 0;
        const char *failure = particles_create(&vm->particles, capacity, position, seed, !args[3].bound || args[3].value.as.boolean,
            args[4].bound && args[4].value.as.boolean, args[5].bound && args[5].value.as.boolean, &vm->game_clock, &emitter);
        if (failure) {
            return particles_failure(vm, frame, operation, failure);
        }
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_particle_emitter(&vm->heap, emitter, frame->id, site, result);
        if (status != HEAP_OK) {
            particles_destroy(emitter);
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_particle_emitter(&vm->heap, args[0].value, &emitter)) ||
        !particles_failure(vm, frame, operation, particles_sync(emitter, &vm->game_clock))) {
        return false;
    }
    const char *failure = NULL;
    switch (operation) {
    case NATIVE_PARTICLES_SHAPE: return native_particles_shape(vm, frame, emitter, args);
    case NATIVE_PARTICLES_RATE: failure = particles_set_rate(emitter, args[1].value.as.decimal); break;
    case NATIVE_PARTICLES_MOTION: failure = native_particles_motion(emitter, args); break;
    case NATIVE_PARTICLES_POSITION: {
        Vec2 position = particles_position(emitter);
        *result = value_vec2(position.x, position.y);
        break;
    }
    case NATIVE_PARTICLES_SET_POSITION: failure = particles_set_position(emitter, args[1].value.as.vec2); break;
    case NATIVE_PARTICLES_SEED: particles_seed(emitter, (uint64_t)args[1].value.as.integer); break;
    case NATIVE_PARTICLES_START:
        failure = particles_start(emitter, args[1].bound ? args[1].value.as.decimal : 0, args[1].bound);
        break;
    case NATIVE_PARTICLES_STOP: particles_stop(emitter); break;
    case NATIVE_PARTICLES_CLEAR: particles_clear(emitter); break;
    case NATIVE_PARTICLES_EMITTING: *result = value_bool(particles_emitting(emitter)); break;
    case NATIVE_PARTICLES_COUNT: *result = value_integer((int64_t)particles_count(emitter)); break;
    case NATIVE_PARTICLES_CAPACITY: *result = value_integer((int64_t)particles_capacity(emitter)); break;
    case NATIVE_PARTICLES_DRAWN: *result = value_integer((int64_t)particles_drawn(emitter)); break;
    case NATIVE_PARTICLES_STYLE: failure = native_particles_style(emitter, args); break;
    case NATIVE_PARTICLES_SPRITES: return native_particles_sprites(vm, frame, emitter, args);
    case NATIVE_PARTICLES_CURVE: return native_particles_curve(vm, frame, emitter, args);
    case NATIVE_PARTICLES_DRAW: return native_particles_draw(vm, frame, emitter);
    case NATIVE_PARTICLES_COLLISION: failure = native_particles_collision(emitter, args); break;
    case NATIVE_PARTICLES_TRAIL:
        failure = particles_set_trail(emitter, args[1].value.as.integer, args[2].bound ? args[2].value.as.decimal : 1.0 / 60,
                                      args[3].bound ? args[3].value.as.decimal : 1);
        break;
    case NATIVE_PARTICLES_UPDATE: failure = particles_update(emitter, args[1].value.as.decimal); break;
    case NATIVE_PARTICLES_BURST: {
        size_t count;
        failure = particles_burst(emitter, args[1].value.as.integer, &count);
        if (!failure) {
            *result = value_integer((int64_t)count);
        }
        break;
    }
    case NATIVE_PARTICLES_PEEK: {
        ParticleState state;
        if (!particles_peek(emitter, args[1].value.as.integer, &state)) {
            failure = "particle index is outside the live pool";
            break;
        }
        const char *fields[] = {"position", "velocity", "age", "lifetime", "rotation"};
        const Value values[] = {value_vec2(state.position.x, state.position.y), value_vec2(state.velocity.x, state.velocity.y),
            (Value){VALUE_FLOAT, {.decimal = state.age}}, (Value){VALUE_FLOAT, {.decimal = state.lifetime}},
            (Value){VALUE_FLOAT, {.decimal = state.rotation}}};
        return named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, result);
    }
    default: return runtime_error(vm, frame, "invalid particles operation");
    }
    return particles_failure(vm, frame, operation, failure);
}

static bool ui_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "ui.%s: %s", natives[operation].name.data, failure);
}

static bool ui_author_failure(Vm *vm, const Frame *frame, NativeId operation, const char *failure, Text context)
{
    if (!failure) return true;
    StringBuilder message = {0};
    bool complete = string_builder_append(&message, text_from_cstr("ui.")) &&
                    string_builder_append(&message, natives[operation].name) &&
                    string_builder_append(&message, text_from_cstr(": ")) &&
                    string_builder_append(&message, text_from_cstr(failure)) &&
                    string_builder_append(&message, text_from_cstr(" [")) &&
                    string_builder_append(&message, context) &&
                    string_builder_append(&message, text_from_cstr("]"));
    if (!complete) {
        string_builder_destroy(&message);
        return vm_error(vm, frame, active_span(frame), "BL0001", "out of memory reporting UI authoring error");
    }
    Value text = string_builder_finish(&message);
    bool ok = raise_string(vm, frame, text);
    value_release(text);
    return ok;
}

static const char *ui_author_root(const char *project, const Slot *root_arg, char **resolved)
{
    if (!root_arg->bound) return NULL;
    char *directory = NULL;
    const char *failure = path_project(project, value_string_text(root_arg->value), &directory);
    if (!failure) {
        *resolved = path_real(directory, true);
        if (!*resolved) failure = "cannot resolve UI authoring project directory";
    }
    free(directory);
    return failure;
}

static bool native_ui_asset_revision(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    Text path = value_string_text(args[0].value);
    char *directory = NULL;
    char revision[UI_ASSET_REVISION_SIZE];
    const char *failure = ui_author_root(vm->program->root, &args[1], &directory);
    if (!failure && !ui_blueprint_path(path) && !ui_theme_path(path) && !blit_defs_path(path))
        failure = "expected a project-relative .ui, .uitheme or .blitdefs asset path";
    if (!failure)
        failure = ui_asset_revision(directory ? directory : vm->program->root, path, revision);
    free(directory);
    if (failure) return ui_author_failure(vm, frame, NATIVE_UI_ASSET_REVISION, failure, path);
    return owned_string(vm, frame, text_from_cstr(revision), result);
}

static const char *ui_author_write(const char *root, Text path, const FileBytes *bytes, const Slot *expected_arg,
                                   char revision[UI_ASSET_REVISION_SIZE])
{
    Text expected = expected_arg->bound ? value_string_text(expected_arg->value) : (Text){0};
    const char *failure = ui_asset_write_project(root, path, bytes, expected_arg->bound ? &expected : NULL);
    if (!failure) ui_asset_revision_bytes(bytes, revision);
    return failure;
}

static const char *ui_author_instance(Vm *vm, UiBlueprintInstanceContext context, const char *root, Text path,
                                      const FileBytes *compiled, bool authoring, Value *preview,
                                      char issue[UI_BLUEPRINT_ERROR_BYTES])
{
    Vfs workspace = {0};
    const char *failure = vfs_init(&workspace, root);
    if (!failure) {
        UiAssets assets = {&workspace, &vm->images, &vm->fonts};
        failure = ui_blueprint_author_instance(assets, context, path, compiled, authoring, preview, issue);
    }
    vfs_destroy(&workspace);
    return failure;
}

static bool native_ui_author_blueprint(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    Text path = value_string_text(args[0].value);
    bool open = operation == NATIVE_UI_READ_BLUEPRINT;
    bool check = operation == NATIVE_UI_CHECK_BLUEPRINT;
    char *resolved = NULL;
    const char *failure;
    if (check) {
        char *directory = NULL;
        failure = path_normalize(args[1].bound ? value_string_text(args[1].value) : text_from_cstr("."), &directory);
        if (!failure && !(resolved = path_real(directory, true))) failure = "cannot resolve UI authoring project directory";
        free(directory);
    } else {
        failure = ui_author_root(vm->program->root, &args[open ? 1 : 2], &resolved);
    }
    const char *root = resolved ? resolved : vm->program->root;
    bool save = operation == NATIVE_UI_SAVE_BLUEPRINT;

    StringBuilder detail = {0};
    char issue[UI_BLUEPRINT_ERROR_BYTES];
    char revision[UI_ASSET_REVISION_SIZE];
    UiBlueprintInstanceContext context = {&vm->heap, frame->id, site, &vm->animations, &vm->game_clock};
    if (!failure && open) {
        failure = ui_blueprint_open_tree(&vm->heap, frame->id, site, root, path, result);
    } else if (!failure && check) {
        failure = ui_blueprint_check_asset(root, path, NULL, &detail);
        if (!failure) failure = ui_author_instance(vm, context, root, path, NULL, false, NULL, issue);
    } else if (!failure) {
        FileBytes compiled = {0};
        const Slot *mode = &args[save ? 5 : 3];
        bool authoring = mode->bound && mode->value.as.boolean;
        Text source = save && args[6].bound ? value_string_text(args[6].value) : path;
        failure = authoring ? ui_blueprint_compile_draft(&vm->heap, args[1].value, root, path, source, &compiled, &detail) :
                              ui_blueprint_compile_tree(&vm->heap, args[1].value, root, path, &compiled, &detail);
        if (!failure && (!save || (args[4].bound && args[4].value.as.boolean))) {
            failure = ui_author_instance(vm, context, root, path, &compiled, authoring, save ? NULL : result, issue);
        }
        if (!failure && save) {
            failure = ui_author_write(root, path, &compiled, &args[3], revision);
        }
        free(compiled.data);
    }
    free(resolved);
    bool ok = ui_author_failure(vm, frame, operation, failure, detail.string ? string_text(detail.string) : path);
    string_builder_destroy(&detail);
    return ok && (failure || !save || owned_string(vm, frame, text_from_cstr(revision), result));
}

static bool native_ui_workspace(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    StringBuilder detail = {0};
    UiWorkspaceContext context = {&vm->heap, frame->id, {&frame->fn->module->source, active_span(frame)}, &detail};
    Text path = text_from_cstr(".");
    char issue[UI_BLUEPRINT_ERROR_BYTES];
    const char *failure;
    switch (operation) {
    case NATIVE_UI_OPEN_PROJECT:
        if (args[0].bound) path = value_string_text(args[0].value);
        failure = ui_workspace_open(context, path, result);
        break;
    case NATIVE_UI_SAVE_PROJECT:
        path = value_string_text(args[0].value);
        failure = ui_workspace_save(context, path, args[1].value);
        break;
    case NATIVE_UI_PROJECT_ASSETS:
        failure = ui_workspace_assets(context, args[0].value, result);
        break;
    case NATIVE_UI_REBUILD_PROJECT: {
        Text changed = args[1].bound ? value_string_text(args[1].value) : (Text){0};
        if (changed.length) path = changed;
        UiAssets assets = {.images = &vm->images, .fonts = &vm->fonts};
        failure = ui_workspace_rebuild(context, args[0].value, changed, args[2].bound && args[2].value.as.boolean,
                                       args[3].bound && args[3].value.as.boolean ? &assets : NULL, result, issue);
        break;
    }
    default:
        failure = "invalid UI workspace operation";
        break;
    }
    bool ok = ui_author_failure(vm, frame, operation, failure, detail.string ? string_text(detail.string) : path);
    string_builder_destroy(&detail);
    return ok;
}

static bool native_ui_definitions(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    bool save = operation == NATIVE_UI_SAVE_DEFINITIONS;
    Text path = value_string_text(args[0].value);
    char *directory = NULL;
    const char *failure = ui_author_root(vm->program->root, args + (save ? 2 : 1), &directory);
    const char *root = directory ? directory : vm->program->root;
    char revision[UI_ASSET_REVISION_SIZE];
    if (!failure && !blit_defs_path(path)) failure = "expected a project-relative .blitdefs resource";
    if (!failure && save) {
        Value json;
        failure = blit_defs_encode(&vm->heap, args[1].value, &json);
        if (!failure) {
            Text text = value_string_text(json);
            FileBytes bytes = {.data = (uint8_t *)text.data, .count = text.length};
            failure = ui_author_write(root, path, &bytes, &args[3], revision);
            value_release(json);
        }
    } else if (!failure) {
        Span span = active_span(frame);
        failure = blit_defs_read(root, path, &vm->heap, frame->id, (AllocationSite){&frame->fn->module->source, span}, result);
    }
    free(directory);
    bool ok = ui_author_failure(vm, frame, operation, failure, path);
    return ok && (failure || !save || owned_string(vm, frame, text_from_cstr(revision), result));
}

static bool native_ui_theme_asset(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    char issue[UI_THEME_ASSET_ERROR_BYTES];
    UiThemeResource *theme = NULL;
    StringBuilder detail = {0};
    bool preview = operation == NATIVE_UI_PREVIEW_THEME;
    Text path = preview ? text_from_cstr("theme draft") : value_string_text(args[0].value);
    const char *failure;
    char revision[UI_ASSET_REVISION_SIZE];
    if (operation == NATIVE_UI_LOAD_THEME) {
        UiAssets assets = {&vm->vfs, &vm->images, &vm->fonts};
        failure = ui_theme_load(assets, vm->vfs.root, path, &theme, issue);
    } else {
        char *directory = NULL;
        bool save = operation == NATIVE_UI_SAVE_THEME;
        failure = ui_author_root(vm->program->root, args + (save ? 2 : 1), &directory);
        const char *root = directory ? directory : vm->program->root;
        UiThemeDefinition definition = {0}, repair_base = {0};
        FileBytes bytes = {0};
        if (!failure && operation == NATIVE_UI_READ_THEME) {
            failure = ui_theme_read_project(root, path, &bytes, &definition);
            if (!failure) failure = ui_theme_open_document(&vm->heap, frame->id, site, &definition, result);
        } else if (!failure) {
            if (save && !ui_theme_path(path)) failure = "expected a project-relative .uitheme asset";
            if (!failure) failure = ui_theme_compile_document(&vm->heap, args[save ? 1 : 0].value, &definition, &detail);
            if (!failure) failure = ui_theme_encode(&definition, &bytes);
            bool repair = preview && args[2].bound;
            const Slot *mode = &args[save ? 4 : 3];
            bool authoring = mode->bound && mode->value.as.boolean;
            if (!failure && repair) failure = ui_theme_compile_document(&vm->heap, args[2].value, &repair_base, &detail);
            if (!failure && !(save && authoring)) {
                Vfs workspace = {0};
                failure = vfs_init(&workspace, root);
                if (!failure) {
                    UiAssets assets = {&workspace, &vm->images, &vm->fonts};
                    failure = authoring ? ui_theme_prepare_draft(assets, &definition, &theme, issue) :
                                          ui_theme_prepare(assets, &definition, &theme, repair ? &repair_base : NULL, &detail, issue);
                }
                vfs_destroy(&workspace);
            }
            if (!failure && save) failure = ui_author_write(root, path, &bytes, &args[3], revision);
        }
        arena_destroy(&definition.arena);
        arena_destroy(&repair_base.arena);
        free(bytes.data);
        free(directory);
    }
    if (failure || operation == NATIVE_UI_SAVE_THEME) {
        ui_theme_release(theme);
        bool ok = ui_author_failure(vm, frame, operation, failure, detail.string ? string_text(detail.string) : path);
        string_builder_destroy(&detail);
        return ok && (failure || owned_string(vm, frame, text_from_cstr(revision), result));
    }
    string_builder_destroy(&detail);
    if (!theme) return true;
    HeapStatus status = heap_make_ui_theme(&vm->heap, theme, frame->id, site, result);
    if (status != HEAP_OK) ui_theme_release(theme);
    return check_heap(vm, frame, span, status);
}

static bool native_ui_blueprint(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    UiBlueprintInstanceContext context = {&vm->heap, frame->id, site, &vm->animations, &vm->game_clock};
    UiPreparedBlueprint *prepared;
    char detail[UI_BLUEPRINT_ERROR_BYTES];
    if (operation == NATIVE_UI_INSTANTIATE) {
        if (!check_heap(vm, frame, span, heap_get_ui_blueprint(&vm->heap, args[0].value, &prepared))) return false;
        return ui_failure(vm, frame, operation, ui_blueprint_instantiate(prepared, context, result, detail));
    }

    Text path = value_string_text(args[0].value);
    UiAssets assets = {&vm->vfs, &vm->images, &vm->fonts};
    const char *failure = ui_blueprint_prepare(assets, path, &prepared, detail);
    if (failure)
        return vm_error(vm, frame, span, "BL5001", "ui.%s: %.*s: %s",
                        natives[operation].name.data, (int)path.length, path.data, failure);
    if (operation == NATIVE_UI_BLUEPRINT) {
        HeapStatus status = heap_make_ui_blueprint(&vm->heap, prepared, frame->id, site, result);
        if (status != HEAP_OK) ui_blueprint_release(prepared);
        return check_heap(vm, frame, span, status);
    }
    failure = ui_blueprint_instantiate(prepared, context, result, detail);
    ui_blueprint_release(prepared);
    return ui_failure(vm, frame, operation, failure);
}

static bool ui_info_array(Vm *vm, const Frame *frame, Value owner, const char *field, Type element, Value *array)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, element, 0, frame->id, site, array);
    if (status == HEAP_OK) {
        status = heap_dict_insert(&vm->heap, owner, value_string(text_from_cstr(field)), *array, TYPE_INFER, true);
        if (status != HEAP_OK) heap_free(&vm->heap, *array);
    }
    return check_heap(vm, frame, span, status);
}

static bool ui_info_adopt(Vm *vm, const Frame *frame, Value array, Value entry)
{
    HeapStatus status = heap_array_add(&vm->heap, array, entry, true);
    if (status != HEAP_OK) heap_free(&vm->heap, entry);
    return check_heap(vm, frame, active_span(frame), status);
}

static Value ui_info_limit(const UiPropertySpec *spec, double number)
{
    if (spec->type == TYPE_INT || spec->domain == UI_DOMAIN_COUNT || spec->domain == UI_DOMAIN_BYTES)
        return value_integer((int64_t)number);
    return (Value){.kind = VALUE_FLOAT, .as.decimal = number};
}

static bool ui_info_property(Vm *vm, const Frame *frame, UiKind kind, UiPropertyId id, Value array)
{
    const UiPropertySpec *spec = &ui_property_specs[id];
    static const char *const domains[] = {"none", "number", "number", "bytes", "count"};
    Value nil = {.kind = VALUE_NIL};
    Text rule = ui_property_default_rule(kind, id);
    Vec2 minimum = ui_property_component_minimum(kind, id);
    Value lower = spec->type == TYPE_VEC2 && minimum.x != minimum.y ? (Value){.kind = VALUE_VEC2, .as.vec2 = minimum} :
                                                                   ui_info_limit(spec, minimum.y);
    const char *fields[] = {"id", "name", "type", "group", "default", "default_rule", "domain",
                            "minimum", "maximum", "special", "runtime_only", "instance_override"};
    Value values[] = {value_integer(id), value_string(spec->name), value_string(text_from_cstr(type_name(spec->type))),
        value_string(ui_property_group_name(spec->group)), ui_property_default(kind, id), rule.length ? value_string(rule) : nil,
        value_string(text_from_cstr(domains[spec->domain])), spec->domain != UI_DOMAIN_NONE ? lower : nil,
        spec->domain != UI_DOMAIN_NONE ? ui_info_limit(spec, spec->maximum) : nil,
        spec->domain == UI_DOMAIN_SENTINEL ? ui_info_limit(spec, spec->sentinel) : nil,
        value_bool(spec->runtime_only), value_bool(ui_property_link_override(id))};
    Value entry;
    if (!named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, &entry)) return false;
    const NativeEnum *enumeration = native_enum(spec->type);
    if (enumeration) {
        Value choices;
        if (!ui_info_array(vm, frame, entry, "choices", enumeration->type, &choices)) {
            heap_free(&vm->heap, entry);
            return false;
        }
        for (size_t i = 0; i < ui_property_enum_count(id); ++i) {
            Value choice = {.kind = VALUE_ENUM, .as.enumeration = {enumeration->type, (int64_t)i}};
            HeapStatus status = heap_array_add(&vm->heap, choices, choice, false);
            if (status != HEAP_OK) {
                heap_free(&vm->heap, entry);
                return check_heap(vm, frame, active_span(frame), status);
            }
        }
    }
    return ui_info_adopt(vm, frame, array, entry);
}

static bool ui_info_part(Vm *vm, const Frame *frame, Value array, UiPart part, unsigned mask)
{
    const char *fields[] = {"part", "name"};
    Value values[] = {{.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_PART, part}}, value_string(ui_part_names[part])};
    Value entry, states;
    if (!named_values(vm, frame, fields, values, 2, &entry)) return false;
    if (!ui_info_array(vm, frame, entry, "states", TYPE_UI_PART_STATE, &states)) {
        heap_free(&vm->heap, entry);
        return false;
    }
    for (unsigned i = 0; i < UI_PART_STATE_COUNT; ++i) {
        if (!(mask & (1u << i))) continue;
        HeapStatus status = heap_array_add(&vm->heap, states, (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_PART_STATE, i}}, false);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, entry);
            return check_heap(vm, frame, active_span(frame), status);
        }
    }
    return ui_info_adopt(vm, frame, array, entry);
}

static bool native_ui_control_info(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    int64_t control = args[0].value.as.enumeration.integer;
    if (control < 0 || control >= UI_CONTROL_COUNT) return ui_failure(vm, frame, NATIVE_UI_CONTROL_INFO, "unknown UI control");
    UiKind kind = (UiKind)control;
    const UiControlSpec *spec = &ui_control_specs[kind];
    const Native *ctor = spec->constructor == NATIVE_COUNT ? NULL : &natives[spec->constructor];
    size_t child_limit = ui_child_policy_limit(spec->children);
    const char *fields[] = {"id", "control", "name", "constructor", "child_policy", "child_limit", "collection", "tooltip",
                             "floating"};
    Value values[] = {value_integer(control), args[0].value, value_string(ui_control_names[kind]),
        ctor ? value_string(ctor->name) : (Value){.kind = VALUE_NIL}, value_string(ui_child_policy_name(spec->children)),
        value_integer((int64_t)child_limit), value_bool(ui_control_has(kind, UI_CONTROL_COLLECTION)), value_bool(kind == UI_TOOLTIP),
        value_bool(ui_overlay_kind(kind))};
    if (!named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, result)) return false;
    Value properties, parameters, parts, signals;
    if (!ui_info_array(vm, frame, *result, "properties", TYPE_DICT, &properties) ||
        !ui_info_array(vm, frame, *result, "parameters", TYPE_DICT, &parameters) ||
        !ui_info_array(vm, frame, *result, "parts", TYPE_DICT, &parts) ||
        !ui_info_array(vm, frame, *result, "signals", TYPE_STRING, &signals)) goto fail;
    for (unsigned i = 0; i < UI_PROPERTY_COUNT; ++i) {
        if (ui_property_applies(kind, (UiPropertyId)i) && !ui_info_property(vm, frame, kind, (UiPropertyId)i, properties)) goto fail;
    }
    for (unsigned i = 0; ctor && i < ctor->parameter_count; ++i) {
        const ParameterInfo *parameter = &ctor->parameters[i];
        UiPropertyId property = ui_property_lookup(parameter->name);
        if ((property == UI_PROP_COLUMNS || property == UI_PROP_ANCHOR) && !ui_property_applies(kind, property)) continue;
        const char *names[] = {"name", "type", "required"};
        Value parameter_values[] = {value_string(parameter->name), value_string(text_from_cstr(type_name(parameter->type))),
                                    value_bool(i < ctor->minimum_arguments)};
        Value entry;
        if (!named_values(vm, frame, names, parameter_values, 3, &entry) || !ui_info_adopt(vm, frame, parameters, entry)) goto fail;
    }
    for (unsigned i = 0; i < UI_PART_COUNT; ++i) {
        unsigned states = ui_control_part_states(kind, (UiPart)i);
        if (states && !ui_info_part(vm, frame, parts, (UiPart)i, states)) goto fail;
    }
    for (unsigned i = 0; ctor && i < UI_EVENT_COUNT; ++i) {
        if (!ui_event_supported(kind, (UiEvent)i)) continue;
        HeapStatus status = heap_array_add(&vm->heap, signals, value_string(ui_event_name(i)), false);
        if (!check_heap(vm, frame, active_span(frame), status)) goto fail;
    }
    return true;

fail:
    heap_free(&vm->heap, *result);
    return false;
}

static bool native_ui_controls(Vm *vm, const Frame *frame, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, TYPE_UI_CONTROL, 0, frame->id, site, result);
    if (status != HEAP_OK) return check_heap(vm, frame, span, status);
    for (unsigned i = 0; status == HEAP_OK && i < UI_CONTROL_COUNT; ++i) {
        if (ui_control_specs[i].constructor == NATIVE_COUNT) continue;
        Value value = {.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_CONTROL, i}};
        status = heap_array_add(&vm->heap, *result, value, false);
    }
    if (status != HEAP_OK) heap_free(&vm->heap, *result);
    return check_heap(vm, frame, span, status);
}

static bool native_ui_theme_info(Vm *vm, const Frame *frame, Value *result)
{
    if (!named_values(vm, frame, NULL, NULL, 0, result)) return false;
    Value style, colors;
    if (!ui_info_array(vm, frame, *result, "style", TYPE_DICT, &style) ||
        !ui_info_array(vm, frame, *result, "colors", TYPE_STRING, &colors)) goto fail;
    for (unsigned i = 0; i < UI_PROPERTY_COUNT; ++i) {
        if (ui_theme_style_property((UiPropertyId)i) && !ui_info_property(vm, frame, UI_ALL, (UiPropertyId)i, style))
            goto fail;
    }
    for (unsigned i = 0; i < UI_COLOR_COUNT; ++i) {
        HeapStatus status = heap_array_add(&vm->heap, colors, value_string(ui_theme_color_names[i]), false);
        if (!check_heap(vm, frame, active_span(frame), status)) goto fail;
    }
    return true;

fail:
    heap_free(&vm->heap, *result);
    return false;
}

static bool ui_node_member_value(Vm *vm, const Frame *frame, Value value, Value member, Value *result)
{
    Span span = active_span(frame);
    UiNode *node;
    if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, value, &node))) {
        return false;
    }
    UiEvent event;
    Text name = value_type(member) == TYPE_STRING ? value_string_text(member) : (Text){0};
    if (!ui_event(name, &event)) {
        NativeId operation;
        NativeMember field = ui_node_member(ui_kind(node), name, &operation);
        if (operation == NATIVE_COUNT) return runtime_error(vm, frame, "unknown UI signal");
        if (!field.name.length) return runtime_error(vm, frame, "this UI node does not expose that member");
        if (field.type == TYPE_FN) {
            *result = bind_object_method(value, operation);
            return true;
        }
        Slot argument = {.bound = true, .value = value};
        return execute_fixed_native(vm, frame, operation, &argument, result, false, NULL);
    }
    bool available = ui_event_supported(ui_kind(node), event);
    if (event < UI_EVENT_DRAG_STARTED && ui_is_collection_kind(ui_kind(node))) available &= ui_has_items(node);
    if (!available) {
        return runtime_error(vm, frame, "this UI node does not expose that signal");
    }
    const SignalInfo *definition = ui_event_definition(ui_kind(node), event);
    if (!definition) {
        return runtime_error(vm, frame, "this UI node does not expose that signal");
    }
    AllocationSite site = {&frame->fn->module->source, span};
    return check_heap(vm, frame, span, heap_ui_signal(&vm->heap, value, event, definition, frame->id, site, result));
}

static bool dispatch_ui_notices(Vm *vm, const Frame *frame, UiNotices *notices)
{
    bool ok = true;
    Fiber *origin = vm->fiber;
    Frame caller = *frame;
    const UiNotice *items = ui_notice_items(notices);
    for (size_t i = 0; i < notices->count && ok && !vm->exit_requested; ++i) {
        UiNotice notice = items[i];
        if (heap_signal(&vm->heap, notice.signal)) {
            CallArgument parameter = {.span = active_span(&caller)};
            CallSite site = {&parameter, notice.argument.kind != VALUE_VOID ? 1u : 0u};
            ok = dispatch_native_signal(vm, origin, caller, notice.signal, site, site.count ? &notice.argument : NULL);
        }
    }
    ui_discard_notices(notices);
    return ok;
}

static bool set_label_text(Vm *vm, const Frame *frame, NativeId operation, UiNode *node, Value input)
{
    StyledText styled = {0};
    bool ok = styled_text(vm, frame, input, &styled);
    if (ok) {
        const char *failure = valid_utf8(styled.text) ? ui_set_styled_text(node, styled.text, styled.data, styled.count) :
                              "UI text must be valid UTF-8";
        if (!failure) {
            styled.data = NULL;
        }
        ok = ui_failure(vm, frame, operation, failure);
    }
    destroy_styled_text(&styled);
    return ok;
}

static bool native_ui_filedialog(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    bool directories = args[1].bound && args[1].value.as.boolean;
    UiFileDialogOptions options = {
        .root = vm->program->root,
        .location = args[0].bound ? value_string_text(args[0].value) : text_from_cstr("."),
        .directories = directories,
        .extension = args[2].bound ? value_string_text(args[2].value) : (Text){0},
        .title = args[3].bound ? value_string_text(args[3].value) : ui_default_title(UI_FILEDIALOG, (Text){0}, directories),
        .size = args[4].bound ? args[4].value.as.vec2 : (Vec2){0},
        .has_size = args[4].bound,
        .name = args[5].bound ? value_string_text(args[5].value) : (Text){0},
    };
    if (!valid_utf8(options.title) || !valid_utf8(options.name))
        return ui_failure(vm, frame, NATIVE_UI_FILEDIALOG, "UI names and text must be valid UTF-8");
    AllocationSite site = {&frame->fn->module->source, active_span(frame)};
    return ui_failure(vm, frame, NATIVE_UI_FILEDIALOG, ui_make_file_dialog(&vm->heap, frame->id, site, options, result));
}

static bool native_ui_animatedimage(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    AnimationDef *definition = NULL;
    if (args[0].bound && !check_heap(vm, frame, span, heap_get_animation(&vm->heap, args[0].value, &definition)))
        return false;
    Text initial = args[1].bound ? value_string_text(args[1].value) : (Text){0};
    Text name = args[4].bound ? value_string_text(args[4].value) : (Text){0};
    if (!valid_utf8(name) || !valid_utf8(initial))
        return ui_failure(vm, frame, NATIVE_UI_ANIMATEDIMAGE, "UI names and animation names must be valid UTF-8");
    uint64_t now;
    if (!scheduler_now(vm, &now)) return ui_failure(vm, frame, NATIVE_UI_ANIMATEDIMAGE, "cannot read animation clock");
    UiNode *node = NULL;
    const char *failure = ui_create(UI_ANIMATEDIMAGE, name, (Text){0}, ui_default_style(UI_ANIMATEDIMAGE), 0, &node);
    if (!failure && args[5].bound) failure = ui_set_image_mode(node, (UiImageMode)args[5].value.as.enumeration.integer);
    if (failure) {
        ui_destroy(node);
        return ui_failure(vm, frame, NATIVE_UI_ANIMATEDIMAGE, failure);
    }
    HeapStatus status = heap_make_ui(&vm->heap, node, frame->id, site, result);
    if (status != HEAP_OK) {
        ui_destroy(node);
        return check_heap(vm, frame, span, status);
    }
    failure = heap_ui_animate(&vm->heap, *result, &vm->animations, &vm->game_clock, definition, initial,
                              !args[2].bound || args[2].value.as.boolean,
                              args[3].bound ? args[3].value.as.decimal : 1, frame->id, site);
    if (failure) heap_free(&vm->heap, *result);
    return ui_failure(vm, frame, NATIVE_UI_ANIMATEDIMAGE, failure);
}

static bool native_ui_get_animator(Vm *vm, const Frame *frame, const Slot *args, Value *result)
{
    UiNode *node;
    if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) return false;
    ObjectHandle handle = ui_animator_handle(node);
    if (!handle.generation) return ui_failure(vm, frame, NATIVE_UI_ANIMATOR, "expected an AnimatedImage");
    *result = (Value){.kind = VALUE_ANIMATOR, .as.object.handle = handle};
    return true;
}

static bool native_ui_create(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    UiKind kind = ui_control_from_constructor(operation);
    bool overlay = ui_overlay_kind(kind);
    bool new_container = (kind >= UI_STACKPANEL && kind <= UI_CANVASVIEW) || kind == UI_MENUBAR;
    UiStyle style = ui_default_style(kind);
    unsigned fields = 0;
    Text name = {0}, title = {0};
    Value children = {.kind = VALUE_NIL};
    Font *font = NULL;
    Canvas *canvas = NULL;
    Span span = active_span(frame);
    if (overlay) {
        bool titled = kind == UI_DIALOG || kind == UI_WINDOW;
        size_t size_arg = titled ? 2 : 1;
        size_t name_arg = size_arg + 1;
        if (args[0].bound) children = args[0].value;
        if (titled && args[1].bound) title = value_string_text(args[1].value);
        if (args[size_arg].bound) {
            style.size = args[size_arg].value.as.vec2;
            fields |= UI_STYLE_SIZE;
        }
        if (args[name_arg].bound) name = value_string_text(args[name_arg].value);
    } else if (kind == UI_MENUITEM) {
        title = value_string_text(args[0].value);
        if (args[1].bound && args[1].value.kind != VALUE_NIL) {
            UiNode *submenu;
            if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[1].value, &submenu))) return false;
            if (ui_kind(submenu) != UI_POPUPMENU) return ui_failure(vm, frame, operation, "submenu must be a PopupMenu");
            children = args[1].value;
        }
        if (args[2].bound) name = value_string_text(args[2].value);
        style.enabled = !args[3].bound || args[3].value.as.boolean;
    } else if (kind == UI_CANVASVIEW) {
        if (args[0].bound && !check_heap(vm, frame, span, heap_get_canvas(&vm->heap, args[0].value, &canvas))) return false;
        if (args[1].bound) children = args[1].value;
        if (args[2].bound) { style.size = args[2].value.as.vec2; fields |= UI_STYLE_SIZE; }
        if (args[3].bound) {
            if (!ui_read_insets(args[3].value, &style.padding)) return ui_failure(vm, frame, operation, "invalid canvas view padding");
            fields |= UI_STYLE_PADDING;
        }
        if (args[4].bound) name = value_string_text(args[4].value);
    } else if (kind == UI_LABEL) {
        style.font_size = args[1].bound ? args[1].value.as.decimal : 0;
        fields = args[1].bound ? UI_STYLE_FONT_SIZE : 0;
        if (args[2].bound) {
            name = value_string_text(args[2].value);
        }
        if (args[3].bound && !check_heap(vm, frame, span, heap_get_font(&vm->heap, args[3].value, &font))) {
            return false;
        }
    } else {
        if (args[0].bound) {
            children = args[0].value;
        }
        if (args[1].bound) style.spacing = args[1].value.as.decimal;
        if (args[2].bound && !ui_read_insets(args[2].value, &style.padding)) {
            return ui_failure(vm, frame, operation, "padding requires a number, vec2 or rect");
        }
        if (args[3].bound) {
            style.size = args[3].value.as.vec2;
        }
        fields = (args[1].bound ? UI_STYLE_SPACING : 0) | (args[2].bound ? UI_STYLE_PADDING : 0) |
                 (args[3].bound ? UI_STYLE_SIZE : 0);
        if (args[4].bound) {
            name = value_string_text(args[4].value);
        }
        if (!new_container && args[5].bound) {
            int64_t columns = args[5].value.as.integer;
            if (!ui_property_applies(kind, UI_PROP_COLUMNS) || !ui_property_number_valid(UI_PROP_COLUMNS, (double)columns)) {
                return ui_failure(vm, frame, operation, "columns apply to grids and must be in 1..256");
            }
            style.columns = (int)columns;
        }
        if (!new_container && args[6].bound) {
            if (!ui_property_applies(kind, UI_PROP_ANCHOR)) {
                return ui_failure(vm, frame, operation, "anchor applies to anchor containers");
            }
            style.anchor = args[6].value.as.vec2;
        }
    }
    if (children.kind != VALUE_ARRAY && children.kind != VALUE_UI_NODE && children.kind != VALUE_NIL) {
        return ui_failure(vm, frame, operation, "children must be an owned node or array of owned nodes");
    }
    if (kind == UI_FOLDPANEL) title = args[5].bound ? value_string_text(args[5].value) : ui_default_title(kind, name, false);
    if (!valid_utf8(name) || !valid_utf8(title)) {
        return ui_failure(vm, frame, operation, "UI names and text must be valid UTF-8");
    }
    UiNode *node = NULL;
    const char *failure = ui_create(kind, name, title, style, fields, &node);
    if (!failure && overlay && kind != UI_POPUPMENU && kind != UI_TOOLTIP) {
        if (kind == UI_WINDOW) {
            failure = ui_configure_overlay(node, args[4].bound && args[4].value.as.boolean, false);
            ui_set_window_resizable(node, !args[5].bound || args[5].value.as.boolean);
        } else {
            bool modal = kind == UI_DIALOG || (args[3].bound && args[3].value.as.boolean);
            bool dismiss = args[4].bound ? args[4].value.as.boolean : kind == UI_POPUP;
            failure = ui_configure_overlay(node, modal, dismiss);
        }
    }
    if (!failure && canvas) failure = ui_set_canvas(node, canvas, args[5].bound && args[5].value.as.boolean);
    if (!failure && kind == UI_FOLDPANEL && args[6].bound) ui_set_expanded(node, args[6].value.as.boolean);
    if (!failure && ui_is_split(node)) {
        UiLayoutOptions options = ui_layout_options(node);
        if (args[5].bound) options.split = args[5].value.as.decimal;
        if (kind == UI_SPLITPANEL && args[6].bound) options.axis = (UiAxis)args[6].value.as.enumeration.integer;
        failure = ui_configure_layout(node, style, fields, options);
    } else if (!failure && (kind == UI_STACKPANEL || kind == UI_FLOWPANEL || kind == UI_ASPECTRATIOPANEL) && args[5].bound) {
        UiLayoutOptions options = ui_layout_options(node);
        if (kind == UI_ASPECTRATIOPANEL) {
            options.ratio = args[5].value.as.decimal;
        } else {
            options.axis = (UiAxis)args[5].value.as.enumeration.integer;
        }
        failure = ui_configure_layout(node, style, fields, options);
    }
    if (!failure && font) {
        failure = ui_set_font(node, font);
    }
    if (failure) {
        ui_destroy(node);
        return ui_failure(vm, frame, operation, failure);
    }
    if (kind == UI_LABEL && !set_label_text(vm, frame, operation, node, args[0].value)) {
        ui_destroy(node);
        return false;
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_ui(&vm->heap, node, frame->id, site, result);
    if (status != HEAP_OK) {
        ui_destroy(node);
        return check_heap(vm, frame, span, status);
    }
    if (children.kind == VALUE_ARRAY) {
        status = heap_ui_adopt_children(&vm->heap, *result, children);
    } else if (children.kind == VALUE_UI_NODE) {
        status = heap_ui_add(&vm->heap, *result, children, false);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static const char *native_ui_style(UiNode *node, const Slot *args)
{
    UiStyle style = ui_authored_style(node);
    bool layout = args[UI_PROP_MAXIMUM + 1].bound || args[UI_PROP_WEIGHT + 1].bound;
    UiLayoutOptions options = layout ? ui_layout_options(node) : (UiLayoutOptions){0};
    unsigned fields = 0;
    for (unsigned i = 0; i <= UI_PROP_STYLE_LAST; ++i) {
        if (!args[i + 1].bound) continue;
        const char *failure = ui_style_property(ui_kind(node), (UiPropertyId)i, args[i + 1].value, &style, &options, &fields);
        if (failure) return failure;
    }
    return layout ? ui_configure_layout(node, style, fields, options) : ui_set_style(node, style, fields);
}

static bool read_ui_image(Vm *vm, const Frame *frame, const Slot *slot, const Image **result)
{
    if (!slot->bound || slot->value.kind == VALUE_NIL) {
        *result = NULL;
        return true;
    }
    Image *image;
    if (!check_heap(vm, frame, active_span(frame), heap_get_image(&vm->heap, slot->value, &image))) {
        return false;
    }
    *result = image;
    return true;
}

static bool read_skin_borders(const Slot *slot, UiSkinSpec *skin)
{
    if (slot->value.kind == VALUE_NINEPATCH) {
        skin->patch = &slot->value.as.ninepatch;
        return true;
    }
    return ui_read_insets(slot->value, &skin->borders);
}

static bool read_ui_choices(Vm *vm, const Frame *frame, NativeId operation, Value options,
                            Text choices[UI_CHOICE_LIMIT], size_t *count)
{
    Span span = active_span(frame);
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, options, count))) return false;
    if (*count > UI_CHOICE_LIMIT)
        return ui_failure(vm, frame, operation, "optionbutton supports up to 256 choices");
    for (size_t i = 0; i < *count; ++i) {
        Value item;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, options, i, &item))) return false;
        if (value_type(item) != TYPE_STRING || !valid_utf8(value_string_text(item)))
            return ui_failure(vm, frame, operation, "optionbutton choices must be valid UTF-8 strings");
        choices[i] = value_string_text(item);
    }
    return true;
}

static bool native_ui_control(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    UiKind kind = ui_control_from_constructor(operation);
    UiStyle style = ui_default_style(kind);
    Text name = {0}, text = {0};
    UiSkinSpec skin = {0};
    UiRange range = {0};
    Text choices[UI_CHOICE_LIMIT];
    size_t count = 0;
    int64_t selected = 0;
    Span span = active_span(frame);
    size_t name_slot = 1;
    const char *failure = NULL;
    if (kind == UI_IMAGE || kind == UI_TEXTUREBUTTON || kind == UI_NINEPATCH) {
        if (!read_ui_image(vm, frame, args, &skin.images[UI_NORMAL])) {
            return false;
        }
        if (kind == UI_TEXTUREBUTTON) {
            for (size_t i = UI_HOVERED; i < UI_FOCUSED; ++i) {
                if (!read_ui_image(vm, frame, args + i + 1, skin.images + i)) {
                    return false;
                }
            }
            if (!read_ui_image(vm, frame, args + 6, skin.images + UI_FOCUSED)) {
                return false;
            }
            if (args[5].bound && !read_skin_borders(args + 5, &skin)) {
                failure = "invalid texturebutton skin borders";
            }
        } else if (kind == UI_NINEPATCH) {
            name_slot = 2;
            if (!read_skin_borders(args + 1, &skin)) {
                failure = "invalid ninepatch borders";
            }
        }
    } else if (ui_range_kind(kind)) {
        name_slot = 4;
        if (kind != UI_SPINBOX && args[5].bound) {
            double along = fmax(style.minimum.x, style.minimum.y);
            double cross = fmin(style.minimum.x, style.minimum.y);
            style.minimum = args[5].value.as.enumeration.integer == UI_AXIS_VERTICAL ?
                (Vec2){cross, along} : (Vec2){along, cross};
        }
        range = ui_default_range(kind, args[0].value.as.decimal, args[1].value.as.decimal);
        if (args[2].bound) range.value = args[2].value.as.decimal;
        if (args[3].bound) range.step = args[3].value.as.decimal;
    } else if (kind == UI_GRIDVIEW || kind == UI_TREEVIEW) {
        name_slot = 0;
    } else if (kind == UI_COLORPICKER || kind == UI_COLORPICKERBUTTON) {
        if (kind == UI_COLORPICKERBUTTON) {
            text = args[0].bound ? value_string_text(args[0].value) : (Text){0};
            name_slot = 2;
        }
    } else if (kind == UI_OPTIONBUTTON || kind == UI_MENUBUTTON) {
        name_slot = 2;
        bool menu = kind == UI_MENUBUTTON;
        if (menu) text = value_string_text(args[0].value);
        selected = menu ? -1 : args[1].bound ? args[1].value.as.integer : 0;
        Value options = args[menu ? 1 : 0].value;
        if (!read_ui_choices(vm, frame, operation, options, choices, &count)) return false;
    } else if (ui_separator_kind(kind)) {
        name_slot = kind == UI_SEPARATOR ? 1 : 0;
        if (kind == UI_SEPARATOR && args[0].bound && args[0].value.as.enumeration.integer == UI_AXIS_VERTICAL) {
            style.horizontal = UI_START;
            style.vertical = UI_STRETCH;
        }
    } else {
        text = args[0].bound ? value_string_text(args[0].value) : (Text){0};
        if (ui_boolean_kind(kind)) {
            name_slot = 2;
        }
    }
    if (args[name_slot].bound) {
        name = value_string_text(args[name_slot].value);
    }
    if (!failure && (!valid_utf8(name) || !valid_utf8(text))) {
        failure = "UI names and text must be valid UTF-8";
    }
    UiNode *node = NULL;
    if (!failure) {
        failure = ui_create(kind, name, text, style, 0, &node);
    }
    if (!failure && (kind == UI_IMAGE || kind == UI_TEXTUREBUTTON || kind == UI_NINEPATCH)) {
        failure = ui_set_skin(node, &skin);
        size_t mode_slot = kind == UI_IMAGE ? 2 : 7;
        if (!failure && kind != UI_NINEPATCH && args[mode_slot].bound) {
            failure = ui_set_image_mode(node, (UiImageMode)args[mode_slot].value.as.enumeration.integer);
        }
    }
    if (!failure) {
        if (ui_range_kind(kind)) {
            failure = ui_set_range(node, range);
            if (!failure && kind != UI_SPINBOX) {
                UiRangeStyle range_style = ui_range_style(node);
                if (args[5].bound) range_style.axis = (UiAxis)args[5].value.as.enumeration.integer;
                if (args[6].bound) range_style.reversed = args[6].value.as.boolean;
                if (ui_scrollbar_kind(kind) && args[7].bound) range_style.page = args[7].value.as.decimal;
                if (ui_scrollbar_kind(kind) && args[8].bound) range_style.arrows = args[8].value.as.boolean;
                failure = ui_set_range_style(node, range_style);
            }
        } else if (kind == UI_SEPARATOR && args[0].bound) {
            UiRangeStyle range_style = {.axis = (UiAxis)args[0].value.as.enumeration.integer};
            failure = ui_set_range_style(node, range_style);
        } else if (ui_boolean_kind(kind)) {
            failure = ui_set_checked(node, args[1].bound && args[1].value.as.boolean);
        } else if (kind == UI_COLORPICKER || kind == UI_COLORPICKERBUTTON) {
            size_t slot = kind == UI_COLORPICKER ? 0 : 1;
            if (args[slot].bound) failure = ui_set_color(node, args[slot].value.as.color);
        } else if (kind == UI_OPTIONBUTTON || kind == UI_MENUBUTTON) {
            failure = ui_set_options(node, choices, count, selected);
            if (!failure && kind == UI_OPTIONBUTTON && args[3].bound && args[3].value.as.boolean)
                failure = ui_enable_dropdown(node);
        }
    }
    if (failure) {
        ui_destroy(node);
        return ui_failure(vm, frame, operation, failure);
    }
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_ui(&vm->heap, node, frame->id, site, result);
    if (status != HEAP_OK) {
        ui_destroy(node);
    }
    return check_heap(vm, frame, span, status);
}

static bool read_ui_skin(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, UiSkinSpec *skin)
{
    for (size_t i = 0; i < UI_FOCUSED; ++i) {
        if (!read_ui_image(vm, frame, args + i, skin->images + i)) {
            return false;
        }
    }
    if (args[4].bound && !read_skin_borders(args + 4, skin)) {
        return ui_failure(vm, frame, operation, "skin borders require a number, vec2, rect or ninepatch");
    }
    return read_ui_image(vm, frame, args + 5, skin->images + UI_FOCUSED);
}

static const char *native_ui_typography(UiNode *node, const Slot *args)
{
    TextLayoutOptions options = ui_text_style(node);
    unsigned fields = 0;
    if (args[1].bound) { options.align = (TextAlign)args[1].value.as.enumeration.integer; }
    if (args[2].bound) { options.wrap = args[2].value.as.decimal; }
    if (args[3].bound) { options.spacing = args[3].value.as.decimal; }
    if (args[4].bound) { options.line_spacing = args[4].value.as.decimal; }
    if (args[5].bound) { options.direction = (TextDirection)args[5].value.as.enumeration.integer; }
    if (!ui_property_number_valid(UI_PROP_TEXT_WRAP, options.wrap) ||
        !ui_property_number_valid(UI_PROP_LETTER_SPACING, options.spacing) ||
        !ui_property_number_valid(UI_PROP_LINE_SPACING, options.line_spacing)) {
        return "UI wrap and spacing exceed the supported range";
    }
    if (args[1].bound) fields |= UI_TEXT_ALIGN;
    if (args[2].bound) fields |= UI_TEXT_WRAP;
    if (args[3].bound) fields |= UI_TEXT_SPACING;
    if (args[4].bound) fields |= UI_TEXT_LINE_SPACING;
    if (args[5].bound) fields |= UI_TEXT_DIRECTION;
    if (args[6].bound) {
        UiStyle style = ui_authored_style(node);
        UiLayoutOptions layout = {0};
        unsigned style_fields = 0;
        const char *failure = ui_style_property(ui_kind(node), UI_PROP_TEXT_VALIGN, args[6].value, &style, &layout, &style_fields);
        if (failure) return failure;
        failure = ui_set_style(node, style, style_fields);
        if (failure) return failure;
    }
    if (fields) ui_set_text_layout(node, options, fields);
    return NULL;
}

static UiTheme read_ui_colors(const Slot *args, unsigned count)
{
    UiTheme palette = {0};
    for (unsigned i = 0; i < count; ++i) {
        if (args[i].bound) {
            palette.colors[i] = args[i].value.as.color;
            palette.defined |= 1u << i;
        }
    }
    return palette;
}

static bool native_ui_theme_style(Vm *vm, const Frame *frame, UiThemeResource *theme, UiKind kind, const Slot *args)
{
    UiThemeStyle style = {.style = ui_default_style(UI_ALL)};
    if (args[2].bound) { style.style.size = args[2].value.as.vec2; style.fields |= UI_STYLE_SIZE; }
    if (args[3].bound) { style.style.minimum = args[3].value.as.vec2; style.fields |= UI_STYLE_MINIMUM; }
    if ((args[4].bound && !ui_read_insets(args[4].value, &style.style.padding)) ||
        (args[5].bound && !ui_read_insets(args[5].value, &style.style.margin))) {
        return ui_failure(vm, frame, NATIVE_UI_THEME_STYLE, "padding and margin require a number, vec2 or rect");
    }
    if (args[4].bound) { style.fields |= UI_STYLE_PADDING; }
    if (args[5].bound) { style.fields |= UI_STYLE_MARGIN; }
    if (args[6].bound) { style.style.spacing = args[6].value.as.decimal; style.fields |= UI_STYLE_SPACING; }
    if (args[7].bound) {
        style.style.horizontal = (UiAlign)args[7].value.as.enumeration.integer;
        style.fields |= UI_STYLE_HORIZONTAL;
    }
    if (args[8].bound) {
        style.style.vertical = (UiAlign)args[8].value.as.enumeration.integer;
        style.fields |= UI_STYLE_VERTICAL;
    }
    if (args[9].bound) {
        Font *font = NULL;
        if (args[9].value.kind != VALUE_NIL &&
            !check_heap(vm, frame, active_span(frame), heap_get_font(&vm->heap, args[9].value, &font))) {
            return false;
        }
        style.set_font = true;
        style.font = font;
    }
    if (args[10].bound) { style.style.font_size = args[10].value.as.decimal; style.fields |= UI_STYLE_FONT_SIZE; }
    if (args[11].bound) {
        style.text_fields |= UI_TEXT_ALIGN;
        style.text.align = (TextAlign)args[11].value.as.enumeration.integer;
    }
    UiKind style_kind = kind == UI_ALL ? UI_STACKPANEL : kind;
    UiLayoutOptions layout = {0};
    const UiPropertyId extensions[] = {UI_PROP_CHILD_HORIZONTAL, UI_PROP_CHILD_VERTICAL, UI_PROP_TEXT_VALIGN,
                                       UI_PROP_SHADOW_COLOR, UI_PROP_SHADOW_OFFSET};
    for (unsigned i = 0; i < sizeof extensions / sizeof *extensions; ++i) {
        if (!args[i + 13].bound) continue;
        UiPropertyId property = extensions[i];
        UiKind property_kind = kind == UI_ALL && property >= UI_PROP_SHADOW_COLOR ? UI_LABEL : style_kind;
        const char *failure = ui_style_property(property_kind, property, args[i + 13].value, &style.style, &layout, &style.fields);
        if (failure) return ui_failure(vm, frame, NATIVE_UI_THEME_STYLE, failure);
    }
    Text variation = args[12].bound ? value_string_text(args[12].value) : (Text){0};
    return ui_failure(vm, frame, NATIVE_UI_THEME_STYLE,
                      valid_utf8(variation) ? ui_theme_set_style(theme, kind, variation, &style) : "UI variation must be UTF-8");
}

static bool native_ui_component_skin(Vm *vm, const Frame *frame, NativeId id, const Slot *args)
{
    Span span = active_span(frame);
    if (id == NATIVE_UI_SET_VARIATION) {
        UiNode *node;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) {
            return false;
        }
        Text name = value_string_text(args[1].value);
        return ui_failure(vm, frame, id, valid_utf8(name) ? ui_set_variation(node, name) : "UI variation must be UTF-8");
    }
    bool themed = id == NATIVE_UI_THEME_SKIN_PART;
    const Slot *options = args + (themed ? 2 : 1);
    UiPart part = (UiPart)options[0].value.as.enumeration.integer;
    UiPartState state = options[2].bound ? (UiPartState)options[2].value.as.enumeration.integer : UI_PART_NORMAL;
    Value value = options[1].value;
    UiPartPaint paint = {.color = UINT32_MAX};
    if (value.kind == VALUE_COLOR) {
        paint.color = value.as.color;
    } else if (!read_ui_image(vm, frame, options + 1, &paint.image)) {
        return false;
    }
    if (options[3].bound) {
        if (!paint.image) {
            return ui_failure(vm, frame, id, "a UI component ninepatch requires an image");
        }
        paint.patch = &options[3].value.as.ninepatch;
    }
    const UiPartPaint *replacement = value.kind == VALUE_NIL ? NULL : &paint;
    const char *failure;
    if (themed) {
        UiThemeResource *theme;
        if (!check_heap(vm, frame, span, heap_get_ui_theme(&vm->heap, args[0].value, &theme))) {
            return false;
        }
        Text variation = options[4].bound ? value_string_text(options[4].value) : (Text){0};
        UiKind kind = (UiKind)args[1].value.as.enumeration.integer;
        failure = valid_utf8(variation) ? ui_theme_set_part(theme, kind, part, state, variation, replacement) :
                                        "UI variation must be UTF-8";
    } else {
        UiNode *node;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) {
            return false;
        }
        failure = ui_set_part(node, part, state, replacement);
    }
    return ui_failure(vm, frame, id, failure);
}

static bool native_ui_theme_resource(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    if (operation == NATIVE_UI_THEME_CREATE) {
        UiThemeResource *theme = ui_theme_create();
        if (!theme) {
            return check_heap(vm, frame, span, HEAP_NO_MEMORY);
        }
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_ui_theme(&vm->heap, theme, frame->id, site, result);
        if (status != HEAP_OK) {
            ui_theme_release(theme);
        }
        return check_heap(vm, frame, span, status);
    }
    UiThemeResource *theme;
    if (!check_heap(vm, frame, span, heap_get_ui_theme(&vm->heap, args[0].value, &theme))) {
        return false;
    }
    int64_t control = args[1].value.as.enumeration.integer;
    if (control < 0 || control >= UI_CONTROL_COUNT) {
        return ui_failure(vm, frame, operation, "invalid UI theme control");
    }
    UiKind kind = (UiKind)control;
    if (operation == NATIVE_UI_THEME_STYLE) {
        return native_ui_theme_style(vm, frame, theme, kind, args);
    }
    if (operation == NATIVE_UI_THEME_COLORS) {
        UiTheme colors = read_ui_colors(args + 2, UI_COLOR_COUNT);
        Text variation = args[10].bound ? value_string_text(args[10].value) : (Text){0};
        return ui_failure(vm, frame, operation,
                          valid_utf8(variation) ? ui_theme_set_colors(theme, kind, variation, &colors) : "UI variation must be UTF-8");
    }
    UiSkinSpec skin = {0};
    return read_ui_skin(vm, frame, operation, args + 2, &skin) &&
           ui_failure(vm, frame, operation, ui_theme_set_skin(theme, kind, &skin));
}

static bool native_ui_value(Vm *vm, const Frame *frame, NativeId operation, UiNode *node, const Slot *args, Value *result)
{
    bool set = operation == NATIVE_UI_SET_VALUE;
    const char *failure = NULL;
    bool changed = false;
    if (ui_toggleable(node)) {
        if (!set) {
            *result = value_bool(ui_checked(node));
            return true;
        }
        if (args[1].value.kind != VALUE_BOOL) {
            return ui_failure(vm, frame, operation,
                              ui_kind(node) == UI_CHECKBOX ? "checkbox needs a boolean" : "toggle needs a boolean");
        }
        UiNotices notices = {0};
        failure = ui_set_toggle_value(node, args[1].value.as.boolean, &notices);
        if (failure) {
            ui_discard_notices(&notices);
            return ui_failure(vm, frame, operation, failure);
        }
        return dispatch_ui_notices(vm, frame, &notices);
    }
    switch (ui_kind(node)) {
    case UI_TABPANEL: {
        int64_t next;
        int64_t previous = ui_tab_index(node);
        if (set) {
            failure = value_as_integer(args[1].value, &next) ? ui_select_tab(node, next) : "tab panel needs a child index";
            changed = !failure && previous != next;
        } else {
            *result = value_integer(previous);
        }
        break;
    }
    case UI_FOLDPANEL:
        if (set) {
            if (args[1].value.kind != VALUE_BOOL) {
                failure = "fold panel needs a boolean";
            } else {
                changed = ui_expanded(node) != args[1].value.as.boolean;
                ui_set_expanded(node, args[1].value.as.boolean);
            }
        } else {
            *result = value_bool(ui_expanded(node));
        }
        break;
    case UI_SLIDER: case UI_HSLIDER: case UI_VSLIDER: case UI_PROGRESSBAR:
    case UI_SCROLLBAR: case UI_HSCROLLBAR: case UI_VSCROLLBAR: case UI_SPINBOX: {
        UiRange range = ui_range(node);
        if (set) {
            Value decimal;
            if (value_coerce(args[1].value, TYPE_FLOAT, &decimal)) {
                failure = ui_kind(node) == UI_SLIDER || ui_kind(node) == UI_PROGRESSBAR ?
                    "slider or progressbar needs a numeric value" : "range control needs a numeric value";
            } else {
                range.value = decimal.as.decimal;
                double previous = ui_range(node).value;
                failure = ui_set_range(node, range);
                changed = ui_range(node).value != previous;
            }
        } else {
            *result = (Value){VALUE_FLOAT, {.decimal = range.value}};
        }
        break;
    }
    case UI_COLORPICKER: case UI_COLORPICKERBUTTON:
        if (!set) {
            *result = (Value){VALUE_COLOR, {.color = ui_color(node)}};
        } else if (args[1].value.kind != VALUE_COLOR) {
            failure = "color picker needs a color value";
        } else {
            uint32_t color = args[1].value.as.color;
            changed = ui_color(node) != color;
            failure = ui_set_color(node, color);
        }
        break;
    case UI_OPTIONBUTTON: case UI_MENUBUTTON:
        if (set) {
            int64_t selected = -1;
            int64_t previous = ui_selected(node);
            failure = value_as_integer(args[1].value, &selected) ? ui_select(node, selected) : "optionbutton needs a choice index";
            changed = previous != selected;
        } else {
            *result = value_integer(ui_selected(node));
        }
        break;
    case UI_TEXTBOX: case UI_TEXTAREA:
        if (!set) {
            return owned_string(vm, frame, ui_text(node), result);
        }
        if (value_type(args[1].value) == TYPE_STRING && valid_utf8(value_string_text(args[1].value))) {
            Text text = value_string_text(args[1].value);
            changed = !text_equal(ui_text(node), text);
            failure = ui_set_text(node, text);
        } else {
            failure = "text control needs valid UTF-8 text";
        }
        break;
    case UI_FILEDIALOG: {
        if (set) return ui_failure(vm, frame, operation, "file dialog selection is read-only");
        Text path = ui_file_dialog_result(node);
        if (path.length) return owned_string(vm, frame, path, result);
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    default:
        if (set) {
            failure = "this UI node has no editable value";
        } else {
            *result = (Value){.kind = VALUE_NIL};
        }
        break;
    }
    UiNotices notices = {0};
    if (!failure && changed) {
        failure = ui_emit_value(node, UI_EVENT_CHANGED, &notices);
    }
    if (failure) {
        ui_discard_notices(&notices);
        return ui_failure(vm, frame, operation, failure);
    }
    return dispatch_ui_notices(vm, frame, &notices);
}

static UiNode *resolve_ui_node(void *context, ObjectHandle handle)
{
    return heap_ui_node(context, handle);
}

static UiNode *ui_custom_drag_preview(Heap *heap, const UiInteraction *interaction, const UiNode *root)
{
    const UiDrag *drag = &interaction->drag;
    if (!drag->active || drag->preview.kind != VALUE_UI_NODE || !object_handle_equal(drag->root, ui_handle(root))) return NULL;
    return heap_ui_node(heap, drag->preview.as.object.handle);
}

static Rect ui_target_bounds(const Vm *vm, const UiNode *root)
{
    Vec2 target;
    return graphics_ui_target_size(vm->graphics, &target) ? (Rect){0, 0, target.x, target.y} : ui_bounds(root);
}

static Rect visible_ui_viewport(const Vm *vm, const UiNode *root)
{
    return graphics_ui_visible_area(vm->graphics, ui_target_bounds(vm, root));
}

static const char *layout_ui(Vm *vm, UiNode *node, const Slot *args, bool drawing, UiInteraction *interaction)
{
    Font *font;
    const char *failure = font_builtin(&vm->fonts, &font);
    if (failure) {
        return failure;
    }
    Vec2 pos = args[1].bound ? args[1].value.as.vec2 : (Vec2){0, 0};
    Vec2 size = args[2].bound ? args[2].value.as.vec2 : (Vec2){-1, -1};
    if (drawing && !args[2].bound) {
        Vec2 target;
        if (!graphics_ui_target_size(vm->graphics, &target)) {
            return "UI needs an active drawing surface or a supplied layout size";
        }
        UiStyle style = ui_style(node);
        size = (Vec2){style.size.x < 0 ? target.x : style.size.x, style.size.y < 0 ? target.y : style.size.y};
    }
    failure = ui_layout(node, font, pos, size);
    if (!failure && (interaction->overlay_count || interaction->tooltip.shown) &&
        object_handle_equal(interaction->root, ui_handle(node))) {
        Rect viewport = visible_ui_viewport(vm, node);
        for (size_t i = 0; i < interaction->overlay_count && !failure; ++i) {
            UiOverlayEntry *entry = &interaction->overlays[i];
            UiNode *layer = heap_ui_node(&vm->heap, entry->node);
            if (!ui_overlay_visible(layer, node)) continue;
            failure = ui_layout_overlay(layer, font, viewport);
            if (!failure && entry->reveal_focus) {
                ui_reveal_focus(heap_ui_node(&vm->heap, entry->last_focus));
                failure = ui_layout_overlay(layer, font, viewport);
                if (!failure) entry->reveal_focus = false;
            }
        }
        UiNode *tip = ui_shown_tooltip(interaction, node, resolve_ui_node, &vm->heap);
        if (!failure && tip) failure = ui_layout_tooltip(tip, font, viewport, interaction->pointer);
    }
    UiNode *preview = ui_custom_drag_preview(&vm->heap, interaction, node);
    if (!failure && preview) failure = ui_layout(preview, font, (Vec2){0}, (Vec2){-1, -1});
    return failure;
}

static bool call_ui_row(Vm *vm, const Frame *frame, Value owner, Value view, Value callable,
                        UiNode *binding_row, int64_t id, NativeId operation)
{
    HeapMutationGuard guard;
    Span span = active_span(frame);
    if (!check_heap(vm, frame, span, heap_guard_ui(&vm->heap, owner, &guard))) return false;
    HeapRootJournal journal;
    heap_begin_root_journal(&vm->heap, &journal, vm->last_frame, vm->last_scope);
    Fiber row = {0};
    Fiber *origin = vm->fiber;
    record_fiber_origin(&row, origin);
    vm->fiber = &row;
    vm->ui_row_building = true;
    vm->ui_binding_row = binding_row ? ui_handle(binding_row) : (ObjectHandle){0};
    vm->ui_binding_guard = binding_row ? &guard : NULL;
    ++vm->collection_callback_depth;
    Value args[] = {heap_ui_ref(binding_row), value_integer(id)};
    CallArgument positions[] = {{.span = span}, {.span = span}};
    CallSite call = {.arguments = positions, .count = binding_row ? 2 : 0};
    bool ok = invoke(vm, *frame, callable, call, NO_INDEX, args, false) && execute_guarded(vm, 0, 0, false);
    if (ok && !vm->exit_requested && binding_row && row.result.kind != VALUE_VOID) {
        ok = ui_failure(vm, frame, operation, "row binder must return void");
    } else if (ok && !vm->exit_requested && !binding_row) {
        if (row.result.kind != VALUE_UI_NODE) {
            ok = ui_failure(vm, frame, operation, "row factory must return a new owned UI node");
        } else {
            ok = check_heap(vm, frame, span, heap_ui_adopt_row(&vm->heap, view, row.result, row.result_frame));
        }
    }
    if (row.result_frame) heap_unwind(&vm->heap, row.result_frame);
    Failure failure = dispose_fiber(vm, &row);
    heap_end_root_journal(&vm->heap, &journal);
    --vm->collection_callback_depth;
    vm->ui_row_building = false;
    vm->ui_binding_row = (ObjectHandle){0};
    vm->ui_binding_guard = NULL;
    vm->fiber = origin;
    heap_unguard_collection(&vm->heap, &guard);
    restore_failure(vm, failure);
    return ok && !failure.diag.code && !vm->exit_requested;
}

static bool make_blueprint_row(Vm *vm, const Frame *frame, Value view, const UiItemTemplate *template, NativeId operation)
{
    Span span = active_span(frame);
    UiBlueprintInstanceContext context = {&vm->heap, frame->id, {&frame->fn->module->source, span},
                                          &vm->animations, &vm->game_clock};
    Value row;
    char detail[UI_BLUEPRINT_ERROR_BYTES];
    const char *failure = ui_blueprint_create_row(template, context, &row, detail);
    if (failure) return ui_failure(vm, frame, operation, failure);
    HeapStatus status = heap_ui_adopt_row(&vm->heap, view, row, frame->id);
    if (status != HEAP_OK) heap_free(&vm->heap, row);
    return check_heap(vm, frame, span, status);
}

static bool sync_ui_item_rows(Vm *vm, const Frame *frame, Value owner, UiNode *node, Rect clip, NativeId operation)
{
    if (!ui_has_item_templates(node)) return true;
    clip = ui_child_viewport(node, clip);
    Value factory = ui_item_factory(node);
    bool collection = ui_has_items(node);
    const UiItemTemplate *template = ui_item_template(node);
    if (template) {
        Value view = heap_ui_ref(node);
        if (ui_item_rows_need_reset(node)) {
            while (ui_private_child_count(node)) {
                if (!check_heap(vm, frame, active_span(frame), heap_ui_discard_row(&vm->heap, view, frame->id))) return false;
            }
        }
        size_t capacity = ui_prepare_item_rows(node, clip);
        while (ui_private_child_count(node) > capacity) {
            if (!check_heap(vm, frame, active_span(frame), heap_ui_discard_row(&vm->heap, view, frame->id))) return false;
        }
        while (ui_private_child_count(node) < capacity) {
            bool ok = factory.kind == VALUE_NIL ? make_blueprint_row(vm, frame, view, template, operation) :
                                                call_ui_row(vm, frame, owner, view, factory, NULL, 0, operation);
            if (!ok) return false;
        }
        Value binder = ui_item_binder(node);
        if (capacity && binder.kind != VALUE_NIL) {
            for (size_t position = ui_next_item_row(node, SIZE_MAX); position != SIZE_MAX;
                 position = ui_next_item_row(node, position)) {
                int64_t id;
                if (!ui_needs_item_binding(node, position, &id)) continue;
                UiNode *row = ui_item_row_node(node, position);
                if (!call_ui_row(vm, frame, owner, view, binder, row, id, operation) ||
                    !ui_failure(vm, frame, operation, ui_record_item_binding(node, position))) return false;
            }
        }
        if (!ui_failure(vm, frame, operation, ui_layout_item_rows(node))) return false;
    }
    if (!ui_has_item_template_children(node)) return true;
    for (size_t i = 0; i < ui_child_count(node); ++i) {
        UiNode *child = ui_child(node, i);
        if (!ui_has_item_templates(child) || ui_overlay_kind(ui_kind(child))) continue;
        Rect child_clip = clip;
        if (collection && ui_is_private_child(child)) {
            Rect row = ui_bounds(child);
            double x = fmax(clip.x, row.x), y = fmax(clip.y, row.y);
            child_clip = (Rect){x, y, fmax(0, fmin(clip.x + clip.width, row.x + row.width) - x),
                                     fmax(0, fmin(clip.y + clip.height, row.y + row.height) - y)};
        }
        if (!sync_ui_item_rows(vm, frame, owner, child, child_clip, operation)) return false;
    }
    return true;
}

static bool sync_ui_templates(Vm *vm, const Frame *frame, UiNode *root, Rect clip, NativeId operation,
                              const UiInteraction *interaction)
{
    Value owner = heap_ui_ref(root);
    if (ui_has_item_templates(root)) {
        if (!ui_overlay_kind(ui_kind(root)) && !sync_ui_item_rows(vm, frame, owner, root, clip, operation)) return false;
        if (object_handle_equal(interaction->root, ui_handle(root))) {
            for (size_t i = 0; i < interaction->overlay_count; ++i) {
                UiNode *layer = heap_ui_node(&vm->heap, interaction->overlays[i].node);
                if (!ui_overlay_visible(layer, root)) continue;
                if (!sync_ui_item_rows(vm, frame, owner, layer, clip, operation)) return false;
            }
        }
    }
    UiNode *tip = ui_shown_tooltip(interaction, root, resolve_ui_node, &vm->heap);
    if (tip && !sync_ui_item_rows(vm, frame, owner, tip, clip, operation)) return false;
    UiNode *preview = ui_custom_drag_preview(&vm->heap, interaction, root);
    if (!preview || !ui_has_item_templates(preview)) return true;
    Rect bounds = ui_bounds(preview);
    bounds.width = fmin(bounds.width, clip.width);
    bounds.height = fmin(bounds.height, clip.height);
    return sync_ui_item_rows(vm, frame, heap_ui_ref(preview), preview, bounds, operation);
}

static const char *const tree_placements[] = {
    [UI_TREE_BEFORE] = "before", [UI_TREE_AFTER] = "after", [UI_TREE_INSIDE] = "inside",
};

static bool parse_item_placement(Text text, UiTreePlacement *placement)
{
    for (size_t i = 0; i < sizeof tree_placements / sizeof *tree_placements; ++i) {
        if (text_equal(text, text_from_cstr(tree_placements[i]))) {
            *placement = (UiTreePlacement)i;
            return true;
        }
    }
    return false;
}

static bool native_ui_items(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    UiNode *node;
    if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
    if (vm->ui_row_building && heap_mutation_blocked(&vm->heap, args[0].value))
        return ui_failure(vm, frame, operation, "a row factory cannot change its layout tree");
    if (operation == NATIVE_UI_ITEM_ROW) {
        int64_t id, item;
        bool has_id = args[1].bound && args[1].value.kind != VALUE_NIL;
        const Vec2 *point = args[2].bound ? &args[2].value.as.vec2 : NULL;
        if (has_id && (point || args[1].value.kind < VALUE_BYTE || args[1].value.kind > VALUE_INT ||
                       !value_as_integer(args[1].value, &id) || id < 0))
            return ui_failure(vm, frame, operation, "use a nonnegative integer ID or a position to find a materialized row");
        UiNode *row = ui_visible_item_row(node, has_id ? &id : NULL, point, &item);
        if (!row) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        const char *fields[] = {"id", "node"};
        Value values[] = {value_integer(item), heap_ui_ref(row)};
        return named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, result);
    }
    if (operation == NATIVE_UI_INVALIDATE_ITEM)
        return ui_failure(vm, frame, operation, ui_invalidate_item(node, args[1].value.as.integer));
    if (operation == NATIVE_UI_SET_ITEM_TEMPLATE) {
        Value factory = args[1].value;
        Value binder = args[3].bound ? args[3].value : (Value){.kind = VALUE_NIL};
        if (!ui_has_items(node)) return ui_failure(vm, frame, operation, "a row template requires a configured collection");
        UiPreparedBlueprint *blueprint = NULL;
        if (factory.kind == VALUE_UI_BLUEPRINT) {
            if (!check_heap(vm, frame, span, heap_get_ui_blueprint(&vm->heap, factory, &blueprint))) return false;
        } else if (factory.kind != VALUE_NIL) {
            if (factory.kind != VALUE_FN && factory.kind != VALUE_CLOSURE)
                return ui_failure(vm, frame, operation, "row factory must be a synchronous function with no parameters");
            const Function *fn = vm->program->functions.data[value_script_function(factory)];
            if (fn->may_await || fn->parameter_count ||
                (!fn->implicit_result && fn->result != TYPE_UI_NODE && fn->result != TYPE_ANY))
                return ui_failure(vm, frame, operation, "row factory must be synchronous, take no parameters and return a UI node");
        }
        if (binder.kind != VALUE_NIL) {
            if (factory.kind == VALUE_NIL || (binder.kind != VALUE_FN && binder.kind != VALUE_CLOSURE))
                return ui_failure(vm, frame, operation, "a row binder requires a row factory and a synchronous function");
            const Function *fn = vm->program->functions.data[value_script_function(binder)];
            if (fn->may_await || fn->parameter_count != 2 ||
                (!fn->implicit_result && fn->result != TYPE_VOID && fn->result != TYPE_ANY))
                return ui_failure(vm, frame, operation, "row binder must be synchronous, take the row and item ID and return void");
        }
        Text caption = args[2].bound ? value_string_text(args[2].value) : text_from_cstr("caption");
        if (caption.length > 128 || !valid_utf8(caption))
            return ui_failure(vm, frame, operation, "row caption name must be UTF-8 and at most 128 bytes");
        while (ui_private_child_count(node)) {
            HeapStatus status = heap_ui_discard_row(&vm->heap, args[0].value, frame->id);
            if (status != HEAP_OK) return check_heap(vm, frame, span, status);
        }
        const char *failure = blueprint ? ui_use_blueprint_item_template(node, blueprint, binder, caption) :
                                          ui_set_item_template(node, factory, binder, caption);
        return ui_failure(vm, frame, operation, failure);
    }
    if (operation == NATIVE_UI_ITEM_SELECTION) {
        if (!ui_has_items(node)) return ui_failure(vm, frame, operation, "expected a configured collection");
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_array(&vm->heap, TYPE_INT, 0, frame->id, site, result);
        if (status != HEAP_OK) return check_heap(vm, frame, span, status);
        for (size_t i = ui_next_item(node, SIZE_MAX); status == HEAP_OK && i != SIZE_MAX; i = ui_next_item(node, i)) {
            if (ui_item_selected(node, i)) status = heap_array_add(&vm->heap, *result, value_integer(ui_item_id(node, i)), false);
        }
        if (status != HEAP_OK) heap_free(&vm->heap, *result);
        return check_heap(vm, frame, span, status);
    }
    if (operation == NATIVE_UI_ITEM_EXPANDED) {
        bool expanded;
        const char *failure = ui_item_expanded(node, args[1].value.as.integer, &expanded);
        if (failure) return ui_failure(vm, frame, operation, failure);
        *result = value_bool(expanded);
        return true;
    }
    if (operation == NATIVE_UI_TREE_DROP_TARGET || operation == NATIVE_UI_COLLECTION_DROP_TARGET) {
        UiDropLocation location = {.has_item = true};
        Vec2 point = args[1].value.as.vec2;
        Rect viewport = visible_ui_viewport(vm, ui_root(node));
        bool found = operation == NATIVE_UI_TREE_DROP_TARGET ?
                     ui_tree_drop_target(node, viewport, point, &location.id, &location.placement) :
                     ui_collection_drop_target(node, viewport, point, &location);
        if (!found) {
            *result = (Value){.kind = VALUE_NIL};
            return true;
        }
        const char *fields[] = {"id", "position"};
        Value values[] = {location.has_item ? value_integer(location.id) : (Value){.kind = VALUE_NIL},
                          value_string(text_from_cstr(tree_placements[location.placement]))};
        return named_values(vm, frame, fields, values, 2, result);
    }
    if (operation == NATIVE_UI_MOVE_TREE_ITEM) {
        UiTreePlacement placement;
        if (!parse_item_placement(value_string_text(args[3].value), &placement))
            return ui_failure(vm, frame, operation, "tree move position must be before, after or inside");
        return ui_failure(vm, frame, operation,
                          ui_move_tree_item(node, args[1].value.as.integer, args[2].value.as.integer, placement));
    }
    if (operation == NATIVE_UI_CAN_MOVE_ITEM || operation == NATIVE_UI_MOVE_ITEM) {
        UiNode *destination;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[2].value, &destination))) return false;
        UiDropLocation location = {.placement = UI_TREE_AFTER, .has_item = args[3].bound && args[3].value.kind != VALUE_NIL};
        if (location.has_item && !value_as_integer(args[3].value, &location.id))
            return ui_failure(vm, frame, operation, "target must be a collection item ID or nil");
        if (args[4].bound && !parse_item_placement(value_string_text(args[4].value), &location.placement))
            return ui_failure(vm, frame, operation, "move position must be before, after or inside");
        int64_t id = args[1].value.as.integer;
        if (operation == NATIVE_UI_CAN_MOVE_ITEM) {
            *result = value_bool(ui_collection_can_move(node, id, destination, location));
            return true;
        }
        if (heap_mutation_blocked(&vm->heap, args[0].value) || heap_mutation_blocked(&vm->heap, args[2].value))
            return ui_failure(vm, frame, operation, "cannot move an item in a collection callback");
        return ui_failure(vm, frame, operation, ui_collection_move(node, id, destination, location));
    }
    if (operation == NATIVE_UI_SELECT_ITEM || operation == NATIVE_UI_SET_ITEM || operation == NATIVE_UI_SET_ITEM_EXPANDED) {
        UiNotices notices = {0};
        int64_t id = args[1].value.as.integer;
        const char *failure;
        if (operation == NATIVE_UI_SET_ITEM_EXPANDED) {
            failure = ui_change_item_expansion(node, id, args[2].value.as.boolean, &notices);
        } else if (operation == NATIVE_UI_SELECT_ITEM) {
            failure = ui_change_item_selection(node, id, !args[2].bound || args[2].value.as.boolean, &notices);
        } else {
            Text caption = args[2].bound ? value_string_text(args[2].value) : (Text){0};
            bool disabled = args[3].bound && args[3].value.as.boolean;
            bool changed;
            if (args[2].bound && !valid_utf8(caption)) return ui_failure(vm, frame, operation, "collection caption must be UTF-8");
            failure = ui_set_item(node, id, args[2].bound ? &caption : NULL, args[3].bound ? &disabled : NULL, &changed);
            if (!failure && changed) failure = ui_emit_item_change(node, id, &notices);
        }
        if (!failure) return dispatch_ui_notices(vm, frame, &notices);
        ui_discard_notices(&notices);
        return ui_failure(vm, frame, operation, failure);
    }

    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[1].value, &count))) return false;
    if (count > UI_ITEM_LIMIT) return ui_failure(vm, frame, operation, "collection exceeds the item limit");
    UiItemSpec *items = count ? calloc(count, sizeof *items) : NULL;
    if (count && !items) return ui_failure(vm, frame, operation, "out of memory reading collection items");
    Value id_key = value_string(text_from_cstr("id")), text_key = value_string(text_from_cstr("text"));
    Value disabled_key = value_string(text_from_cstr("disabled"));
    Value parent_key = value_string(text_from_cstr("parent")), expanded_key = value_string(text_from_cstr("expanded"));
    Value enabled = value_bool(false), none = {.kind = VALUE_NIL};
    bool tree = ui_kind(node) == UI_TREEVIEW;
    const char *failure = NULL;
    HeapStatus status = HEAP_OK;
    for (size_t i = 0; i < count && !failure; ++i) {
        Value row, id, text, disabled;
        status = heap_array_get(&vm->heap, args[1].value, i, &row);
        if (status != HEAP_OK) break;
        if (value_type(row) != TYPE_DICT) {
            failure = "collection items must be dictionaries";
            break;
        }
        status = heap_dict_get(&vm->heap, row, id_key, &id);
        if (status == HEAP_OK) status = heap_dict_get(&vm->heap, row, text_key, &text);
        if (status == HEAP_OK) status = heap_dict_get_or(&vm->heap, row, disabled_key, &enabled, &disabled);
        if (status != HEAP_OK) break;
        int64_t identity;
        if (id.kind < VALUE_BYTE || id.kind > VALUE_INT || !value_as_integer(id, &identity) ||
            value_type(text) != TYPE_STRING || !valid_utf8(value_string_text(text)) || disabled.kind != VALUE_BOOL) {
            failure = "collection items need an integer id, UTF-8 text, and optional boolean disabled";
        } else {
            items[i] = (UiItemSpec){.id = identity, .text = value_string_text(text), .disabled = disabled.as.boolean};
            if (tree) {
                Value parent, expanded;
                status = heap_dict_get_or(&vm->heap, row, parent_key, &none, &parent);
                if (status == HEAP_OK) status = heap_dict_get_or(&vm->heap, row, expanded_key, &none, &expanded);
                if (status != HEAP_OK) break;
                items[i].has_parent = parent.kind != VALUE_NIL;
                items[i].has_expanded = expanded.kind != VALUE_NIL;
                if (items[i].has_parent && (parent.kind < VALUE_BYTE || parent.kind > VALUE_INT ||
                    !value_as_integer(parent, &items[i].parent))) failure = "tree parent must be an integer item ID or nil";
                if (items[i].has_expanded && expanded.kind != VALUE_BOOL) failure = "tree expanded state must be a boolean or nil";
                items[i].expanded = items[i].has_expanded && expanded.kind == VALUE_BOOL && expanded.as.boolean;
            }
        }
    }
    if (!failure && status == HEAP_OK) {
        Vec2 size = args[2].bound ? args[2].value.as.vec2 : (Vec2){96, 24};
        bool virtualized = args[4].bound ? args[4].value.as.boolean : ui_items_virtualized(node);
        failure = ui_set_items_mode(node, items, count, size, args[3].bound && args[3].value.as.boolean, virtualized);
    }
    free(items);
    return check_heap(vm, frame, span, status) && ui_failure(vm, frame, operation, failure);
}

static bool ui_scene_accepts_input(const Vm *vm)
{
    const Scene *scene = find_scene(vm, vm->ui.scene);
    return !vm->ui.scene || (scene && scene->input_enabled && !scene->retiring);
}

static bool ui_drag_callback_type(const Vm *vm, Value callback, size_t parameters, Type result)
{
    if (callback.kind != VALUE_FN && callback.kind != VALUE_CLOSURE) return false;
    const Function *fn = vm->program->functions.data[value_script_function(callback)];
    if (fn->may_await || fn->parameter_count != parameters) return false;
    if (fn->implicit_result || fn->result == TYPE_ANY) return true;
    return result == TYPE_ANY ? fn->result != TYPE_VOID : fn->result == result;
}

static bool call_ui_drag(Vm *vm, const Frame *frame, NativeId operation, Value callback, const Value *arguments,
                         uint32_t count, Type expected, Value *result)
{
    Fiber *fiber = &vm->ui_drag_fiber;
    Fiber *origin = vm->fiber;
    record_fiber_origin(fiber, origin);
    HeapRootJournal journal;
    heap_begin_root_journal(&vm->heap, &journal, vm->last_frame, vm->last_scope);
    vm->fiber = fiber;
    vm->ui_drag_callback = true;
    value_retain(callback);
    Span span = active_span(frame);
    CallArgument positions[5];
    for (uint32_t i = 0; i < count; ++i) positions[i] = (CallArgument){.span = span};
    CallSite site = {.arguments = positions, .count = count};
    bool ok = invoke(vm, *frame, callback, site, NO_INDEX, arguments, false) && execute_guarded(vm, 0, 0, false);
    ok = ok && !vm->exit_requested;
    Value value = fiber->result;
    bool capture = expected == TYPE_ANY || expected == TYPE_UI_NODE;
    if (ok && capture) {
        if (expected == TYPE_UI_NODE && value.kind != VALUE_UI_NODE && value.kind != VALUE_NIL) {
            ok = ui_failure(vm, frame, operation, "drag preview must return a new UI node or nil");
        } else if (value.kind == VALUE_VOID) {
            ok = ui_failure(vm, frame, operation, "drag source must return a payload or nil");
        } else if (value_is_managed(value)) {
            if (vm->last_frame == UINT64_MAX) ok = ui_failure(vm, frame, operation, "frame identity limit exceeded");
            else ok = check_heap(vm, frame, span, heap_return(&vm->heap, fiber->result_frame, ++vm->last_frame, value, &value));
            if (ok && !value.as.object.claim)
                ok = ui_failure(vm, frame, operation, expected == TYPE_UI_NODE ? "a drag preview must be owned by its callback" :
                                "a managed drag payload must be owned by the source callback");
        }
    } else if (ok && value_type(value) != expected) {
        ok = ui_failure(vm, frame, operation, expected == TYPE_BOOL ? "can_drop must return bool" : "on_drop must return void");
    }
    if (fiber->result_frame) heap_unwind(&vm->heap, fiber->result_frame);
    if (ok && result) {
        value_retain(value);
        *result = value;
    }
    Failure failure = {0};
    if (ok) {
        value_release(fiber->result);
        fiber->result = (Value){0};
        fiber->result_frame = 0;
    } else {
        failure = dispose_fiber(vm, fiber);
    }
    value_release(callback);
    vm->ui_drag_callback = false;
    vm->fiber = origin;
    heap_end_root_journal(&vm->heap, &journal);
    if (!ok) restore_failure(vm, failure);
    return ok;
}

static void release_ui_drag(Vm *vm)
{
    UiDrag *drag = &vm->ui.drag;
    if (value_is_managed(drag->payload)) heap_free(&vm->heap, drag->payload);
    if (value_is_managed(drag->preview)) heap_free(&vm->heap, drag->preview);
    value_release(drag->payload);
    value_release(drag->preview);
    *drag = (UiDrag){0};
}

static bool finish_ui_drag(Vm *vm, const Frame *frame, NativeId operation, bool success, UiNotices *notices)
{
    UiDrag *drag = &vm->ui.drag;
    const char *failure = NULL;
    if (drag->active) {
        failure = ui_drag_notice(heap_ui_node(&vm->heap, drag->target), UI_EVENT_DRAG_EXITED, false, notices);
        if (!failure) failure = ui_drag_notice(heap_ui_node(&vm->heap, drag->source), UI_EVENT_DRAG_ENDED, success, notices);
    }
    release_ui_drag(vm);
    return ui_failure(vm, frame, operation, failure);
}

static bool begin_ui_drag(Vm *vm, const Frame *frame, NativeId operation, UiNotices *notices)
{
    UiDrag *drag = &vm->ui.drag;
    UiNode *source = heap_ui_node(&vm->heap, drag->source);
    drag->begin = false;
    if (!ui_drag_source_available(&vm->ui, source, resolve_ui_node, &vm->heap)) {
        release_ui_drag(vm);
        return true;
    }
    Value arguments[] = {heap_ui_ref(source), drag->has_item ? value_integer(drag->item) : (Value){.kind = VALUE_NIL}};
    if (!call_ui_drag(vm, frame, operation, ui_drag_callbacks(source).get_data, arguments, 2, TYPE_ANY, &drag->payload)) {
        release_ui_drag(vm);
        return false;
    }
    source = heap_ui_node(&vm->heap, drag->source);
    if (drag->payload.kind == VALUE_NIL || !ui_drag_source_available(&vm->ui, source, resolve_ui_node, &vm->heap)) {
        release_ui_drag(vm);
        return true;
    }
    UiDragCallbacks callbacks = ui_drag_callbacks(source);
    drag->hide_preview = callbacks.hide_preview;
    if (!drag->hide_preview && callbacks.preview.kind != VALUE_NIL) {
        Value preview_arguments[] = {heap_ui_ref(source), heap_borrow(drag->payload)};
        if (!call_ui_drag(vm, frame, operation, callbacks.preview, preview_arguments, 2, TYPE_UI_NODE, &drag->preview)) return false;
        if (drag->preview.kind == VALUE_NIL) drag->hide_preview = true;
        else {
            UiNode *preview = heap_ui_node(&vm->heap, drag->preview.as.object.handle);
            if (!preview || ui_parent(preview) || ui_overlay_kind(ui_kind(preview)))
                return ui_failure(vm, frame, operation, "drag preview requires a standalone UI subtree");
        }
        source = heap_ui_node(&vm->heap, drag->source);
        if (!ui_drag_source_available(&vm->ui, source, resolve_ui_node, &vm->heap)) {
            release_ui_drag(vm);
            return true;
        }
    }
    drag->active = true;
    return ui_failure(vm, frame, operation, ui_drag_notice(source, UI_EVENT_DRAG_STARTED, false, notices));
}

static bool ui_drag_target_location(Vm *vm, UiNode *target, Rect viewport, UiDropLocation *location, bool *has_location)
{
    *has_location = ui_has_items(target);
    Vec2 position = vm->ui.drag.position;
    return ui_drag_registered(target, false) && ui_drag_allowed(&vm->ui, target, resolve_ui_node, &vm->heap) &&
           ui_drag_drop_point(target, viewport, &position, true) &&
           (!*has_location || ui_collection_drop_target(target, viewport, position, location));
}

static bool same_drop_location(bool first_present, UiDropLocation first, bool second_present, UiDropLocation second)
{
    return first_present == second_present && (!first_present ||
           (first.placement == second.placement && first.has_item == second.has_item && (!first.has_item || first.id == second.id)));
}

static bool call_ui_drop_target(Vm *vm, const Frame *frame, NativeId operation, UiNode *target, Value callback,
                                bool has_location, UiDropLocation location, Type expected, Value *result)
{
    const Function *fn = vm->program->functions.data[value_script_function(callback)];
    Value nil = {.kind = VALUE_NIL};
    Value arguments[] = {heap_ui_ref(target), heap_borrow(vm->ui.drag.payload),
        {.kind = VALUE_VEC2, .as.vec2 = vm->ui.drag.position},
        has_location && location.has_item ? value_integer(location.id) : nil,
        has_location ? value_string(text_from_cstr(tree_placements[location.placement])) : nil};
    return call_ui_drag(vm, frame, operation, callback, arguments, fn->parameter_count, expected, result);
}

static bool update_ui_drag(Vm *vm, const Frame *frame, NativeId operation, Rect viewport, UiNotices *notices, bool *dropped)
{
    UiDrag *drag = &vm->ui.drag;
    *dropped = false;
    if (drag->begin && !begin_ui_drag(vm, frame, operation, notices)) {
        release_ui_drag(vm);
        return false;
    }
    if (!drag->active) return true;
    if (drag->cancel || !ui_scene_accepts_input(vm) ||
        !ui_drag_source_available(&vm->ui, heap_ui_node(&vm->heap, drag->source), resolve_ui_node, &vm->heap)) {
        return finish_ui_drag(vm, frame, operation, false, notices);
    }
    if (!drag->from_pointer && !drag->release) {
        UiNode *focus = heap_ui_node(&vm->heap, vm->ui.focused);
        bool target = ui_drag_registered(focus, false) && ui_drag_drop_point(focus, viewport, &drag->position, false);
        drag->candidate = target ? ui_handle(focus) : (ObjectHandle){0};
    }
    UiNode *target = heap_ui_node(&vm->heap, drag->candidate);
    UiDropLocation location = {0};
    bool has_location;
    bool eligible = ui_drag_target_location(vm, target, viewport, &location, &has_location);
    Value accepted = value_bool(false);
    if (eligible) {
        Value can_drop = ui_drag_callbacks(target).can_drop;
        if (can_drop.kind == VALUE_NIL) accepted = value_bool(true);
        else if (!call_ui_drop_target(vm, frame, operation, target, can_drop, has_location, location, TYPE_BOOL, &accepted)) {
            release_ui_drag(vm);
            return false;
        }
        target = heap_ui_node(&vm->heap, drag->candidate);
        UiDropLocation refreshed = {0};
        bool refreshed_present;
        eligible = ui_drag_target_location(vm, target, viewport, &refreshed, &refreshed_present);
        if (!same_drop_location(has_location, location, refreshed_present, refreshed)) accepted = value_bool(false);
        location = refreshed;
        has_location = refreshed_present;
    }
    if (!ui_drag_source_available(&vm->ui, heap_ui_node(&vm->heap, drag->source), resolve_ui_node, &vm->heap)) {
        return finish_ui_drag(vm, frame, operation, false, notices);
    }
    ObjectHandle next = eligible ? drag->candidate : (ObjectHandle){0};
    has_location &= eligible;
    bool changed_target = !object_handle_equal(next, drag->target);
    if (changed_target || !same_drop_location(drag->has_location, drag->location, has_location, location) ||
        !drag->accepted || !accepted.as.boolean) drag->hover_since = drag->pointer_time;
    const char *failure = NULL;
    if (changed_target) {
        failure = ui_drag_notice(heap_ui_node(&vm->heap, drag->target), UI_EVENT_DRAG_EXITED, false, notices);
        if (!failure && eligible) failure = ui_drag_notice(target, UI_EVENT_DRAG_ENTERED, false, notices);
        drag->target = next;
    }
    if (failure) {
        release_ui_drag(vm);
        return ui_failure(vm, frame, operation, failure);
    }
    drag->location = location;
    drag->has_location = has_location;
    drag->accepted = eligible && accepted.as.boolean;
    if (!drag->release) {
        if (drag->from_pointer && drag->accepted && has_location && location.has_item && location.placement == UI_TREE_INSIDE) {
            UiDragCallbacks callbacks = ui_drag_callbacks(target);
            if (callbacks.expand_on_hover && drag->pointer_time - drag->hover_since >= callbacks.expand_delay &&
                ui_collection_can_expand(target, location.id)) {
                failure = ui_change_item_expansion(target, location.id, true, notices);
                if (failure) {
                    release_ui_drag(vm);
                    return ui_failure(vm, frame, operation, failure);
                }
            }
        }
        return true;
    }
    if (drag->accepted) {
        Value drop = ui_drag_callbacks(target).on_drop;
        if (!call_ui_drop_target(vm, frame, operation, target, drop, has_location, location, TYPE_VOID, NULL)) {
            release_ui_drag(vm);
            return false;
        }
        *dropped = true;
    }
    return finish_ui_drag(vm, frame, operation, *dropped, notices);
}

static bool draw_ui_tree(Vm *vm, const Frame *frame, UiNode *node, const Slot *args, UiInteraction *interaction)
{
    const char *failure = layout_ui(vm, node, args, true, interaction);
    if (!failure && (ui_has_item_templates(node) || interaction->tooltip.shown ||
                     ui_custom_drag_preview(&vm->heap, interaction, node))) {
        if (!sync_ui_templates(vm, frame, node, ui_target_bounds(vm, node), NATIVE_UI_DRAW, interaction)) return false;
    }
    if (failure) return ui_failure(vm, frame, NATIVE_UI_DRAW, failure);
    bool separate;
    failure = graphics_begin_ui(vm->graphics, &separate);
    if (failure) return ui_failure(vm, frame, NATIVE_UI_DRAW, failure);
    failure = graphics_set_camera(vm->graphics, NULL);
    if (!failure) failure = ui_draw_interaction(node, vm->graphics, interaction, resolve_ui_node, &vm->heap);
    bool drawn = ui_failure(vm, frame, NATIVE_UI_DRAW, failure);
    const char *end = separate ? graphics_end_ui(vm->graphics) : NULL;
    bool ended = drawn && ui_failure(vm, frame, NATIVE_UI_DRAW, end);
    const char *restore = graphics_set_camera(vm->graphics, heap_camera(&vm->heap, vm->active_camera));
    return ended && ui_failure(vm, frame, NATIVE_UI_DRAW, restore);
}

static const char *open_sample_layers(UiInteraction *preview, UiNode *node, Heap *heap, UiNotices *notices)
{
    UiNode *layers[UI_DEPTH_LIMIT];
    size_t count = 0;
    for (UiNode *ancestor = node; ancestor; ancestor = (UiNode *)ui_parent(ancestor)) {
        UiKind kind = ui_kind(ancestor);
        if (!ui_overlay_kind(kind)) continue;
        if (kind == UI_TOOLTIP || ui_overlay_open(ancestor))
            return "preview overlay must have closed retained ancestors";
        if (count == UI_DEPTH_LIMIT) return "preview overlay exceeds the UI depth limit";
        layers[count++] = ancestor;
    }
    const char *failure = NULL;
    while (count && !failure) failure = ui_open_overlay(preview, layers[--count], resolve_ui_node, heap, notices);
    return failure;
}

static bool native_ui_draw_preview(Vm *vm, const Frame *frame, UiNode *root, const Slot *args)
{
    UiNode *layer;
    if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[3].value, &layer))) return false;
    ObjectHandle handle = ui_handle(root);
    if (ui_root(layer) != root || object_handle_equal(vm->ui.root, handle)) {
        return ui_failure(vm, frame, NATIVE_UI_DRAW, "preview overlay requires a separate UI tree containing the overlay");
    }
    UiInteraction preview = {.root = handle};
    UiNotices notices = {0};
    UiKind kind = ui_kind(layer);
    bool retained = ui_overlay_kind(kind) && kind != UI_TOOLTIP;
    bool tooltip = kind == UI_TOOLTIP && ui_overlay_previewable(layer);
    bool popup_button = ui_has_popup(layer) && ui_focusable(layer);
    if (!retained && !tooltip && !popup_button)
        return ui_failure(vm, frame, NATIVE_UI_DRAW, "preview overlay requires a popup, an enabled popup control, or an attached tooltip");
    UiNode *first = retained ? layer : (UiNode *)ui_parent(layer);
    const char *failure = open_sample_layers(&preview, first, &vm->heap, &notices);
    if (!failure && popup_button) {
        failure = ui_change_focus(&preview, layer, resolve_ui_node, &vm->heap, &notices);
        if (!failure) failure = ui_trigger(&preview, layer, resolve_ui_node, &vm->heap, &notices);
    } else if (!failure && tooltip) {
        failure = layout_ui(vm, root, args, true, &preview);
        if (!failure) {
            Rect viewport = visible_ui_viewport(vm, root);
            Rect anchor = ui_tooltip_anchor(ui_parent(layer), &viewport);
            if (anchor.width > 0 && anchor.height > 0) {
                preview.pointer = (Vec2){anchor.x + anchor.width * 0.5, anchor.y + anchor.height * 0.5};
                preview.pointer_present = true;
                preview.tooltip = (UiTooltipHover){.node = ui_handle(layer), .shown = true};
            }
        }
    }
    bool ok = failure ? ui_failure(vm, frame, NATIVE_UI_DRAW, failure) :
                        draw_ui_tree(vm, frame, root, args, &preview);
    // The preview never dispatches input or notices to the application's tree.
    if (preview.overlay_count && !preview.overlays[0].transient) {
        UiNode *outer = resolve_ui_node(&vm->heap, preview.overlays[0].node);
        const char *closed = ui_close_overlay(&preview, outer, resolve_ui_node, &vm->heap, &notices);
        if (ok && closed) ok = ui_failure(vm, frame, NATIVE_UI_DRAW, closed);
    }
    ui_discard_notices(&notices);
    ui_dispose_interaction(&preview);
    return ok;
}

static bool native_ui_draw(Vm *vm, const Frame *frame, UiNode *node, const Slot *args)
{
    if (args[3].bound) return native_ui_draw_preview(vm, frame, node, args);
    if (vm->ui.tooltip.node.generation && !ui_scene_accepts_input(vm)) {
        vm->ui.tooltip = (UiTooltipHover){0};
    }
    return draw_ui_tree(vm, frame, node, args, &vm->ui);
}

static const char *stop_ui_ime(Vm *vm)
{
    if (!vm->ui.editor.generation) return NULL;
    const char *failure = graphics_text_active(vm->graphics) ? graphics_text_input(vm->graphics, false, NULL, 0, true) : NULL;
    if (failure) return failure;
    ui_clear_composition(heap_ui_node(&vm->heap, vm->ui.editor));
    vm->ui.editor = (ObjectHandle){0};
    input_track_edits(vm->input, false);
    input_clear_editing(vm->input);
    return NULL;
}

static const char *update_ui_ime(Vm *vm)
{
    UiNode *focused = heap_ui_node(&vm->heap, vm->ui.focused);
    bool picker = ui_picker_editing(focused);
    if (picker && ui_kind(focused) == UI_COLORPICKERBUTTON) {
        const UiOverlayEntry *popup = vm->ui.overlay_count ? &vm->ui.overlays[vm->ui.overlay_count - 1] : NULL;
        if (!popup || !popup->transient || !object_handle_equal(popup->node, vm->ui.focused)) {
            ui_picker_clear_entry(focused);
            picker = false;
        }
    }
    bool editable = !vm->ui.drag.active && (picker || ui_editable(focused)) && ui_focusable(focused) && ui_scene_accepts_input(vm);
    bool window = graphics_is_open(vm->graphics);
    if (!editable || (!window && vm->input_trace.mode != INPUT_TRACE_REPLAY)) return stop_ui_ime(vm);
    if (!object_handle_equal(vm->ui.editor, vm->ui.focused)) {
        const char *failure = stop_ui_ime(vm);
        if (failure) return failure;
    }
    if (!input_create(&vm->input)) return "out of memory initializing UI text input";
    double caret;
    Rect box;
    if (picker) {
        Rect surface = ui_target_bounds(vm, ui_root(focused));
        box = ui_picker_editing_area(focused, graphics_ui_visible_area(vm->graphics, surface), &caret);
    } else box = ui_editing_area(focused, &caret);
    if (window && !(box.width > 0 && box.height > 0)) return NULL;
    const char *failure = window ? graphics_text_input(vm->graphics, true, &box, caret, true) : NULL;
    if (!failure) {
        vm->ui.editor = vm->ui.focused;
        input_track_edits(vm->input, true);
    }
    return failure;
}

static bool ui_key(const Input *input, const char *name, InputQuery query)
{
    bool value = false;
    input_key(input, text_from_cstr(name), query, &value);
    return value;
}

static bool ui_pad(const Input *input, int64_t pad, const char *name)
{
    bool value = false;
    input_gamepad_button(input, pad, text_from_cstr(name), INPUT_PRESSED, &value);
    return value;
}

static void ui_pointer(Vm *vm, UiInputFrame *frame)
{
    bool replay = vm->input_trace.mode == INPUT_TRACE_REPLAY;
    if (graphics_is_open(vm->graphics) || vm->input_trace.has_position) {
        frame->pointer_present = replay ? vm->input_trace.has_position : graphics_is_open(vm->graphics);
        frame->pointer_outside = !replay && !graphics_has_mouse_focus(vm->graphics);
        if (replay) frame->pointer = vm->input_trace.position;
        frame->pointer_present = frame->pointer_present &&
            !graphics_ui_pointer(vm->graphics, &frame->pointer, &frame->pointer_outside, NULL, replay);
        Text left = text_from_cstr("left");
        input_mouse_button(vm->input, left, INPUT_DOWN, &frame->pointer_down);
        input_mouse_button(vm->input, left, INPUT_PRESSED, &frame->pointer_pressed);
        input_mouse_button(vm->input, left, INPUT_RELEASED, &frame->pointer_released);
        frame->wheel = input_mouse_wheel(vm->input);
    }
    int64_t touch = vm->ui.touch;
    Vec2 normalized = {0};
    bool touch_active = touch != 0;
    if (touch_active) {
        frame->pointer_pressed = frame->pointer_released = frame->pointer_down = false;
        frame->pointer_present = false;
        frame->wheel = (Vec2){0, 0};
    }
    size_t count;
    const InputTouch *events = input_touch_changes(vm->input, &count);
    for (size_t i = 0; i < count; ++i) {
        const InputTouch *event = events + i;
        if (!touch && !touch_active && event->kind == INPUT_TOUCH_DOWN) {
            touch = event->id;
            touch_active = true;
            frame->pointer_pressed = true;
            frame->pointer_released = false;
            frame->wheel = (Vec2){0, 0};
        }
        if (touch && event->id == touch) {
            frame->pointer = event->position;
            normalized = event->normalized;
            frame->pointer_present = true;
            if (event->kind == INPUT_TOUCH_UP || event->kind == INPUT_TOUCH_CANCEL) {
                frame->pointer_released = true;
                frame->pointer_canceled = event->kind == INPUT_TOUCH_CANCEL;
                touch = 0;
            }
        }
    }
    if (touch) {
        for (size_t i = 0; i < input_touch_count(vm->input); ++i) {
            InputTouch current = input_touch_at(vm->input, i);
            if (current.id == touch) {
                frame->pointer = current.position;
                normalized = current.normalized;
                frame->pointer_present = true;
                break;
            }
        }
    }
    if (touch_active) {
        frame->pointer_down = touch != 0;
        frame->pointer_outside = false;
        if (frame->pointer_present &&
            graphics_ui_pointer(vm->graphics, &frame->pointer, &frame->pointer_outside, &normalized, false))
            frame->pointer_present = false;
    }
    frame->pointer_canceled |= input_pointer_canceled(vm->input);
    if (frame->pointer_canceled) {
        frame->pointer_pressed = false;
        frame->pointer_down = false;
    }
    frame->pointer_touch = touch_active;
    vm->ui.touch = touch;
}

static void read_ui_input(Vm *vm, UiInputFrame *frame)
{
    const Input *input = vm->input;
    ui_pointer(vm, frame);
    UiNode *focused = heap_ui_node(&vm->heap, vm->ui.focused);
    bool editing = !vm->ui.drag.active && (ui_editable(focused) || ui_picker_editing(focused));
    bool collection = ui_has_items(focused);
    if (!editing || !input_composing(input)) {
        bool tab = ui_key(input, "Tab", INPUT_PRESSED);
        frame->previous = input_key_chord(input, text_from_cstr("Tab"), SDL_KMOD_SHIFT);
        frame->next = tab && !frame->previous;
        frame->left = ui_key(input, "Left", INPUT_PRESSED);
        frame->right = ui_key(input, "Right", INPUT_PRESSED);
        frame->up = ui_key(input, "Up", INPUT_PRESSED);
        frame->down = ui_key(input, "Down", INPUT_PRESSED);
        frame->cancel = ui_key(input, "Escape", INPUT_PRESSED) && !(editing && ui_edit_cancel_first(focused));
        frame->home = ui_key(input, "Home", INPUT_PRESSED);
        frame->end = ui_key(input, "End", INPUT_PRESSED);
    }
    bool space = !editing && ui_key(input, "Space", INPUT_PRESSED);
    frame->toggle_item = collection && space;
    frame->activate = !editing && (ui_key(input, "Return", INPUT_PRESSED) ||
                      ui_key(input, "Keypad Enter", INPUT_PRESSED) || (!collection && space));
    for (size_t i = 0; i < input_gamepad_count(input); ++i) {
        int64_t pad = input_gamepad_id(input, i);
        frame->previous |= ui_pad(input, pad, "leftshoulder");
        frame->next |= ui_pad(input, pad, "rightshoulder");
        frame->left |= ui_pad(input, pad, "dpleft");
        frame->right |= ui_pad(input, pad, "dpright");
        frame->up |= ui_pad(input, pad, "dpup");
        frame->down |= ui_pad(input, pad, "dpdown");
        frame->cancel |= ui_pad(input, pad, "east");
        frame->activate |= !editing && ui_pad(input, pad, "south");
        frame->toggle_item |= collection && ui_pad(input, pad, "west");
    }
}

static const char *apply_ui_edit_batch(Vm *vm, UiNode *root, const Slot *args, UiNode *editor,
                                       UiNotices *notices, bool *consumed)
{
    bool picker = ui_picker_editing(editor);
    bool file_path = ui_file_dialog_owner(editor) != NULL;
    Text committed;
    size_t count;
    const InputEditEvent *events = input_edit_events(vm->input, &count, &committed);
    for (size_t i = 0; i < count; ++i) {
        InputEditEvent event = events[i];
        SDL_Scancode key = event.key;
        bool enter = key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER;
        bool control = (event.modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
        UiEditInput input = {
            .left = key == SDL_SCANCODE_LEFT, .right = key == SDL_SCANCODE_RIGHT,
            .up = key == SDL_SCANCODE_UP, .down = key == SDL_SCANCODE_DOWN,
            .shift = (event.modifiers & SDL_KMOD_SHIFT) != 0,
            .home = key == SDL_SCANCODE_HOME, .end = key == SDL_SCANCODE_END,
            .backspace = key == SDL_SCANCODE_BACKSPACE, .delete_key = key == SDL_SCANCODE_DELETE,
            .activate = enter, .submit = enter && control, .cancel = key == SDL_SCANCODE_ESCAPE,
            .select_all = key == SDL_SCANCODE_A,
            .cut = key == SDL_SCANCODE_X,
        };
        FileBytes paste = {0};
        if (event.length) {
            input.text = (Text){committed.data + event.offset, event.length};
        } else if (key == SDL_SCANCODE_X || key == SDL_SCANCODE_C) {
            Text selection = picker ? ui_picker_selection(editor) : ui_selection(editor);
            if (selection.length && platform_clipboard_write(selection)) {
                *consumed = true;
                continue;
            }
        } else if (key == SDL_SCANCODE_V) {
            bool has_text = false;
            int error = platform_clipboard_read(&paste, &has_text);
            Text text = {(const char *)paste.data, paste.count};
            if (error || (has_text && !valid_utf8(text))) {
                free(paste.data);
                *consumed = true;
                continue;
            }
            if (has_text) {
                input.text = text;
            }
        }
        const char *failure = NULL;
        if (!picker && (input.left || input.right || input.home || input.end || input.up || input.down) &&
            ui_editing_layout_stale(editor)) {
            failure = layout_ui(vm, root, args, true, &vm->ui);
        }
        if (!failure) {
            if (!valid_utf8(input.text)) failure = "UI input needs valid UTF-8";
            else if (picker) failure = ui_apply_picker_edit(editor, &input, notices, consumed);
            else failure = ui_apply_edit(editor, &input, notices, consumed);
        }
        free(paste.data);
        if (failure) {
            return failure;
        }
        if (picker && !ui_picker_editing(editor)) return NULL;
        if (file_path && enter) {
            failure = ui_trigger(&vm->ui, editor, resolve_ui_node, &vm->heap, notices);
            if (failure || !ui_focusable(editor)) return failure;
        }
    }
    int64_t start, length;
    Text composition = input_text_editing(vm->input, &start, &length);
    *consumed |= input_composition_input(vm->input);
    if (picker) return NULL;
    return valid_utf8(composition) ? ui_set_composition(editor, composition, start, length) : "UI input needs valid UTF-8";
}

static bool native_ui_update(Vm *vm, const Frame *frame, UiNode *node, const Slot *args, Value *result)
{
    const char *failure = layout_ui(vm, node, args, true, &vm->ui);
    if (failure) {
        return ui_failure(vm, frame, NATIVE_UI_UPDATE, failure);
    }
    if (!scene_input_enabled(frame)) {
        if (object_handle_equal(vm->ui.root, ui_handle(node))) {
            vm->ui.tooltip = (UiTooltipHover){0};
        }
        *result = value_bool(false);
        if (object_handle_equal(vm->ui.drag.root, ui_handle(node))) {
            UiNotices notices = {0};
            if (!finish_ui_drag(vm, frame, NATIVE_UI_UPDATE, false, &notices)) {
                ui_discard_notices(&notices);
                return false;
            }
            return dispatch_ui_notices(vm, frame, &notices);
        }
        return true;
    }
    if (!input_create(&vm->input)) {
        return ui_failure(vm, frame, NATIVE_UI_UPDATE, "out of memory initializing UI input");
    }
    uint64_t epoch = input_epoch(vm->input);
    if (vm->ui.processed && vm->ui.epoch == epoch) {
        *result = value_bool(false);
        return true;
    }
    if (graphics_is_open(vm->graphics) && !input_gamepads_started(vm->input)) {
        failure = input_start_gamepads(vm->input);
    }
    Rect surface = ui_target_bounds(vm, node);
    UiInputFrame input = {.viewport = graphics_ui_visible_area(vm->graphics, surface)};
    ObjectHandle focused = vm->ui.focused;
    bool composing = ui_composing(heap_ui_node(&vm->heap, focused));
    if (!failure) {
        read_ui_input(vm, &input);
        if (input.pointer_present && !input.pointer_outside) {
            if (vm->automatic_frames) input.now = vm->game_clock.frame_now;
            else if (!scheduler_now(vm, &input.now)) failure = "could not read the UI pointer clock";
        }
    }
    UiNotices notices = {0};
    bool consumed = false;
    ObjectHandle root = ui_handle(node);
    if (!failure) {
        vm->ui.epoch = epoch;
        vm->ui.processed = true;
        vm->ui.scene = frame->scene ? frame->scene->id : 0;
        failure = ui_update(&vm->ui, node, input, resolve_ui_node, &vm->heap, &notices, &consumed);
    }
    if (!failure && vm->ui.drag.scrolled) {
        vm->ui.drag.scrolled = false;
        failure = layout_ui(vm, node, args, true, &vm->ui);
    }
    bool drag_input = vm->ui.drag.active || vm->ui.drag.begin;
    if (!failure && drag_input) {
        bool dropped;
        if (!update_ui_drag(vm, frame, NATIVE_UI_UPDATE, input.viewport, &notices, &dropped)) {
            ui_discard_notices(&notices);
            return false;
        }
        node = heap_ui_node(&vm->heap, root);
    }
    if (!failure && !drag_input && node && object_handle_equal(focused, vm->ui.focused)) {
        UiNode *editor = heap_ui_node(&vm->heap, focused);
        if (ui_editable(editor) || ui_picker_editing(editor)) {
            failure = composing && !ui_composing(editor) ? stop_ui_ime(vm) :
                      apply_ui_edit_batch(vm, node, args, editor, &notices, &consumed);
        }
    }
    if (!failure && node) {
        failure = layout_ui(vm, node, args, true, &vm->ui);
    }
    if (!failure && node && !sync_ui_templates(vm, frame, node, surface, NATIVE_UI_UPDATE, &vm->ui)) {
        ui_discard_notices(&notices);
        return false;
    }
    if (!failure) {
        if (drag_input) input_clear_editing(vm->input);
        failure = update_ui_ime(vm);
    }
    if (failure) {
        ui_discard_notices(&notices);
        return ui_failure(vm, frame, NATIVE_UI_UPDATE, failure);
    }
    *result = value_bool(consumed);
    return dispatch_ui_notices(vm, frame, &notices);
}

static bool native_ui_drag(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    UiDrag *drag = &vm->ui.drag;
    if (operation == NATIVE_UI_DRAGGING) {
        *result = value_bool(drag->active);
        return true;
    }
    if (vm->ui_drag_callback || vm->ui_row_building)
        return ui_failure(vm, frame, operation, "cannot change drag state during a UI callback");
    UiNode *node = NULL;
    if (operation != NATIVE_UI_CANCEL_DRAG &&
        !check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) return false;
    if (operation == NATIVE_UI_DRAG_SOURCE || operation == NATIVE_UI_DROP_TARGET) {
        UiDragCallbacks callbacks = ui_drag_callbacks(node);
        Value first = args[1].bound ? args[1].value : (Value){.kind = VALUE_NIL};
        if (operation == NATIVE_UI_DRAG_SOURCE) {
            if (first.kind != VALUE_NIL && !ui_drag_callback_type(vm, first, 2, TYPE_ANY)) {
                return ui_failure(vm, frame, operation, "get_data must be synchronous, take the source and item ID, and return a payload");
            }
            callbacks.get_data = first;
            Value preview = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
            if (preview.kind != VALUE_NIL && (first.kind == VALUE_NIL || !ui_drag_callback_type(vm, preview, 2, TYPE_UI_NODE)))
                return ui_failure(vm, frame, operation, "preview requires get_data and must synchronously take the source and payload and return a UI node");
            callbacks.preview = preview;
            callbacks.hide_preview = args[3].bound && !args[3].value.as.boolean;
        } else {
            Value drop = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
            if (first.kind != VALUE_NIL && (drop.kind == VALUE_NIL ||
                (!ui_drag_callback_type(vm, first, 3, TYPE_BOOL) && !ui_drag_callback_type(vm, first, 5, TYPE_BOOL)))) {
                return ui_failure(vm, frame, operation, "can_drop requires on_drop and must synchronously take three or five arguments and return bool");
            }
            if (drop.kind != VALUE_NIL && !ui_drag_callback_type(vm, drop, 3, TYPE_VOID) &&
                !ui_drag_callback_type(vm, drop, 5, TYPE_VOID)) {
                return ui_failure(vm, frame, operation, "on_drop must be synchronous, take three or five arguments, and return void");
            }
            callbacks.can_drop = first;
            callbacks.on_drop = drop;
            callbacks.expand_on_hover = args[3].bound;
            if (callbacks.expand_on_hover && (ui_kind(node) != UI_TREEVIEW || drop.kind == VALUE_NIL ||
                !game_clock_duration(args[3].value.as.decimal, &callbacks.expand_delay))) {
                return ui_failure(vm, frame, operation, "expand_delay requires a TreeView drop target and a finite nonnegative duration");
            }
        }
        return ui_failure(vm, frame, operation, ui_set_drag_callbacks(node, callbacks));
    }
    UiNotices notices = {0};
    bool ok = true;
    if (operation == NATIVE_UI_START_DRAG) {
        if (drag->active || !scene_input_enabled(frame) || !ui_drag_registered(node, true)) {
            *result = value_bool(false);
            return true;
        }
        int64_t item = 0;
        bool has_item = args[1].bound && args[1].value.kind != VALUE_NIL;
        if (has_item && !value_as_integer(args[1].value, &item))
            return ui_failure(vm, frame, operation, "item must be an integer ID or nil");
        if (!ui_focus_allowed(&vm->ui, node, resolve_ui_node, &vm->heap)) {
            *result = value_bool(false);
            return true;
        }
        const UiNode *root_node = ui_root(node);
        ObjectHandle root = ui_handle(root_node);
        Vec2 position = {0};
        ui_drag_drop_point(node, visible_ui_viewport(vm, root_node), &position, false);
        *drag = (UiDrag){.root = root, .source = ui_handle(node), .has_item = has_item, .item = item,
                        .origin = position, .position = position};
        vm->ui.scene = frame->scene ? frame->scene->id : 0;
        vm->ui.tooltip = (UiTooltipHover){0};
        vm->ui.pressed = (ObjectHandle){0};
        ok = begin_ui_drag(vm, frame, operation, &notices);
        if (!ok) release_ui_drag(vm);
        if (ok && drag->active) vm->ui.root = root;
        *result = value_bool(drag->active);
    } else if (operation == NATIVE_UI_DROP_AT) {
        *result = value_bool(false);
        if (!drag->active) return true;
        Vec2 position = args[1].bound ? args[1].value.as.vec2 : (Vec2){0};
        Rect viewport = visible_ui_viewport(vm, ui_root(node));
        bool inside = ui_drag_drop_point(node, viewport, &position, args[1].bound);
        drag->candidate = inside ? ui_handle(node) : (ObjectHandle){0};
        drag->position = position;
        drag->release = true;
        bool dropped;
        ok = update_ui_drag(vm, frame, operation, viewport, &notices, &dropped);
        *result = value_bool(dropped);
    } else {
        if (drag->armed) vm->ui.pressed = (ObjectHandle){0};
        ok = finish_ui_drag(vm, frame, operation, false, &notices);
    }
    if (ok) {
        const char *failure = update_ui_ime(vm);
        if (!failure) return dispatch_ui_notices(vm, frame, &notices);
        release_ui_drag(vm);
        ui_failure(vm, frame, operation, failure);
    }
    ui_discard_notices(&notices);
    return false;
}

static bool native_ui_focus(Vm *vm, const Frame *frame, const Slot *args)
{
    UiNode *node = NULL;
    if (args[0].bound && args[0].value.kind != VALUE_NIL) {
        if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) {
            return false;
        }
        if (!ui_focusable(node)) {
            return ui_failure(vm, frame, NATIVE_UI_FOCUS, "only enabled and visible controls can receive focus");
        }
        if (!ui_focus_allowed(&vm->ui, node, resolve_ui_node, &vm->heap))
            return ui_failure(vm, frame, NATIVE_UI_FOCUS, "focus is restricted to the active modal overlay");
        vm->ui.root = ui_handle(ui_root(node));
    }
    UiNotices notices = {0};
    vm->ui.scene = frame->scene ? frame->scene->id : 0;
    const char *failure = ui_change_focus(&vm->ui, node, resolve_ui_node, &vm->heap, &notices);
    if (!failure) {
        ui_reveal_focus(node);
        failure = update_ui_ime(vm);
    }
    if (failure) {
        ui_discard_notices(&notices);
        return ui_failure(vm, frame, NATIVE_UI_FOCUS, failure);
    }
    return dispatch_ui_notices(vm, frame, &notices);
}

static bool native_ui_overlay(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    UiNode *node;
    if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) return false;
    if (!ui_overlay_kind(ui_kind(node))) return ui_failure(vm, frame, operation, "expected a retained UI overlay");
    if (operation == NATIVE_UI_POPUP_OPEN) {
        const UiNode *root = ui_root(node);
        bool open = ui_kind(node) == UI_TOOLTIP ?
            ui_scene_accepts_input(vm) && ui_shown_tooltip(&vm->ui, root, resolve_ui_node, &vm->heap) == node :
            ui_overlay_visible(node, root);
        *result = value_bool(open);
        return true;
    }
    if (vm->ui_row_building)
        return ui_failure(vm, frame, operation, "a row factory cannot open or close UI overlays");
    UiNotices notices = {0};
    vm->ui.scene = frame->scene ? frame->scene->id : 0;
    const char *failure = operation == NATIVE_UI_OPEN_POPUP ?
        ui_open_overlay(&vm->ui, node, resolve_ui_node, &vm->heap, &notices) :
        ui_close_overlay(&vm->ui, node, resolve_ui_node, &vm->heap, &notices);
    if (!failure) failure = update_ui_ime(vm);
    if (!failure) return dispatch_ui_notices(vm, frame, &notices);
    ui_discard_notices(&notices);
    return ui_failure(vm, frame, operation, failure);
}

static bool native_ui(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (vm->ui_drag_callback && (operation == NATIVE_UI_UPDATE || operation == NATIVE_UI_DRAW))
        return ui_failure(vm, frame, operation, "cannot update or draw UI during a drag callback");
    if (vm->ui_row_building && (operation == NATIVE_UI_LAYOUT || operation == NATIVE_UI_DRAW ||
        operation == NATIVE_UI_UPDATE || operation == NATIVE_UI_FOCUS))
        return ui_failure(vm, frame, operation, "a row factory cannot run UI layout, rendering or input");
    if (operation == NATIVE_UI_FOCUS) {
        return native_ui_focus(vm, frame, args);
    }
    if (operation == NATIVE_UI_FOCUSED) {
        UiNode *focused = heap_ui_node(&vm->heap, vm->ui.focused);
        UiNode *dialog = ui_file_dialog_owner(focused);
        *result = heap_ui_ref(ui_focusable(focused) ? (dialog ? dialog : focused) : NULL);
        return true;
    }
    if (operation >= NATIVE_UI_THEME_CREATE && operation <= NATIVE_UI_THEME_SKIN) {
        return native_ui_theme_resource(vm, frame, operation, args, result);
    }
    Span span = active_span(frame);
    UiNode *node;
    if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) {
        return false;
    }
    const char *failure = NULL;
    Value parent = args[0].value;
    if (vm->ui_row_building && heap_mutation_blocked(&vm->heap, parent) &&
        !ui_inside_tree(node, heap_ui_node(&vm->heap, vm->ui_binding_row)))
        return ui_failure(vm, frame, operation, "a row callback cannot access the rest of its layout tree");
    switch (operation) {
    case NATIVE_UI_GET_PROPERTY: case NATIVE_UI_SET_PROPERTY: case NATIVE_UI_ENUM_VALUE: case NATIVE_UI_COMPONENT_SIGNAL: {
        UiBlueprintInstanceContext context = {&vm->heap, frame->id, {&frame->fn->module->source, span},
                                          &vm->animations, &vm->game_clock};
        Text name = value_string_text(args[1].value);
        if (operation == NATIVE_UI_GET_PROPERTY) failure = ui_component_get(context, node, name, result);
        else if (operation == NATIVE_UI_SET_PROPERTY) {
            UiAssets assets = {&vm->vfs, &vm->images, &vm->fonts};
            // A row binder may update its retained row's component values and bound controls.
            // Limit the exemption to this synchronous native call and its own row guard.
            HeapMutationGuard *guard = vm->ui_binding_guard;
            if (guard && ui_inside_tree(node, heap_ui_node(&vm->heap, vm->ui_binding_row)))
                guard->exempt_subtree = vm->ui_binding_row;
            failure = ui_component_set(context, assets, node, name, args[2].value);
            if (guard) guard->exempt_subtree = (ObjectHandle){0};
        } else if (operation == NATIVE_UI_ENUM_VALUE) failure = ui_component_enum(node, name, value_string_text(args[2].value), result);
        else failure = ui_component_signal(node, name, result);
        break;
    }
    case NATIVE_UI_SET_CHOICES: {
        UiKind kind = ui_kind(node);
        if (kind != UI_OPTIONBUTTON && kind != UI_MENUBUTTON)
            return ui_failure(vm, frame, operation, "choices require an optionbutton or menubutton");
        if (kind == UI_MENUBUTTON && args[2].bound)
            return ui_failure(vm, frame, operation, "initial selection requires an optionbutton");
        Text choices[UI_CHOICE_LIMIT];
        size_t count;
        if (!read_ui_choices(vm, frame, operation, args[1].value, choices, &count)) return false;
        int64_t selected = kind == UI_MENUBUTTON ? -1 : args[2].bound ? args[2].value.as.integer : 0;
        failure = ui_set_options(node, choices, count, selected);
        if (!failure) ui_close_choice_popup(&vm->ui, node);
        break;
    }
    case NATIVE_UI_SELECT_ON_FOCUS:
        failure = ui_set_select_on_focus(node, !args[1].bound || args[1].value.as.boolean);
        break;
    case NATIVE_UI_ADD: case NATIVE_UI_REPARENT:
        return check_heap(vm, frame, span, heap_ui_add(&vm->heap, parent, args[1].value, operation == NATIVE_UI_REPARENT));
    case NATIVE_UI_SET_TOOLTIP: {
        uint64_t delay;
        if (!game_clock_duration(args[2].bound ? args[2].value.as.decimal : 0.5, &delay))
            return ui_failure(vm, frame, operation, "tooltip delay must be finite, nonnegative and representable");
        Value tooltip = args[1].bound ? args[1].value : (Value){.kind = VALUE_NIL};
        return check_heap(vm, frame, span, heap_ui_set_tooltip(&vm->heap, parent, tooltip, delay));
    }
    case NATIVE_UI_DETACH:
        return check_heap(vm, frame, span, heap_ui_detach(&vm->heap, parent, args[1].value, frame->id, result));
    case NATIVE_UI_GET_TOOLTIP: *result = heap_ui_ref(ui_tooltip(node)); return true;
    case NATIVE_UI_FIND: *result = heap_ui_ref(ui_find(node, value_string_text(args[1].value))); return true;
    case NATIVE_UI_PARENT: *result = heap_ui_ref(ui_parent(node)); return true;
    case NATIVE_UI_CHILD: {
        int64_t index = args[1].value.as.integer;
        *result = heap_ui_ref(index >= 0 && (uint64_t)index < ui_public_child_count(node) ?
                              ui_public_child(node, (size_t)index) : NULL);
        return true;
    }
    case NATIVE_UI_CHILD_COUNT:
        *result = value_integer((int64_t)ui_public_child_count(node));
        return true;
    case NATIVE_UI_FILE_DIALOG_LOCATION:
    case NATIVE_UI_SET_FILE_DIALOG_LOCATION:
        if (ui_kind(node) != UI_FILEDIALOG) return ui_failure(vm, frame, operation, "expected a FileDialog");
        if (operation == NATIVE_UI_FILE_DIALOG_LOCATION) return owned_string(vm, frame, ui_file_dialog_location(node), result);
        return ui_failure(vm, frame, operation, ui_set_file_dialog_location(node, value_string_text(args[1].value)));
    case NATIVE_UI_NAME: case NATIVE_UI_TEXT:
        return owned_string(vm, frame, operation == NATIVE_UI_NAME ? ui_name(node) : ui_text(node), result);
    case NATIVE_UI_SET_TEXT: {
        if (ui_kind(node) == UI_LABEL) {
            return set_label_text(vm, frame, operation, node, args[1].value);
        }
        if (value_type(args[1].value) != TYPE_STRING) {
            return ui_failure(vm, frame, operation, "this control requires plain text");
        }
        if (ui_kind(node) == UI_TEXTBOX || ui_kind(node) == UI_TEXTAREA) {
            return native_ui_value(vm, frame, NATIVE_UI_SET_VALUE, node, args, result);
        }
        Text text = value_string_text(args[1].value);
        failure = !ui_is_text_control(node) && ui_kind(node) != UI_FOLDPANEL ? "expected a text control" :
            valid_utf8(text) ? ui_set_text(node, text) : "UI text must be valid UTF-8";
        break;
    }
    case NATIVE_UI_SET_FONT: {
        Font *font = NULL;
        if (args[1].value.kind != VALUE_NIL && !check_heap(vm, frame, span, heap_get_font(&vm->heap, args[1].value, &font))) {
            return false;
        }
        failure = ui_set_font(node, font);
        break;
    }
    case NATIVE_UI_STYLE: failure = native_ui_style(node, args); break;
    case NATIVE_UI_LAYOUT: {
        failure = layout_ui(vm, node, args, false, &vm->ui);
        if (failure) {
            break;
        }
        Rect bounds = ui_bounds(node);
        if (!sync_ui_templates(vm, frame, node, bounds, operation, &vm->ui)) return false;
        *result = (Value){VALUE_RECT, {.rect = bounds}};
        return true;
    }
    case NATIVE_UI_BOUNDS: *result = (Value){VALUE_RECT, {.rect = ui_bounds(node)}}; return true;
    case NATIVE_UI_POSITION: case NATIVE_UI_SCROLL_OFFSET: {
        Vec2 position = operation == NATIVE_UI_POSITION ? ui_local_position(node) : ui_scroll(node);
        *result = value_vec2(position.x, position.y);
        return true;
    }
    case NATIVE_UI_SCROLL_LIMIT: {
        Vec2 limit = ui_scroll_limit(node);
        *result = value_vec2(limit.x, limit.y);
        return true;
    }
    case NATIVE_UI_SET_SCROLL: failure = ui_set_scroll(node, args[1].value.as.vec2); break;
    case NATIVE_UI_THEME: {
        UiTheme theme = read_ui_colors(args + 1, UI_BACKGROUND_COLOR);
        ui_set_theme(node, &theme);
        break;
    }
    case NATIVE_UI_SET_THEME: {
        UiThemeResource *theme = NULL;
        if (args[1].value.kind != VALUE_NIL &&
            !check_heap(vm, frame, span, heap_get_ui_theme(&vm->heap, args[1].value, &theme))) {
            return false;
        }
        ui_set_theme_resource(node, theme);
        break;
    }
    case NATIVE_UI_PAINT:
        ui_set_paint(node, args[1].bound ? &args[1].value.as.color : NULL, args[2].bound ? &args[2].value.as.color : NULL);
        break;
    case NATIVE_UI_SKIN: {
        UiSkinSpec skin = {0};
        return read_ui_skin(vm, frame, operation, args + 1, &skin) &&
               ui_failure(vm, frame, operation, ui_set_skin(node, &skin));
    }
    case NATIVE_UI_TYPOGRAPHY: failure = native_ui_typography(node, args); break;
    case NATIVE_UI_VALUE: case NATIVE_UI_SET_VALUE: return native_ui_value(vm, frame, operation, node, args, result);
    case NATIVE_UI_DRAW: return native_ui_draw(vm, frame, node, args);
    case NATIVE_UI_UPDATE: return native_ui_update(vm, frame, node, args, result);
    case NATIVE_UI_ACTIVATE: {
        if (!ui_focus_allowed(&vm->ui, node, resolve_ui_node, &vm->heap))
            return ui_failure(vm, frame, operation, "activation is restricted to the active modal overlay");
        bool affects_focus = ui_has_popup(node) || ui_kind(node) == UI_MENUITEM || ui_kind(node) == UI_FILEDIALOG;
        if (vm->ui_row_building && affects_focus)
            return ui_failure(vm, frame, operation, "a row factory cannot activate a menu or popup control");
        UiNotices notices = {0};
        if (affects_focus) vm->ui.scene = frame->scene ? frame->scene->id : 0;
        if (ui_has_popup(node) && ui_focusable(node)) {
            failure = ui_change_focus(&vm->ui, node, resolve_ui_node, &vm->heap, &notices);
        }
        if (!failure) failure = ui_trigger(&vm->ui, node, resolve_ui_node, &vm->heap, &notices);
        if (!failure && affects_focus) {
            if (ui_has_popup(node)) ui_reveal_focus(node);
            failure = update_ui_ime(vm);
        }
        if (!failure) {
            return dispatch_ui_notices(vm, frame, &notices);
        }
        ui_discard_notices(&notices);
        break;
    }
    default: return runtime_error(vm, frame, "invalid UI operation");
    }
    return ui_failure(vm, frame, operation, failure);
}

static bool register_test(Vm *vm, const Frame *frame, const Slot *args)
{
    VmTest *test = vm->options->test;
    if (!test || vm->test_running) {
        return runtime_error(vm, frame, "test.run requires the registration phase of blit test");
    }
    Text name = value_string_text(args[0].value);
    if (!name.length || name.length > 1024 || !valid_utf8(name)) {
        return runtime_error(vm, frame, "test name must be 1..1024 bytes of UTF-8");
    }
    for (size_t i = 0; i < name.length; ++i) {
        unsigned char c = (unsigned char)name.data[i];
        if (c < 0x20 || c == 0x7f) {
            return runtime_error(vm, frame, "test name contains a control character");
        }
    }
    Value callback = args[1].value;
    if (callback.kind != VALUE_FN && callback.kind != VALUE_CLOSURE) {
        return runtime_error(vm, frame, "test callback must be a Blit function");
    }
    uint32_t index = value_script_function(callback);
    const Function *fn = vm->program->functions.data[index];
    if (fn->parameter_count || (fn->result != TYPE_VOID && fn->result != TYPE_ANY)) {
        return runtime_error(vm, frame, "test callback must have no parameters and return void");
    }
    const Source *source = &frame->fn->module->source;
    if (test->registered >= 16384) {
        return runtime_error(vm, frame, "test registration limit exceeded");
    }
    size_t ordinal = test->registered++;
    if (test->discovered) {
        for (size_t i = 0; i < test->discovered->count; ++i) {
            BlitTest prior = test->discovered->data[i];
            if (prior.source == source && text_equal(prior.name, name)) {
                return runtime_error(vm, frame, "duplicate test name in module");
            }
        }
        char *saved = path_combine("", name);
        BlitTest entry = {{saved, name.length}, source, active_span(frame)};
        if (!saved || !VECTOR_PUSH(test->discovered, entry)) {
            free(saved);
            return runtime_error(vm, frame, "out of memory storing test registration");
        }
    } else if (ordinal == test->selected) {
        if (source != test->expected->source || !text_equal(test->expected->name, name)) {
            return runtime_error(vm, frame, "test registration changed between discovery and execution");
        }
        value_retain(callback);
        vm->test_callback = callback;
        vm->test_origin = *frame;
    }
    return true;
}

#ifdef BLIT_ENABLE_LOCALE
static Localization *vm_localization(Vm *vm)
{
    if (!vm->localization.current.tag[0]) {
        char *system = platform_language();
        localization_init(&vm->localization, system ? text_from_cstr(system) : (Text){0});
        free(system);
    }
    return &vm->localization;
}

static bool locale_error(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "locale.%s: %s",
                                natives[operation].name.data, failure);
}

static bool load_localization(Vm *vm, const Frame *frame, Localization *store, Text resource, Value *result)
{
    char *path;
    const char *failure = path_project(vm->program->root, resource, &path);
    if (failure) {
        return locale_error(vm, frame, NATIVE_LOCALE_LOAD, failure);
    }
    FileBytes bytes = {0};
    bool ok = read_resource(vm, frame, NATIVE_LOCALE_LOAD, path, 4 * 1024 * 1024, &bytes);
    free(path);
    if (!ok) {
        return false;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t offset = 0;
    Value root;
    failure = json_parse(&vm->heap, (Text){(const char *)bytes.data, bytes.count}, frame->id, site, &root, &offset);
    free(bytes.data);
    if (failure) {
        return vm_error(vm, frame, span, "BL5001", "locale.load: JSON byte %zu: %s", offset, failure);
    }
    LocaleTag loaded;
    failure = localization_load(store, &vm->heap, root, &loaded);
    if (value_is_managed(root)) {
        heap_free(&vm->heap, root);
    } else {
        value_release(root);
    }
    return failure ? locale_error(vm, frame, NATIVE_LOCALE_LOAD, failure) :
                     owned_string(vm, frame, text_from_cstr(loaded.tag), result);
}

static void warn_missing_translation(Vm *vm, const Frame *frame, const LocaleTag *language, Text key)
{
    if (localization_first_missing(&vm->localization, language, key)) {
        Span span = active_span(frame);
        Diagnostic warning = {0};
        diagnostic_set(&warning, &frame->fn->module->source, span, "BL5201",
                       "locale '%s' has no translation for '%.*s'", language->tag, (int)key.length, key.data);
        warning.warning = true;
        diagnostic_write(vm->errors, vm->options->diagnostics, &warning, NULL, 0);
    }
}

typedef struct {
    UiNode *node;
    UiLocaleUpdate update;
    bool missing;
} LocalizedNodeUpdate;

static void prune_localized_nodes(Vm *vm)
{
    size_t count = 0;
    for (size_t i = 0; i < vm->localized_count; ++i) {
        ObjectHandle handle = vm->localized_nodes[i];
        UiNode *node = heap_ui_node(&vm->heap, handle);
        if (node && ui_localization(node)) {
            vm->localized_nodes[count++] = handle;
        }
    }
    vm->localized_count = count;
}

static const char *prepare_localized_node(const Localization *store, const LocaleTag *language, const LocaleTag *fallback,
                                          UiNode *node, const LocaleBinding *binding, LocalizedNodeUpdate *change)
{
    Value text;
    const LocaleTag *resolved;
    const char *failure = localization_text(store, language, fallback, value_string_text(binding->key),
                                            &binding->parameters, binding->count, &text, &resolved, &change->missing);
    change->node = node;
    if (!failure) {
        const Font *font = localization_font(store, resolved, fallback);
        TextDirection direction = localization_direction(store, resolved);
        failure = ui_prepare_locale(node, value_string_text(text), font, direction, &change->update);
        value_release(text);
    }
    return failure;
}

static const char *update_localized_nodes(Vm *vm, const Frame *frame, const LocaleTag *language, const LocaleTag *fallback)
{
    prune_localized_nodes(vm);
    if (!vm->localized_count) {
        return NULL;
    }
    LocalizedNodeUpdate *changes = calloc(vm->localized_count, sizeof *changes);
    if (!changes) {
        return "out of memory updating localized UI";
    }
    const char *failure = NULL;
    for (size_t i = 0; !failure && i < vm->localized_count; ++i) {
        UiNode *node = heap_ui_node(&vm->heap, vm->localized_nodes[i]);
        failure = prepare_localized_node(&vm->localization, language, fallback, node, ui_localization(node), &changes[i]);
    }
    for (size_t i = 0; i < vm->localized_count; ++i) {
        LocalizedNodeUpdate *change = &changes[i];
        if (!failure) {
            ui_commit_locale(change->node, &change->update);
            if (change->missing) {
                Text key = value_string_text(ui_localization(change->node)->key);
                warn_missing_translation(vm, frame, language, key);
            }
        } else {
            ui_discard_locale(&change->update);
        }
    }
    free(changes);
    return failure;
}

static bool bind_localized_node(Vm *vm, const Frame *frame, const Slot *args)
{
    UiNode *node;
    if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) {
        return false;
    }
    if (!ui_is_text_control(node)) {
        return locale_error(vm, frame, NATIVE_LOCALE_BIND, "node needs a text caption");
    }
    bool replacing = ui_localization(node) != NULL;
    prune_localized_nodes(vm);
    if (!replacing && (vm->localized_count >= 16384 ||
        !reserve(&vm->localized_nodes, &vm->localized_capacity, vm->localized_count + 1, sizeof *vm->localized_nodes))) {
        return locale_error(vm, frame, NATIVE_LOCALE_BIND, "cannot track another localized UI node");
    }
    LocaleBinding *binding = calloc(1, sizeof *binding);
    if (!binding) {
        return locale_error(vm, frame, NATIVE_LOCALE_BIND, "out of memory binding localized UI text");
    }
    binding->key = args[1].value;
    value_retain(binding->key);
    binding->count = args[3].bound ? args[3].value : (Value){.kind = VALUE_NIL};
    const char *failure = args[2].bound ? localization_parameters(&vm->heap, args[2].value, &binding->parameters) : NULL;
    const Localization *store = &vm->localization;
    LocalizedNodeUpdate change = {0};
    if (!failure) {
        failure = prepare_localized_node(store, &store->current, &store->fallback, node, binding, &change);
    }
    if (failure) {
        ui_discard_locale(&change.update);
        localization_destroy_binding(binding);
        return locale_error(vm, frame, NATIVE_LOCALE_BIND, failure);
    }
    ui_set_localization(node, binding);
    ui_commit_locale(node, &change.update);
    if (!replacing) {
        vm->localized_nodes[vm->localized_count++] = ui_handle(node);
    }
    if (change.missing) {
        warn_missing_translation(vm, frame, &store->current, value_string_text(binding->key));
    }
    return true;
}

static bool native_locale_languages(Vm *vm, const Frame *frame, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    size_t count = vm->localization.catalog_count;
    HeapStatus status = heap_make_array(&vm->heap, TYPE_STRING, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value language;
        if (!owned_string(vm, frame, localization_language_at(&vm->localization, i), &language)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        status = heap_array_add(&vm->heap, *result, language, false);
        value_release(language);
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_locale(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Localization *store = vm_localization(vm);
    const char *failure = NULL;
    switch (operation) {
    case NATIVE_LOCALE_LOAD:
        return load_localization(vm, frame, store, value_string_text(args[0].value), result);
    case NATIVE_LOCALE_LANGUAGE:
        return owned_string(vm, frame, text_from_cstr(store->current.tag), result);
    case NATIVE_LOCALE_SYSTEM_LANGUAGE:
        return owned_string(vm, frame, text_from_cstr(store->system.tag), result);
    case NATIVE_LOCALE_LANGUAGES:
        return native_locale_languages(vm, frame, result);
    case NATIVE_LOCALE_HAS_TEXT:
        *result = value_bool(localization_has_text(store, value_string_text(args[0].value)));
        return true;
    case NATIVE_LOCALE_USE: case NATIVE_LOCALE_FALLBACK: {
        bool current = operation == NATIVE_LOCALE_USE;
        LocaleTag *target = current ? &store->current : &store->fallback;
        if (args[0].bound) {
            LocaleTag candidate;
            failure = localization_tag(value_string_text(args[0].value), &candidate);
            if (!failure) {
                failure = update_localized_nodes(vm, frame, current ? &candidate : &store->current,
                                                current ? &store->fallback : &candidate);
            }
            if (!failure) {
                *target = candidate;
            }
        }
        if (!failure && !current) {
            return owned_string(vm, frame, text_from_cstr(target->tag), result);
        }
        break;
    }
    case NATIVE_LOCALE_BIND: return bind_localized_node(vm, frame, args);
    case NATIVE_LOCALE_UNBIND: {
        UiNode *node;
        if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) {
            return false;
        }
        ui_set_localization(node, NULL);
        prune_localized_nodes(vm);
        break;
    }
    case NATIVE_LOCALE_SET_FONT: {
        LocaleTag language;
        failure = localization_tag(value_string_text(args[0].value), &language);
        Font *font = NULL;
        if (!failure && args[1].bound && args[1].value.kind != VALUE_NIL &&
            !check_heap(vm, frame, active_span(frame), heap_get_font(&vm->heap, args[1].value, &font))) {
            return false;
        }
        if (!failure) {
            failure = localization_set_font(store, &language, font);
        }
        break;
    }
    case NATIVE_LOCALE_FONT: {
        LocaleTag tag = store->current;
        if (args[0].bound) {
            failure = localization_tag(value_string_text(args[0].value), &tag);
        }
        if (failure) {
            break;
        }
        const Font *matched = localization_font(store, &tag, &store->fallback);
        if (!matched) {
            *result = (Value){.kind = VALUE_NIL};
            break;
        }
        Font *font;
        failure = font_clone(matched, &font);
        if (failure) {
            break;
        }
        Span span = active_span(frame);
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_font(&vm->heap, font, frame->id, site, result);
        if (status != HEAP_OK) {
            font_destroy(font);
        }
        return check_heap(vm, frame, span, status);
    }
    case NATIVE_LOCALE_TEXT: {
        Text key = value_string_text(args[0].value);
        Value count = args[2].bound ? args[2].value : (Value){.kind = VALUE_NIL};
        LocaleParameters parameters = {0};
        if (args[1].bound) {
            failure = localization_parameters(&vm->heap, args[1].value, &parameters);
        }
        bool missing = false;
        if (!failure) {
            failure = localization_text(store, &store->current, &store->fallback, key, &parameters, count, result, NULL, &missing);
        }
        localization_release_parameters(&parameters);
        if (!failure && missing) {
            warn_missing_translation(vm, frame, &store->current, key);
        }
        break;
    }
    case NATIVE_LOCALE_NUMBER: {
        int64_t digits = args[1].bound ? args[1].value.as.integer : -1;
        if (args[1].bound && (digits < 0 || digits > 12)) {
            failure = "fraction digits must be in 0..12";
        } else {
            failure = localization_number(&store->current, args[0].value, (int)digits,
                                          !args[2].bound || args[2].value.as.boolean, result);
        }
        break;
    }
    case NATIVE_LOCALE_PLURAL: case NATIVE_LOCALE_DIRECTION: {
        const Slot *language = &args[operation == NATIVE_LOCALE_PLURAL ? 1 : 0];
        LocaleTag tag = store->current;
        if (language->bound) {
            failure = localization_tag(value_string_text(language->value), &tag);
        }
        if (failure) {
            break;
        }
        if (operation == NATIVE_LOCALE_PLURAL) {
            LocalePluralForm form;
            failure = localization_plural(&tag, args[0].value, &form);
            if (!failure) {
                *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_LOCALE_PLURAL_FORM, form}}};
            }
        } else {
            *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_FONT_DIRECTION, localization_direction(store, &tag)}}};
        }
        break;
    }
    default: failure = "invalid localization operation"; break;
    }
    return locale_error(vm, frame, operation, failure);
}
#endif

static const ParameterInfo peer_notice_parameters[] = {
    {.name = {"peer", 4}, .type = TYPE_NET_PEER}, {.name = {"data", 4}, .type = TYPE_INT},
};
static const ParameterInfo packet_notice_parameters[] = {
    {.name = {"peer", 4}, .type = TYPE_NET_PEER}, {.name = {"channel", 7}, .type = TYPE_INT},
    {.name = {"value", 5}, .type = TYPE_ANY}, {.name = {"reliable", 8}, .type = TYPE_BOOL},
};
static const ParameterInfo reject_notice_parameters[] = {
    {.name = {"peer", 4}, .type = TYPE_NET_PEER}, {.name = {"channel", 7}, .type = TYPE_INT},
    {.name = {"reason", 6}, .type = TYPE_STRING},
};
static const SignalInfo network_notices[] = {
    [NET_CONNECTED] = {.name = {"connected", 9}, .parameters = peer_notice_parameters, .count = 2},
    [NET_DISCONNECTED] = {.name = {"disconnected", 12}, .parameters = peer_notice_parameters, .count = 2},
    [NET_RECEIVED] = {.name = {"received", 8}, .parameters = packet_notice_parameters, .count = 4},
    [NET_REJECTED] = {.name = {"rejected", 8}, .parameters = reject_notice_parameters, .count = 3},
};

enum { RPC_WAIT_LIMIT = 128, RPC_CALLBACK_DEPTH = 32 };

static bool rpc_error(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "rpc.%s: %s",
                                natives[operation].name.data, failure);
}

static bool net_error(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "net.%s: %s",
                                natives[operation].name.data, failure);
}

static bool native_net_create(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (platform_id() == HOST_WEB) {
        return net_error(vm, frame, operation, "ENet requires native UDP sockets. Use the browser WebSocket transport.");
    }
    bool listen = operation == NATIVE_NET_SERVER;
    int64_t port = listen && args[0].bound ? args[0].value.as.integer : 0;
    size_t offset = listen ? 2 : 0;
    int64_t peers = args[offset].bound ? args[offset].value.as.integer : listen ? 16 : 1;
    int64_t channels = args[offset + 1].bound ? args[offset + 1].value.as.integer : 2;
    if (port < 0 || port > 65535 || peers < 1 || peers > NETWORK_PEER_LIMIT ||
        channels < 1 || channels > NETWORK_CHANNEL_LIMIT) {
        return net_error(vm, frame, operation, "port, peers or channels outside supported range");
    }
    if (!vm->network_started) {
        vm->network_started = network_start();
        if (!vm->network_started) {
            return net_error(vm, frame, operation, "cannot initialize ENet");
        }
    }
    Text address = listen && args[1].bound ? value_string_text(args[1].value) : text_from_cstr("127.0.0.1");
    NetworkHost *host;
    const char *failure = network_host_create(address, (unsigned)port, listen, (size_t)peers, (size_t)channels, &host);
    if (failure) {
        return net_error(vm, frame, operation, failure);
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_network_host(&vm->heap, host, frame->id, site, result);
    if (status != HEAP_OK) {
        network_host_destroy(host);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_net_send(Vm *vm, const Frame *frame, NetworkHost *host, const Slot *args)
{
    int64_t channel = args[2].bound ? args[2].value.as.integer : 0;
    bool reliable = !args[3].bound || args[3].value.as.boolean;
    bool ordered = !args[4].bound || args[4].value.as.boolean;
    if (channel < 0 || channel >= NETWORK_CHANNEL_LIMIT) {
        return net_error(vm, frame, NATIVE_NET_SEND, "invalid channel index");
    }
    uint8_t *bytes;
    size_t size;
    Value value = args[1].value;
    bool raw = value.kind == VALUE_ARRAY && heap_bytes(&vm->heap, value, &bytes, &size) == HEAP_OK;
    Value json = {0};
    const char *failure = NULL;
    if (!raw) {
        failure = json_encode_limit(&vm->heap, value, NETWORK_PAYLOAD_LIMIT, &json);
        if (!failure) {
            Text encoded = value_string_text(json);
            bytes = (uint8_t *)encoded.data;
            size = encoded.length;
        }
    }
    if (!failure) {
        failure = network_send(host, args[0].value.as.peer.peer, (unsigned)channel, bytes, size, raw, reliable, ordered);
    }
    value_release(json);
    return net_error(vm, frame, NATIVE_NET_SEND, failure);
}

static bool rpc_live_peer(Vm *vm, NetPeerRef peer)
{
    return network_peer_alive(heap_network_host(&vm->heap, peer.host), peer.peer);
}

static void clear_rpc_wait(Vm *vm, Fiber *fiber)
{
    if (fiber->rpc.id) {
        --vm->rpc_waiting;
        free(fiber->rpc.reply.data);
        fiber->rpc = (RpcWait){0};
    }
}

static bool rpc_value(Vm *vm, const Frame *frame, RpcField field, Value *result)
{
    if (field.bytes) {
        Text raw = value_string_text(field.value);
        uint8_t *copy = raw.length ? malloc(raw.length) : NULL;
        if (raw.length && !copy) {
            return runtime_error(vm, frame, "out of memory copying RPC bytes");
        }
        if (raw.length) {
            memcpy(copy, raw.data, raw.length);
        }
        return native_bytes(vm, frame, (FileBytes){copy, raw.length, raw.length}, result);
    }
    if (field.value.kind == VALUE_STRING) {
        return owned_string(vm, frame, value_string_text(field.value), result);
    }
    *result = field.value;
    return true;
}

static const char *rpc_field(Vm *vm, Value value, RpcField *field)
{
    if (value.kind == VALUE_ARRAY) {
        uint8_t *raw;
        size_t length;
        if (heap_bytes(&vm->heap, value, &raw, &length) != HEAP_OK) {
            return "RPC arrays must contain packed bytes";
        }
        *field = (RpcField){value_string((Text){(const char *)raw, length}), true};
    } else {
        *field = (RpcField){.value = value.kind == VALUE_VOID ? (Value){.kind = VALUE_NIL} : value};
    }
    return NULL;
}

static bool accept_rpc_reply(Fiber *fiber, NetPeerRef peer, unsigned channel, uint32_t id, uint64_t now,
                             const uint8_t *bytes, size_t size)
{
    RpcWait *wait = &fiber->rpc;
    if (wait->id != id || wait->channel != channel || fiber->wake <= now ||
        !object_handle_equal(wait->peer.host, peer.host) || !object_handle_equal(wait->peer.peer, peer.peer)) {
        return false;
    }
    uint8_t *copy = malloc(size);
    if (copy) {
        memcpy(copy, bytes, size);
        wait->reply = (FileBytes){copy, size, size};
    } else {
        wait->failure = "out of memory queuing RPC reply";
    }
    fiber->wake = now;
    return true;
}

static const char *dispatch_rpc_packet(Vm *vm, Frame caller, NetworkHost *host, Value peer,
                                       NetworkEvent *event, const uint8_t *bytes, size_t size)
{
    RpcMessage message;
    const char *failure = event->reliable ? rpc_decode(bytes, size, &message) : "RPC requires a reliable channel";
    if (failure) {
        network_release_event(event);
        return failure;
    }
    unsigned channel = event->channel;
    NetPeerRef reference = peer.as.peer;
    if (message.kind == RPC_REPLY || message.kind == RPC_ERROR) {
        uint64_t now;
        if (vm->rpc_waiting && scheduler_now(vm, &now) &&
            !accept_rpc_reply(vm->foreground, reference, channel, message.id, now, bytes, size)) {
            for (size_t i = 0; i < vm->pending.count; ++i) {
                if (accept_rpc_reply(vm->pending.data[i], reference, channel, message.id, now, bytes, size)) {
                    break;
                }
            }
        }
        network_release_event(event);
        return NULL;
    }

    Value handler;
    bool registered = rpc_lookup(network_rpc_registry(host), message.name, &handler);
    FileBytes encoded = {0};
    if (!registered || vm->rpc_callback_depth >= RPC_CALLBACK_DEPTH) {
        network_release_event(event);
        failure = registered ? "RPC callback depth limit exceeded" : "RPC handler is not registered";
    } else {
        Fiber callback = {0};
        Fiber *origin = vm->fiber;
        vm->fiber = &callback;
        ++vm->rpc_callback_depth;
        Value arguments[RPC_ARGUMENT_LIMIT + 1] = {peer};
        CallArgument positions[RPC_ARGUMENT_LIMIT + 1] = {0};
        positions[0].span = active_span(&caller);
        bool ok = true;
        for (size_t i = 0; ok && i < message.count; ++i) {
            positions[i + 1].span = positions[0].span;
            ok = rpc_value(vm, &caller, message.fields[i], &arguments[i + 1]);
        }
        network_release_event(event);
        if (ok) {
            CallSite site = {positions, (uint32_t)message.count + 1};
            ok = invoke(vm, caller, handler, site, NO_INDEX, arguments, false) && execute_guarded(vm, 0, 0, false);
        }
        if (!ok) {
            failure = "RPC handler failed or received incompatible arguments";
        } else if (message.kind == RPC_REQUEST) {
            RpcMessage reply = {.kind = RPC_REPLY, .id = message.id, .count = 1};
            failure = rpc_field(vm, callback.result, &reply.fields[0]);
            if (!failure) {
                failure = rpc_encode(&reply, &encoded);
            }
        }
        if (callback.result_frame) {
            heap_unwind(&vm->heap, callback.result_frame);
        }
        discard_failure(dispose_fiber(vm, &callback));
        --vm->rpc_callback_depth;
        vm->fiber = origin;
        for (size_t i = 1; i <= message.count; ++i) {
            if (value_is_managed(arguments[i])) {
                heap_free(&vm->heap, arguments[i]);
            } else {
                value_release(arguments[i]);
            }
        }
    }
    if (message.kind == RPC_NOTICE) {
        return failure;
    }
    if (failure) {
        RpcMessage rejected = {.kind = RPC_ERROR, .id = message.id, .count = 1,
                               .fields = {{.value = value_string(text_from_cstr(failure))}}};
        failure = rpc_encode(&rejected, &encoded);
    }
    host = heap_network_host(&vm->heap, reference.host);
    if (host && !failure && !vm->exit_requested) {
        failure = network_send_rpc(host, reference.peer, channel, &encoded);
    }
    free(encoded.data);
    return failure;
}

static const char *interpret_network_packet(Vm *vm, const Frame *frame, NetworkPacketKind kind,
                                             const uint8_t *bytes, size_t size, Value *value)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    if (kind == NETWORK_PACKET_JSON) {
        size_t position;
        return json_parse(&vm->heap, (Text){(const char *)bytes, size}, frame->id, site, value, &position);
    }
    uint8_t *copy = size ? malloc(size) : NULL;
    if (size && !copy) {
        return "out of memory copying received bytes";
    }
    if (size) {
        memcpy(copy, bytes, size);
    }
    HeapStatus status = heap_take_bytes(&vm->heap, copy, size, size, frame->id, site, value);
    if (status != HEAP_OK) {
        free(copy);
        return heap_status_message(status);
    }
    return NULL;
}

static bool emit_network_event(Vm *vm, Frame caller, ObjectHandle host, NetworkHost *network, NetworkEvent *event)
{
    Value peer = {VALUE_NET_PEER, {.peer = {host, event->peer}}};
    Value payload = {0};
    Value arguments[4] = {peer, value_integer(event->data)};
    NetworkEventKind kind = event->kind;
    bool released = false;
    if (kind == NET_RECEIVED) {
        NetworkPacketKind packet_kind;
        size_t size;
        const uint8_t *bytes;
        const char *failure = network_packet(event, &packet_kind, &bytes, &size);
        bool rpc = !failure && packet_kind == NETWORK_PACKET_RPC;
        arguments[1] = value_integer(event->channel);
        if (rpc) {
            failure = dispatch_rpc_packet(vm, caller, network, peer, event, bytes, size);
            released = true;
            network = heap_network_host(&vm->heap, host);
            if (!failure || !network) {
                return true;
            }
        } else if (!network_signal(network, NET_RECEIVED).generation && !network_signal(network, NET_REJECTED).generation) {
            network_release_event(event);
            return true;
        }
        if (!failure) {
            failure = interpret_network_packet(vm, &caller, packet_kind, bytes, size, &payload);
        }
        if (failure) {
            kind = NET_REJECTED;
            arguments[2] = value_string(text_from_cstr(failure));
        } else {
            arguments[2] = payload;
            arguments[3] = value_bool(event->reliable);
        }
    }
    if (!released) {
        network_release_event(event);
    }
    ObjectHandle signal = network_signal(network, kind);
    CallArgument positions[4] = {0};
    for (size_t i = 0; i < sizeof positions / sizeof *positions; ++i) {
        positions[i].span = active_span(&caller);
    }
    CallSite site = {positions, network_notices[kind].count};
    bool ok = dispatch_native_signal(vm, vm->fiber, caller, signal, site, arguments);
    if (value_is_managed(payload)) {
        heap_free(&vm->heap, payload);
    } else {
        value_release(payload);
    }
    return ok;
}

static bool native_net_poll(Vm *vm, Frame frame, NetworkHost *host, const Slot *args, Value *result)
{
    double seconds = args[1].bound ? args[1].value.as.decimal : 0;
    int64_t limit = args[2].bound ? args[2].value.as.integer : 128;
    if (!(seconds >= 0 && seconds <= 0.25) || limit < 1 || limit > 1024) {
        return net_error(vm, &frame, NATIVE_NET_POLL, "timeout must be 0..0.25 seconds and limit 1..1024");
    }
    if (!network_begin_poll(host)) {
        return net_error(vm, &frame, NATIVE_NET_POLL, "this host is already dispatching events");
    }
    unsigned wait = (unsigned)ceil(seconds * 1000);
    ObjectHandle handle = args[0].value.as.object.handle;
    int64_t count = 0;
    bool ok = true;
    while (host && count < limit && !vm->exit_requested) {
        NetworkEvent event;
        const char *failure = network_poll(host, wait, &event);
        if (failure) {
            ok = net_error(vm, &frame, NATIVE_NET_POLL, failure);
            break;
        }
        if (!event.available) {
            break;
        }
        ++count;
        if (!emit_network_event(vm, frame, handle, host, &event)) {
            ok = false;
            break;
        }
        host = heap_network_host(&vm->heap, handle);
        wait = 0;
    }
    host = heap_network_host(&vm->heap, handle);
    if (host) {
        network_end_poll(host);
    }
    *result = value_integer(count);
    return ok;
}

static bool native_rpc(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result, bool awaited)
{
    Span span = active_span(frame);
    NetworkHost *host;
    NetPeerRef peer = {0};
    if (args[0].value.kind == VALUE_NET_HOST) {
        if (!check_heap(vm, frame, span, heap_get_network_host(&vm->heap, args[0].value, &host))) {
            return false;
        }
    } else {
        peer = args[0].value.as.peer;
        host = heap_network_host(&vm->heap, peer.host);
        if (!host) {
            return rpc_error(vm, frame, operation, "peer host has been released");
        }
    }
    Text name = value_string_text(args[1].value);
    if (operation == NATIVE_RPC_REGISTER) {
        Value handler = args[2].value;
        if (handler.kind != VALUE_FN && handler.kind != VALUE_CLOSURE) {
            return rpc_error(vm, frame, operation, "RPC registration requires a Blit function");
        }
        const Function *fn = vm->program->functions.data[value_script_function(handler)];
        if (fn->may_await || !fn->parameter_count || fn->parameter_count > RPC_ARGUMENT_LIMIT + 1 ||
            (fn->parameters[0].type != TYPE_NET_PEER && fn->parameters[0].type != TYPE_ANY)) {
            return rpc_error(vm, frame, operation, "handler must be synchronous and accept a peer first and up to 16 arguments");
        }
        return rpc_error(vm, frame, operation, rpc_register(network_rpc_registry(host), name, handler));
    }
    bool request = operation == NATIVE_RPC_CALL;
    size_t channel_slot = request ? 4 : 3;
    int64_t channel = args[channel_slot].bound ? args[channel_slot].value.as.integer : 0;
    if (channel < 0 || channel >= NETWORK_CHANNEL_LIMIT) {
        return rpc_error(vm, frame, operation, "invalid channel index");
    }
    uint64_t duration = 0;
    if (request) {
        double timeout = args[3].bound ? args[3].value.as.decimal : 5;
        if (!awaited) {
            return rpc_error(vm, frame, operation, "use await with rpc.call");
        }
        if (!(timeout >= 0.001 && timeout <= 60) || !game_clock_duration(timeout, &duration)) {
            return rpc_error(vm, frame, operation, "timeout must be 0.001..60 seconds");
        }
        if (vm->rpc_waiting >= RPC_WAIT_LIMIT || vm->last_rpc_id == UINT32_MAX) {
            return rpc_error(vm, frame, operation, "pending RPC or request identifier limit exceeded");
        }
    }
    if (!rpc_name_valid(name)) {
        return rpc_error(vm, frame, operation, "RPC name must use up to 64 ASCII letters, digits, dots, hyphens or underscores");
    }
    RpcMessage message = {.kind = request ? RPC_REQUEST : RPC_NOTICE, .name = name,
                          .id = request ? vm->last_rpc_id + 1 : 0};
    if (args[2].bound && !check_heap(vm, frame, span, heap_count(&vm->heap, args[2].value, &message.count))) {
        return false;
    }
    if (message.count > RPC_ARGUMENT_LIMIT) {
        return rpc_error(vm, frame, operation, "RPC argument count exceeds 16");
    }
    for (size_t i = 0; i < message.count; ++i) {
        Value argument;
        if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, args[2].value, i, &argument))) {
            return false;
        }
        const char *failure = rpc_field(vm, argument, &message.fields[i]);
        if (failure) {
            return rpc_error(vm, frame, operation, failure);
        }
    }
    FileBytes encoded;
    const char *failure = rpc_encode(&message, &encoded);
    if (failure) {
        return rpc_error(vm, frame, operation, failure);
    }
    if (operation == NATIVE_RPC_BROADCAST) {
        ObjectHandle peers[NETWORK_PEER_LIMIT];
        size_t count = network_connected_peers(host, peers);
        int64_t queued = 0;
        for (size_t i = 0; i < count; ++i) {
            if (!network_send_rpc(host, peers[i], (unsigned)channel, &encoded)) {
                ++queued;
            }
        }
        free(encoded.data);
        *result = value_integer(queued);
        return true;
    }
    if (request && !schedule_wait(vm, frame, duration, false)) {
        free(encoded.data);
        return false;
    }
    failure = network_send_rpc(host, peer.peer, (unsigned)channel, &encoded);
    free(encoded.data);
    if (request) {
        if (failure) {
            vm->fiber->waiting = false;
        } else {
            vm->last_rpc_id = message.id;
            ++vm->rpc_waiting;
            vm->fiber->rpc = (RpcWait){.id = message.id, .peer = peer, .channel = (unsigned)channel};
        }
    }
    return rpc_error(vm, frame, operation, failure);
}

static bool native_net(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_NET_SERVER || operation == NATIVE_NET_CLIENT) {
        return native_net_create(vm, frame, operation, args, result);
    }
    Value target = args[0].value;
    NetworkHost *host = NULL;
    if (target.kind == VALUE_NET_HOST) {
        if (!check_heap(vm, frame, active_span(frame), heap_get_network_host(&vm->heap, target, &host))) {
            return false;
        }
    } else {
        host = heap_network_host(&vm->heap, target.as.peer.host);
        if (operation == NATIVE_NET_ALIVE) {
            *result = value_bool(network_peer_alive(host, target.as.peer.peer));
            return true;
        }
        if (!host) {
            return net_error(vm, frame, operation, "peer host has been released");
        }
    }
    switch (operation) {
    case NATIVE_NET_PORT: *result = value_integer(network_host_port(host)); return true;
    case NATIVE_NET_PEERS: {
        ObjectHandle peers[NETWORK_PEER_LIMIT];
        size_t count = network_connected_peers(host, peers);
        Span span = active_span(frame);
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_make_array(&vm->heap, TYPE_NET_PEER, 0, frame->id, site, result);
        for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
            Value peer = {VALUE_NET_PEER, {.peer = {target.as.object.handle, peers[i]}}};
            status = heap_array_add(&vm->heap, *result, peer, false);
        }
        if (status != HEAP_OK && result->kind == VALUE_ARRAY) {
            heap_free(&vm->heap, *result);
        }
        return check_heap(vm, frame, span, status);
    }
    case NATIVE_NET_FLUSH: network_flush(host); return true;
    case NATIVE_NET_POLL: return native_net_poll(vm, *frame, host, args, result);
    case NATIVE_NET_CONNECT: {
        int64_t port = args[2].value.as.integer;
        int64_t channels = args[3].bound ? args[3].value.as.integer : 2;
        int64_t data = args[4].bound ? args[4].value.as.integer : 0;
        if (port < 1 || port > 65535 || channels < 1 || channels > NETWORK_CHANNEL_LIMIT ||
            data < 0 || data > UINT32_MAX) {
            return net_error(vm, frame, operation, "port, channels or connection data outside supported range");
        }
        ObjectHandle peer;
        const char *failure = network_connect(host, value_string_text(args[1].value), (unsigned)port,
                                              (size_t)channels, (uint32_t)data, &peer);
        if (!failure) {
            *result = (Value){VALUE_NET_PEER, {.peer = {target.as.object.handle, peer}}};
        }
        return net_error(vm, frame, operation, failure);
    }
    case NATIVE_NET_STATS: {
        NetworkPeerInfo info;
        const char *failure = network_peer_info(host, target.as.peer.peer, &info);
        if (failure) {
            return net_error(vm, frame, operation, failure);
        }
        static const char *const fields[] = {"address", "port", "channels", "sent", "lost", "latency", "loss", "connected", "state"};
        Value items[] = {{0}, value_integer(info.port), value_integer(info.channels), value_integer(info.sent),
                         value_integer(info.lost), {VALUE_FLOAT, {.decimal = info.latency}},
                         {VALUE_FLOAT, {.decimal = info.loss}}, value_bool(info.connected),
                         {VALUE_ENUM, {.enumeration = {TYPE_NET_STATE, info.state}}}};
        if (!owned_string(vm, frame, text_from_cstr(info.address), &items[0])) {
            return false;
        }
        bool ok = named_values(vm, frame, fields, items, sizeof items / sizeof *items, result);
        value_release(items[0]);
        return ok;
    }
    case NATIVE_NET_SEND: return native_net_send(vm, frame, host, args);
    case NATIVE_NET_DISCONNECT: {
        int64_t reason = args[1].bound ? args[1].value.as.integer : 0;
        if (reason < 0 || reason > UINT32_MAX) {
            return net_error(vm, frame, operation, "disconnect reason must be an unsigned 32-bit integer");
        }
        const char *failure = network_disconnect(host, target.as.peer.peer, (uint32_t)reason,
                                                 args[2].bound && args[2].value.as.boolean);
        return net_error(vm, frame, operation, failure);
    }
    case NATIVE_NET_TIMEOUT: {
        double minimum = args[1].value.as.decimal, maximum = args[2].value.as.decimal;
        int64_t retries = args[3].bound ? args[3].value.as.integer : 32;
        if (!(minimum >= 0.001 && minimum <= maximum && maximum <= 3600) || retries < 1 || retries > 128) {
            return net_error(vm, frame, operation, "timeouts require 0.001 <= minimum <= maximum <= 3600 and retries in 1..128");
        }
        const char *failure = network_timeout(host, target.as.peer.peer, (unsigned)retries,
                                              (unsigned)ceil(minimum * 1000), (unsigned)ceil(maximum * 1000));
        return net_error(vm, frame, operation, failure);
    }
    case NATIVE_NET_CONNECTED: case NATIVE_NET_DISCONNECTED: case NATIVE_NET_RECEIVED: case NATIVE_NET_REJECTED: {
        NetworkEventKind kind = (NetworkEventKind)(operation - NATIVE_NET_CONNECTED);
        Span span = active_span(frame);
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span, heap_network_signal(&vm->heap, target, kind, &network_notices[kind],
                                                               frame->id, site, result));
    }
    default:
        return net_error(vm, frame, operation, "invalid network operation");
    }
}

static bool socket_error_at(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    const char *library = operation <= NATIVE_TCP_SHUTDOWN ? "tcp" : operation <= NATIVE_UDP_RECEIVE ? "udp" : "socket";
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "%s.%s: %s",
                                library, natives[operation].name.data, failure);
}

static bool own_socket(Vm *vm, const Frame *frame, InternetSocket *socket, Value *result)
{
    if (!socket) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_socket(&vm->heap, socket, frame->id, site, result);
    if (status != HEAP_OK) {
        internet_close(socket);
    }
    return check_heap(vm, frame, span, status);
}

static bool create_socket(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (platform_id() == HOST_WEB) {
        return socket_error_at(vm, frame, operation, "native TCP and UDP sockets are unavailable in browsers");
    }
    bool connect = operation == NATIVE_TCP_CONNECT;
    int64_t port = connect ? args[1].value.as.integer : args[0].bound ? args[0].value.as.integer : 0;
    Text address = connect ? value_string_text(args[0].value) :
                   args[1].bound ? value_string_text(args[1].value) : text_from_cstr("127.0.0.1");
    if (port < (connect ? 1 : 0) || port > 65535) {
        return socket_error_at(vm, frame, operation, "port is outside the supported range");
    }
    if (!vm->internet_started) {
        vm->internet_started = internet_start();
        if (!vm->internet_started) {
            return socket_error_at(vm, frame, operation, "cannot initialize sockets");
        }
    }
    InternetSocket *socket;
    const char *failure;
    if (operation == NATIVE_TCP_LISTEN) {
        int64_t backlog = args[2].bound ? args[2].value.as.integer : 16;
        failure = backlog < 1 || backlog > 256 ? "backlog must be between 1 and 256" :
                  internet_listen(address, (unsigned)port, (int)backlog, &socket);
    } else if (connect) {
        double seconds = args[2].bound ? args[2].value.as.decimal : 5;
        failure = !(seconds >= 0.001 && seconds <= 60) ? "timeout must be 0.001..60 seconds" :
                  internet_connect(address, (unsigned)port, (uint64_t)ceil(seconds * 1e9), &socket);
    } else {
        failure = internet_udp_bind(address, (unsigned)port, &socket);
    }
    return socket_error_at(vm, frame, operation, failure) && own_socket(vm, frame, socket, result);
}

static bool socket_data(Vm *vm, const Frame *frame, NativeId operation, Value value, const uint8_t **bytes, size_t *size)
{
    if (value_type(value) == TYPE_STRING) {
        Text text = value_string_text(value);
        *bytes = (const uint8_t *)text.data;
        *size = text.length;
        return true;
    }
    uint8_t *packed;
    if (value.kind == VALUE_ARRAY && heap_bytes(&vm->heap, value, &packed, size) == HEAP_OK) {
        *bytes = packed;
        return true;
    }
    return socket_error_at(vm, frame, operation, "data must be a string or a packed byte array");
}

static bool own_network_bytes(Vm *vm, const Frame *frame, const uint8_t *bytes, size_t size, Value *result)
{
    uint8_t *data = size ? malloc(size) : NULL;
    if (size && !data) {
        return vm_error(vm, frame, active_span(frame), "BL0001", "out of memory storing socket bytes");
    }
    if (size) {
        memcpy(data, bytes, size);
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_take_bytes(&vm->heap, data, size, size, frame->id, site, result);
    if (status != HEAP_OK) {
        free(data);
    }
    return check_heap(vm, frame, span, status);
}

static bool receive_tcp(Vm *vm, const Frame *frame, InternetSocket *socket, const Slot *args, Value *result)
{
    int64_t limit = args[1].bound ? args[1].value.as.integer : 4096;
    if (limit < 1 || (uint64_t)limit > INTERNET_IO_LIMIT) {
        return socket_error_at(vm, frame, NATIVE_TCP_RECEIVE, "receive limit must be 1 byte to 1 MiB");
    }
    uint8_t local[4096];
    uint8_t *bytes = limit <= (int64_t)sizeof local ? local : malloc((size_t)limit);
    if (!bytes) {
        return vm_error(vm, frame, active_span(frame), "BL0001", "out of memory receiving TCP bytes");
    }
    size_t size;
    bool available;
    const char *failure = internet_tcp_receive(socket, bytes, (size_t)limit, &size, &available);
    bool ok = socket_error_at(vm, frame, NATIVE_TCP_RECEIVE, failure);
    if (ok) {
        if (available) {
            ok = own_network_bytes(vm, frame, bytes, size, result);
        } else {
            *result = (Value){.kind = VALUE_NIL};
        }
    }
    if (bytes != local) {
        free(bytes);
    }
    return ok;
}

static bool receive_udp(Vm *vm, const Frame *frame, InternetSocket *socket, const Slot *args, Value *result)
{
    int64_t limit = args[1].bound ? args[1].value.as.integer : (int64_t)INTERNET_UDP_CAPACITY;
    if (limit < 0 || (uint64_t)limit > INTERNET_UDP_CAPACITY) {
        return socket_error_at(vm, frame, NATIVE_UDP_RECEIVE, "receive limit must be 0..65535");
    }
    InternetDatagram packet;
    const char *failure = internet_udp_receive(socket, &packet);
    if (failure) {
        return socket_error_at(vm, frame, NATIVE_UDP_RECEIVE, failure);
    }
    if (!packet.available) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    bool truncated = packet.size > (size_t)limit;
    size_t size = truncated ? (size_t)limit : packet.size;
    static const char *const keys[] = {"address", "port", "truncated"};
    Value fields[] = {{0}, value_integer(packet.address.port), value_bool(truncated)};
    if (!owned_string(vm, frame, text_from_cstr(packet.address.address), &fields[0])) {
        return false;
    }
    bool ok = named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, result);
    value_release(fields[0]);
    if (!ok) {
        return false;
    }
    Value bytes = {0};
    ok = own_network_bytes(vm, frame, packet.bytes, size, &bytes);
    if (ok) {
        HeapStatus status = heap_dict_insert(&vm->heap, *result, value_string(text_from_cstr("bytes")),
                                            bytes, TYPE_ARRAY, true);
        ok = check_heap(vm, frame, active_span(frame), status);
    }
    if (!ok) {
        if (value_is_managed(bytes)) {
            heap_free(&vm->heap, bytes);
        }
        heap_free(&vm->heap, *result);
    }
    return ok;
}

static bool native_socket(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_TCP_LISTEN || operation == NATIVE_TCP_CONNECT || operation == NATIVE_UDP_BIND) {
        return create_socket(vm, frame, operation, args, result);
    }
    InternetSocket *socket;
    if (!check_heap(vm, frame, active_span(frame), heap_get_socket(&vm->heap, args[0].value, &socket))) {
        return false;
    }
    const char *failure = NULL;
    switch (operation) {
    case NATIVE_TCP_ACCEPT: {
        InternetSocket *accepted;
        failure = internet_accept(socket, &accepted);
        return socket_error_at(vm, frame, operation, failure) && own_socket(vm, frame, accepted, result);
    }
    case NATIVE_TCP_STATUS: {
        bool connected;
        failure = internet_tcp_status(socket, &connected);
        if (!failure) {
            *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_TCP_STATE, connected ? TCP_CONNECTED : TCP_CONNECTING}}};
        }
        break;
    }
    case NATIVE_TCP_SEND: case NATIVE_UDP_SEND: {
        bool udp = operation == NATIVE_UDP_SEND;
        const uint8_t *bytes;
        size_t size;
        if (!socket_data(vm, frame, operation, args[udp ? 3 : 1].value, &bytes, &size)) {
            return false;
        }
        if (size > (udp ? 65507 : INTERNET_IO_LIMIT)) {
            failure = udp ? "datagram exceeds 65507 bytes" : "send exceeds 1 MiB";
        } else if (udp) {
            int64_t port = args[2].value.as.integer;
            bool sent;
            failure = port < 1 || port > 65535 ? "port is outside the supported range" :
                internet_udp_send(socket, value_string_text(args[1].value), (unsigned)port, bytes, size, &sent);
            if (!failure) {
                *result = value_bool(sent);
            }
        } else {
            size_t sent;
            failure = internet_tcp_send(socket, bytes, size, &sent);
            if (!failure) {
                *result = value_integer((int64_t)sent);
            }
        }
        break;
    }
    case NATIVE_TCP_RECEIVE: return receive_tcp(vm, frame, socket, args, result);
    case NATIVE_UDP_RECEIVE: return receive_udp(vm, frame, socket, args, result);
    case NATIVE_TCP_SHUTDOWN: {
        bool reading = args[1].bound && args[1].value.as.boolean;
        bool writing = !args[2].bound || args[2].value.as.boolean;
        failure = reading || writing ? internet_tcp_shutdown(socket, reading, writing) : "select reading or writing to shut down";
        break;
    }
    case NATIVE_SOCKET_LOCAL: case NATIVE_SOCKET_PEER: {
        InternetAddress address;
        failure = internet_address(socket, operation == NATIVE_SOCKET_PEER, &address);
        if (failure) {
            break;
        }
        Value fields[] = {{0}, value_integer(address.port)};
        static const char *const keys[] = {"address", "port"};
        if (!owned_string(vm, frame, text_from_cstr(address.address), &fields[0])) {
            return false;
        }
        bool ok = named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, result);
        value_release(fields[0]);
        return ok;
    }
    default:
        failure = "invalid socket operation";
        break;
    }
    return socket_error_at(vm, frame, operation, failure);
}

static bool web_error_at(Vm *vm, const Frame *frame, NativeId operation, const char *failure)
{
    return !failure || vm_error(vm, frame, active_span(frame), "BL5001", "%s.%s: %s",
                               operation <= NATIVE_HTTP_CANCEL ? "http" : "ws", natives[operation].name.data, failure);
}

static const char *web_payload(Vm *vm, Value value, Text *bytes)
{
    if (value_type(value) == TYPE_STRING) {
        *bytes = value_string_text(value);
        return NULL;
    }
    uint8_t *data;
    size_t count;
    if (value.kind == VALUE_ARRAY && heap_bytes(&vm->heap, value, &data, &count) == HEAP_OK) {
        *bytes = (Text){(const char *)data, count};
        return NULL;
    }
    return "body or message needs a string or a packed byte array";
}

static const char *web_request_headers(Vm *vm, Value dictionary, WebHeader *headers, size_t *count)
{
    uint32_t iterator;
    HeapStatus status = heap_iterator_open(&vm->heap, dictionary, &iterator);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    const char *failure = NULL;
    bool available;
    Value name, value;
    while (!failure && (status = heap_iterator_next(&vm->heap, iterator, &available, &name, &value)) == HEAP_OK && available) {
        if (*count == WEB_HEADER_LIMIT) {
            failure = "at most 64 request headers are supported";
        } else if (value_type(name) != TYPE_STRING || value_type(value) != TYPE_STRING) {
            failure = "request headers need string names and values";
        } else {
            headers[(*count)++] = (WebHeader){value_string_text(name), value_string_text(value)};
        }
    }
    heap_iterator_close(&vm->heap, iterator);
    return status == HEAP_OK ? failure : heap_status_message(status);
}

static bool start_web_native(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    bool websocket = operation == NATIVE_WS_OPEN;
    double seconds = args[websocket ? 2 : 4].bound ? args[websocket ? 2 : 4].value.as.decimal : 10;
    int64_t limit = args[websocket ? 3 : 5].bound ? args[websocket ? 3 : 5].value.as.integer : 262144;
    int64_t redirects = !websocket && args[6].bound ? args[6].value.as.integer : 0;
    if (!(seconds >= 0.001 && seconds <= 120) || limit < 1 || (uint64_t)limit > WEB_BODY_LIMIT ||
        redirects < 0 || redirects > 8) {
        return web_error_at(vm, frame, operation, "invalid timeout, response size limit or redirect limit");
    }
    WebHeader headers[WEB_HEADER_LIMIT];
    WebOptions options = {
        .url = value_string_text(args[0].value),
        .method = !websocket && args[1].bound ? (HttpMethod)args[1].value.as.enumeration.integer : HTTP_GET,
        .limit = (size_t)limit, .timeout_ms = (long)ceil(seconds * 1000), .redirects = (long)redirects,
        .headers = headers,
    };
    const char *failure = NULL;
    if (!websocket && args[2].bound) {
        failure = web_payload(vm, args[2].value, &options.body);
        if (!failure && options.body.length > WEB_OUTBOUND_LIMIT) {
            failure = "HTTP request body exceeds 1 MiB";
        }
    }
    const Slot *header_arg = &args[websocket ? 1 : 3];
    if (!failure && header_arg->bound) {
        failure = web_request_headers(vm, header_arg->value, headers, &options.header_count);
    }
    FileBytes certificate = {0};
    const Slot *ca_arg = &args[websocket ? 4 : 7];
    if (!failure && ca_arg->bound) {
        char *path;
        failure = path_project(vm->program->root, value_string_text(ca_arg->value), &path);
        if (!failure) {
            bool ok = read_resource(vm, frame, operation, path, 1024 * 1024, &certificate);
            free(path);
            if (!ok) {
                free(certificate.data);
                return false;
            }
            options.certificate = (Text){(const char *)certificate.data, certificate.count};
            if (!certificate.count) {
                failure = "CA certificate file is empty";
            }
        }
    }
    if (!failure && !vm->web) {
        failure = web_runtime_create(&vm->web);
    }
    WebTransfer *transfer;
    if (!failure) {
        failure = websocket ? web_socket_open(vm->web, &options, &transfer) :
                              web_http_start(vm->web, &options, &transfer);
    }
    free(certificate.data);
    if (failure) {
        return web_error_at(vm, frame, operation, failure);
    }
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_web_transfer(&vm->heap, transfer, websocket, frame->id, site, result);
    if (status != HEAP_OK) {
        web_transfer_destroy(transfer);
    }
    return check_heap(vm, frame, span, status);
}

static bool add_web_bytes(Vm *vm, const Frame *frame, Value dictionary, const char *name, Text bytes)
{
    Value value;
    if (!own_network_bytes(vm, frame, (const uint8_t *)bytes.data, bytes.length, &value)) {
        return false;
    }
    HeapStatus status = heap_dict_insert(&vm->heap, dictionary, value_string(text_from_cstr(name)),
                                        value, TYPE_ARRAY, true);
    if (status != HEAP_OK) {
        heap_free(&vm->heap, value);
    }
    return check_heap(vm, frame, active_span(frame), status);
}

static bool poll_http_native(Vm *vm, const Frame *frame, WebTransfer *transfer, Value *result)
{
    WebResponse response;
    const char *failure = web_http_poll(transfer, &response);
    if (failure) {
        return web_error_at(vm, frame, NATIVE_HTTP_POLL, failure);
    }
    if (!response.available) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    static const char *const keys[] = {"status", "url"};
    Value fields[] = {value_integer(response.status), {0}};
    if (!owned_string(vm, frame, response.url, &fields[1])) {
        return false;
    }
    bool ok = named_values(vm, frame, keys, fields, sizeof fields / sizeof *fields, result);
    value_release(fields[1]);
    if (!ok) {
        return false;
    }
    ok = add_web_bytes(vm, frame, *result, "headers", response.headers) &&
         add_web_bytes(vm, frame, *result, "body", response.body);
    if (!ok) {
        heap_free(&vm->heap, *result);
    }
    return ok;
}

static bool receive_websocket_native(Vm *vm, const Frame *frame, WebTransfer *transfer, Value *result)
{
    WebMessage message;
    const char *failure = web_socket_receive(transfer, &message);
    if (failure) {
        return web_error_at(vm, frame, NATIVE_WS_RECEIVE, failure);
    }
    if (!message.available) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    const char *keys[] = {"kind", message.kind == WEB_CLOSE ? "reason" : "data", "code"};
    Value fields[] = {{VALUE_ENUM, {.enumeration = {TYPE_WS_MESSAGE_KIND, message.kind}}}, {0},
                      message.code ? value_integer(message.code) : (Value){.kind = VALUE_NIL}};
    bool binary = message.kind == WEB_BINARY;
    if (binary) {
        if (!named_values(vm, frame, keys, fields, 1, result)) {
            return false;
        }
        if (!add_web_bytes(vm, frame, *result, "data", message.data)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        return true;
    }
    if (!owned_string(vm, frame, message.data, &fields[1])) {
        return false;
    }
    bool ok = named_values(vm, frame, keys, fields, message.kind == WEB_CLOSE ? 3 : 2, result);
    value_release(fields[1]);
    return ok;
}

static bool native_web(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_HTTP_START || operation == NATIVE_WS_OPEN) {
        return start_web_native(vm, frame, operation, args, result);
    }
    WebTransfer *transfer;
    if (!check_heap(vm, frame, active_span(frame), heap_get_web_transfer(&vm->heap, args[0].value, &transfer))) {
        return false;
    }
    const char *failure = NULL;
    switch (operation) {
    case NATIVE_HTTP_POLL: return poll_http_native(vm, frame, transfer, result);
    case NATIVE_HTTP_CANCEL: web_http_cancel(transfer); return true;
    case NATIVE_WS_RECEIVE: return receive_websocket_native(vm, frame, transfer, result);
    case NATIVE_WS_STATUS: {
        WebSocketState state;
        failure = web_socket_status(transfer, &state);
        if (!failure) {
            *result = (Value){VALUE_ENUM, {.enumeration = {TYPE_WS_STATE, state}}};
        }
        break;
    }
    case NATIVE_WS_SEND: {
        Text data;
        failure = web_payload(vm, args[1].value, &data);
        bool binary = args[1].value.kind == VALUE_ARRAY;
        if (!failure && !binary && !valid_utf8(data)) {
            failure = "WebSocket text needs valid UTF-8";
        }
        bool queued;
        if (!failure) {
            failure = web_socket_send(transfer, data, binary, &queued);
        }
        if (!failure) {
            *result = value_bool(queued);
        }
        break;
    }
    case NATIVE_WS_CLOSE: {
        int64_t code = args[1].bound ? args[1].value.as.integer : 1000;
        Text reason = args[2].bound ? value_string_text(args[2].value) : (Text){0};
        failure = code < 0 || code > 65535 ? "invalid close code" :
                  web_socket_close(transfer, (unsigned)code, reason);
        break;
    }
    default: failure = "invalid web operation"; break;
    }
    return web_error_at(vm, frame, operation, failure);
}

static bool check_collection_callback(Vm *vm, const Frame *frame, Value callable, uint32_t count)
{
    if (callable.kind == VALUE_FN || callable.kind == VALUE_CLOSURE) {
        const Function *fn = vm->program->functions.data[value_script_function(callable)];
        if (!fn->may_await && fn->parameter_count == count &&
            (fn->result == TYPE_BOOL || fn->result == TYPE_ANY || fn->implicit_result)) {
            return true;
        }
    }
    return vm_error(vm, frame, active_span(frame), "BL5001",
                    "collection callback must be synchronous, take %s and return bool",
                    count == 1 ? "one argument" : "two arguments");
}

static bool call_collection_callback(Vm *vm, const Frame *frame, Fiber *fiber, Value callable,
                                     const Value *values, uint32_t count, bool *matched)
{
    if (vm->collection_callback_depth >= 256) {
        return runtime_error(vm, frame, "collection callback depth exceeds 256");
    }
    Fiber *origin = vm->fiber;
    vm->fiber = fiber;
    ++vm->collection_callback_depth;
    CallArgument arguments[2] = {{.span = active_span(frame)}, {.span = active_span(frame)}};
    CallSite call = {.arguments = arguments, .count = count};
    bool ok = invoke(vm, *frame, callable, call, NO_INDEX, values, false) && execute_guarded(vm, 0, 0, false);
    if (ok && !vm->exit_requested) {
        if (fiber->result.kind != VALUE_BOOL) {
            if (fiber->result_frame) {
                heap_unwind(&vm->heap, fiber->result_frame);
            }
            ok = runtime_error(vm, frame, "collection callback must return bool");
        } else {
            *matched = fiber->result.as.boolean;
        }
    }
    --vm->collection_callback_depth;
    vm->fiber = origin;
    return ok;
}

static bool finish_collection_callback(Vm *vm, Fiber *fiber, bool ok)
{
    Fiber *origin = vm->fiber;
    ++vm->collection_callback_depth;
    Failure failure = dispose_fiber(vm, fiber);
    --vm->collection_callback_depth;
    vm->fiber = origin;
    if (failure.diag.code) {
        restore_failure(vm, failure);
        return false;
    }
    discard_failure(failure);
    return ok;
}

static bool find_with_predicate(Vm *vm, const Frame *frame, Value collection, Value predicate, Value *result)
{
    if (!check_collection_callback(vm, frame, predicate, 1)) {
        return false;
    }
    Span span = active_span(frame);
    HeapMutationGuard guard;
    if (!check_heap(vm, frame, span, heap_guard_collection(&vm->heap, collection, &guard))) {
        return false;
    }
    uint32_t token;
    bool ok = check_heap(vm, frame, span, heap_iterator_open(&vm->heap, collection, &token));
    if (ok) {
        Fiber callback = {0};
        record_fiber_origin(&callback, vm->fiber);
        *result = (Value){.kind = VALUE_NIL};
        while (!vm->exit_requested) {
            bool available, matched = false;
            Value key, value;
            ok = check_heap(vm, frame, span, heap_iterator_next(&vm->heap, token, &available, &key, &value));
            if (!ok || !available) {
                break;
            }
            ok = call_collection_callback(vm, frame, &callback, predicate, &value, 1, &matched);
            if (ok && matched) {
                ok = check_heap(vm, frame, span, heap_check(&vm->heap, value));
            }
            if (!ok || matched) {
                if (ok && matched) {
                    *result = key;
                    value_retain(key);
                }
                break;
            }
        }
        ok = finish_collection_callback(vm, &callback, ok);
        heap_iterator_close(&vm->heap, token);
    }
    heap_unguard_collection(&vm->heap, &guard);
    return ok;
}

static bool sort_before(Vm *vm, const Frame *frame, Value array, size_t first, size_t second,
                        Fiber *fiber, const Slot *comparator, bool *before)
{
    Span span = active_span(frame);
    Value pair[2];
    if (!check_heap(vm, frame, span, heap_array_get(&vm->heap, array, first, &pair[0])) ||
        !check_heap(vm, frame, span, heap_array_get(&vm->heap, array, second, &pair[1]))) {
        return false;
    }
    if (comparator->bound) {
        return call_collection_callback(vm, frame, fiber, comparator->value, pair, 2, before);
    }
    if (value_type(pair[0]) == TYPE_STRING && value_type(pair[1]) == TYPE_STRING) {
        Text left = value_string_text(pair[0]), right = value_string_text(pair[1]);
        int order = memcmp(left.data, right.data, left.length < right.length ? left.length : right.length);
        *before = order < 0 || (!order && left.length < right.length);
        return true;
    }
    if (type_is_number(value_type(pair[0])) && type_is_number(value_type(pair[1]))) {
        Value result;
        const char *failure = value_binary(TOK_LT, pair[0], pair[1], &result);
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
        *before = result.as.boolean;
        return true;
    }
    return runtime_error(vm, frame, "sort requires numbers, strings, or an explicit comparator");
}

static bool sort_array(Vm *vm, const Frame *frame, Value array, const Slot *comparator)
{
    Span span = active_span(frame);
    if (heap_mutation_blocked(&vm->heap, array)) {
        return check_heap(vm, frame, span, HEAP_MUTATION_GUARDED);
    }
    if (comparator->bound && !check_collection_callback(vm, frame, comparator->value, 2)) {
        return false;
    }
    size_t count;
    if (!check_heap(vm, frame, span, heap_count(&vm->heap, array, &count))) {
        return false;
    }
    if (!count) {
        return true;
    }
    size_t *buffer = count <= SIZE_MAX / (2 * sizeof *buffer) ? malloc(2 * count * sizeof *buffer) : NULL;
    if (!buffer) {
        return vm_error(vm, frame, span, "BL0001", "cannot allocate array sort permutation");
    }
    HeapMutationGuard guard;
    if (!check_heap(vm, frame, span, heap_guard_collection(&vm->heap, array, &guard))) {
        free(buffer);
        return false;
    }
    Fiber callback = {0};
    if (comparator->bound) {
        record_fiber_origin(&callback, vm->fiber);
    }
    size_t *order = buffer, *scratch = buffer + count;
    for (size_t i = 0; i < count; ++i) {
        order[i] = i;
    }
    bool ok = true;
    for (size_t width = 1; width < count && ok && !vm->exit_requested; width *= 2) {
        for (size_t start = 0; start < count && ok && !vm->exit_requested;) {
            size_t middle = start + (width < count - start ? width : count - start);
            size_t end = middle + (width < count - middle ? width : count - middle);
            size_t left = start, right = middle;
            for (size_t output = start; output < end && ok && !vm->exit_requested; ++output) {
                bool before = left == middle;
                if (left < middle && right < end) {
                    ok = sort_before(vm, frame, array, order[right], order[left], &callback, comparator, &before);
                }
                if (ok) {
                    scratch[output] = before ? order[right++] : order[left++];
                }
            }
            start = end;
        }
        size_t *previous = order;
        order = scratch;
        scratch = previous;
    }
    if (comparator->bound) {
        ok = finish_collection_callback(vm, &callback, ok);
    }
    heap_unguard_collection(&vm->heap, &guard);
    if (ok && !vm->exit_requested) {
        ok = check_heap(vm, frame, span, heap_array_reorder(&vm->heap, array, order, count));
    }
    free(buffer);
    return ok;
}

typedef struct {
    Heap *heap;
    Value output;
    HeapStatus status;
    size_t count;
} GridOutput;

static bool grid_output_cell(void *context, int64_t x, int64_t y, double fraction)
{
    (void)fraction;
    GridOutput *output = context;
    if (output->count == GRID_GENERATION_LIMIT) {
        output->status = HEAP_TOO_LARGE;
        return false;
    }
    ++output->count;
    if (output->output.kind == VALUE_ARRAY) {
        output->status = heap_array_add(output->heap, output->output, value_vec2((double)x, (double)y), false);
    }
    return output->status == HEAP_OK;
}

static bool native_grid(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Value arguments[4];
    uint32_t parameter_count = natives[operation].parameter_count;
    for (uint32_t i = 0; i < parameter_count; ++i) {
        arguments[i] = args[i].value;
    }
    if (operation >= NATIVE_GRID_CELL_TO_WORLD && operation <= NATIVE_GRID_EUCLIDEAN) {
        const char *failure = grid_query(operation, arguments, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (operation == NATIVE_GRID_RECTANGLE && !args[2].bound) {
        arguments[2] = value_bool(true);
    }
    if (operation == NATIVE_GRID_NEIGHBORS && !args[1].bound) {
        arguments[1] = (Value){VALUE_ENUM, {.enumeration = {TYPE_GRID_CONNECTIVITY, GRID_CARDINAL}}};
    }
    Span span = active_span(frame);
    const Slot *destination = &args[parameter_count - 1];
    bool fresh = !destination->bound;
    if (!fresh) {
        Type type;
        if (!check_heap(vm, frame, span, heap_value_type(&vm->heap, destination->value, &type))) {
            return false;
        }
        Type element = types_element(&vm->heap.types, type);
        if (element != TYPE_VEC2 && element != TYPE_ANY) {
            return runtime_error(vm, frame, "grid output must be an array of vec2 or any");
        }
        if (heap_mutation_blocked(&vm->heap, destination->value)) {
            return check_heap(vm, frame, span, HEAP_MUTATION_GUARDED);
        }
    }
    GridOutput count = {0};
    const char *failure = grid_generate(operation, arguments, grid_output_cell, &count);
    if (failure) {
        return runtime_error(vm, frame, failure);
    }
    if (!check_heap(vm, frame, span, count.status)) {
        return false;
    }
    Value output = fresh ? (Value){0} : destination->value;
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = fresh ? heap_make_array(&vm->heap, TYPE_VEC2, 0, frame->id, site, &output) : HEAP_OK;
    if (!check_heap(vm, frame, span, status)) {
        return false;
    }
    status = heap_array_reserve(&vm->heap, output, count.count);
    if (status == HEAP_OK && !fresh) {
        status = heap_clear(&vm->heap, output);
    }
    GridOutput write = {.heap = &vm->heap, .output = output};
    if (status == HEAP_OK) {
        grid_generate(operation, arguments, grid_output_cell, &write);
        status = write.status;
    }
    if (status != HEAP_OK && fresh) {
        heap_free(&vm->heap, output);
    }
    *result = fresh ? output : heap_borrow(output);
    return check_heap(vm, frame, span, status);
}

static bool native_spatial(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    SpatialIndex *index;
    if (operation == NATIVE_SPATIAL_CREATE) {
        const char *error = spatial_create(&index);
        if (error) {
            return runtime_error(vm, frame, error);
        }
        HeapStatus status = heap_make_spatial_index(&vm->heap, index, frame->id, site, result);
        if (status != HEAP_OK) {
            spatial_destroy(index);
        }
        return check_heap(vm, frame, span, status);
    }
    if (!check_heap(vm, frame, span, heap_get_spatial_index(&vm->heap, args[0].value, &index))) {
        return false;
    }
    if (operation == NATIVE_SPATIAL_QUERY) {
        SpatialMatches matches;
        const char *error = spatial_query(index, args[1].value.as.rect, &matches);
        if (error) {
            return runtime_error(vm, frame, error);
        }
        HeapStatus status = heap_take_integers(&vm->heap, matches.data, matches.count, matches.capacity,
                                              frame->id, site, result);
        if (status != HEAP_OK) {
            free(matches.data);
        }
        return check_heap(vm, frame, span, status);
    }
    int64_t id = args[1].value.as.integer;
    if (operation == NATIVE_SPATIAL_REMOVE) {
        *result = value_bool(spatial_remove(index, id));
        return true;
    }
    Rect bounds = args[2].value.as.rect;
    bool changed;
    const char *error = operation == NATIVE_SPATIAL_INSERT ? spatial_insert(index, id, bounds, &changed) :
                         spatial_update(index, id, bounds, &changed);
    *result = value_bool(changed);
    return !error || runtime_error(vm, frame, error);
}

static bool native_enum_method(Vm *vm, const Frame *frame, NativeId operation, const Value *receiver,
                               const Slot *args, Value *result)
{
    if (!receiver || receiver->kind != VALUE_ENUM) {
        return runtime_error(vm, frame, "enum methods require an enum receiver");
    }
    Type type = receiver->as.enumeration.type;
    const Types *types = &vm->heap.types;
    const NativeEnum *native = native_enum(type);
    if (operation == NATIVE_ENUM_NAME) {
        int64_t integer = receiver->as.enumeration.integer;
        Text name = native ? native_enum_member_name(native, integer) : types_enum_member_name(types, type, integer);
        if (!name.length) {
            return runtime_error(vm, frame, "enum value has no declared member name");
        }
        *result = value_string(name);
        return true;
    }
    size_t count = native ? native->count : 0;
    const EnumMember *members = native ? NULL : types_enum_members(types, type, &count);
    if (operation == NATIVE_ENUM_CONTAINS) {
        Value target = args[0].value;
        if (value_type(target) == TYPE_STRING) {
            Text name = value_string_text(target);
            int64_t unused;
            if (native) {
                *result = value_bool(native_enum_member_value(native, name, &unused));
                return true;
            }
            for (size_t i = 0; i < count; ++i) {
                if (text_equal(members[i].name, name)) {
                    *result = value_bool(true);
                    return true;
                }
            }
        } else {
            int64_t integer;
            bool numeric = value_as_integer(target, &integer);
            if (target.kind == VALUE_ENUM && target.as.enumeration.type == type) {
                numeric = true;
                integer = target.as.enumeration.integer;
            }
            if (numeric) {
                Text name = native ? native_enum_member_name(native, integer) : types_enum_member_name(types, type, integer);
                *result = value_bool(name.length != 0);
                return true;
            }
        }
        *result = value_bool(false);
        return true;
    }
    Span span = active_span(frame);
    bool names = operation == NATIVE_ENUM_NAMES;
    AllocationSite site = {&frame->fn->module->source, span};
    HeapStatus status = heap_make_array(&vm->heap, names ? TYPE_STRING : type, 0, frame->id, site, result);
    if (status != HEAP_OK) {
        return check_heap(vm, frame, span, status);
    }
    status = heap_array_reserve(&vm->heap, *result, count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Text name = native ? native->names[i] : members[i].name;
        if (name.length) {
            Value item = names ? value_string(name) :
                (Value){VALUE_ENUM, {.enumeration = {type, native ? (int64_t)i : members[i].value}}};
            status = heap_array_add(&vm->heap, *result, item, false);
        }
    }
    if (status != HEAP_OK) {
        heap_free(&vm->heap, *result);
    }
    return check_heap(vm, frame, span, status);
}

static bool native_game_method(Vm *vm, const Frame *frame, NativeId operation, const Value *receiver,
                               const Slot *args, Value *result)
{
    if (operation == NATIVE_COLOR_FROM_HSV) {
        double hue = args[0].value.as.decimal, saturation = args[1].value.as.decimal, brightness = args[2].value.as.decimal;
        if (!isfinite(hue) || saturation < 0 || saturation > 1 || brightness < 0 || brightness > 1) {
            return runtime_error(vm, frame, "HSV requires a finite hue and saturation and value in 0..1");
        }
        uint8_t alpha = args[3].bound ? args[3].value.as.byte : UINT8_MAX;
        *result = (Value){VALUE_COLOR, {.color = color_from_hsv(hue, saturation, brightness, alpha)}};
        return true;
    }
    if (!receiver) {
        return runtime_error(vm, frame, "game value method requires a receiver");
    }
    if (operation >= NATIVE_VEC2_LENGTH_SQUARED && operation <= NATIVE_VEC2_REFLECT) {
        unsigned offset = (unsigned)(operation - NATIVE_VEC2_LENGTH_SQUARED);
        VectorMethod method = (VectorMethod)(VECTOR_LENGTH_SQUARED + offset);
        Value arguments[2] = {0};
        for (uint32_t i = 0; i < natives[operation].parameter_count; ++i) {
            arguments[i] = args[i].value;
        }
        const char *failure = vector_method_with_args(method, receiver->as.vec2, arguments, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (operation >= NATIVE_RECT_CENTER && operation <= NATIVE_RECT_GROW) {
        unsigned offset = (unsigned)(operation - NATIVE_RECT_CENTER);
        ValueKind kind = (ValueKind)(VALUE_RECT_CENTER_METHOD + offset);
        Value argument = operation == NATIVE_RECT_CENTER ? (Value){0} : args[0].value;
        const char *failure = rect_method(kind, receiver->as.rect, argument, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    uint32_t color = receiver->as.color;
    if (operation == NATIVE_COLOR_TO_HSV) {
        double brightness;
        Vec2 components = color_hue_saturation(color, &brightness);
        static const char *const keys[] = {"hue", "saturation", "value", "alpha"};
        Value items[] = {{VALUE_FLOAT, {.decimal = components.x}}, {VALUE_FLOAT, {.decimal = components.y}},
                         {VALUE_FLOAT, {.decimal = brightness}}, value_integer(color & UINT8_MAX)};
        return named_values(vm, frame, keys, items, sizeof items / sizeof *items, result);
    }
    if (operation == NATIVE_COLOR_LERP) {
        *result = (Value){VALUE_COLOR, {.color = color_lerp(color, args[0].value.as.color, args[1].value.as.decimal)}};
        return true;
    }
    double amount = args[0].value.as.decimal;
    if (amount < 0 || amount > 1) {
        return runtime_error(vm, frame, "color amount must be in 0..1");
    }
    uint32_t target = (operation == NATIVE_COLOR_LIGHTEN ? UINT32_C(0xffffff00) : 0) | (color & UINT8_MAX);
    *result = (Value){VALUE_COLOR, {.color = color_lerp(color, target, amount)}};
    return true;
}

static bool execute_fixed_native(Vm *vm, const Frame *frame, NativeId id, const Slot *args,
                                 Value *result, bool awaited, const Value *receiver)
{
    Span span = active_span(frame);
    if ((id >= NATIVE_MATH_DIV && id <= NATIVE_MATH_ATAN2) ||
        (id >= NATIVE_MATH_MIN && id <= NATIVE_MATH_MOVE_TOWARD_ANGLE)) {
        Value arguments[5];
        for (uint32_t i = 0; i < natives[id].parameter_count; ++i) {
            arguments[i] = args[i].value;
        }
        if (id == NATIVE_MATH_APPROXIMATELY && !args[2].bound) {
            arguments[2] = (Value){VALUE_FLOAT, {.decimal = 1.0e-9}};
        }
        const char *failure = math_apply(id, arguments, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (id >= NATIVE_GEOMETRY_POINT_RECT && id <= NATIVE_GEOMETRY_POLYGON_POLYGON) {
        Value arguments[4];
        for (uint32_t i = 0; i < natives[id].parameter_count; ++i) {
            arguments[i] = args[i].value;
        }
        bool hit;
        const char *failure = geometry_test(id, &vm->heap, arguments, &hit);
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
        *result = value_bool(hit);
        return true;
    }
    if (id >= NATIVE_RANDOM_SEED && id <= NATIVE_RANDOM_CREATE) {
        RandomState *generator = receiver ? heap_generator(&vm->heap, receiver->as.object.handle) : &vm->random;
        return generator ? native_random(vm, frame, id, args, generator, result) :
                           runtime_error(vm, frame, "random generator was destroyed");
    }
    if (id >= NATIVE_DICT_KEYS && id <= NATIVE_DICT_CONTAINS) {
        if (!receiver) {
            return runtime_error(vm, frame, "dictionary methods require a receiver");
        }
        if (id == NATIVE_DICT_CONTAINS) {
            bool present;
            if (!check_heap(vm, frame, span, heap_dict_contains(&vm->heap, *receiver, args[0].value, &present))) {
                return false;
            }
            *result = value_bool(present);
            return true;
        }
        AllocationSite site = {&frame->fn->module->source, span};
        return check_heap(vm, frame, span, heap_dict_entries(&vm->heap, *receiver, id == NATIVE_DICT_KEYS,
                                                           frame->id, site, result));
    }
    if (id == NATIVE_STRING_EQUALS) {
        if (!receiver) {
            return runtime_error(vm, frame, "string equals requires a receiver");
        }
        bool equal;
        const char *failure = string_equals(*receiver, args[0].value, args[1].bound && args[1].value.as.boolean, &equal);
        *result = value_bool(equal);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (id >= NATIVE_ENUM_NAME && id <= NATIVE_ENUM_CONTAINS) {
        return native_enum_method(vm, frame, id, receiver, args, result);
    }
    if (id >= NATIVE_VEC2_LENGTH_SQUARED && id <= NATIVE_COLOR_FROM_HSV) {
        return native_game_method(vm, frame, id, receiver, args, result);
    }
    if (id >= NATIVE_STATIC_VEC2_LENGTH && id <= NATIVE_STATIC_VEC2_ROTATED) {
        BoundVectorMethod method = {.vector = args[0].value.as.vec2,
                                    .method = (VectorMethod)(id - NATIVE_STATIC_VEC2_LENGTH)};
        Value argument = natives[id].parameter_count > 1 ? args[1].value : (Value){0};
        const char *failure = vector_method(method, argument, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (id >= NATIVE_STATIC_VEC2_LENGTH_SQUARED && id <= NATIVE_STATIC_COLOR_DARKEN) {
        return native_game_method(vm, frame, native_static_method_target(id), &args[0].value, args + 1, result);
    }
    if (id >= NATIVE_ARRAY_REVERSE && id <= NATIVE_ARRAY_SORT) {
        if (!receiver) {
            return runtime_error(vm, frame, "array methods require a receiver");
        }
        if (id == NATIVE_ARRAY_SORT) {
            return sort_array(vm, frame, *receiver, args);
        }
        if (id == NATIVE_ARRAY_REVERSE) {
            return check_heap(vm, frame, span, heap_array_reverse(&vm->heap, *receiver));
        }
        if (id == NATIVE_ARRAY_CONTAINS) {
            size_t position;
            if (!check_heap(vm, frame, span, heap_array_find(&vm->heap, *receiver, args[0].value, false, &position))) {
                return false;
            }
            *result = value_bool(position != SIZE_MAX);
            return true;
        }
        size_t start, length;
        AllocationSite site = {&frame->fn->module->source, span};
        if (id == NATIVE_ARRAY_RESIZE) {
            if (!array_index(args[0].value, &length)) {
                return runtime_error(vm, frame, "array size must be a nonnegative exact integer");
            }
            return check_heap(vm, frame, span, heap_array_resize(&vm->heap, *receiver, length, frame->id, site));
        }
        if (!array_index(args[0].value, &start) || !array_index(args[1].value, &length)) {
            return runtime_error(vm, frame, "array slice start and length must be nonnegative exact integers");
        }
        return check_heap(vm, frame, span, heap_array_slice(&vm->heap, *receiver, start, length, frame->id, site, result));
    }
    if (id == NATIVE_TEXT_UPPER || id == NATIVE_TEXT_LOWER || (id >= NATIVE_TEXT_TRIM && id <= NATIVE_TEXT_PAD_RIGHT)) {
        Value arguments[3] = {0};
        for (uint32_t i = 0; i < natives[id].parameter_count; ++i) {
            arguments[i] = args[i].value;
        }
        if ((id == NATIVE_TEXT_PAD_LEFT || id == NATIVE_TEXT_PAD_RIGHT) && !args[2].bound) {
            arguments[2] = value_string(text_from_cstr(" "));
        }
        AllocationSite site = {&frame->fn->module->source, span};
        const char *failure = text_apply(&vm->heap, id, arguments, frame->id, site, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    if (id >= NATIVE_NOISE_PERLIN && id <= NATIVE_NOISE_FRACTAL) {
        double x = args[0].value.as.decimal, y = args[1].value.as.decimal;
        double sample;
        const char *failure;
        if (id == NATIVE_NOISE_FRACTAL) {
            NativeId kind = args[2].bound ? (NativeId)(NATIVE_NOISE_PERLIN + args[2].value.as.enumeration.integer)
                                          : NATIVE_NOISE_PERLIN;
            uint64_t seed = args[3].bound ? (uint64_t)args[3].value.as.integer : 0;
            int64_t octaves = args[4].bound ? args[4].value.as.integer : 4;
            double lacunarity = args[5].bound ? args[5].value.as.decimal : 2.0;
            double gain = args[6].bound ? args[6].value.as.decimal : 0.5;
            failure = noise_fractal(kind, x, y, seed, octaves, lacunarity, gain, &sample);
        } else {
            uint64_t seed = args[2].bound ? (uint64_t)args[2].value.as.integer : 0;
            failure = noise_sample(id, x, y, seed, &sample);
        }
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
        *result = (Value){VALUE_FLOAT, {.decimal = sample}};
        return true;
    }
    if (id >= NATIVE_EASE_LINEAR && id <= NATIVE_EASE_IN_OUT_ELASTIC) {
        *result = (Value){VALUE_FLOAT, {.decimal = easing_sample(id, args[0].value.as.decimal)}};
        return true;
    }
    if (id >= NATIVE_PATH_NORMALIZE && id <= NATIVE_PATH_RESOLVE) {
        return native_path(vm, frame, id, args, result);
    }
    if (id >= NATIVE_FS_OPEN && id <= NATIVE_FS_USERDATA) {
        return native_fs(vm, frame, id, args, result);
    }
    if (id >= NATIVE_BINARY_CREATE && id <= NATIVE_BINARY_WRITE_F64) {
        return native_binary(vm, frame, id, args, result);
    }
    if (id >= NATIVE_BINARY_ENCODE && id <= NATIVE_BINARY_LOAD) {
        return native_save(vm, frame, id, args, result);
    }
    if (id >= NATIVE_BINARY_CHECKED && id <= NATIVE_CHECKED_SAVE) {
        return native_checked_binary(vm, frame, id, args, receiver, result);
    }
    if (id >= NATIVE_SPATIAL_CREATE && id <= NATIVE_SPATIAL_QUERY) {
        return native_spatial(vm, frame, id, args, result);
    }
    if (id == NATIVE_COMPRESS_ENCODE || id == NATIVE_COMPRESS_DECODE) {
        return native_compression(vm, frame, id, args, result);
    }
    if (id >= NATIVE_ARCHIVE_CREATE && id <= NATIVE_ARCHIVE_UNMOUNT) {
        return native_archive(vm, frame, id, args, result);
    }
    if (id >= NATIVE_DATE_NOW && id <= NATIVE_DATE_MONTH_DAYS) {
        return native_date(vm, frame, id, args, result);
    }
    if (id >= NATIVE_TIME_DELTA && id <= NATIVE_TIME_SET_SCALE) {
        return native_clock(vm, frame, id, args, result);
    }
    if (id >= NATIVE_TIME_TIMER && id <= NATIVE_TIME_REPEAT) {
        return native_timer(vm, frame, id, args, result);
    }
    if (id >= NATIVE_SYSTEM_PLATFORM && id <= NATIVE_SYSTEM_SCREENSHOT) {
        return native_system(vm, frame, id, args, result);
    }
    if (id == NATIVE_SYSTEM_HAS_FEATURE || id == NATIVE_SYSTEM_FEATURES) {
        return native_system_features(vm, frame, id, args, result);
    }
    if (id >= NATIVE_SYSTEM_OPEN_FILE && id <= NATIVE_SYSTEM_CONFIRM) {
        return native_dialog(vm, frame, id, args, awaited);
    }
    if (id >= NATIVE_SYSTEM_START_INSTANCE && id <= NATIVE_SYSTEM_STOP_INSTANCE) {
        return native_instance(vm, frame, id, args, result);
    }
    if ((id >= NATIVE_WINDOW_CREATE && id <= NATIVE_WINDOW_SET_FILTER) ||
        (id >= NATIVE_WINDOW_GET_SCALE && id <= NATIVE_WINDOW_GET_FPS_CAP) ||
        id == NATIVE_V3_WINDOW_CREATE || id == NATIVE_V3_WINDOW_SET_VIEWPORT) {
        return native_window(vm, frame, id, args, result);
    }
    if (id >= NATIVE_MONITOR_COUNT && id <= NATIVE_MONITOR_EVENTS) {
        return native_monitor(vm, frame, id, args, result);
    }
    if (id >= NATIVE_DRAW_CLEAR && id <= NATIVE_DRAW_TEXT) {
        return native_draw(vm, frame, id, args);
    }
    if (id >= NATIVE_IMAGE_CREATE && id <= NATIVE_IMAGE_PALETTE) {
        return native_image(vm, frame, id, args, result);
    }
    if (id >= NATIVE_CANVAS_CREATE && id <= NATIVE_CANVAS_TO_IMAGE) {
        return native_canvas(vm, frame, id, args, result);
    }
    if (id >= NATIVE_CAMERA_CREATE && id <= NATIVE_CAMERA_MOUSE) {
        return native_camera(vm, frame, id, args, result);
    }
    if ((id >= NATIVE_FONT_DEFAULT && id <= NATIVE_FONT_MEASURE) ||
        id == NATIVE_FONT_HAS_GLYPH || id == NATIVE_FONT_METRICS ||
        id == NATIVE_FONT_CREATE || id == NATIVE_FONT_FROM_IMAGE || id == NATIVE_FONT_TEXTURE_CELLS) {
        return native_font(vm, frame, id, args, result);
    }
    if (id >= NATIVE_BLIT_PUSH_RECT && id <= NATIVE_BLIT_CLEAR_CLIPS) {
        return native_blit(vm, frame, id, args);
    }
    if (id >= NATIVE_BLIT_PALETTE && id <= NATIVE_BLIT_QUANTIZE) {
        return native_palette(vm, frame, id, args, result);
    }
    if (id == NATIVE_BLIT_BLEND) {
        const char *failure = graphics_set_blend(vm->graphics, (GpuBlend)args[0].value.as.enumeration.integer);
        return !failure || vm_error(vm, frame, span, "BL5001", "blit.blend: %s", failure);
    }
    if (id >= NATIVE_BLIT_GRADIENT && id <= NATIVE_BLIT_MESH) {
        return native_texture(vm, frame, id, args);
    }
    if (id >= NATIVE_BLIT_PIXELATE && id <= NATIVE_BLIT_TRAIL) {
        return native_texture_filter(vm, frame, id, args);
    }
    if (id >= NATIVE_PHYSICS_WORLD && id <= NATIVE_PHYSICS_ADD_CHAIN) {
        return native_physics(vm, frame, id, args, result);
    }
    if (id >= NATIVE_PHYSICS_RAYCAST && id <= NATIVE_PHYSICS_OVERLAP_CAPSULE) {
        return native_physics_query(vm, frame, id, args, result);
    }
    if (id == NATIVE_PHYSICS_DEBUG_DRAW) {
        PhysicsWorld *world;
        if (!physics_select_world(vm, frame, id, args, &world) || !apply_draw_camera(vm, frame)) {
            return false;
        }
        const uint32_t *color = NULL;
        if (args[1].bound && args[1].value.kind != VALUE_NIL) {
            if (args[1].value.kind != VALUE_COLOR) {
                return physics_failure(vm, frame, id, "expected a color or nil");
            }
            color = &args[1].value.as.color;
        }
        return physics_failure(vm, frame, id, physics_debug_draw(world, vm->graphics, color,
                               args[2].bound && args[2].value.as.boolean, args[3].bound && args[3].value.as.boolean));
    }
    if (id >= NATIVE_PHYSICS_JOINT && id <= NATIVE_PHYSICS_SET_JOINT_LENGTH) {
        return native_physics_joint(vm, frame, id, args, result);
    }
    if (id == NATIVE_PHYSICS_CONTACT_ENTER || id == NATIVE_PHYSICS_CONTACT_EXIT) {
        static const ParameterInfo parameters[] = {
            {.name = {"other", 5}, .type = TYPE_PHYSICS_BODY}, {.name = {"sensor", 6}, .type = TYPE_BOOL},
        };
        static const SignalInfo contacts[] = {
            {.name = {"contact_enter", 13}, .parameters = parameters, .count = 2},
            {.name = {"contact_exit", 12}, .parameters = parameters, .count = 2},
        };
        PhysicsBody *body;
        if (!check_heap(vm, frame, span, heap_get_physics_body(&vm->heap, args[0].value, &body))) {
            return false;
        }
        if (!physics_body_is_live(body)) {
            return physics_failure(vm, frame, id, "physics world has been freed");
        }
        bool ending = id == NATIVE_PHYSICS_CONTACT_EXIT;
        AllocationSite site = {&frame->fn->module->source, span};
        HeapStatus status = heap_physics_contact_signal(&vm->heap, args[0].value, ending, &contacts[ending],
                                                        frame->id, site, result);
        return check_heap(vm, frame, span, status);
    }
    if (id == NATIVE_PHYSICS_ONE_WAY) {
        PhysicsBody *body;
        if (!check_heap(vm, frame, span, heap_get_physics_body(&vm->heap, args[0].value, &body))) {
            return false;
        }
        Vec2 normal = args[1].bound ? args[1].value.as.vec2 : (Vec2){0, -1};
        return physics_failure(vm, frame, id,
                               physics_body_one_way(body, normal, !args[2].bound || args[2].value.as.boolean));
    }
    if (id == NATIVE_PHYSICS_MOVE_AND_SLIDE) {
        return native_physics_move(vm, frame, args, result);
    }
    if (id >= NATIVE_AUDIO_START && id <= NATIVE_AUDIO_RENDER) {
        return native_audio(vm, frame, id, args, result);
    }
    if ((id >= NATIVE_INPUT_KEY_DOWN && id <= NATIVE_INPUT_CANCEL_CAPTURE) || id == NATIVE_INPUT_MOUSE_CANCELED) {
        return native_input(vm, frame, id, args, result);
    }
    if (id >= NATIVE_ANIMATION_CREATE && id <= NATIVE_ANIMATION_SET_PROGRESS) {
        return native_animation(vm, frame, id, args, result);
    }
    if (id >= NATIVE_ANIMATION_SEQUENCE && id <= NATIVE_ANIMATION_SPEED) {
        return native_animation_edit(vm, frame, id, args, result);
    }
    if (id >= NATIVE_TWEEN_PROPERTY && id <= NATIVE_TWEEN_FINISHED) {
        return native_tween(vm, frame, id, args, result);
    }
    if ((id >= NATIVE_TILEMAP_CREATE && id <= NATIVE_TILEMAP_DIRTY_REGION) || id == NATIVE_TILEMAP_RAYCAST) {
        return native_tilemap(vm, frame, id, args, result);
    }
    if (id == NATIVE_GRID_LINE || (id >= NATIVE_GRID_CELL_TO_WORLD && id <= NATIVE_GRID_OCCUPIED_CELLS)) {
        return native_grid(vm, frame, id, args, result);
    }
    if (id >= NATIVE_PATHFINDING_GRID && id <= NATIVE_PATHFINDING_REACHABLE) {
        return native_pathfinding(vm, frame, id, args, result);
    }
    if (id >= NATIVE_PARTICLES_CREATE && id <= NATIVE_PARTICLES_TRAIL) {
        return native_particles(vm, frame, id, args, result);
    }
    if (id == NATIVE_UI_ANIMATEDIMAGE) return native_ui_animatedimage(vm, frame, args, result);
    if (id == NATIVE_UI_ANIMATOR) return native_ui_get_animator(vm, frame, args, result);
    if (id == NATIVE_UI_COLORPICKER_MODES) {
        UiNode *node;
        if (!check_heap(vm, frame, active_span(frame), heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        const char *failure = ui_enable_color_picker_modes(node, &vm->color_picker_mode);
        return !failure || ui_failure(vm, frame, id, failure);
    }
    if (id == NATIVE_UI_COLORPICKER_MODE) {
        static const char *const names[] = {"rgba255", "rgba1", "hsv", "hsl"};
        if (args[0].bound) {
            unsigned mode = 0;
            Text name = value_string_text(args[0].value);
            while (mode < UI_PICKER_MODE_COUNT && !text_equal(name, text_from_cstr(names[mode]))) ++mode;
            if (mode == UI_PICKER_MODE_COUNT) return ui_failure(vm, frame, id, "expected rgba255, rgba1, hsv or hsl");
            vm->color_picker_mode = (UiPickerMode)mode;
        }
        *result = value_string(text_from_cstr(names[vm->color_picker_mode]));
        return true;
    }
    if (natives[id].result == TYPE_UI_NODE) {
        UiKind control = ui_control_from_constructor(id);
        if (control == UI_FILEDIALOG) return native_ui_filedialog(vm, frame, args, result);
        if (control != UI_CONTROL_COUNT) {
            if (control == UI_LABEL || ui_control_specs[control].children != UI_CHILD_FREE)
                return native_ui_create(vm, frame, id, args, result);
            return native_ui_control(vm, frame, id, args, result);
        }
    }
    if (id >= NATIVE_UI_PANEL && id <= NATIVE_UI_SET_THEME) {
        return native_ui(vm, frame, id, args, result);
    }
    if (id == NATIVE_V3_UI_SET_TEXT) {
        return native_ui(vm, frame, NATIVE_UI_SET_TEXT, args, result);
    }
    if ((id >= NATIVE_SCENE_ADD && id <= NATIVE_SCENE_TRANSITION) || id == NATIVE_SCENE_GET) {
        return native_scene(vm, frame, id, args, result);
    }
    if ((id >= NATIVE_XPACK_MOUNT && id <= NATIVE_XPACK_ADD_SCENE) ||
        id == NATIVE_XPACK_INSPECT || id == NATIVE_XPACK_MOUNTED) {
        return native_xpack(vm, frame, id, args, result);
    }
    if (id >= NATIVE_STEAM_INIT && id <= NATIVE_STEAM_INPUT_STOP) {
        return native_steam(vm, frame, id, args, result);
    }
#ifdef BLIT_ENABLE_LOCALE
    if ((id >= NATIVE_LOCALE_LOAD && id <= NATIVE_LOCALE_UNBIND) ||
        id == NATIVE_LOCALE_LANGUAGES || id == NATIVE_LOCALE_HAS_TEXT) {
        return native_locale(vm, frame, id, args, result);
    }
#endif
    if ((id >= NATIVE_NET_SERVER && id <= NATIVE_NET_REJECTED) || id == NATIVE_NET_PEERS) {
        return native_net(vm, frame, id, args, result);
    }
    if (id >= NATIVE_RPC_REGISTER && id <= NATIVE_RPC_BROADCAST) {
        return native_rpc(vm, frame, id, args, result, awaited);
    }
    if (id >= NATIVE_TCP_LISTEN && id <= NATIVE_SOCKET_PEER) {
        return native_socket(vm, frame, id, args, result);
    }
    if (id >= NATIVE_HTTP_START && id <= NATIVE_WS_CLOSE) {
        return native_web(vm, frame, id, args, result);
    }
    switch (id) {
    case NATIVE_RESOURCE_VALID:
        *result = value_bool(resource_valid(&vm->heap, vm->audio, args[0].value));
        return true;
    case NATIVE_RESOURCE_INFO:
        return native_resource_info(vm, frame, args[0].value, result);
    case NATIVE_RESOURCE_PRELOAD: return native_preload(vm, frame, args, result);
    case NATIVE_RESOURCE_TAKE_PRELOADED: return native_take_preloaded(vm, frame, args, result);
    case NATIVE_RESOURCE_WATCH: return native_resource_watch(vm, frame, args);
    case NATIVE_RESOURCE_UNWATCH: *result = value_bool(asset_watch_remove(&vm->watches, args[0].value)); return true;
    case NATIVE_RUNTIME_MEASURE:
        runtime_measure(vm, !args[0].bound || args[0].value.as.boolean);
        return true;
    case NATIVE_RUNTIME_STATS:
        return runtime_snapshot(vm, frame, result);
    case NATIVE_DEBUG_DRAW_CAMERA: case NATIVE_DEBUG_DRAW_NAVIGATION:
    case NATIVE_DEBUG_DRAW_TILE_COLLISION: case NATIVE_DEBUG_DRAW_ENTITIES:
        return native_debug_draw(vm, frame, id, args);
    case NATIVE_DEBUG_DRAW_PERFORMANCE:
        return draw_performance(vm, frame, args[0].bound ? args[0].value.as.vec2 : (Vec2){8, 8});
    case NATIVE_TEST_RUN: return register_test(vm, frame, args);
    case NATIVE_JSON_PARSE: {
        Text text = value_string_text(args[0].value);
        AllocationSite site = {&frame->fn->module->source, span};
        size_t offset;
        const char *failure = json_parse(&vm->heap, text, frame->id, site, result, &offset);
        return !failure || vm_error(vm, frame, span, "BL5001", "json.parse at byte %zu: %s", offset, failure);
    }
    case NATIVE_JSON_ENCODE: {
        const char *failure = json_encode(&vm->heap, args[0].value, result);
        return !failure || vm_error(vm, frame, span, "BL5001", "json.encode: %s", failure);
    }
    case NATIVE_ASSERT:
        if (!args[0].value.as.boolean) {
            Value message = args[1].bound ? args[1].value :
                                           value_string(text_from_cstr("assertion failed"));
            return raise_string(vm, frame, message);
        }
        return true;
    case NATIVE_VALUE_COUNT:
        if (value_is_managed(args[0].value)) {
            size_t count;
            if (!check_heap(vm, frame, span, heap_count(&vm->heap, args[0].value, &count))) {
                return false;
            }
            *result = value_integer((int64_t)count);
            return true;
        }
        if (value_type(args[0].value) == TYPE_STRING) {
            const char *failure = string_count(args[0].value, result);
            return !failure || runtime_error(vm, frame, failure);
        }
        return runtime_error(vm, frame, "count requires a collection or string");
    case NATIVE_GET:
        return index_value(vm, frame, args[0].value, args[1].value,
                           args[2].bound ? &args[2].value : NULL, result);
    case NATIVE_SET: return set_index(vm, frame, args[0].value, args[1].value, args[2].value);
    case NATIVE_ADD: {
        if (args[0].value.kind == VALUE_DICT) {
            return set_index(vm, frame, args[0].value, args[1].value, args[2].value);
        }
        bool adopt = !args[2].bound || args[2].value.as.boolean;
        size_t position;
        if (!args[3].bound) {
            return check_heap(vm, frame, span, heap_array_add(&vm->heap, args[0].value, args[1].value, adopt));
        }
        if (!array_index(args[3].value, &position)) {
            return runtime_error(vm, frame, "array index must be a nonnegative exact integer");
        }
        return check_heap(vm, frame, span, heap_array_insert(&vm->heap, args[0].value, position, args[1].value, adopt));
    }
    case NATIVE_REMOVE: return native_remove(vm, frame, args, result);
    case NATIVE_CLEAR:
        return check_heap(vm, frame, span, heap_clear(&vm->heap, args[0].value));
    case NATIVE_FREE:
        if (!check_heap(vm, frame, span, heap_free(&vm->heap, args[0].value))) {
            return false;
        }
        if (vm->ui.editor.generation && !heap_ui_node(&vm->heap, vm->ui.editor)) {
            const char *failure = update_ui_ime(vm);
            if (failure) {
                return runtime_error(vm, frame, failure);
            }
        }
        return true;
    case NATIVE_FIND:
        if (args[1].bound == args[2].bound) {
            return runtime_error(vm, frame, "find requires a value or a predicate");
        }
        if (args[2].bound) {
            return find_with_predicate(vm, frame, args[0].value, args[2].value, result);
        }
        if (!check_heap(vm, frame, span, heap_find(&vm->heap, args[0].value, args[1].value, result))) {
            return false;
        }
        value_retain(*result);
        return true;
    case NATIVE_COPY:
        return check_heap(vm, frame, span, heap_copy(&vm->heap, args[0].value,
            args[1].bound && args[1].value.as.boolean, frame->id,
            (AllocationSite){&frame->fn->module->source, span}, result));
    case NATIVE_TYPE: {
        Type type;
        if (!check_heap(vm, frame, span, heap_value_type(&vm->heap, args[0].value, &type))) {
            return false;
        }
        *result = value_string(text_from_cstr(types_name(&vm->heap.types, type)));
        return true;
    }
    case NATIVE_CONVERT: {
        if (receiver) {
            Type type = receiver->as.enumeration.type;
            const char *failure = native_convert_enum(&vm->heap.types, type, args[0].value, result);
            return !failure || vm_error(vm, frame, span, "BL5001", "%s for enum %s",
                                        failure, types_name(&vm->heap.types, type));
        }
        const char *failure = value_convert(args[0].value, value_string_text(args[1].value), result);
        return !failure || runtime_error(vm, frame, failure);
    }
    case NATIVE_CREATE: return native_create(vm, frame, args, result);
    case NATIVE_COLOR:
        *result = value_color(args[0].value.as.byte, args[1].value.as.byte, args[2].value.as.byte,
                              args[3].bound ? args[3].value.as.byte : UINT8_MAX);
        return true;
    case NATIVE_INPUT_DROPPED_FILES: return native_dropped_files(vm, frame, result);
    case NATIVE_UI_SELECT_ON_FOCUS: case NATIVE_UI_SET_CHOICES:
    case NATIVE_UI_GET_PROPERTY: case NATIVE_UI_SET_PROPERTY: case NATIVE_UI_ENUM_VALUE: case NATIVE_UI_COMPONENT_SIGNAL:
        return native_ui(vm, frame, id, args, result);
    case NATIVE_UI_CONTROL_INFO: return native_ui_control_info(vm, frame, args, result);
    case NATIVE_UI_CONTROLS: return native_ui_controls(vm, frame, result);
    case NATIVE_UI_THEME_INFO: return native_ui_theme_info(vm, frame, result);
    case NATIVE_UI_ASSET_REVISION: return native_ui_asset_revision(vm, frame, args, result);
    case NATIVE_UI_SET_VIEWPORT: case NATIVE_UI_RESET_VIEWPORT: {
        if (vm->ui_row_building) return ui_failure(vm, frame, id, "a row factory cannot change the UI viewport");
        if (id == NATIVE_UI_RESET_VIEWPORT) {
            graphics_reset_ui_viewport(vm->graphics);
            return true;
        }
        int width, height;
        if (!nonnegative_int_pair(args, &width, &height))
            return ui_failure(vm, frame, id, "UI viewport dimensions exceed the supported range");
        ViewportFilter filter = args[3].bound ? (ViewportFilter)args[3].value.as.enumeration.integer : VIEWPORT_FILTER_NEAREST;
        return ui_failure(vm, frame, id, graphics_set_ui_viewport(vm->graphics, width, height, window_scale(&args[2], false),
                                                                  args[3].bound ? &filter : NULL));
    }
    case NATIVE_UI_BLUEPRINT: case NATIVE_UI_INSTANTIATE: case NATIVE_UI_LOAD:
        return native_ui_blueprint(vm, frame, id, args, result);
    case NATIVE_UI_READ_BLUEPRINT: case NATIVE_UI_SAVE_BLUEPRINT: case NATIVE_UI_PREVIEW_BLUEPRINT: case NATIVE_UI_CHECK_BLUEPRINT:
        return native_ui_author_blueprint(vm, frame, id, args, result);
    case NATIVE_UI_OPEN_PROJECT: case NATIVE_UI_SAVE_PROJECT: case NATIVE_UI_PROJECT_ASSETS: case NATIVE_UI_REBUILD_PROJECT:
        return native_ui_workspace(vm, frame, id, args, result);
    case NATIVE_UI_READ_DEFINITIONS: case NATIVE_UI_SAVE_DEFINITIONS:
        return native_ui_definitions(vm, frame, id, args, result);
    case NATIVE_UI_LOAD_THEME: case NATIVE_UI_READ_THEME: case NATIVE_UI_SAVE_THEME: case NATIVE_UI_PREVIEW_THEME:
        return native_ui_theme_asset(vm, frame, id, args, result);
    case NATIVE_UI_CONTROL_ACCEPTS: {
        int64_t parent = args[0].value.as.enumeration.integer, child = args[1].value.as.enumeration.integer;
        *result = value_bool(parent >= 0 && parent < UI_CONTROL_COUNT && child >= 0 && child < UI_CONTROL_COUNT &&
                             ui_controls_accept_child((UiKind)parent, (UiKind)child, true));
        return true;
    }
    case NATIVE_UI_FILE_DIALOG_LOCATION: case NATIVE_UI_SET_FILE_DIALOG_LOCATION: case NATIVE_UI_SET_TOOLTIP:
    case NATIVE_UI_SCROLL_LIMIT: case NATIVE_UI_GET_TOOLTIP:
        return native_ui(vm, frame, id, args, result);
    case NATIVE_UI_DRAG_SOURCE: case NATIVE_UI_DROP_TARGET: case NATIVE_UI_START_DRAG:
    case NATIVE_UI_DROP_AT: case NATIVE_UI_CANCEL_DRAG: case NATIVE_UI_DRAGGING:
        return native_ui_drag(vm, frame, id, args, result);
    case NATIVE_UI_COLLECTION_DROP_TARGET: case NATIVE_UI_CAN_MOVE_ITEM: case NATIVE_UI_MOVE_ITEM:
        return native_ui_items(vm, frame, id, args, result);
    case NATIVE_UI_OPEN_POPUP: case NATIVE_UI_CLOSE_POPUP: case NATIVE_UI_POPUP_OPEN:
        return native_ui_overlay(vm, frame, id, args, result);
    case NATIVE_UI_ITEM_ROW:
    case NATIVE_UI_SET_ITEMS: case NATIVE_UI_ITEM_SELECTION: case NATIVE_UI_SELECT_ITEM: case NATIVE_UI_SET_ITEM:
    case NATIVE_UI_ITEM_EXPANDED: case NATIVE_UI_SET_ITEM_EXPANDED: case NATIVE_UI_MOVE_TREE_ITEM: case NATIVE_UI_TREE_DROP_TARGET: case NATIVE_UI_SET_ITEM_TEMPLATE: case NATIVE_UI_INVALIDATE_ITEM:
        return native_ui_items(vm, frame, id, args, result);
    case NATIVE_UI_RANGE_STYLE: case NATIVE_UI_TOGGLE: case NATIVE_UI_SET_IMAGE_MODE: {
        UiNode *node;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        if (id == NATIVE_UI_SET_IMAGE_MODE) {
            return ui_failure(vm, frame, id, ui_set_image_mode(node, (UiImageMode)args[1].value.as.enumeration.integer));
        }
        if (id == NATIVE_UI_TOGGLE) {
            Text group = args[2].bound ? value_string_text(args[2].value) : (Text){0};
            if (!valid_utf8(group)) return ui_failure(vm, frame, id, "toggle group must be UTF-8");
            return ui_failure(vm, frame, id, ui_configure_toggle(node, !args[1].bound || args[1].value.as.boolean, group));
        }
        UiRangeStyle style = ui_range_style(node);
        if (args[1].bound) style.axis = (UiAxis)args[1].value.as.enumeration.integer;
        if (args[2].bound) style.reversed = args[2].value.as.boolean;
        if (args[3].bound) style.page = args[3].value.as.decimal;
        if (args[4].bound) style.arrows = args[4].value.as.boolean;
        return ui_failure(vm, frame, id, ui_set_range_style(node, style));
    }
    case NATIVE_UI_SET_CANVAS: {
        UiNode *node;
        Canvas *canvas = NULL;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        if (args[1].value.kind != VALUE_NIL &&
            !check_heap(vm, frame, span, heap_get_canvas(&vm->heap, args[1].value, &canvas))) return false;
        bool stretch = args[2].bound ? args[2].value.as.boolean : ui_canvas_stretch_default(node);
        return ui_failure(vm, frame, id, ui_set_canvas(node, canvas, stretch));
    }
    case NATIVE_UI_CANVAS_BOUNDS: {
        UiNode *node;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        if (ui_kind(node) != UI_CANVASVIEW) return ui_failure(vm, frame, id, "canvas bounds require a canvas view");
        Rect bounds = {0};
        Vec2 scale;
        ui_canvas_destination(node, &bounds, &scale);
        *result = (Value){.kind = VALUE_RECT, .as.rect = bounds};
        return true;
    }
    case NATIVE_UI_SET_CANVAS_TRANSFORM: {
        UiNode *node;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        double zoom = args[1].bound ? args[1].value.as.decimal : 1;
        Vec2 pan = args[2].bound ? args[2].value.as.vec2 : (Vec2){0};
        return ui_failure(vm, frame, id, ui_set_canvas_transform(node, zoom, pan));
    }
    case NATIVE_UI_LAYOUT_INFO: case NATIVE_UI_VISIBLE_BOUNDS: case NATIVE_UI_ALIGNMENT_GUIDES: {
        UiNode *node, *preview_overlay = NULL;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        const Slot *sample = &args[id == NATIVE_UI_ALIGNMENT_GUIDES ? 2 : 1];
        if (sample->bound && sample->value.kind != VALUE_NIL) {
            if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, sample->value, &preview_overlay))) return false;
            if (!ui_overlay_kind(ui_kind(preview_overlay)) || ui_root(preview_overlay) != ui_root(node))
                return ui_failure(vm, frame, id, "preview overlay must be a retained overlay in the same UI tree");
        }
        if (id == NATIVE_UI_VISIBLE_BOUNDS) {
            *result = (Value){VALUE_RECT, {.rect = ui_visible_bounds(node, preview_overlay)}};
            return true;
        }
        if (id == NATIVE_UI_ALIGNMENT_GUIDES) {
            Vec2 tolerance = args[1].bound ? args[1].value.as.vec2 : (Vec2){1, 1};
            if (!isfinite(tolerance.x) || !isfinite(tolerance.y) || tolerance.x < 0 || tolerance.y < 0)
                return ui_failure(vm, frame, id, "alignment tolerance must have finite nonnegative components");
            Rect guides[UI_ALIGNMENT_GUIDE_LIMIT];
            size_t count = ui_alignment_guides(node, tolerance, preview_overlay, guides);
            AllocationSite site = {&frame->fn->module->source, span};
            HeapStatus status = heap_make_array(&vm->heap, TYPE_RECT, 0, frame->id, site, result);
            if (status != HEAP_OK) return check_heap(vm, frame, span, status);
            for (size_t i = 0; i < count && status == HEAP_OK; ++i)
                status = heap_array_add(&vm->heap, *result, (Value){VALUE_RECT, {.rect = guides[i]}}, false);
            if (status != HEAP_OK) heap_free(&vm->heap, *result);
            return check_heap(vm, frame, span, status);
        }
        UiLayoutDetails info = ui_layout_details(node, preview_overlay);
        UiStyle style = ui_style(node);
        const char *fields[] = {"bounds", "content", "margin_bounds", "visible_bounds", "size", "minimum", "maximum",
                                "alignment", "anchor", "offset", "independent_position", "visible", "enabled", "previewable"};
        Value values[] = {{VALUE_RECT, {.rect = info.bounds}}, {VALUE_RECT, {.rect = info.content}},
                          {VALUE_RECT, {.rect = info.margin_bounds}}, {VALUE_RECT, {.rect = info.visible_bounds}},
                          value_vec2(info.size.x, info.size.y), value_vec2(info.minimum.x, info.minimum.y),
                          value_vec2(info.maximum.x, info.maximum.y), value_vec2(info.alignment.x, info.alignment.y),
                          info.has_anchor ? value_vec2(info.anchor.x, info.anchor.y) : (Value){.kind = VALUE_NIL},
                          value_vec2(info.offset.x, info.offset.y), value_bool(info.independent_position),
                          value_bool(style.visible), value_bool(style.enabled), value_bool(ui_overlay_previewable(node))};
        return named_values(vm, frame, fields, values, sizeof fields / sizeof *fields, result);
    }
    case NATIVE_UI_PICK: {
        UiNode *root, *node, *sample = NULL;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &root))) return false;
        if (args[2].bound && args[2].value.kind != VALUE_NIL) {
            if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[2].value, &sample))) return false;
            if (!ui_overlay_kind(ui_kind(sample)) || ui_root(sample) != root)
                return ui_failure(vm, frame, id, "preview overlay must be a retained overlay in the same UI tree");
            if (!ui_overlay_previewable(sample)) {
                *result = (Value){.kind = VALUE_NIL};
                return true;
            }
        }
        Rect viewport = ui_bounds(root);
        if (args[3].bound) viewport = args[3].value.as.rect;
        else if (sample || object_handle_equal(vm->ui.root, ui_handle(root))) viewport = visible_ui_viewport(vm, root);
        const char *failure = ui_pick(&vm->ui, root, sample, args[1].value.as.vec2, viewport, resolve_ui_node, &vm->heap, &node);
        if (failure) return ui_failure(vm, frame, id, failure);
        *result = node ? heap_ui_ref(node) : (Value){.kind = VALUE_NIL};
        return true;
    }
    case NATIVE_UI_SPLIT_POSITION: case NATIVE_UI_SET_SPLIT_POSITION: {
        UiNode *node;
        if (!check_heap(vm, frame, span, heap_get_ui(&vm->heap, args[0].value, &node))) return false;
        if (id == NATIVE_UI_SET_SPLIT_POSITION) {
            return ui_failure(vm, frame, id, ui_set_split(node, args[1].value.as.decimal));
        }
        if (!ui_is_split(node)) return ui_failure(vm, frame, id, "position requires a split panel");
        *result = (Value){VALUE_FLOAT, {.decimal = ui_layout_options(node).split}};
        return true;
    }
    case NATIVE_UI_SKIN_PART: case NATIVE_UI_THEME_SKIN_PART: case NATIVE_UI_SET_VARIATION:
        return native_ui_component_skin(vm, frame, id, args);
    case NATIVE_NINEPATCH: {
        Ninepatch patch = {
            .source = args[0].value.as.rect, .borders = args[1].value.as.rect,
            .mode = args[2].bound ? (PatchMode)args[2].value.as.enumeration.integer : PATCH_NINE,
            .edges = args[3].bound ? (PatchFill)args[3].value.as.enumeration.integer : PATCH_STRETCH,
            .center = args[4].bound ? (PatchFill)args[4].value.as.enumeration.integer : PATCH_STRETCH,
        };
        const char *failure = value_ninepatch(patch, result);
        return !failure || runtime_error(vm, frame, failure);
    }
    case NATIVE_BLIT_PATCH: {
        TextureSource source = {0};
        if (!apply_draw_camera(vm, frame) || !texture_source(vm, frame, args[0].value, &source)) {
            return false;
        }
        PatchDraw draw = {
            .bounds = args[2].value.as.rect,
            .tint = args[3].bound ? args[3].value.as.color : UINT32_MAX,
            .origin = args[4].bound ? args[4].value.as.vec2 : (Vec2){0},
            .rotation = args[5].bound ? args[5].value.as.decimal : 0,
            .linear = texture_filter(vm->graphics, source, &args[6]),
        };
        Ninepatch patch = ninepatch_geometry(args[1].value.as.ninepatch);
        return texture_failure(vm, frame, id, graphics_draw_ninepatch(vm->graphics, source, patch, &draw));
    }
    case NATIVE_VEC2: case NATIVE_RECT: {
        double coordinates[4];
        size_t count = id == NATIVE_VEC2 ? 2 : 4;
        for (size_t i = 0; i < count; ++i) {
            Value cast;
            const char *failure = value_coerce(args[i].value, TYPE_FLOAT, &cast);
            if (failure) {
                return runtime_error(vm, frame, failure);
            }
            coordinates[i] = cast.as.decimal;
        }
        if (id == NATIVE_VEC2) {
            *result = value_vec2(coordinates[0], coordinates[1]);
        } else {
            if (coordinates[2] < 0.0 || coordinates[3] < 0.0) {
                return runtime_error(vm, frame, "rectangle dimensions must be nonnegative");
            }
            *result = (Value){VALUE_RECT, {.rect = {
                coordinates[0], coordinates[1], coordinates[2], coordinates[3]}}};
        }
        return true;
    }
    case NATIVE_TIME_FRAME:
        return awaited ? schedule_frame(vm, frame) :
                         runtime_error(vm, frame, "time.frame requires await");
    case NATIVE_TIME_WAIT: {
        if (!awaited) {
            return runtime_error(vm, frame, "time.wait requires await");
        }
        Value decimal;
        if (value_coerce(args[0].value, TYPE_FLOAT, &decimal) || decimal.as.decimal < 0.0) {
            return runtime_error(vm, frame, "wait requires a nonnegative duration in seconds");
        }
        uint64_t duration;
        if (!game_clock_duration(decimal.as.decimal, &duration)) {
            return runtime_error(vm, frame, "wait duration is outside the scheduler clock range");
        }
        bool scaled = duration && (!args[1].bound || !args[1].value.as.boolean);
        return schedule_wait(vm, frame, duration ? duration : 1, scaled);
    }
    default: return runtime_error(vm, frame, "invalid native function");
    }
}

static const Native *add_signature(Vm *vm, const Frame *caller, CallSite site, const Value *captured)
{
    Value collection = {0};
    uint32_t positional = 0;
    Text receiver = natives[NATIVE_ADD].parameters[0].name;
    for (uint32_t i = 0; i < site.count; ++i) {
        CallArgument arg = site.arguments[i];
        bool first = !arg.name.length && positional++ == 0;
        if (first || text_equal(arg.name, receiver)) {
            collection = captured ? captured[i] : read_value(vm, caller, arg.reg);
        }
    }
    if (collection.kind == VALUE_DICT) {
        return &native_dict_add;
    }
    if (positional > 3) {
        runtime_error(vm, caller, "array insertion requires a named index argument");
        return NULL;
    }
    return &natives[NATIVE_ADD];
}

static unsigned native_mutation_arguments(NativeId id)
{
    if ((id >= NATIVE_BINARY_WRITE_U8 && id <= NATIVE_BINARY_WRITE_F64) ||
        (id >= NATIVE_IMAGE_SET_PIXEL && id <= NATIVE_IMAGE_REPLACE_COLOR) ||
        (id >= NATIVE_CAMERA_SET_POSITION && id <= NATIVE_CAMERA_UPDATE) ||
        (id >= NATIVE_PHYSICS_APPLY_FORCE && id <= NATIVE_PHYSICS_ADD_CHAIN) ||
        (id >= NATIVE_AUDIO_PAUSE && id <= NATIVE_AUDIO_SEEK) ||
        (id >= NATIVE_ANIMATION_PLAY && id <= NATIVE_ANIMATION_SET_FRAME) ||
        (id >= NATIVE_TWEEN_PLAY && id <= NATIVE_TWEEN_UPDATE) ||
        (id >= NATIVE_TILEMAP_FILL && id <= NATIVE_TILEMAP_MOVE_LAYER)) {
        return 1;
    }
    switch (id) {
    case NATIVE_SPATIAL_INSERT: case NATIVE_SPATIAL_UPDATE: case NATIVE_SPATIAL_REMOVE:
    case NATIVE_RESOURCE_TAKE_PRELOADED:
    case NATIVE_RPC_REGISTER:
    case NATIVE_TIME_START: case NATIVE_TIME_STOP: case NATIVE_TIME_REPEAT:
    case NATIVE_FS_READ: case NATIVE_FS_WRITE: case NATIVE_FS_SEEK: case NATIVE_FS_FLUSH:
    case NATIVE_ARCHIVE_ADD: case NATIVE_ARCHIVE_ADD_FILE: case NATIVE_ARCHIVE_FINISH:
    case NATIVE_ARCHIVE_MOUNT: case NATIVE_ARCHIVE_UNMOUNT: case NATIVE_XPACK_UNMOUNT:
    case NATIVE_CANVAS_RESIZE: case NATIVE_CANVAS_SET_FILTER: case NATIVE_DRAW_TARGET:
    case NATIVE_FONT_ADD_FALLBACK:
    case NATIVE_PHYSICS_STEP: case NATIVE_PHYSICS_SET_GRAVITY: case NATIVE_PHYSICS_CREATE:
    case NATIVE_PHYSICS_SET_POSITION: case NATIVE_PHYSICS_SET_VELOCITY: case NATIVE_PHYSICS_SET_ROTATION:
    case NATIVE_PHYSICS_SET_ANGULAR_VELOCITY: case NATIVE_PHYSICS_SET_MASS: case NATIVE_PHYSICS_SET_GRAVITY_SCALE:
    case NATIVE_PHYSICS_JOINT: case NATIVE_PHYSICS_SET_JOINT_LENGTH: case NATIVE_PHYSICS_ONE_WAY:
    case NATIVE_PHYSICS_MOVE_AND_SLIDE: case NATIVE_PHYSICS_CONTACT_ENTER: case NATIVE_PHYSICS_CONTACT_EXIT:
    case NATIVE_AUDIO_LOOP: case NATIVE_AUDIO_FADE: case NATIVE_AUDIO_SPATIAL: case NATIVE_AUDIO_ROUTE:
    case NATIVE_AUDIO_FINISHED:
    case NATIVE_ANIMATION_SET_CLIP: case NATIVE_ANIMATION_RENAME_CLIP: case NATIVE_ANIMATION_DUPLICATE_CLIP:
    case NATIVE_ANIMATION_DELETE_CLIP: case NATIVE_ANIMATION_SELECT: case NATIVE_ANIMATION_SET_DEFINITION:
    case NATIVE_ANIMATION_ADD: case NATIVE_ANIMATION_UPDATE: case NATIVE_ANIMATION_SET_PROGRESS:
    case NATIVE_ANIMATION_EVENT: case NATIVE_ANIMATION_FINISHED: case NATIVE_TWEEN_FINISHED:
    case NATIVE_TILEMAP_ADD_LAYER: case NATIVE_TILEMAP_SET_LAYER: case NATIVE_TILEMAP_ADD_TILESET: case NATIVE_TILEMAP_SET:
    case NATIVE_TILEMAP_ANIMATE: case NATIVE_TILEMAP_ADVANCE: case NATIVE_TILEMAP_SET_COLLISION:
    case NATIVE_TILEMAP_SET_PROPERTIES: case NATIVE_TILEMAP_REGISTER_ENTITY: case NATIVE_TILEMAP_UPDATE_COLLISION:
    case NATIVE_TILEMAP_UPDATE_NAVIGATION: case NATIVE_TILEMAP_LOAD_ROOM: case NATIVE_TILEMAP_LOAD_ADJACENT:
    case NATIVE_TILEMAP_UNLOAD_ROOM:
    case NATIVE_PATHFINDING_BLOCK: case NATIVE_PATHFINDING_SET_WEIGHT: case NATIVE_PATHFINDING_BLOCK_MANY:
    case NATIVE_PATHFINDING_SET_WEIGHTS:
    case NATIVE_PARTICLES_SHAPE: case NATIVE_PARTICLES_RATE: case NATIVE_PARTICLES_MOTION:
    case NATIVE_PARTICLES_SET_POSITION: case NATIVE_PARTICLES_SEED: case NATIVE_PARTICLES_START:
    case NATIVE_PARTICLES_STOP: case NATIVE_PARTICLES_CLEAR: case NATIVE_PARTICLES_BURST: case NATIVE_PARTICLES_UPDATE:
    case NATIVE_PARTICLES_STYLE: case NATIVE_PARTICLES_SPRITES: case NATIVE_PARTICLES_CURVE:
    case NATIVE_PARTICLES_COLLISION: case NATIVE_PARTICLES_TRAIL:
    case NATIVE_UI_DETACH: case NATIVE_UI_SET_TEXT: case NATIVE_V3_UI_SET_TEXT: case NATIVE_UI_SET_FONT: case NATIVE_UI_STYLE:
    case NATIVE_UI_LAYOUT: case NATIVE_UI_SET_SCROLL: case NATIVE_UI_THEME: case NATIVE_UI_PAINT:
    case NATIVE_UI_SKIN: case NATIVE_UI_TYPOGRAPHY: case NATIVE_UI_SET_VALUE: case NATIVE_UI_DRAW:
    case NATIVE_UI_UPDATE: case NATIVE_UI_FOCUS: case NATIVE_UI_SELECT_ON_FOCUS: case NATIVE_UI_ACTIVATE: case NATIVE_UI_THEME_STYLE:
    case NATIVE_UI_COLORPICKER_MODES:
    case NATIVE_UI_THEME_COLORS: case NATIVE_UI_THEME_SKIN: case NATIVE_UI_SET_THEME:
    case NATIVE_UI_SET_ITEMS: case NATIVE_UI_SET_CHOICES: case NATIVE_UI_SET_PROPERTY: case NATIVE_UI_SELECT_ITEM: case NATIVE_UI_SET_ITEM: case NATIVE_UI_SET_ITEM_EXPANDED:
    case NATIVE_UI_MOVE_TREE_ITEM: case NATIVE_UI_SET_ITEM_TEMPLATE: case NATIVE_UI_INVALIDATE_ITEM:
    case NATIVE_NET_CONNECT: case NATIVE_NET_SEND: case NATIVE_NET_DISCONNECT: case NATIVE_NET_TIMEOUT:
    case NATIVE_NET_POLL: case NATIVE_NET_FLUSH: case NATIVE_NET_CONNECTED: case NATIVE_NET_DISCONNECTED:
    case NATIVE_NET_RECEIVED: case NATIVE_NET_REJECTED:
    case NATIVE_TCP_ACCEPT: case NATIVE_TCP_SEND: case NATIVE_TCP_RECEIVE: case NATIVE_TCP_SHUTDOWN:
    case NATIVE_UDP_SEND: case NATIVE_UDP_RECEIVE: case NATIVE_HTTP_POLL: case NATIVE_HTTP_CANCEL:
    case NATIVE_WS_SEND: case NATIVE_WS_RECEIVE: case NATIVE_WS_CLOSE:
        return 1;
    case NATIVE_AUDIO_CROSSFADE: case NATIVE_UI_ADD: case NATIVE_UI_REPARENT:
        return 3;
    case NATIVE_PATHFINDING_FIND_INTO:
        return 1u << 3;
    default:
        return 0;
    }
}

static bool check_native_mutation(Vm *vm, const Frame *frame, NativeId operation, const Slot *args,
                                  const Value *receiver)
{
    if (!vm->heap.mutation_guards) {
        return true;
    }
    bool draws = (operation >= NATIVE_DRAW_CLEAR && operation <= NATIVE_DRAW_BLIT) ||
                 operation == NATIVE_DRAW_TEXT ||
                 (operation >= NATIVE_BLIT_PUSH_RECT && operation <= NATIVE_BLIT_CLEAR_CLIPS) ||
                 (operation >= NATIVE_BLIT_BLEND && operation <= NATIVE_BLIT_TRAIL) ||
                 operation == NATIVE_TILEMAP_DRAW || operation == NATIVE_TILEMAP_DRAW_BACKGROUND ||
                 operation == NATIVE_PHYSICS_DEBUG_DRAW || operation == NATIVE_PARTICLES_DRAW ||
                 operation == NATIVE_UI_DRAW ||
                 (operation >= NATIVE_DEBUG_DRAW_CAMERA && operation <= NATIVE_DEBUG_DRAW_ENTITIES) ||
                 operation == NATIVE_DEBUG_DRAW_PERFORMANCE;
    if (draws && heap_canvas_mutation_blocked(&vm->heap, graphics_active_canvas(vm->graphics))) {
        return check_heap(vm, frame, active_span(frame), HEAP_MUTATION_GUARDED);
    }
    bool checked_write = (operation >= NATIVE_CHECKED_WRITE_U8 && operation <= NATIVE_CHECKED_WRITE_F64) ||
                         operation == NATIVE_CHECKED_WRITE_BYTES || operation == NATIVE_CHECKED_WRITE_TEXT;
    bool blocked = receiver && (receiver->kind == VALUE_RANDOM_GENERATOR || checked_write) &&
                   heap_mutation_blocked(&vm->heap, *receiver);
    unsigned mask = native_mutation_arguments(operation);
    if (vm->ui_binding_row.generation && args[0].bound && args[0].value.kind == VALUE_UI_NODE) {
        switch (operation) {
        case NATIVE_UI_SET_TEXT: case NATIVE_UI_SET_FONT: case NATIVE_UI_STYLE: case NATIVE_UI_THEME:
        case NATIVE_UI_PAINT: case NATIVE_UI_SKIN: case NATIVE_UI_TYPOGRAPHY: case NATIVE_UI_SET_VALUE:
        case NATIVE_UI_SET_THEME: case NATIVE_UI_ACTIVATE: case NATIVE_UI_SET_PROPERTY:
            if (ui_inside_tree(heap_ui_node(&vm->heap, args[0].value.as.object.handle),
                               heap_ui_node(&vm->heap, vm->ui_binding_row))) mask &= ~1u;
            break;
        default: break;
        }
    }
    for (size_t i = 0; mask && !blocked; ++i, mask >>= 1) {
        blocked = (mask & 1) && args[i].bound && heap_mutation_blocked(&vm->heap, args[i].value);
    }
    return !blocked || check_heap(vm, frame, active_span(frame), HEAP_MUTATION_GUARDED);
}

static unsigned native_temporary_collections(NativeId operation)
{
    // Only parameters whose collections and managed children cannot escape the call.
    switch (operation) {
    case NATIVE_VALUE_COUNT: case NATIVE_JSON_ENCODE: case NATIVE_ARRAY_CONTAINS: case NATIVE_TEXT_JOIN:
        return 1;
    case NATIVE_UI_OPTIONBUTTON:
        return 1;
    case NATIVE_INPUT_BIND: case NATIVE_UI_MENUBUTTON: case NATIVE_UI_SET_ITEMS: case NATIVE_UI_SET_CHOICES:
        return 1u << 1;
    case NATIVE_UI_SET_PROPERTY:
        return 1u << 2;
    case NATIVE_RESOURCE_PRELOAD:
        return 3; // image and sound paths
    case NATIVE_ANIMATION_SET_CLIP:
        return (1u << 2) | (1u << 5);
    case NATIVE_ANIMATION_ADD:
        return (1u << 2) | (1u << 4) | (1u << 6); // frames, durations, events
    case NATIVE_TILEMAP_ANIMATE:
        return (1u << 2) | (1u << 3); // frames, durations
    case NATIVE_PARTICLES_CURVE:
        return (1u << 1) | (1u << 2) | (1u << 3); // positions, colors, sizes
    default:
        return 0;
    }
}

static Value registered_arguments(Vm *vm, const Frame *frame, CallSite site, const Value *captured)
{
    Text name = natives[NATIVE_TILEMAP_REGISTER_ENTITY].parameters[3].name;
    uint32_t positional = 0;
    for (uint32_t i = 0; i < site.count; ++i) {
        CallArgument arg = site.arguments[i];
        if (arg.name.length ? text_equal(arg.name, name) : positional++ == 3) {
            return captured ? captured[i] : read_value(vm, frame, arg.reg);
        }
    }
    return (Value){.kind = VALUE_NIL};
}

static bool execute_native_body(Vm *vm, const Frame *caller, uint32_t native_id,
                           CallSite site, uint32_t destination, const Value *captured, bool awaited,
                           const Value *receiver)
{
    if (vm->options->crash_report) {
        crash_report_context(&caller->fn->module->source, caller->fn->module->image_path, active_span(caller), caller->fn->name,
                             natives[native_id].name);
    }
    Value result = {.kind = VALUE_VOID};
    if (native_id == NATIVE_PRINT) {
        bool ok = native_print(vm, caller, site, captured);
        for (uint32_t i = 0; i < site.count; ++i) {
            Value value = captured ? captured[i] : read_value(vm, caller, site.arguments[i].reg);
            heap_release_temporary_collection(&vm->heap, caller->id, value);
        }
        if (!ok) {
            return false;
        }
    } else {
        const Native *native = native_id == NATIVE_ADD ? add_signature(vm, caller, site, captured) : &natives[native_id];
        if (!native) {
            return false;
        }
        uint32_t required = native->minimum_arguments;
        uint32_t count = native->parameter_count;
        if (native_id == NATIVE_CONVERT && receiver) {
            required = count = 1;
        }
        Slot local[16];
        Slot *args = count <= sizeof local / sizeof *local ?
            memset(local, 0, count * sizeof *local) : calloc(count, sizeof *args);
        if (!args) {
            return vm_error(vm, caller, active_span(caller), "BL0001", "cannot allocate native arguments");
        }
        bool instantiate = native_id == NATIVE_TILEMAP_INSTANTIATE;
        ArgumentAccess access = native_id == NATIVE_FREE ? ARGUMENT_RELEASE :
            native_id == NATIVE_RESOURCE_VALID || native_id == NATIVE_RESOURCE_INFO ? ARGUMENT_INSPECT : ARGUMENT_SHARE;
        uint32_t prefix = receiver && receiver->kind == VALUE_UI_NODE ? 1 : 0;
        Value extra = native_id == NATIVE_TILEMAP_REGISTER_ENTITY ? registered_arguments(vm, caller, site, captured) :
                                                                  (Value){.kind = VALUE_NIL};
        bool ok = (extra.kind != VALUE_ARRAY || check_heap(vm, caller, active_span(caller),
                    heap_borrow_temporary_arguments(&vm->heap, extra, caller->id, read_live_root, vm))) &&
                  (!prefix || initialize_slot(vm, caller, active_span(caller), args, native->parameters[0].type,
                                               *receiver, NULL)) &&
                  bind_arguments(vm, caller, site, prefix ? native->parameters + prefix : native->parameters,
                                 required >= prefix ? required - prefix : 0, count - prefix,
                                 args + prefix, access, captured) &&
                  check_native_mutation(vm, caller, (NativeId)native_id, args, receiver);
        if (ok) {
            // A factory call uses the caller's destination and the normal script return path.
            ok = instantiate ? tilemap_instantiate(vm, *caller, args, destination) :
                execute_fixed_native(vm, caller, (NativeId)native_id, args, &result, awaited, receiver);
        }
        heap_release_temporary_collection(&vm->heap, caller->id, extra);
        unsigned temporaries = native_temporary_collections((NativeId)native_id);
        for (uint32_t i = 0; i < count; ++i, temporaries >>= 1) {
            if (temporaries & 1) {
                heap_release_temporary_collection(&vm->heap, caller->id, args[i].value);
            }
            value_release(args[i].value);
        }
        if (args != local) {
            free(args);
        }
        if (!ok || instantiate) {
            return ok;
        }
    }
    if (vm->fiber->dialog) {
        vm->fiber->dialog_destination = destination;
        return true;
    }
    if (native_id == NATIVE_RPC_CALL) {
        vm->fiber->rpc.destination = destination;
        return true;
    }
    heap_root_scope(&vm->heap, result, active_scope(vm)->id);
    bool completed = caller->fn->constructs_result ||
                     check_heap(vm, caller, active_span(caller), heap_lifecycle_complete(&vm->heap, result));
    if (completed && destination != NO_INDEX) write_value(vm, caller, destination, result);
    value_release(result);
    return completed;
}

static bool execute_native(Vm *vm, const Frame *caller, uint32_t native_id,
                           CallSite site, uint32_t destination, const Value *captured, bool awaited,
                           const Value *receiver)
{
    Profiler *profile = vm->options->profile;
    if (!profile) {
        return execute_native_body(vm, caller, native_id, site, destination, captured, awaited, receiver);
    }
    uint64_t begin = 0;
    bool timed = profiler_cpu(profile, &begin);
    bool ok = execute_native_body(vm, caller, native_id, site, destination, captured, awaited, receiver);
    profiler_native(profile, native_id, begin, timed);
    return ok;
}

static bool native_result(Vm *vm, NativeId native, bool ok)
{
    if (!ok && vm->fiber->diag.code && !vm->fiber->diag.native_operation.data) {
        vm->fiber->diag.native_operation = native == NATIVE_PRINT ? text_from_cstr("print") : natives[native].name;
    }
    return ok;
}

static bool invoke_function(Vm *vm, Frame caller, Value value, const Function *fn, CallSite site,
                            uint32_t destination, const Value *captured)
{
    Frame origin = caller;
    uint64_t scene = value_script_scene(value);
    if (scene && (!origin.scene || origin.scene->id != scene)) {
        origin.scene = find_scene(vm, scene);
        if (!origin.scene) {
            return runtime_error(vm, &caller, "function belongs to a removed scene");
        }
    }
    if (!push_frame(vm, fn, destination, &origin)) {
        return false;
    }
    Frame *callee = &vm->fiber->frames.data[vm->fiber->frames.count - 1];
    value_retain(value);
    callee->self = value;
    Slot *parameters = fn->parameter_count ? vm->fiber->registers + callee->base : NULL;
    const ParameterInfo *signature = fn->parameters;
    uint32_t count = fn->parameter_count;
    if (value.kind == VALUE_RECORD_METHOD) {
        Value receiver = {VALUE_DICT, {.object = {.handle = value.as.record_method.handle}}};
        if (!initialize_slot(vm, &caller, active_span(&caller), parameters, signature->type, receiver, NULL)) {
            pop_frame(vm, true);
            return false;
        }
        ++parameters;
        ++signature;
        --count;
    }
    if (!bind_arguments(vm, &caller, site, signature, count, count, parameters, ARGUMENT_BORROW, captured)) {
        pop_frame(vm, true);
        return false;
    }
    return true;
}

static bool run_lifecycle_callback(Vm *vm, Frame caller, Value callable)
{
    Fiber *origin = vm->fiber;
    const Function *fn = vm->program->functions.data[value_script_function(callable)];
    if (fn->may_await) return runtime_error(vm, &caller, "lifecycle callbacks cannot await");
    if (vm->lifecycle_depth >= 256) return runtime_error(vm, &caller, "lifecycle callback depth exceeds 256");
    Fiber nested = {0};
    Fiber *fiber = vm->lifecycle_depth ? &nested : &vm->lifecycle_fiber;
    Failure first = take_failure(vm);
    record_fiber_origin(fiber, origin);
    AllocationSite site = vm->heap.current_site;
    unsigned previous_debug_depth = vm->lifecycle_debug_depth;
    // Normal lifecycle callbacks are inspectable, but deferred failure cleanup
    // and forced debugger shutdown must finish without further checkpoints.
    bool debug_callback = vm->options->debugger && !vm->debugger_stopped && !first.diag.code &&
                          (!vm->lifecycle_depth || previous_debug_depth);
    vm->fiber = fiber;
    ++vm->lifecycle_depth;
    ++vm->cleanup_depth;
    vm->lifecycle_debug_depth = debug_callback ? vm->cleanup_depth : 0;
    bool ok = invoke_function(vm, caller, callable, fn, (CallSite){0}, NO_INDEX, NULL) &&
              execute_guarded(vm, 0, 0, false);
    if (ok && fiber->result.kind != VALUE_VOID) {
        if (fiber->result_frame) heap_unwind(&vm->heap, fiber->result_frame);
        ok = runtime_error(vm, &caller, "lifecycle callback must return void");
    }
    Failure failure = {0};
    if (!ok || fiber == &nested || fiber->frames.count) {
        if (!ok) save_trace(vm);
        failure = dispose_fiber(vm, fiber);
    } else {
        value_release(fiber->result);
        fiber->result = (Value){0};
        fiber->result_frame = 0;
    }
    --vm->cleanup_depth;
    --vm->lifecycle_depth;
    vm->lifecycle_debug_depth = previous_debug_depth;
    vm->fiber = origin;
    vm->heap.current_site = site;
    if (first.diag.code) {
        discard_failure(failure);
        restore_failure(vm, first);
    } else {
        discard_failure(first);
        restore_failure(vm, failure);
    }
    return ok;
}

static bool run_record_callback(void *context, Value receiver, uint32_t function, bool entering, uint64_t *scene_id)
{
    Vm *vm = context;
    Fiber *origin = vm->fiber;
    const Function *fn = vm->program->functions.data[function];
    Frame caller = origin->frames.count ? origin->frames.data[origin->frames.count - 1] : (Frame){.fn = fn};
    if (entering) {
        *scene_id = caller.scene ? caller.scene->id : 0;
    } else {
        caller.scene = find_scene(vm, *scene_id);
        if (!caller.scene && vm->retiring_scene && vm->retiring_scene->id == *scene_id) caller.scene = vm->retiring_scene;
    }
    uint64_t bound_scene = caller.scene && caller.scene->module == fn->module ? caller.scene->id : 0;
    Value callable = {VALUE_RECORD_METHOD, {.record_method = {receiver.as.object.handle, function, bound_scene}}};
    return run_lifecycle_callback(vm, caller, callable);
}

static bool exit_shared_module(Vm *vm, Frame caller, const Module *module)
{
    size_t index = module->order_index;
    vm->module_states[index] = MODULE_EXITING;
    caller.scene = NULL;
    bool ok = !module->shared_exit || run_lifecycle_callback(vm, caller, value_function(module->shared_exit - 1));
    vm->module_states[index] = MODULE_EXITED;
    return ok;
}

static bool complete_shared_module(Vm *vm, Frame caller, const Module *module)
{
    size_t index = module->order_index;
    if (!VECTOR_PUSH(&vm->initialized_modules, module)) {
        vm->module_states[index] = MODULE_FAILED;
        return vm_error(vm, &caller, active_span(&caller), "BL0001", "cannot record module initialization order");
    }
    vm->module_states[index] = MODULE_ENTERING;
    caller.scene = NULL;
    bool ok = !module->shared_enter || run_lifecycle_callback(vm, caller, value_function(module->shared_enter - 1));
    if (!ok) {
        exit_shared_module(vm, caller, module);
        --vm->initialized_modules.count;
        vm->module_states[index] = MODULE_FAILED;
        return false;
    }
    vm->module_states[index] = MODULE_READY;
    return true;
}

static bool explicit_shared_lifecycle(Vm *vm, Frame caller, const Function *fn, bool *handled)
{
    const Module *module = fn->module;
    ModuleState state = (ModuleState)vm->module_states[module->order_index];
    *handled = state != MODULE_WAITING;
    if (!*handled) return true;
    if (fn->shared_lifecycle == SHARED_ENTER) {
        // An old explicit call during initialization is covered by automatic entry at completion.
        if (state == MODULE_INITIALIZING || state == MODULE_READY) return true;
    } else {
        if (state == MODULE_EXITED) return true;
        if (state == MODULE_READY) return exit_shared_module(vm, caller, module);
    }
    return runtime_error(vm, &caller, "invalid module lifecycle reentry");
}

static bool invoke(Vm *vm, Frame caller, Value value, CallSite site, uint32_t destination,
                   const Value *captured, bool awaited)
{
    if (vm->heap.debug) {
        vm->heap.current_site = (AllocationSite){&caller.fn->module->source, active_span(&caller)};
    }
    if (awaited && vm->lifecycle_depth) return runtime_error(vm, &caller, "lifecycle callbacks cannot await");
    if (awaited && vm->cleanup_depth) {
        return runtime_error(vm, &caller, "deferred code cannot await");
    }
    if (awaited && vm->collection_callback_depth) {
        return runtime_error(vm, &caller, "collection callbacks cannot await");
    }
    if (awaited && vm->ui_drag_callback) return runtime_error(vm, &caller, "drag callbacks cannot await");
    if (awaited && vm->rpc_callback_depth) {
        return runtime_error(vm, &caller, "RPC handlers cannot await");
    }
    if (value.kind == VALUE_NATIVE) {
        NativeId native = (NativeId)value.as.function;
        return native_result(vm, native,
                             execute_native(vm, &caller, native, site, destination, captured, awaited, NULL));
    }
    if (value.kind == VALUE_OBJECT_METHOD) {
        BoundObjectMethod method = value.as.object_method;
        Value receiver = {method.receiver, {.object = {.handle = method.handle}}};
        NativeId native = (NativeId)method.native;
        bool ok = execute_native(vm, &caller, native, site, destination, captured, awaited, &receiver);
        // Direct calls retain the claim only for methods whose result cannot borrow a child.
        if (method.claim && (native == NATIVE_ARRAY_CONTAINS || native == NATIVE_DICT_CONTAINS ||
                             native == NATIVE_DICT_KEYS)) {
            receiver.as.object.claim = method.claim;
            heap_release_temporary_collection(&vm->heap, caller.id, receiver);
        }
        return native_result(vm, native, ok);
    }
    if (value.kind == VALUE_STRING_METHOD) {
        BoundStringMethod method = value.as.string_method;
        Value receiver = method.storage ? (Value){VALUE_DYNAMIC_STRING, {.dynamic_string = method.storage}} :
                                          value_string(method.text);
        NativeId native = (NativeId)method.native;
        return native_result(vm, native,
                             execute_native(vm, &caller, native, site, destination, captured, awaited, &receiver));
    }
    if (value.kind == VALUE_ENUM_METHOD) {
        BoundEnumMethod method = value.as.enum_method;
        Value receiver = {VALUE_ENUM, {.enumeration = method.enumeration}};
        NativeId native = (NativeId)method.native;
        return native_result(vm, native,
                             execute_native(vm, &caller, native, site, destination, captured, awaited, &receiver));
    }
    if (value.kind >= VALUE_RECT_CENTER_METHOD && value.kind <= VALUE_RECT_GROW_METHOD) {
        unsigned offset = (unsigned)(value.kind - VALUE_RECT_CENTER_METHOD);
        NativeId native = (NativeId)(NATIVE_RECT_CENTER + offset);
        Value receiver = {VALUE_RECT, {.rect = value.as.rect}};
        return native_result(vm, native,
                             execute_native(vm, &caller, native, site, destination, captured, awaited, &receiver));
    }
    if (value.kind == VALUE_COLOR_METHOD) {
        NativeId native = (NativeId)value.as.color_method.native;
        Value receiver = {VALUE_COLOR, {.color = value.as.color_method.color}};
        return native_result(vm, native,
                             execute_native(vm, &caller, native, site, destination, captured, awaited, &receiver));
    }
    if (value.kind == VALUE_SIGNAL_METHOD) {
        return invoke_signal(vm, caller, value.as.signal_method, site, destination, captured);
    }
    if (value.kind == VALUE_VECTOR_METHOD) {
        BoundVectorMethod method = value.as.vector_method;
        if (method.method >= VECTOR_LENGTH_SQUARED) {
            unsigned offset = (unsigned)(method.method - VECTOR_LENGTH_SQUARED);
            NativeId native = (NativeId)(NATIVE_VEC2_LENGTH_SQUARED + offset);
            Value receiver = value_vec2(method.vector.x, method.vector.y);
            return native_result(vm, native,
                                 execute_native(vm, &caller, native, site, destination, captured, awaited, &receiver));
        }
        const ParameterInfo *parameter = game_vector_parameter(method.method);
        uint32_t count = parameter ? 1 : 0;
        Slot argument = {0};
        if (!bind_arguments(vm, &caller, site, parameter, count, count, &argument, ARGUMENT_BORROW, captured)) {
            return false;
        }
        Value result;
        const char *failure = vector_method(method, argument.value, &result);
        if (failure) {
            return runtime_error(vm, &caller, failure);
        }
        if (destination != NO_INDEX) {
            write_value(vm, &caller, destination, result);
        }
        return true;
    }
    if (value.kind != VALUE_FN && value.kind != VALUE_CLOSURE && value.kind != VALUE_RECORD_METHOD) {
        return vm_error(vm, &caller, active_span(&caller), "BL5001", "expected fn, got %s",
                        type_name(value_type(value)));
    }
    uint32_t function = value_script_function(value);
    const Function *fn = vm->program->functions.data[function];
    if (value.kind == VALUE_RECORD_METHOD && !site.count) {
        Value receiver = {VALUE_DICT, {.object = {.handle = value.as.record_method.handle}}};
        bool handled;
        HeapStatus status = heap_lifecycle_explicit(&vm->heap, receiver, function, &handled);
        if (!check_heap(vm, &caller, active_span(&caller), status)) return false;
        if (handled) {
            if (destination != NO_INDEX) write_value(vm, &caller, destination, (Value){.kind = VALUE_VOID});
            return true;
        }
    }
    if (fn->shared_lifecycle && fn->module != vm->program->entry && !value_script_scene(value) && !site.count) {
        bool handled;
        if (!explicit_shared_lifecycle(vm, caller, fn, &handled)) return false;
        if (handled) {
            if (destination != NO_INDEX) write_value(vm, &caller, destination, (Value){.kind = VALUE_VOID});
            return true;
        }
    }
    if (fn->may_await && vm->lifecycle_depth) return runtime_error(vm, &caller, "lifecycle callbacks cannot launch coroutines");
    if (fn->may_await && vm->ui_drag_callback) return runtime_error(vm, &caller, "drag callbacks cannot launch coroutines");
    if (fn->may_await && vm->collection_callback_depth) {
        return runtime_error(vm, &caller, "collection callbacks cannot launch coroutines");
    }
    if (fn->may_await && vm->rpc_callback_depth) {
        return runtime_error(vm, &caller, "RPC handlers cannot launch coroutines");
    }
    if (fn->may_await && !awaited && !vm->cleanup_depth) {
        return spawn_function(vm, caller, value, fn, site, destination, captured);
    }
    return invoke_function(vm, caller, value, fn, site, destination, captured);
}

static void wake_signal_waiter(Fiber *fiber, ObjectHandle signal, uint64_t when)
{
    if (fiber && fiber->waiting && object_handle_equal(fiber->wait_signal, signal)) {
        fiber->wait_signal = (ObjectHandle){0};
        fiber->wake = when;
        fiber->scaled_wait = false;
    }
}

static bool wake_signal_waiters(Vm *vm, const Frame *frame, ObjectHandle signal)
{
    uint64_t now;
    if (!scheduler_now(vm, &now)) {
        return runtime_error(vm, frame, "cannot read scheduler clock");
    }
    uint64_t when = now == UINT64_MAX ? now : now + 1;
    wake_signal_waiter(vm->foreground, signal, when);
    for (size_t i = 0; i < vm->pending.count; ++i) {
        wake_signal_waiter(vm->pending.data[i], signal, when);
    }
    return true;
}

static bool signal_scene_active(uint64_t id, const Scene *scene)
{
    return !id || (scene && !scene->retiring && scene->active && (!scene->entered || scene->was_active));
}

static bool dispatch_signal(Vm *vm, Frame caller, ObjectHandle handle, SignalState *signal,
                            CallSite site, const Value *captured)
{
    if (vm->dispatch_depth >= 256) {
        return runtime_error(vm, &caller, "signal emission depth exceeds 256");
    }
    uint32_t count = signal->definition->count;
    Slot local_slots[8] = {0};
    Value local_values[8];
    CallArgument local_arguments[8] = {0};
    Slot *slots = count <= 8 ? local_slots : calloc(count, sizeof *slots);
    Value *values = count <= 8 ? local_values : calloc(count, sizeof *values);
    CallArgument *arguments = count <= 8 ? local_arguments : calloc(count, sizeof *arguments);
    bool ok = slots && values && arguments;
    if (!ok) {
        vm_error(vm, &caller, active_span(&caller), "BL0001", "cannot allocate signal arguments");
    }
    if (ok) {
        ok = bind_arguments(vm, &caller, site, signal->definition->parameters, count, count,
                            slots, ARGUMENT_BORROW, captured);
    }
    if (ok) {
        for (uint32_t i = 0; i < count; ++i) {
            values[i] = slots[i].value;
            arguments[i].span = active_span(&caller);
        }
        UiBlueprintInstanceContext context = {&vm->heap, caller.id,
            {caller.fn ? &caller.fn->module->source : NULL, active_span(&caller)},
            &vm->animations, &vm->game_clock};
        if (signal->contract_owner.generation) {
            const char *failure = ui_component_validate_signal(context, signal->contract_owner, signal->contract_signal, values);
            if (failure) ok = runtime_error(vm, &caller, failure);
        }
        if (ok) ok = wake_signal_waiters(vm, &caller, handle);
        CallSite ordered = {arguments, count};
        size_t limit = signal_begin(signal);
        ++vm->dispatch_depth;
        for (size_t i = 0; ok && i < limit && (!vm->exit_requested || vm->cleanup_depth); ++i) {
            SignalState *current = heap_signal(&vm->heap, handle);
            if (!current) {
                break;
            }
            SignalListener entry = current->listeners[i];
            Value listener = entry.callback;
            if (listener.kind == VALUE_VOID) {
                continue;
            }
            Scene *registrar = find_scene(vm, entry.registrar);
            uint64_t bound_scene = value_script_scene(listener);
            Scene *bound = bound_scene == entry.registrar ? registrar : find_scene(vm, bound_scene);
            if (!signal_scene_active(entry.registrar, registrar) || !signal_scene_active(bound_scene, bound)) {
                continue;
            }
            Frame dispatch = caller;
            dispatch.scene = registrar;
            value_retain(listener);
            size_t frames = vm->fiber->frames.count;
            size_t scopes = vm->fiber->scopes.count;
            ok = invoke(vm, dispatch, listener, ordered, NO_INDEX, count ? values : NULL, false) &&
                 execute_guarded(vm, frames, scopes, false);
            if (!ok) {
                save_trace(vm);
                while (vm->fiber->frames.count > frames) {
                    pop_frame(vm, true);
                }
            }
            value_release(listener);
        }
        for (size_t i = 0; ok && !vm->exit_requested; ++i) {
            SignalState *current = heap_signal(&vm->heap, handle);
            if (!current || i >= current->forward_count) break;
            SignalForward forwarding = current->forwards[i];
            ObjectHandle target;
            Value forwarded[64];
            uint32_t forwarded_count;
            const char *failure = ui_component_forward(context, forwarding.owner, forwarding.signal, values,
                                                       &target, forwarded, &forwarded_count);
            if (failure) ok = runtime_error(vm, &caller, failure);
            else if (target.generation) {
                CallArgument parameters[64] = {0};
                for (uint32_t j = 0; j < forwarded_count; ++j) parameters[j].span = active_span(&caller);
                SignalState *destination = heap_signal(&vm->heap, target);
                if (destination) ok = dispatch_signal(vm, caller, target, destination,
                                                      (CallSite){parameters, forwarded_count}, forwarded);
            }
            for (uint32_t j = 0; j < forwarded_count; ++j)
                ui_contract_release_value(&vm->heap, forwarded[j]);
        }
        --vm->dispatch_depth;
        SignalState *current = heap_signal(&vm->heap, handle);
        if (current) {
            signal_end(current);
        }
    }
    if (slots) {
        for (uint32_t i = 0; i < count; ++i) {
            value_release(slots[i].value);
        }
    }
    if (count > 8) {
        free(slots);
        free(values);
        free(arguments);
    }
    return ok;
}

static bool track_scene_signal(Vm *vm, Scene *scene, ObjectHandle handle)
{
    if (!scene) {
        return true;
    }
    size_t count = 0;
    bool found = false;
    for (size_t i = 0; i < scene->connection_count; ++i) {
        ObjectHandle previous = scene->connections[i];
        SignalState *signal = heap_signal(&vm->heap, previous);
        bool matching = object_handle_equal(previous, handle);
        if (matching || (signal && signal_has_scene(signal, scene->id))) {
            scene->connections[count++] = previous;
            found |= matching;
        }
    }
    scene->connection_count = count;
    if (found) {
        return true;
    }
    if (!reserve(&scene->connections, &scene->connection_capacity, scene->connection_count + 1,
                 sizeof *scene->connections)) {
        return false;
    }
    scene->connections[scene->connection_count++] = handle;
    return true;
}

static bool invoke_signal(Vm *vm, Frame caller, BoundSignalMethod method, CallSite site,
                          uint32_t destination, const Value *captured)
{
    Value receiver = {VALUE_SIGNAL, {.object = {.handle = method.handle}}};
    bool blocked = method.method == SIGNAL_DISCONNECT ? heap_signal_disconnect_blocked(&vm->heap, receiver) :
                   heap_mutation_blocked(&vm->heap, receiver);
    if (blocked) return check_heap(vm, &caller, active_span(&caller), HEAP_MUTATION_GUARDED);
    SignalState *state = heap_signal(&vm->heap, method.handle);
    if (!state) {
        return runtime_error(vm, &caller, "signal was destroyed");
    }
    bool ok;
    if (method.method == SIGNAL_EMIT) {
        if (state->definition == &timer_finished) {
            return runtime_error(vm, &caller, "timer.finished is emitted by the scheduler");
        }
        for (size_t i = 0; i < sizeof network_notices / sizeof *network_notices; ++i) {
            if (state->definition == &network_notices[i]) {
                return runtime_error(vm, &caller, "network signals are emitted by net.poll");
            }
        }
        ok = dispatch_signal(vm, caller, method.handle, state, site, captured);
    } else {
        Slot argument = {0};
        ok = bind_arguments(vm, &caller, site, &native_signal_listener, 1, 1, &argument, ARGUMENT_BORROW, captured);
        if (ok) {
            uint64_t bound_scene = value_script_scene(argument.value);
            Scene *registrar = caller.scene;
            uint64_t id = registrar ? registrar->id : 0;
            if (method.method == SIGNAL_CONNECT) {
                Scene *owner = bound_scene == id ? registrar : find_scene(vm, bound_scene);
                if (bound_scene && !owner) {
                    ok = runtime_error(vm, &caller, "listener belongs to a removed scene");
                } else if (!track_scene_signal(vm, registrar, method.handle) ||
                           (owner != registrar && !track_scene_signal(vm, owner, method.handle)) ||
                           !signal_connect(state, argument.value, id)) {
                    ok = vm_error(vm, &caller, active_span(&caller), "BL0001", "cannot connect signal listener");
                }
            } else {
                signal_disconnect(state, argument.value, id);
            }
        }
        value_release(argument.value);
    }
    if (ok && destination != NO_INDEX) {
        write_value(vm, &caller, destination, (Value){.kind = VALUE_VOID});
    }
    return ok;
}

static Cell *frame_capture(const Frame *frame, uint32_t index)
{
    if (frame->self.kind != VALUE_CLOSURE || index >= frame->self.as.closure->count) {
        return NULL;
    }
    return frame->self.as.closure->cells[index];
}

static Cell *open_capture(Vm *vm, const Frame *frame, CaptureInfo capture)
{
    if (capture.enclosing_capture) {
        return frame_capture(frame, capture.index);
    }
    Slot *slot = get_register(vm, frame, capture.index);
    if (!slot->cell) {
        uint64_t scope_id = slot->scope ? slot->scope : active_scope(vm)->id;
        Type type = slot->bound ? slot->type : capture.type;
        if (type == TYPE_INFER) {
            type = TYPE_ANY;
        }
        RootLocation location = {.frame = frame->id, .slot = capture.index, .scope = scope_id};
        Cell *cell = cell_create(slot->value, type, location);
        if (!cell) {
            return NULL;
        }
        for (size_t i = vm->fiber->scopes.count; i > frame->scope_base; --i) {
            Scope *scope = &vm->fiber->scopes.data[i - 1];
            if (scope->id == scope_id) {
                scope->cells = true;
                break;
            }
        }
        value_release(slot->value);
        slot->value = (Value){.kind = VALUE_VOID};
        slot->cell = cell;
    }
    return slot->cell;
}

static bool execute_closure(Vm *vm, const Frame *frame, Instruction ins)
{
    const Function *function = vm->program->functions.data[ins.b];
    Closure *closure = closure_create(ins.b, function->captures.count);
    if (!closure) {
        return vm_error(vm, frame, active_span(frame), "BL0001", "cannot allocate closure");
    }
    closure->scene = frame->scene ? frame->scene->id : 0;
    for (uint32_t i = 0; i < closure->count; ++i) {
        Cell *cell = open_capture(vm, frame, function->captures.data[i]);
        if (!cell) {
            closure_release(closure);
            return vm_error(vm, frame, active_span(frame), "BL0001", "cannot allocate closure capture");
        }
        cell_retain(cell);
        closure->cells[i] = cell;
    }
    write_value(vm, frame, ins.a, (Value){VALUE_CLOSURE, {.closure = closure}});
    closure_release(closure);
    return true;
}

static bool execute_return(Vm *vm, Frame frame, Value value)
{
    if (value.kind == VALUE_VOID && frame.requires_result) {
        return tilemap_failure(vm, &frame, NATIVE_TILEMAP_INSTANTIATE, "entity factory must return a value");
    }
    Value result = value;
    if (!frame.fn->implicit_result) {
        const char *failure = heap_coerce(&vm->heap, value, frame.fn->result, &result);
        if (failure) {
            return vm_error(vm, &frame, active_span(&frame), "BL5001", "return expected %s, got %s: %s",
                            types_name(&vm->heap.types, frame.fn->result),
                            type_name(value_type(value)), failure);
        }
    }
    value_retain(result);
    while (vm->fiber->scopes.count > frame.scope_base) {
        if (!pop_scope(vm, frame, false)) {
            value_release(result);
            return false;
        }
    }
    if (vm->fiber->frames.count > 1) {
        const Frame *caller = &vm->fiber->frames.data[vm->fiber->frames.count - 2];
        if (!check_heap(vm, &frame, active_span(&frame),
                        heap_return(&vm->heap, frame.id, caller->id, result, &result))) {
            value_release(result);
            return false;
        }
        heap_root_scope(&vm->heap, result, active_scope(vm)->id);
        if (!caller->fn->constructs_result &&
            !check_heap(vm, &frame, active_span(&frame), heap_lifecycle_complete(&vm->heap, result))) {
            value_release(result);
            return false;
        }
        if (frame.destination != NO_INDEX) {
            write_value(vm, caller, frame.destination, result);
        }
    } else {
        if (!check_heap(vm, &frame, active_span(&frame), heap_lifecycle_complete(&vm->heap, result))) {
            value_release(result);
            return false;
        }
        value_retain(result);
        value_release(vm->fiber->result);
        vm->fiber->result = result;
        vm->fiber->result_frame = frame.id;
    }
    value_release(result);
    pop_frame(vm, false);
    return true;
}

static bool prepare_native_arguments(Vm *vm, Frame *frame, NativeArgument *arguments)
{
    const Function *fn = frame->fn;
    for (uint32_t i = 0; i < fn->parameter_count; ++i) {
        Value input = read_value(vm, frame, i);
        arguments[i] = (NativeArgument){0};
        if (input.kind == VALUE_ARRAY) {
            if (heap_integer_data(&vm->heap, input, &arguments[i].elements, &arguments[i].count) != HEAP_OK) {
                return false;
            }
        } else if (input.kind == VALUE_DICT) {
            arguments[i].record = heap_packed_record_data(&vm->heap, input);
            if (!arguments[i].record) {
                return false;
            }
        } else if (input.kind == VALUE_FLOAT) {
            if (!isfinite(input.as.decimal)) {
                return false;
            }
            arguments[i].x = input.as.decimal;
        } else if (input.kind == VALUE_VEC2) {
            if (!isfinite(input.as.vec2.x) || !isfinite(input.as.vec2.y)) {
                return false;
            }
            arguments[i].x = input.as.vec2.x;
            arguments[i].y = input.as.vec2.y;
        } else if (input.kind == VALUE_BOOL) {
            arguments[i].value = input.as.boolean;
        } else if (!native_integer(input, &arguments[i].value)) {
            return false;
        }
    }
    return true;
}

static bool execute_native_function(Vm *vm, Frame *frame, Value *result)
{
    const Function *fn = frame->fn;
    Profiler *profile = vm->options->profile;
    NativeCode code = NULL;
    if (vm->aot) {
        if (fn->index < vm->aot->function_count) {
            code = vm->aot->functions[fn->index];
        }
    } else if (vm->jit_enabled) {
        code = jit_function(&vm->jit, vm->program, fn, profile);
    }
    if (!code || fn->parameter_count > NATIVE_REGISTER_LIMIT) {
        return false;
    }
    NativeArgument arguments[NATIVE_REGISTER_LIMIT];
    NativeResult value;
    bool completed = prepare_native_arguments(vm, frame, arguments) && code(arguments, &value) != 0;
    if (profile) {
        if (vm->aot) {
            profile->aot_calls += completed;
            profile->aot_fallbacks += !completed;
        } else {
            profile->jit_calls += completed;
            profile->jit_fallbacks += !completed;
        }
    }
    if (completed) {
        switch (fn->result) {
        case TYPE_FLOAT: *result = (Value){VALUE_FLOAT, {.decimal = value.x}}; break;
        case TYPE_VEC2: *result = value_vec2(value.x, value.y); break;
        case TYPE_BOOL: *result = value_bool(value.integer != 0); break;
        default: *result = (Value){VALUE_INT, {.integer = value.integer}}; break;
        }
    }
    return completed;
}

static bool execute_range_start(Vm *vm, Frame *frame, Instruction ins)
{
    RangeSite range = frame->fn->ranges.data[ins.a];
    int64_t start, stop, step;
    if (!value_as_integer(read_value(vm, frame, range.first), &start) ||
        !value_as_integer(read_value(vm, frame, range.stop), &stop)) {
        return runtime_error(vm, frame, "range bounds must be exact signed integers");
    }
    if (!value_as_integer(read_value(vm, frame, range.step), &step) || step <= 0) {
        return runtime_error(vm, frame, "range step must be a positive signed integer");
    }
    if (start >= stop) {
        frame->ip = ins.b;
    }
    int64_t index = start < stop && range.reverse ? stop - 1 : start;
    write_value(vm, frame, range.index, value_integer(index));
    write_value(vm, frame, range.first, (Value){VALUE_INT, {.integer = start}});
    write_value(vm, frame, range.stop, (Value){VALUE_INT, {.integer = stop}});
    write_value(vm, frame, range.step, (Value){VALUE_INT, {.integer = step}});
    return true;
}

static bool execute_range_advance(Vm *vm, Frame *frame, Instruction ins)
{
    RangeSite range = frame->fn->ranges.data[ins.a];
    int64_t index, first, stop, step;
    if (!value_as_integer(read_value(vm, frame, range.index), &index) ||
        !value_as_integer(read_value(vm, frame, range.first), &first) ||
        !value_as_integer(read_value(vm, frame, range.stop), &stop) ||
        !value_as_integer(read_value(vm, frame, range.step), &step) ||
        step <= 0 || index < first || index >= stop) {
        return runtime_error(vm, frame, "invalid range iterator state");
    }
    uint64_t distance = range.reverse ? (uint64_t)index - (uint64_t)first :
                                        (uint64_t)stop - (uint64_t)index;
    bool has_next = range.reverse ? (uint64_t)step <= distance : (uint64_t)step < distance;
    if (has_next) {
        write_value(vm, frame, range.index, value_integer(range.reverse ? index - step : index + step));
        frame->ip = ins.b;
    }
    return true;
}

static bool execute_interpolation(Vm *vm, const Frame *frame, Instruction ins)
{
    StringBuilder builder = {0};
    for (uint32_t i = 0; i < ins.c; ++i) {
        Value value = read_value(vm, frame, ins.b + i);
        if (value.kind == VALUE_VOID || value.kind == VALUE_PENDING) {
            string_builder_destroy(&builder);
            return runtime_error(vm, frame, value.kind == VALUE_PENDING ?
                                 "await a function to use its suspended result" : "cannot interpolate void");
        }
        if (!check_heap(vm, frame, active_span(frame), heap_check(&vm->heap, value))) {
            string_builder_destroy(&builder);
            return false;
        }
        if (!value_display_append(&vm->heap, &builder, value)) {
            string_builder_destroy(&builder);
            return vm_error(vm, frame, active_span(frame), "BL0001", "cannot allocate interpolated string");
        }
    }
    Value result = string_builder_finish(&builder);
    write_value(vm, frame, ins.a, result);
    value_release(result);
    return true;
}

static bool make_array(Vm *vm, const Frame *frame, Type element, size_t length, Value *result)
{
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    if (!check_heap(vm, frame, span, heap_make_array(&vm->heap, element, length, frame->id, site, result))) {
        return false;
    }
    heap_root_scope(&vm->heap, *result, active_scope(vm)->id);
    return true;
}

static bool execute_array(Vm *vm, const Frame *frame, Instruction ins)
{
    ArraySite site = frame->fn->arrays.data[ins.c];
    Type element = site.element;
    if (element == TYPE_INFER) {
        for (uint32_t i = 0; i < site.count; ++i) {
            Value value = read_value(vm, frame, ins.b + i);
            Type type;
            if (!check_heap(vm, frame, active_span(frame), heap_value_type(&vm->heap, value, &type))) {
                return false;
            }
            if (type == TYPE_VOID) {
                return runtime_error(vm, frame, "cannot store void in an array");
            }
            if (type_is_number(type)) {
                type = TYPE_NUMBER;
            }
            if (element == TYPE_INFER) {
                element = type;
            } else if (element != type) {
                element = TYPE_ANY;
                break;
            }
        }
        if (element == TYPE_INFER) {
            element = TYPE_ANY;
        }
    }
    for (uint32_t i = 0; i < site.count; ++i) {
        Value value = read_value(vm, frame, ins.b + i);
        Value cast;
        const char *failure = heap_coerce(&vm->heap, value, element, &cast);
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
    }
    Value array;
    if (!make_array(vm, frame, element, 0, &array)) {
        return false;
    }
    if (!check_heap(vm, frame, active_span(frame), heap_array_reserve(&vm->heap, array, site.count))) {
        heap_free(&vm->heap, array);
        return false;
    }
    for (uint32_t i = 0; i < site.count; ++i) {
        Value value = read_value(vm, frame, ins.b + i);
        if (!check_heap(vm, frame, active_span(frame), heap_array_add(&vm->heap, array, value, true))) {
            heap_free(&vm->heap, array);
            return false;
        }
    }
    write_value(vm, frame, ins.a, array);
    return true;
}

static bool execute_dictionary(Vm *vm, const Frame *frame, Instruction ins)
{
    DictSite metadata = frame->fn->dictionaries.data[ins.c];
    Type key = types_key(&vm->heap.types, metadata.type);
    Type element = types_element(&vm->heap.types, metadata.type);
    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    if (types_shape(&vm->heap.types, metadata.type)) {
        Value local[16];
        Value *fields = metadata.count <= sizeof local / sizeof *local ? local :
            malloc((size_t)metadata.count * sizeof *fields);
        if (!fields) {
            return vm_error(vm, frame, span, "BL0001", "cannot allocate constructor operands");
        }
        for (uint32_t i = 0; i < metadata.count; ++i) {
            fields[i] = read_value(vm, frame, ins.b + i);
        }
        Value result;
        HeapStatus status = heap_make_record(&vm->heap, metadata.type, fields, metadata.count,
                                              frame->id, site, &result);
        if (fields != local) {
            free(fields);
        }
        if (!check_heap(vm, frame, span, status)) {
            return false;
        }
        heap_root_scope(&vm->heap, result, active_scope(vm)->id);
        write_value(vm, frame, ins.a, result);
        return frame->fn->constructs_result || check_heap(vm, frame, span, heap_lifecycle_complete(&vm->heap, result));
    }
    if (ins.op == OP_DICT_KEYS) {
        // Validate every evaluated key before the dictionary can adopt an entry's value.
        uint32_t start = ins.b + metadata.count;
        for (uint32_t i = 0; i < metadata.count; ++i) {
            Value field_key;
            if (!value_dictionary_key(read_value(vm, frame, start + i), key, &field_key)) {
                return check_heap(vm, frame, span, HEAP_KEY_TYPE);
            }
            for (uint32_t j = 0; j < i; ++j) {
                if (value_equal(field_key, read_value(vm, frame, start + j))) {
                    return check_heap(vm, frame, span, HEAP_DUPLICATE_KEY);
                }
            }
        }
    }
    for (uint32_t i = 0; i < metadata.count; ++i) {
        Value value = read_value(vm, frame, ins.b + i);
        Value cast;
        const char *failure = heap_coerce(&vm->heap, value, element, &cast);
        if (failure) {
            return runtime_error(vm, frame, failure);
        }
        Type field = metadata.fields[i].type;
        if (field == TYPE_INFER) {
            if (!check_heap(vm, frame, span, heap_value_type(&vm->heap, cast, &field))) {
                return false;
            }
        } else {
            failure = heap_coerce(&vm->heap, cast, field, &cast);
            if (!failure) {
                failure = heap_coerce(&vm->heap, cast, element, &cast);
            }
            if (failure) {
                return runtime_error(vm, frame, failure);
            }
        }
    }
    Value dictionary;
    if (!check_heap(vm, frame, span, heap_make_dict(&vm->heap, key, element, metadata.type != TYPE_DICT,
                                                     frame->id, site, &dictionary))) {
        return false;
    }
    heap_root_scope(&vm->heap, dictionary, active_scope(vm)->id);
    if (!check_heap(vm, frame, span, heap_dict_reserve(&vm->heap, dictionary, metadata.count))) {
        heap_free(&vm->heap, dictionary);
        return false;
    }
    for (uint32_t i = 0; i < metadata.count; ++i) {
        Value value = read_value(vm, frame, ins.b + i);
        Value field_key = ins.op == OP_DICT_KEYS ? read_value(vm, frame, ins.b + metadata.count + i) :
            value_string(metadata.fields[i].name);
        if (!check_heap(vm, frame, span, heap_dict_insert(&vm->heap, dictionary, field_key,
                                                         value, metadata.fields[i].type, true))) {
            heap_free(&vm->heap, dictionary);
            return false;
        }
    }
    write_value(vm, frame, ins.a, dictionary);
    return true;
}

static bool execute_iteration(Vm *vm, Frame *frame, Instruction ins)
{
    IterationSite site = frame->fn->iterations.data[ins.a];
    Iteration *iterator = &vm->fiber->iterations[frame->iteration_base + ins.a];
    Span span = active_span(frame);
    if (ins.op == OP_ITER_BEGIN) {
        if (iterator->active) {
            return runtime_error(vm, frame, "iterator is already active");
        }
        Value source = read_value(vm, frame, site.collection);
        Scope *scope = active_scope(vm);
        *iterator = (Iteration){.active = true, .scope = scope->id};
        ++scope->iterators;
        if (value_is_managed(source)) {
            return check_heap(vm, frame, span, heap_iterator_open(&vm->heap, source, &iterator->token));
        }
        if (site.index != NO_INDEX || !value_as_integer(source, &iterator->stop)) {
            return runtime_error(vm, frame, site.index != NO_INDEX ?
                "two loop bindings require a collection" : "iteration requires a collection or exact integer");
        }
        return true;
    }
    if (!iterator->active) {
        return runtime_error(vm, frame, "iterator is inactive");
    }
    if (ins.op == OP_ITER_END) {
        Scope *scope = active_scope(vm);
        if (scope->id != iterator->scope) {
            return runtime_error(vm, frame, "iterator is outside its scope");
        }
        if (iterator->token && !check_heap(vm, frame, span, heap_iterator_close(&vm->heap, iterator->token))) {
            return false;
        }
        --scope->iterators;
        *iterator = (Iteration){0};
        return true;
    }
    Value key = {.kind = VALUE_NIL};
    Value value = key;
    bool available;
    if (iterator->token) {
        if (!check_heap(vm, frame, span, heap_iterator_next(&vm->heap, iterator->token,
                                                           &available, &key, &value))) {
            return false;
        }
    } else {
        available = iterator->next < iterator->stop;
        if (available) {
            value = value_integer(iterator->next++);
        }
    }
    write_value(vm, frame, site.value, value);
    if (site.index != NO_INDEX) {
        write_value(vm, frame, site.index, key);
    }
    if (!available) {
        frame->ip = ins.b;
    }
    return true;
}

static bool register_defer(Vm *vm, const Frame *frame, Instruction ins)
{
    bool block = ins.op == OP_DEFER_BLOCK;
    CallSite site = block ? (CallSite){0} : frame->fn->calls.data[ins.b];
    Value callable = block ? (Value){.kind = VALUE_VOID} : read_value(vm, frame, ins.a);
    if (!block && value_type(callable) != TYPE_FN) {
        return runtime_error(vm, frame, "defer requires a function");
    }
    if (site.count > SIZE_MAX - vm->fiber->captures.count) {
        return vm_error(vm, frame, active_span(frame), "BL0001", "deferred capture size overflow");
    }
    Deferred entry = {.callable = callable, .capture_base = vm->fiber->captures.count,
                      .operand = block ? ins.a : ins.b, .origin = frame->ip, .block = block};
    if (!reserve(&vm->fiber->captures.data, &vm->fiber->captures.capacity, vm->fiber->captures.count + site.count,
                 sizeof *vm->fiber->captures.data) || !VECTOR_PUSH(&vm->fiber->defers, entry)) {
        return vm_error(vm, frame, active_span(frame), "BL0001", "out of memory");
    }
    value_retain(callable);
    for (uint32_t i = 0; i < site.count; ++i) {
        Value value = read_value(vm, frame, site.arguments[i].reg);
        value_retain(value);
        vm->fiber->captures.data[vm->fiber->captures.count++] = value;
    }
    return true;
}

static bool debug_checkpoint(Vm *vm, bool idle)
{
    const VmDebugger *debugger = vm->options->debugger;
    bool lifecycle = vm->lifecycle_debug_depth && vm->cleanup_depth == vm->lifecycle_debug_depth &&
                     !vm->debugger_stopped;
    if (debugger && (!vm->cleanup_depth || lifecycle) && !debugger->checkpoint(debugger->context, vm, idle)) {
        vm->exit_requested = true;
        vm->debugger_stopped = true;
        return false;
    }
    return true;
}

static bool execute_until_failure(Vm *vm, size_t minimum_frames, bool block)
{
    while (vm->fiber->frames.count > minimum_frames && !vm->fiber->waiting &&
           (!vm->exit_requested || vm->cleanup_depth)) {
        if (vm->options->debugger && !debug_checkpoint(vm, false)) {
            break;
        }
        if (vm->options->profile) {
            profile_switch(vm, vm->fiber, vm->fiber->frames.count);
        }
        Frame *frame = &vm->fiber->frames.data[vm->fiber->frames.count - 1];
        Value result;
        if ((vm->jit_enabled || vm->aot) && !block && !frame->ip && execute_native_function(vm, frame, &result)) {
            if (!execute_return(vm, *frame, result)) {
                return false;
            }
            continue;
        }
        Instruction ins = frame->fn->instructions.data[frame->ip++];
        Span span = active_span(frame);
        if (vm->options->crash_report) {
            crash_report_context(&frame->fn->module->source, frame->fn->module->image_path, span, frame->fn->name, (Text){0});
        }
        if (vm->heap.debug) {
            vm->heap.current_site = (AllocationSite){&frame->fn->module->source, span};
        }
        const char *failure;
        switch ((Opcode)ins.op) {
        case OP_CONST:
            write_value(vm, frame, ins.a, vm->program->constants.data[ins.b]);
            break;
        case OP_MOVE:
            write_value(vm, frame, ins.a, read_value(vm, frame, ins.b));
            break;
        case OP_FUNCTION: {
            const Function *fn = vm->program->functions.data[ins.b];
            uint64_t scene = frame->scene && frame->scene->module == fn->module ? frame->scene->id : 0;
            write_value(vm, frame, ins.a, value_scene_function(ins.b, scene));
            break;
        }
        case OP_NATIVE:
            write_value(vm, frame, ins.a, (Value){VALUE_NATIVE, {.function = ins.b}});
            break;
        case OP_GET_GLOBAL: {
            uint64_t owner;
            Slot slot = *global_slot(vm, frame, ins.b, &owner);
            if (!slot.bound) {
                Text name = vm->program->globals.data[ins.b]->name;
                return vm_error(vm, frame, span, "BL5001", "global '%.*s' used before initialization",
                                (int)name.length, name.data);
            }
            if (ins.c != LOAD_FOR_INSPECTION && !check_heap(vm, frame, span, heap_check(&vm->heap, slot.value))) {
                return false;
            }
            write_value(vm, frame, ins.a, slot.value);
            break;
        }
        case OP_INIT_GLOBAL: case OP_SET_GLOBAL: {
            const Symbol *symbol = vm->program->globals.data[ins.a];
            uint64_t owner;
            Slot *slot = global_slot(vm, frame, ins.a, &owner);
            bool init = ins.op == OP_INIT_GLOBAL;
            if (init == slot->bound || (!init && symbol->constant)) {
                return runtime_error(vm, frame, init ? "global is already initialized" :
                                     "cannot write an uninitialized or constant global");
            }
            Type type = init ? symbol->type : slot->type;
            RootLocation root = {.frame = owner, .slot = ins.a};
            if (!initialize_slot(vm, frame, span, slot, type, read_value(vm, frame, ins.b), &root)) {
                return false;
            }
            break;
        }
        case OP_BIND: case OP_SET_LOCAL: {
            Slot *slot = get_register(vm, frame, ins.a);
            Value incoming = read_value(vm, frame, ins.b);
            if (slot->cell && ins.op == OP_SET_LOCAL) {
                if (!store_cell(vm, frame, span, slot->cell, incoming)) {
                    return false;
                }
                break;
            }
            if (slot->cell) {
                value_retain(incoming);
                release_slot(slot);
                *slot = (Slot){.value = incoming};
            }
            if (ins.op == OP_SET_LOCAL && !slot->bound) {
                return runtime_error(vm, frame, "cannot write an unbound local");
            }
            Type type = ins.op == OP_BIND ? (Type)ins.c : slot->type;
            RootLocation root = {.frame = frame->id, .slot = ins.a,
                                 .scope = ins.op == OP_BIND ? active_scope(vm)->id : slot->scope};
            if (!initialize_slot(vm, frame, span, slot, type, incoming, &root)) {
                return false;
            }
            break;
        }
        case OP_UNARY:
            failure = value_unary((TokenKind)ins.operation, read_value(vm, frame, ins.b), &result);
            if (failure) {
                return runtime_error(vm, frame, failure);
            }
            write_value(vm, frame, ins.a, result);
            break;
        case OP_BINARY: case OP_BINARY_INT: {
            Value left = read_value(vm, frame, ins.b);
            Value right = read_value(vm, frame, ins.c);
            if (!check_heap(vm, frame, span, heap_check(&vm->heap, left)) ||
                !check_heap(vm, frame, span, heap_check(&vm->heap, right))) {
                return false;
            }
            TokenKind op = (TokenKind)ins.operation;
            failure = ins.op == OP_BINARY_INT ? value_binary_int(op, left, right, &result) :
                                               value_binary(op, left, right, &result);
            if (failure) {
                return runtime_error(vm, frame, failure);
            }
            write_value(vm, frame, ins.a, result);
            break;
        }
        case OP_INTERPOLATE:
            if (!execute_interpolation(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_INDEX:
            if (!index_value(vm, frame, read_value(vm, frame, ins.b), read_value(vm, frame, ins.c),
                             NULL, &result)) {
                return false;
            }
            write_value(vm, frame, ins.a, result);
            value_release(result);
            break;
        case OP_METHOD:
            if (!method_value(vm, frame, read_value(vm, frame, ins.b), read_value(vm, frame, ins.c), &result)) {
                return false;
            }
            write_value(vm, frame, ins.a, result);
            value_release(result);
            break;
        case OP_ENUM_METHOD:
            write_value(vm, frame, ins.a, bind_enum_method((EnumValue){.type = ins.b}, (NativeId)ins.c));
            break;
        case OP_SET_INDEX:
            if (!set_index(vm, frame, read_value(vm, frame, ins.a), read_value(vm, frame, ins.b),
                           read_value(vm, frame, ins.c))) {
                return false;
            }
            break;
        case OP_WRITE_PATH:
            if (!write_path(vm, frame, frame->fn->writes.data[ins.a], read_value(vm, frame, ins.b))) {
                return false;
            }
            break;
        case OP_RECORD_GET:
            if (!check_heap(vm, frame, span, heap_record_get(&vm->heap, read_value(vm, frame, ins.b),
                                                             ins.c, &result))) {
                return false;
            }
            write_value(vm, frame, ins.a, result);
            break;
        case OP_RECORD_SET:
            if (!check_heap(vm, frame, span, heap_record_set(&vm->heap, read_value(vm, frame, ins.a),
                                                             ins.b, read_value(vm, frame, ins.c)))) {
                return false;
            }
            break;
        case OP_ARRAY:
            if (!execute_array(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_DICT: case OP_DICT_KEYS:
            if (!execute_dictionary(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_NEW_ARRAY: {
            size_t count;
            if (!array_index(read_value(vm, frame, ins.b), &count)) {
                return runtime_error(vm, frame, "packed array size must be a nonnegative exact integer");
            }
            if (!make_array(vm, frame, (Type)ins.c, count, &result)) {
                return false;
            }
            write_value(vm, frame, ins.a, result);
            break;
        }
        case OP_BOOL: case OP_JUMP_FALSE: case OP_JUMP_TRUE: {
            Value value = read_value(vm, frame, ins.a);
            if (value.kind != VALUE_BOOL) {
                return vm_error(vm, frame, span, "BL5001", "expected bool, got %s",
                                type_name(value_type(value)));
            }
            if ((ins.op == OP_JUMP_FALSE && !value.as.boolean) ||
                (ins.op == OP_JUMP_TRUE && value.as.boolean)) {
                frame->ip = ins.b;
            }
            break;
        }
        case OP_JUMP:
            frame->ip = ins.a;
            break;
        case OP_SWITCH: {
            Value selector = read_value(vm, frame, ins.a);
            Type type = value_type(selector);
            if (selector.kind != VALUE_ENUM && type != TYPE_BOOL && type != TYPE_STRING && !type_is_number(type)) {
                return vm_error(vm, frame, span, "BL5001", "switch requires a number, string, bool, or enum");
            }
            if (!ins.c) {
                break;
            }
            // The first jump is the default, followed by consecutive values starting at base.
            Value base = vm->program->constants.data[ins.b];
            int64_t first = 0, key = 0;
            bool comparable = base.kind == VALUE_ENUM ? selector.kind == VALUE_ENUM &&
                base.as.enumeration.type == selector.as.enumeration.type :
                value_as_integer(base, &first) && value_as_integer(selector, &key);
            if (base.kind == VALUE_ENUM && comparable) {
                first = base.as.enumeration.integer;
                key = selector.as.enumeration.integer;
            }
            uint64_t offset = comparable && key >= first ? (uint64_t)key - (uint64_t)first : ins.c;
            uint32_t entry = frame->ip + (offset < ins.c ? (uint32_t)offset + 1 : 0);
            frame->ip = frame->fn->instructions.data[entry].a;
            break;
        }
        case OP_JUMP_UNWIND: {
            Frame origin = *frame;
            size_t count = frame->scope_base + 1 + ins.b;
            if (count > vm->fiber->scopes.count) {
                return runtime_error(vm, frame, "jump enters an inactive lexical scope");
            }
            while (vm->fiber->scopes.count > count) {
                if (!pop_scope(vm, origin, false)) {
                    return false;
                }
            }
            vm->fiber->frames.data[vm->fiber->frames.count - 1].ip = ins.a;
            break;
        }
        case OP_SCOPE_ENTER:
            if (!push_scope(vm, frame)) {
                return false;
            }
            break;
        case OP_SCOPE_EXIT:
            if (vm->fiber->scopes.count <= frame->scope_base + 1) {
                return runtime_error(vm, frame, "cannot leave the function's root scope");
            }
            if (!pop_scope(vm, *frame, false)) {
                return false;
            }
            break;
        case OP_TRY: {
            Scope *scope = active_scope(vm);
            if (scope->catches || vm->fiber->scopes.count <= frame->scope_base + 1) {
                return runtime_error(vm, frame, "invalid protected scope");
            }
            scope->catches = true;
            scope->handler = ins.b;
            scope->destination = ins.a;
            break;
        }
        case OP_THROW:
            return raise_string(vm, frame, read_value(vm, frame, ins.a));
        case OP_DEFER_CALL: case OP_DEFER_BLOCK:
            if (!register_defer(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_DEFER_END:
            return (block && vm->fiber->frames.count == minimum_frames + 1) ||
                runtime_error(vm, frame, "unexpected end of deferred block");
        case OP_CLOSURE:
            if (!execute_closure(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_GET_CAPTURE: case OP_SET_CAPTURE: {
            Cell *cell = frame_capture(frame, ins.op == OP_GET_CAPTURE ? ins.b : ins.a);
            if (!cell) {
                return runtime_error(vm, frame, "invalid closure capture");
            }
            if (ins.op == OP_GET_CAPTURE) {
                if (ins.c != LOAD_FOR_INSPECTION && !check_heap(vm, frame, span, heap_check(&vm->heap, cell->value))) {
                    return false;
                }
                write_value(vm, frame, ins.a, heap_borrow(cell->value));
            } else if (!store_cell(vm, frame, span, cell, read_value(vm, frame, ins.b))) {
                return false;
            }
            break;
        }
        case OP_SELF:
            write_value(vm, frame, ins.a, frame->self);
            break;
        case OP_SIGNAL: {
            AllocationSite site = {&frame->fn->module->source, span};
            const SignalInfo *definition = &frame->fn->signals.data[ins.b];
            if (!check_heap(vm, frame, span,
                            heap_make_signal(&vm->heap, definition, frame->id, site, &result))) {
                return false;
            }
            heap_root_scope(&vm->heap, result, active_scope(vm)->id);
            write_value(vm, frame, ins.a, result);
            break;
        }
        case OP_CALL: case OP_AWAIT_CALL:
            if (!invoke(vm, *frame, read_value(vm, frame, ins.b), frame->fn->calls.data[ins.c],
                        ins.a, NULL, ins.op == OP_AWAIT_CALL)) {
                return false;
            }
            break;
        case OP_AWAIT: {
            Value value = read_value(vm, frame, ins.a);
            if (vm->lifecycle_depth) return runtime_error(vm, frame, "lifecycle callbacks cannot await");
            if (vm->cleanup_depth) {
                return runtime_error(vm, frame, "deferred code cannot await");
            }
            if (vm->collection_callback_depth) {
                return runtime_error(vm, frame, "collection callbacks cannot await");
            }
            if (vm->rpc_callback_depth) {
                return runtime_error(vm, frame, "RPC handlers cannot await");
            }
            if (value.kind == VALUE_BOOL) {
                if (!value.as.boolean) {
                    if (!schedule_frame(vm, frame)) {
                        return false;
                    }
                    frame->ip = ins.b;
                }
            } else if (value.kind == VALUE_NATIVE && value.as.function == NATIVE_TIME_FRAME) {
                if (!schedule_frame(vm, frame)) {
                    return false;
                }
            } else if (value.kind == VALUE_SIGNAL) {
                if (!heap_signal(&vm->heap, value.as.object.handle)) {
                    return runtime_error(vm, frame, "signal was destroyed");
                }
                vm->fiber->waiting = true;
                vm->fiber->scaled_wait = false;
                vm->fiber->wait_signal = value.as.object.handle;
                vm->fiber->wake = UINT64_MAX;
            } else {
                return runtime_error(vm, frame, "await requires a signal, time.frame or a boolean condition");
            }
            write_value(vm, frame, ins.a, (Value){.kind = VALUE_VOID});
            break;
        }
        case OP_RETURN:
            if (block && vm->fiber->frames.count == minimum_frames + 1) {
                return runtime_error(vm, frame, "return inside deferred block");
            }
            Value returned = ins.a == NO_INDEX ? (Value){.kind = VALUE_VOID} : read_value(vm, frame, ins.a);
            if (!execute_return(vm, *frame, returned)) {
                return false;
            }
            break;
        case OP_RANGE_START:
            if (!execute_range_start(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_RANGE_ADVANCE:
            if (!execute_range_advance(vm, frame, ins)) {
                return false;
            }
            break;
        case OP_ITER_BEGIN: case OP_ITER_NEXT: case OP_ITER_END:
            if (!execute_iteration(vm, frame, ins)) {
                return false;
            }
            break;
        default:
            return runtime_error(vm, frame, "invalid opcode");
        }
        if (vm->fiber->diag.code) return false;
    }
    return true;
}

static bool recover_error(Vm *vm, size_t floor)
{
    if (!vm->fiber->diag.code || strcmp(vm->fiber->diag.code, "BL0001") == 0) {
        return false;
    }
    size_t count = vm->fiber->scopes.count;
    while (count > floor && !vm->fiber->scopes.data[count - 1].catches) {
        --count;
    }
    if (count <= floor) {
        return false;
    }
    Scope catcher = vm->fiber->scopes.data[count - 1];
    Value message = vm->fiber->exception;
    if (message.kind == VALUE_VOID) {
        StringBuilder builder = {0};
        if (!string_builder_append(&builder, text_from_cstr(vm->fiber->diag.message))) {
            return false;
        }
        message = string_builder_finish(&builder);
    }
    vm->fiber->exception = (Value){.kind = VALUE_VOID};
    while (vm->fiber->frames.data[vm->fiber->frames.count - 1].scope_base >= count) {
        pop_frame(vm, true);
    }
    Frame frame = vm->fiber->frames.data[vm->fiber->frames.count - 1];
    while (vm->fiber->scopes.count >= count) {
        pop_scope(vm, frame, true);
    }
    vm->fiber->frames.data[vm->fiber->frames.count - 1].ip = catcher.handler;
    write_value(vm, &frame, catcher.destination, message);
    value_release(message);
    restore_failure(vm, (Failure){0});
    return true;
}

static bool execute_guarded(Vm *vm, size_t minimum_frames, size_t catch_floor, bool block)
{
    const Profiler *profile = vm->options->profile;
    Fiber *previous = profile ? vm->profile_fiber : NULL;
    size_t previous_depth = previous ? vm->profile_depth : 0;
    uint64_t previous_id = previous_depth && previous_depth <= previous->frames.count ?
                           previous->frames.data[previous_depth - 1].id : 0;
    bool ok = true;
    while (!execute_until_failure(vm, minimum_frames, block)) {
        save_trace(vm);
        if (!recover_error(vm, catch_floor)) {
            const VmDebugger *debugger = vm->options->debugger;
            if (debugger && debugger->failure) {
                debugger->failure(debugger->context, vm, &vm->fiber->diag);
            }
            ok = false;
            break;
        }
    }
    if (profile) {
        bool live = previous_id && previous_depth <= previous->frames.count &&
                    previous->frames.data[previous_depth - 1].id == previous_id;
        profile_switch(vm, live ? previous : NULL, live ? previous_depth : 0);
    }
    return ok;
}

static void run_deferred(Vm *vm, Frame frame, Deferred deferred)
{
    size_t frames = vm->fiber->frames.count;
    size_t scopes = vm->fiber->scopes.count;
    bool was_waiting = vm->fiber->waiting;
    vm->fiber->waiting = false;
    ++vm->cleanup_depth;
    if (deferred.block) {
        vm->fiber->frames.data[frames - 1].ip = deferred.operand;
        execute_guarded(vm, frames - 1, scopes, true);
    } else {
        vm->fiber->frames.data[frames - 1].ip = deferred.origin;
        Frame caller = frame;
        caller.ip = deferred.origin;
        CallSite site = frame.fn->calls.data[deferred.operand];
        const Value *captured = site.count ? vm->fiber->captures.data + deferred.capture_base : NULL;
        if (invoke(vm, caller, deferred.callable, site, NO_INDEX, captured, false)) {
            execute_guarded(vm, frames, scopes, false);
        } else {
            save_trace(vm);
        }
    }
    while (vm->fiber->frames.count > frames) {
        pop_frame(vm, true);
    }
    while (vm->fiber->scopes.count > scopes) {
        pop_scope(vm, frame, true);
    }
    vm->fiber->frames.data[frames - 1].ip = frame.ip;
    while (vm->fiber->captures.count > deferred.capture_base) {
        value_release(vm->fiber->captures.data[--vm->fiber->captures.count]);
    }
    value_release(deferred.callable);
    --vm->cleanup_depth;
    vm->fiber->waiting = was_waiting;
}

static Failure dispose_fiber(Vm *vm, Fiber *fiber)
{
    vm->fiber = fiber;
    dialog_destroy(fiber->dialog);
    fiber->dialog = NULL;
    clear_rpc_wait(vm, fiber);
    while (fiber->frames.count) {
        pop_frame(vm, true);
    }
    Failure failure = take_failure(vm);
    for (size_t i = 0; i < fiber->captures.count; ++i) {
        value_release(fiber->captures.data[i]);
    }
    value_release(fiber->result);
    free(fiber->registers);
    free(fiber->iterations);
    free(fiber->scopes.data);
    free(fiber->frames.data);
    free(fiber->profile_calls);
    free(fiber->defers.data);
    free(fiber->captures.data);
    free(fiber->origin.data);
    free(fiber->launch_scenes.data);
    *fiber = (Fiber){0};
    return failure;
}

static void discard_failure(Failure failure)
{
    value_release(failure.exception);
    free(failure.trace.data);
}


enum { SCENE_LIMIT = 4096, SCENE_BOUNDARY_LIMIT = SCENE_LIMIT * 2 };

static bool scene_diagnostic(Vm *vm, const Frame *frame, const Diagnostic *diagnostic)
{
    if (diagnostic->source) {
        size_t line, column;
        source_location(diagnostic->source, diagnostic->span.start, &line, &column);
        return vm_error(vm, frame, active_span(frame), "BL5001", "scene.add: %s:%zu:%zu [%s] %s",
                        diagnostic->source->path, line, column, diagnostic->code, diagnostic->message);
    }
    return vm_error(vm, frame, active_span(frame), "BL5001", "scene.add: %s", diagnostic->message);
}

static void bind_module_functions(Vm *vm, const Module *module, Scene *scene)
{
    for (uint32_t i = 0; i < module->global_count; ++i) {
        uint32_t index = module->global_first + i;
        const Symbol *symbol = vm->program->globals.data[index];
        if (symbol->function != NO_INDEX) {
            Slot *slot = scene ? &scene->globals[i] : &vm->globals[index];
            *slot = (Slot){.value = value_scene_function(symbol->function, scene ? scene->id : 0),
                           .type = TYPE_FN, .bound = true};
        }
    }
}

static bool install_scene_code(Vm *vm, Program *stage, const Frame *caller)
{
    if (!stage->root) {
        return true;
    }
    size_t globals = vm->program->globals.count;
    size_t modules = vm->program->order.count;
    if (!reserve(&vm->globals, &vm->globals_capacity, stage->globals.count, sizeof *vm->globals) ||
        !reserve(&vm->module_states, &vm->module_capacity, stage->order.count, sizeof *vm->module_states) ||
        !types_clone(&vm->heap.types, &stage->types)) {
        return vm_error(vm, caller, active_span(caller), "BL0001", "cannot install scene code");
    }
    if (stage->globals.count > globals) {
        memset(vm->globals + globals, 0, (stage->globals.count - globals) * sizeof *vm->globals);
    }
    memset(vm->module_states + modules, 0, (stage->order.count - modules) * sizeof *vm->module_states);
    program_commit_extension(&vm->scene_program, stage);
    vm->program = &vm->scene_program;
    for (size_t i = modules; i < vm->program->order.count; ++i) {
        bind_module_functions(vm, vm->program->order.data[i], NULL);
    }
    return true;
}

static bool scene_available(Vm *vm, const Frame *frame)
{
    if (vm->lifecycle_depth) return runtime_error(vm, frame, "scene creation cannot reenter a lifecycle callback");
    if (vm->scene_shutdown) {
        return runtime_error(vm, frame, "scene.add: scene shutdown has started");
    }
    if (vm->scene_count >= SCENE_LIMIT || vm->last_frame == UINT64_MAX) {
        return runtime_error(vm, frame, "scene.add: scene identity or capacity limit reached");
    }
    return true;
}

static bool scene_attach(Vm *vm, const Frame *frame, const Slot *args, const Scene *previous,
                         Module *module, Program *stage, Value *result)
{
    const Program *code = stage->root ? stage : vm->program;
    Diagnostic diagnostic = {0};
    const Symbol *callbacks[SCENE_CALLBACK_COUNT] = {0};
    if (!program_scene_callbacks(code, module, callbacks, &diagnostic)) {
        return scene_diagnostic(vm, frame, &diagnostic);
    }
    bool ok;
    Scene *scene = calloc(1, sizeof *scene);
    if (scene && module->global_count) {
        scene->globals = calloc(module->global_count, sizeof *scene->globals);
    }
    if (!scene || (module->global_count && !scene->globals) ||
        !reserve(&vm->scenes, &vm->scene_capacity, vm->scene_count + 1, sizeof *vm->scenes)) {
        vm_error(vm, frame, active_span(frame), "BL0001", "cannot allocate scene instance");
        ok = false;
    } else {
        ok = install_scene_code(vm, stage, frame);
    }
    if (!ok) {
        if (scene) {
            free(scene->globals);
            free(scene);
        }
        return false;
    }
    scene->module = module;
    for (size_t i = 0; i < SCENE_CALLBACK_COUNT; ++i) {
        scene->callbacks[i] = callbacks[i];
    }
    scene->id = ++vm->last_frame;
    scene->layer = args[1].bound ? args[1].value.as.integer : previous ? previous->layer : 0;
    scene->active = args[2].bound ? args[2].value.as.boolean : !previous || previous->active;
    scene->visible = args[3].bound ? args[3].value.as.boolean : !previous || previous->visible;
    scene->input_enabled = args[4].bound ? args[4].value.as.boolean : !previous || previous->input_enabled;
    bind_module_functions(vm, module, scene);
    vm->scenes[vm->scene_count++] = scene;
    vm->scene_sort = true;
    *result = (Value){VALUE_SCENE, {.scene = scene->id}};
    return true;
}

static bool xpack_add_scene(Vm *vm, const Frame *frame, int64_t id, const Slot *args,
                            const Scene *previous, Value *result)
{
    XPack *pack = xpack_find(&vm->xpacks, id);
    if (!pack) {
        return runtime_error(vm, frame, "unknown XPack mount id");
    }
    if (!pack->allow_scripts) {
        return runtime_error(vm, frame, "XPack scripts require explicit permission at mount");
    }
    Text path = value_string_text(args[0].value);
    if (pack->module_count) {
        Module *module = xpack_module(vm->program, pack->first_module, pack->module_count, path);
        Program stage = {0};
        return module ? scene_attach(vm, frame, args, previous, module, &stage, result) :
                        runtime_error(vm, frame, "scene is absent from the XPack");
    }
    Program expansion = {0}, stage = {0};
    Diagnostic diagnostic = {0};
    bool ok = xpack_image(pack, vm->program->root, &expansion, &diagnostic);
    size_t first = vm->program->order.count, count = expansion.order.count;
    Module *module = ok ? xpack_module(&expansion, 0, count, path) : NULL;
    if (ok && !module) {
        diagnostic_set(&diagnostic, NULL, (Span){0}, "BL4101", "scene is absent from the XPack");
        ok = false;
    }
    if (ok) {
        ok = program_link_pack(&stage, vm->program, &vm->heap.types, &expansion, id, &diagnostic);
    }
    if (!ok) {
        scene_diagnostic(vm, frame, &diagnostic);
    } else {
        ok = scene_attach(vm, frame, args, previous, module, &stage, result);
    }
    if (ok) {
        pack->first_module = first;
        pack->module_count = count;
    }
    program_destroy(&stage);
    program_destroy(&expansion);
    return ok;
}

static bool scene_add(Vm *vm, const Frame *frame, const Slot *args, const Scene *previous, Value *result)
{
    if (!scene_available(vm, frame)) {
        return false;
    }
    if (frame->fn->module->pack) {
        return xpack_add_scene(vm, frame, frame->fn->module->pack, args, previous, result);
    }
    Program stage = {0};
    Module *module = NULL;
    Diagnostic diagnostic = {0};
    Text path = value_string_text(args[0].value);
    bool ok;
    if (!vm->program->from_image && vm->options->source_scene_loader) {
        ok = vm->options->source_scene_loader(&stage, vm->program, &vm->heap.types, path, &module, &diagnostic);
    } else {
        module = program_compiled_scene(vm->program, path, &diagnostic);
        ok = module != NULL;
    }
    if (!ok) {
        scene_diagnostic(vm, frame, &diagnostic);
    } else {
        ok = scene_attach(vm, frame, args, previous, module, &stage, result);
    }
    program_destroy(&stage);
    return ok;
}

static bool scene_get(Vm *vm, const Frame *frame, Text path, Value *result)
{
    Module *module = NULL;
    Diagnostic diagnostic = {0};
    int64_t pack_id = frame->fn->module->pack;
    if (pack_id) {
        const XPack *pack = xpack_find(&vm->xpacks, pack_id);
        if (pack) {
            module = xpack_module(vm->program, pack->first_module, pack->module_count, path);
        }
    } else if (!vm->program->from_image && vm->options->source_scene_loader) {
        vm->options->source_scene_loader(NULL, vm->program, &vm->heap.types, path, &module, &diagnostic);
    } else {
        module = program_compiled_scene(vm->program, path, &diagnostic);
    }

    *result = (Value){.kind = VALUE_NIL};
    if (!module) {
        return true;
    }
    for (size_t i = 0; i < vm->scene_count; ++i) {
        const Scene *scene = vm->scenes[i];
        if (!scene || scene->retiring || scene->module != module) {
            continue;
        }
        if (result->kind == VALUE_SCENE) {
            return vm_error(vm, frame, active_span(frame), "BL5001",
                            "scene.get: ambiguous path '%.*s' matches multiple scene instances",
                            (int)(path.length > 256 ? 256 : path.length), path.data);
        }
        *result = (Value){VALUE_SCENE, {.scene = scene->id}};
    }
    return true;
}

static bool xpack_metadata(Vm *vm, const Frame *frame, const XPack *pack, Value *result)
{
    const PublishManifest *manifest = &pack->manifest;
    static const char *const fields[] = {"id", "name", "version", "author", "description", "game", "game_version",
                                         "mount", "mount_id", "has_scripts", "scripts_allowed"};
    const Text strings[] = {manifest->id, manifest->name, manifest->version, manifest->author, manifest->description,
                            manifest->game, manifest->game_version, manifest->mount};
    enum { TEXT_FIELDS = sizeof strings / sizeof *strings };
    Value values[sizeof fields / sizeof *fields] = {
        [TEXT_FIELDS] = pack->id ? value_integer(pack->id) : (Value){.kind = VALUE_NIL},
        [TEXT_FIELDS + 1] = value_bool(pack->has_scripts),
        [TEXT_FIELDS + 2] = value_bool(pack->allow_scripts),
    };
    bool ok = true;
    for (size_t i = 0; ok && i < TEXT_FIELDS; ++i) {
        ok = owned_string(vm, frame, strings[i], &values[i]);
    }
    if (ok) {
        ok = named_values(vm, frame, fields, values, sizeof values / sizeof *values, result);
    }
    for (size_t i = 0; i < TEXT_FIELDS; ++i) {
        value_release(values[i]);
    }
    if (!ok) {
        return false;
    }

    Span span = active_span(frame);
    AllocationSite site = {&frame->fn->module->source, span};
    Value dependencies = {0};
    HeapStatus status = heap_make_dict(&vm->heap, TYPE_STRING, TYPE_STRING, false, frame->id, site, &dependencies);
    for (size_t i = 0; ok && status == HEAP_OK && i < manifest->dependency_count; ++i) {
        const PackDependency *dependency = &manifest->dependencies[i];
        Value id = {0}, range = {0};
        ok = owned_string(vm, frame, dependency->id, &id) && owned_string(vm, frame, dependency->range, &range);
        if (ok) {
            status = heap_dict_insert(&vm->heap, dependencies, id, range, TYPE_INFER, false);
        }
        value_release(id);
        value_release(range);
    }
    if (ok && status == HEAP_OK) {
        status = heap_dict_insert(&vm->heap, *result, value_string(text_from_cstr("dependencies")),
                                  dependencies, TYPE_INFER, true);
    }
    if (!ok || status != HEAP_OK) {
        if (dependencies.kind == VALUE_DICT) {
            heap_free(&vm->heap, dependencies);
        }
        heap_free(&vm->heap, *result);
        return ok && check_heap(vm, frame, span, status);
    }
    return true;
}

static bool xpack_list(Vm *vm, const Frame *frame, Value *result)
{
    if (!make_array(vm, frame, TYPE_DICT, 0, result)) {
        return false;
    }
    Span span = active_span(frame);
    for (size_t i = 0; i < vm->xpacks.count; ++i) {
        Value metadata;
        if (!xpack_metadata(vm, frame, vm->xpacks.data[i], &metadata)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        HeapStatus status = heap_array_add(&vm->heap, *result, metadata, true);
        if (status != HEAP_OK) {
            heap_free(&vm->heap, metadata);
            heap_free(&vm->heap, *result);
            return check_heap(vm, frame, span, status);
        }
    }
    return true;
}

static bool native_xpack(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    if (operation == NATIVE_XPACK_ADD_SCENE) {
        return scene_available(vm, frame) &&
               xpack_add_scene(vm, frame, args[0].value.as.integer, args + 1, NULL, result);
    }
    if (operation == NATIVE_XPACK_UNMOUNT) {
        const char *error = xpack_unmount(&vm->xpacks, &vm->vfs, args[0].value.as.integer);
        return !error || runtime_error(vm, frame, error);
    }
    if (operation == NATIVE_XPACK_MOUNTED) {
        return xpack_list(vm, frame, result);
    }
    bool inspect = operation == NATIVE_XPACK_INSPECT;
    uint8_t *key;
    if (!native_archive_key(vm, frame, &args[inspect ? 1 : 3], &key)) {
        return false;
    }
    char *path = NULL;
    const char *error = path_project(vm->program->root, value_string_text(args[0].value), &path);
    if (error) {
        return runtime_error(vm, frame, error);
    }
    if (inspect) {
        XPack *pack;
        error = xpack_open(&vm->vfs, path, key, &pack);
        free(path);
        if (error) {
            return runtime_error(vm, frame, error);
        }
        bool ok = xpack_metadata(vm, frame, pack, result);
        xpack_close(pack);
        return ok;
    }
    int64_t id;
    error = xpack_mount(&vm->xpacks, &vm->vfs, vm->program, vm->options->base_archive, path, key,
                        args[1].bound && args[1].value.as.boolean,
                        args[2].bound && args[2].value.as.boolean, &id);
    free(path);
    if (error) {
        return runtime_error(vm, frame, error);
    }
    *result = value_integer(id);
    return true;
}

static bool steam_error(Vm *vm, const Frame *frame, NativeId op, const char *error)
{
    return !error || vm_error(vm, frame, active_span(frame), "BL5001", "steam.%s: %s", natives[op].name.data, error);
}

static bool steam_text_arg(Text text, char *buffer, size_t capacity, bool empty)
{
    if (!text.length) {
        buffer[0] = '\0';
        return empty;
    }
    if (text.length >= capacity || memchr(text.data, 0, text.length) || !valid_utf8(text)) {
        return false;
    }
    memcpy(buffer, text.data, text.length);
    buffer[text.length] = '\0';
    return true;
}

static bool steam_id_arg(Value value, uint64_t *id)
{
    Text text = value_string_text(value);
    uint64_t number = 0;
    if (!text.length || text.length > 20) {
        return false;
    }
    for (size_t i = 0; i < text.length; ++i) {
        char code = text.data[i];
        if (code < '0' || code > '9' || number > (UINT64_MAX - (unsigned)(code - '0')) / 10) {
            return false;
        }
        number = number * 10 + (unsigned)(code - '0');
    }
    *id = number;
    return number != 0;
}

static bool steam_id_value(Vm *vm, const Frame *frame, uint64_t id, Value *result)
{
    char text[21];
    snprintf(text, sizeof text, "%" PRIu64, id);
    return owned_string(vm, frame, text_from_cstr(text), result);
}

static bool steam_rows(Vm *vm, const Frame *frame, const BlitSteamReply *reply, bool ranks, Value *result)
{
    if (!make_array(vm, frame, ranks ? TYPE_DICT : TYPE_STRING, 0, result)) {
        return false;
    }
    Span span = active_span(frame);
    for (size_t i = 0; i < reply->count; ++i) {
        Value id;
        if (!steam_id_value(vm, frame, reply->rows[i].id, &id)) {
            heap_free(&vm->heap, *result);
            return false;
        }
        Value item = id;
        if (ranks) {
            const char *const fields[] = {"user", "rank", "score"};
            Value values[] = {id, value_integer(reply->rows[i].rank), value_integer(reply->rows[i].score)};
            bool ok = named_values(vm, frame, fields, values, 3, &item);
            value_release(id);
            if (!ok) {
                heap_free(&vm->heap, *result);
                return false;
            }
        }
        HeapStatus status = heap_array_add(&vm->heap, *result, item, true);
        if (status != HEAP_OK) {
            if (ranks) {
                heap_free(&vm->heap, item);
            }
            heap_free(&vm->heap, *result);
        }
        value_release(item);
        if (!check_heap(vm, frame, span, status)) {
            return false;
        }
    }
    return true;
}

static bool steam_result_value(Vm *vm, const Frame *frame, unsigned status, const BlitSteamReply *reply, Value *result)
{
    if (status == BLIT_STEAM_PENDING) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    switch (reply->operation) {
    case BLIT_STEAM_LEADERBOARD: case BLIT_STEAM_LOBBY_CREATE: case BLIT_STEAM_LOBBY_JOIN: {
        Value fields[] = {value_bool(status != BLIT_STEAM_MISSING), {.kind = VALUE_NIL}};
        const char *const names[] = {"found", "id"};
        bool ok = (status == BLIT_STEAM_MISSING || steam_id_value(vm, frame, reply->id, fields + 1)) &&
                  named_values(vm, frame, names, fields, 2, result);
        value_release(fields[1]);
        return ok;
    }
    case BLIT_STEAM_UPLOAD_SCORE: {
        Value fields[] = {value_bool(reply->value != 0), value_integer(reply->rows[0].rank), value_integer(reply->rows[0].score)};
        const char *const names[] = {"changed", "rank", "score"};
        return named_values(vm, frame, names, fields, 3, result);
    }
    case BLIT_STEAM_LOBBY_FIND: case BLIT_STEAM_LEADERBOARD_ENTRIES:
        return steam_rows(vm, frame, reply, reply->operation == BLIT_STEAM_LEADERBOARD_ENTRIES, result);
    default: return steam_error(vm, frame, NATIVE_STEAM_RESULT, "unknown Steam reply type");
    }
}

static bool steam_cloud_read(Vm *vm, const Frame *frame, BlitSteamRequest request, Value *result)
{
    BlitSteamReply reply;
    uint32_t status = steam_execute(&vm->steam, &request, &reply);
    if (status == BLIT_STEAM_MISSING) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    if (status != BLIT_STEAM_OK || reply.value < 0 || reply.value > BLIT_STEAM_CLOUD_LIMIT) {
        return steam_error(vm, frame, NATIVE_STEAM_CLOUD_READ, reply.error[0] ? reply.error : "invalid Cloud file size");
    }
    size_t size = (size_t)reply.value;
    uint8_t *data = size ? malloc(size) : NULL;
    if (size && !data) {
        return steam_error(vm, frame, NATIVE_STEAM_CLOUD_READ, "cannot allocate Cloud file bytes");
    }
    request.operation = BLIT_STEAM_CLOUD_READ;
    request.output = data;
    request.size = size;
    status = steam_execute(&vm->steam, &request, &reply);
    if (status != BLIT_STEAM_OK || reply.value != (int64_t)size) {
        free(data);
        return steam_error(vm, frame, NATIVE_STEAM_CLOUD_READ, reply.error[0] ? reply.error : "Cloud file changed while reading");
    }
    return native_bytes(vm, frame, (FileBytes){data, size, size}, result);
}

static bool steam_mount_workshop(Vm *vm, const Frame *frame, const Slot *args, const char *directory, Value *result)
{
    const NativeId op = NATIVE_STEAM_WORKSHOP_MOUNT;
    Text name = value_string_text(args[1].value);
    char member[256];
    if (!steam_text_arg(name, member, sizeof member, false) || strpbrk(member, "/\\:") ||
        !text_equal(path_extension(member), text_from_cstr("xpack"))) {
        return steam_error(vm, frame, op, "expected an XPack filename in the Workshop item directory");
    }
    uint8_t *key;
    if (!native_archive_key(vm, frame, args + 4, &key)) {
        return false;
    }
    char *base = valid_utf8(text_from_cstr(directory)) ? path_real(directory, true) : NULL;
    char *joined = base ? path_combine(base, name) : NULL;
    char *path = joined ? path_real(joined, false) : NULL;
    int64_t mounted;
    const char *failure = !path || !path_contains(base, path) ? "XPack is unavailable inside the Workshop item directory" :
        xpack_mount(&vm->xpacks, &vm->vfs, vm->program, vm->options->base_archive, path, key,
                    args[2].bound && args[2].value.as.boolean, args[3].bound && args[3].value.as.boolean, &mounted);
    free(path);
    free(joined);
    free(base);
    if (failure) {
        return steam_error(vm, frame, op, failure);
    }
    *result = value_integer(mounted);
    return true;
}

static InputActionKey steam_input_key(const SteamInputMap *map)
{
    return (InputActionKey){text_from_cstr(map->action), text_from_cstr(map->context), map->player};
}

static bool steam_input_bind(Vm *vm, const Frame *frame, const Slot *args)
{
    InputActionKey key = input_action_key(args[0], args[2], args[3]);
    SteamInputMap map = {.player = key.player, .controller = args[4].bound ? args[4].value.as.integer : 0};
    if (!vm->steam_input_active || !vm->input) {
        return steam_error(vm, frame, NATIVE_STEAM_INPUT_BIND, "start Steam Input and bind a Blit action first");
    }
    const Text *controls;
    size_t count;
    const char *failure = input_bindings(vm->input, key, &controls, &count);
    if (failure || !count || map.controller < 0 || map.controller >= 32 ||
        !steam_text_arg(key.action, map.action, sizeof map.action, false) ||
        !steam_text_arg(key.context, map.context, sizeof map.context, false) ||
        !steam_text_arg(value_string_text(args[1].value), map.steam_action, sizeof map.steam_action, false)) {
        return steam_error(vm, frame, NATIVE_STEAM_INPUT_BIND,
                           failure ? failure : "expected a bound Blit action, Steam action name and controller in 0..31");
    }
    BlitSteamRequest request = {.operation = BLIT_STEAM_INPUT_DIGITAL, .name = map.steam_action, .first = map.controller};
    BlitSteamReply reply;
    if (steam_execute(&vm->steam, &request, &reply) != BLIT_STEAM_OK) {
        return steam_error(vm, frame, NATIVE_STEAM_INPUT_BIND, reply.error);
    }
    size_t index = 0;
    for (; index < vm->steam_action_count; ++index) {
        InputActionKey previous = steam_input_key(vm->steam_actions + index);
        if (key.player == previous.player && text_equal(key.action, previous.action) && text_equal(key.context, previous.context)) {
            break;
        }
    }
    if (index == vm->steam_action_count) {
        if (index == BLIT_STEAM_ROWS || !reserve(&vm->steam_actions, &vm->steam_action_capacity, index + 1, sizeof map)) {
            return steam_error(vm, frame, NATIVE_STEAM_INPUT_BIND, "cannot add another Steam Input action mapping");
        }
        ++vm->steam_action_count;
    }
    vm->steam_actions[index] = map;
    if (vm->input_trace.mode != INPUT_TRACE_REPLAY) {
        input_external_action(vm->input, key, reply.value != 0);
    }
    return true;
}

static bool steam_poll_input(Vm *vm, const Frame *frame)
{
    if (vm->input_trace.mode == INPUT_TRACE_REPLAY) {
        return true;
    }
    for (size_t i = 0; vm->steam_input_active && i < vm->steam_action_count; ++i) {
        SteamInputMap *map = vm->steam_actions + i;
        BlitSteamRequest request = {.operation = BLIT_STEAM_INPUT_DIGITAL, .name = map->steam_action, .first = map->controller};
        BlitSteamReply reply;
        if (steam_execute(&vm->steam, &request, &reply) != BLIT_STEAM_OK) {
            input_clear_external_actions(vm->input);
            return steam_error(vm, frame, NATIVE_STEAM_POLL, reply.error);
        }
        input_external_action(vm->input, steam_input_key(map), reply.value != 0);
    }
    return true;
}

static bool native_steam(Vm *vm, const Frame *frame, NativeId op, const Slot *args, Value *result)
{
    BlitSteamReply reply;
    if (op == NATIVE_STEAM_INIT) {
        return steam_error(vm, frame, op, steam_initialize(&vm->steam, &reply));
    }
    if (op == NATIVE_STEAM_SHUTDOWN) {
        input_clear_external_actions(vm->input);
        vm->steam_input_active = false;
        vm->steam_action_count = 0;
        steam_shutdown(&vm->steam);
        return true;
    }
    if (!vm->steam.initialized) {
        return steam_error(vm, frame, op, "Steamworks is not initialized");
    }
    if (op == NATIVE_STEAM_INPUT_BIND) {
        return steam_input_bind(vm, frame, args);
    }

    BlitSteamRequest request = {0};
    char name[256], text[BLIT_STEAM_TEXT];
    int name_arg = -1, text_arg = -1;
    bool async = false, steam_id = false;
    switch (op) {
    case NATIVE_STEAM_POLL: request.operation = BLIT_STEAM_POLL; break;
    case NATIVE_STEAM_RESULT: case NATIVE_STEAM_CANCEL:
        if (args[0].value.as.integer <= 0) {
            return steam_error(vm, frame, op, "expected a positive request ticket");
        }
        request.operation = op == NATIVE_STEAM_RESULT ? BLIT_STEAM_RESULT : BLIT_STEAM_CANCEL;
        request.ticket = (uint64_t)args[0].value.as.integer;
        break;
    case NATIVE_STEAM_ACHIEVED: case NATIVE_STEAM_UNLOCK: case NATIVE_STEAM_LEADERBOARD:
        request.operation = op == NATIVE_STEAM_ACHIEVED ? BLIT_STEAM_ACHIEVED :
                            op == NATIVE_STEAM_UNLOCK ? BLIT_STEAM_UNLOCK : BLIT_STEAM_LEADERBOARD;
        name_arg = 0;
        async = op == NATIVE_STEAM_LEADERBOARD;
        break;
    case NATIVE_STEAM_STORE_STATS: request.operation = BLIT_STEAM_STORE_STATS; break;
    case NATIVE_STEAM_UPLOAD_SCORE:
        request.operation = BLIT_STEAM_UPLOAD_SCORE;
        request.first = args[1].value.as.integer;
        request.flags = !args[2].bound || args[2].value.as.boolean;
        if (request.first < INT32_MIN || request.first > INT32_MAX) {
            return steam_error(vm, frame, op, "score must fit a signed 32-bit integer");
        }
        steam_id = async = true;
        break;
    case NATIVE_STEAM_LEADERBOARD_ENTRIES:
        request.operation = BLIT_STEAM_LEADERBOARD_ENTRIES;
        request.first = args[1].value.as.integer;
        request.last = args[2].value.as.integer;
        if (request.first < 1 || request.last < request.first || request.last > INT32_MAX ||
            request.last - request.first >= BLIT_STEAM_ROWS) {
            return steam_error(vm, frame, op, "expected 1..64 consecutive positive ranks");
        }
        steam_id = async = true;
        break;
    case NATIVE_STEAM_CLOUD_READ: case NATIVE_STEAM_CLOUD_WRITE:
        request.operation = op == NATIVE_STEAM_CLOUD_READ ? BLIT_STEAM_CLOUD_SIZE : BLIT_STEAM_CLOUD_WRITE;
        name_arg = 0;
        if (op == NATIVE_STEAM_CLOUD_WRITE) {
            uint8_t *bytes;
            if (!check_heap(vm, frame, active_span(frame), heap_bytes(&vm->heap, args[1].value, &bytes, &request.size))) {
                return false;
            }
            if (request.size > BLIT_STEAM_CLOUD_LIMIT) {
                return steam_error(vm, frame, op, "Cloud file exceeds 16 MiB");
            }
            request.data = bytes;
        }
        break;
    case NATIVE_STEAM_WORKSHOP_ITEMS: request.operation = BLIT_STEAM_WORKSHOP_ITEMS; break;
    case NATIVE_STEAM_WORKSHOP_MOUNT:
        request.operation = BLIT_STEAM_WORKSHOP_PATH;
        steam_id = true;
        break;
    case NATIVE_STEAM_DLC_INSTALLED:
        request.operation = BLIT_STEAM_DLC;
        if (args[0].value.as.integer < 1 || args[0].value.as.integer > UINT32_MAX) {
            return steam_error(vm, frame, op, "expected a positive 32-bit Steam app ID");
        }
        request.id = (uint64_t)args[0].value.as.integer;
        break;
    case NATIVE_STEAM_LOBBY_CREATE: case NATIVE_STEAM_LOBBY_FIND:
        request.operation = op == NATIVE_STEAM_LOBBY_CREATE ? BLIT_STEAM_LOBBY_CREATE : BLIT_STEAM_LOBBY_FIND;
        request.first = args[0].bound ? args[0].value.as.integer : BLIT_STEAM_ROWS;
        if (request.first < 1 || request.first > BLIT_STEAM_ROWS) {
            return steam_error(vm, frame, op, "lobby count must be 1..64");
        }
        if (op == NATIVE_STEAM_LOBBY_FIND) {
            if (args[1].bound != args[2].bound) {
                return steam_error(vm, frame, op, "supply both a filter key and value");
            }
            name_arg = args[1].bound ? 1 : -1;
        } else {
            request.flags = !args[1].bound || args[1].value.as.boolean;
        }
        async = true;
        break;
    case NATIVE_STEAM_LOBBY_JOIN: case NATIVE_STEAM_LOBBY_LEAVE: case NATIVE_STEAM_LOBBY_MEMBERS:
    case NATIVE_STEAM_LOBBY_GET: case NATIVE_STEAM_LOBBY_SET: {
        uint32_t offset = (uint32_t)(op - NATIVE_STEAM_LOBBY_JOIN);
        request.operation = BLIT_STEAM_LOBBY_JOIN + offset;
        async = op == NATIVE_STEAM_LOBBY_JOIN;
        steam_id = true;
        name_arg = op == NATIVE_STEAM_LOBBY_GET || op == NATIVE_STEAM_LOBBY_SET ? 1 : -1;
        break;
    }
    case NATIVE_STEAM_PRESENCE:
        request.operation = BLIT_STEAM_PRESENCE;
        name_arg = 0;
        text_arg = args[1].bound ? 1 : -1;
        break;
    case NATIVE_STEAM_OVERLAY:
        request.operation = BLIT_STEAM_OVERLAY;
        name_arg = 0;
        break;
    case NATIVE_STEAM_OVERLAY_READY: request.operation = BLIT_STEAM_OVERLAY_READY; break;
    case NATIVE_STEAM_INPUT_START: case NATIVE_STEAM_INPUT_STOP:
        request.operation = op == NATIVE_STEAM_INPUT_START ? BLIT_STEAM_INPUT_START : BLIT_STEAM_INPUT_STOP;
        name_arg = op == NATIVE_STEAM_INPUT_START ? 0 : -1;
        break;
    default: return steam_error(vm, frame, op, "invalid Steam operation");
    }
    if (steam_id && !steam_id_arg(args[0].value, &request.id)) {
        return steam_error(vm, frame, op, "expected a positive Steam ID as a decimal string");
    }
    if (name_arg >= 0) {
        size_t capacity = op == NATIVE_STEAM_PRESENCE ? 64 : sizeof name;
        if (!steam_text_arg(value_string_text(args[name_arg].value), name, capacity, false)) {
            return steam_error(vm, frame, op, "name is empty, invalid UTF-8 or exceeds the Steam limit");
        }
        request.name = name;
    }
    if (name_arg == 1 && (op == NATIVE_STEAM_LOBBY_FIND || op == NATIVE_STEAM_LOBBY_SET)) {
        text_arg = 2;
    }
    if (text_arg >= 0) {
        size_t capacity = op == NATIVE_STEAM_PRESENCE ? 256 : sizeof text;
        if (!steam_text_arg(value_string_text(args[text_arg].value), text, capacity, true)) {
            return steam_error(vm, frame, op, "value is invalid UTF-8 or exceeds the Steam limit");
        }
        request.text = text;
    }
    if (request.operation == BLIT_STEAM_CLOUD_SIZE || request.operation == BLIT_STEAM_CLOUD_WRITE) {
        if (strpbrk(name, "/\\:") || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            return steam_error(vm, frame, op, "expected a Cloud filename");
        }
        if (op == NATIVE_STEAM_CLOUD_READ) {
            return steam_cloud_read(vm, frame, request, result);
        }
    }
    if (async) {
        if (vm->steam.last_ticket >= INT64_MAX) {
            return steam_error(vm, frame, op, "Steam request ticket limit exceeded");
        }
        request.ticket = ++vm->steam.last_ticket;
    }
    if (op == NATIVE_STEAM_INPUT_START || op == NATIVE_STEAM_INPUT_STOP) {
        vm->steam_input_active = false;
        vm->steam_action_count = 0;
        input_clear_external_actions(vm->input);
    }
    uint32_t status = steam_execute(&vm->steam, &request, &reply);
    if (status == BLIT_STEAM_FAILED) {
        return steam_error(vm, frame, op, reply.error[0] ? reply.error : "Steam operation failed");
    }
    if (op == NATIVE_STEAM_RESULT) {
        return steam_result_value(vm, frame, status, &reply, result);
    }
    if (op == NATIVE_STEAM_WORKSHOP_MOUNT && status == BLIT_STEAM_MISSING) {
        *result = (Value){.kind = VALUE_NIL};
        return true;
    }
    if (status != BLIT_STEAM_OK) {
        return steam_error(vm, frame, op, "unexpected Steam response status");
    }
    if (async) {
        *result = value_integer((int64_t)request.ticket);
        return true;
    }
    switch (op) {
    case NATIVE_STEAM_POLL: return steam_poll_input(vm, frame);
    case NATIVE_STEAM_INPUT_START: vm->steam_input_active = true; return true;
    case NATIVE_STEAM_ACHIEVED: case NATIVE_STEAM_DLC_INSTALLED: case NATIVE_STEAM_OVERLAY_READY:
        *result = value_bool(reply.value != 0);
        return true;
    case NATIVE_STEAM_WORKSHOP_ITEMS: case NATIVE_STEAM_LOBBY_MEMBERS:
        return steam_rows(vm, frame, &reply, false, result);
    case NATIVE_STEAM_WORKSHOP_MOUNT:
        return steam_mount_workshop(vm, frame, args, reply.text, result);
    case NATIVE_STEAM_LOBBY_GET: {
        Text metadata = text_from_cstr(reply.text);
        return valid_utf8(metadata) ? owned_string(vm, frame, metadata, result) :
                                      steam_error(vm, frame, op, "lobby metadata is invalid UTF-8");
    }
    default: return true;
    }
}

static bool run_scene_code(Vm *vm, Frame caller, Scene *scene, uint32_t index, bool delta, double seconds)
{
    const Function *fn = vm->program->functions.data[index];
    if (fn->may_await) {
        return runtime_error(vm, &caller, "scene initializer cannot await");
    }
    Fiber *origin = vm->fiber;
    Fiber callback = {0};
    if (origin->waiting) {
        record_fiber_origin(&callback, origin);
        vm->fiber = &callback;
    }
    size_t frames = vm->fiber->frames.count;
    size_t scopes = vm->fiber->scopes.count;
    CallArgument argument = {.span = active_span(&caller)};
    CallSite site = {.arguments = &argument, .count = delta ? 1 : 0};
    Value dt = {.kind = VALUE_FLOAT, .as.decimal = seconds};
    caller.scene = scene;
    Value callable = value_scene_function(index, scene ? scene->id : 0);
    bool ok = invoke_function(vm, caller, callable, fn, site, NO_INDEX, delta ? &dt : NULL) &&
              execute_guarded(vm, frames, scopes, false);
    if (!ok) {
        save_trace(vm);
        while (vm->fiber->frames.count > frames) {
            pop_frame(vm, true);
        }
    }
    if (vm->fiber != origin) {
        Failure failure = dispose_fiber(vm, &callback);
        vm->fiber = origin;
        ok = ok && !failure.diag.code;
        restore_failure(vm, failure);
    }
    return ok;
}

static bool call_scene(Vm *vm, Frame caller, Scene *scene, size_t role, double seconds)
{
    const Symbol *callback = scene->callbacks[role];
    return !callback || run_scene_code(vm, caller, scene, callback->function,
                                      role == LIFECYCLE_UPDATE || role == LIFECYCLE_FIXED_UPDATE, seconds);
}

static bool initialize_shared_module(Vm *vm, Frame caller, const Module *module)
{
    size_t index = module->order_index;
    ModuleState state = (ModuleState)vm->module_states[index];
    if (state == MODULE_READY || state == MODULE_EXITED) {
        return true;
    }
    if (state != MODULE_WAITING) {
        return vm_error(vm, &caller, active_span(&caller), "BL5001", "scene dependency '%s' %s",
                        module->source.path, state == MODULE_FAILED ? "failed initialization" : "is still initializing");
    }
    vm->module_states[index] = MODULE_INITIALIZING;
    bool ok = true;
    for (const Import *import = module->imports; ok && import; import = import->next) {
        if (import->module) {
            ok = initialize_shared_module(vm, caller, import->module);
        }
    }
    if (ok) {
        size_t pending = vm->pending.count;
        ok = run_scene_code(vm, caller, NULL, module->initializer, false, 0);
        if (ok && !vm->exit_requested) ok = complete_shared_module(vm, caller, module);
        if (!ok || (vm->exit_requested && vm->module_states[index] != MODULE_READY)) {
            Fiber *origin = vm->fiber;
            Failure first = take_failure(vm);
            while (vm->pending.count > pending) {
                Fiber *task = vm->pending.data[--vm->pending.count];
                Failure cleanup = dispose_fiber(vm, task);
                if (first.diag.code || !cleanup.diag.code) {
                    discard_failure(cleanup);
                } else {
                    discard_failure(first);
                    first = cleanup;
                }
                free(task);
            }
            vm->fiber = origin;
            restore_failure(vm, first);
            heap_unwind_globals(&vm->heap, module->global_first, module->global_count);
            for (uint32_t i = 0; i < module->global_count; ++i) {
                release_slot(&vm->globals[module->global_first + i]);
            }
        }
    }
    if (vm->module_states[index] != MODULE_READY) vm->module_states[index] = MODULE_FAILED;
    return ok;
}

static bool enter_scene(Vm *vm, Frame caller, Scene *scene)
{
    for (const Import *import = scene->module->imports; import; import = import->next) {
        if (import->module && !initialize_shared_module(vm, caller, import->module)) {
            return false;
        }
    }
    if (!run_scene_code(vm, caller, scene, scene->module->initializer, false, 0)) {
        return false;
    }
    scene->entered = !vm->exit_requested;
    scene->was_active = scene->active;
    return !scene->entered || call_scene(vm, caller, scene, LIFECYCLE_ENTER, 0);
}

static bool fiber_uses_scene(const Fiber *fiber, const Scene *scene)
{
    for (size_t i = 0; i < fiber->launch_scenes.count; ++i) {
        if (fiber->launch_scenes.data[i] == scene) {
            return true;
        }
    }
    for (size_t i = 0; i < fiber->frames.count; ++i) {
        if (fiber->frames.data[i].scene == scene) {
            return true;
        }
    }
    return false;
}

static void keep_scene_failure(Failure *first, Failure next)
{
    if (!first->diag.code && next.diag.code) {
        discard_failure(*first);
        *first = next;
    } else {
        discard_failure(next);
    }
}

static void compact_pending(Fibers *pending)
{
    size_t remaining = 0;
    for (size_t i = 0; i < pending->count; ++i) {
        if (pending->data[i]) {
            pending->data[remaining++] = pending->data[i];
        }
    }
    pending->count = remaining;
}

static void cancel_scene_tasks(Vm *vm, const Scene *scene)
{
    Fiber *origin = vm->fiber;
    Failure first = take_failure(vm);
    for (size_t i = 0; i < vm->pending.count; ++i) {
        Fiber *task = vm->pending.data[i];
        if (task && fiber_uses_scene(task, scene)) {
            vm->pending.data[i] = NULL;
            keep_scene_failure(&first, dispose_fiber(vm, task));
            free(task);
        }
    }
    if (!vm->dispatching_tasks) {
        compact_pending(&vm->pending);
    }
    vm->fiber = origin;
    restore_failure(vm, first);
}

static void retire_scene(Vm *vm, Frame caller, Scene *scene, bool run_exit)
{
    Scene *previous_scene = vm->retiring_scene;
    vm->retiring_scene = scene;
    Failure first = take_failure(vm);
    if (scene->entered && run_exit) {
        ++vm->cleanup_depth;
        call_scene(vm, caller, scene, LIFECYCLE_EXIT, 0);
        --vm->cleanup_depth;
        keep_scene_failure(&first, take_failure(vm));
    }
    for (size_t i = 0; i < scene->connection_count; ++i) {
        SignalState *signal = heap_signal(&vm->heap, scene->connections[i]);
        if (signal) {
            signal_disconnect_scene(signal, scene->id);
        }
    }
    heap_unwind(&vm->heap, scene->id);
    for (size_t i = 0; i < scene->module->global_count; ++i) {
        release_slot(&scene->globals[i]);
    }
    free(scene->globals);
    free(scene->connections);
    free(scene);
    vm->retiring_scene = previous_scene;
    restore_failure(vm, first);
}

static int compare_layers(const void *a, const void *b)
{
    const Scene *first = *(Scene *const *)a;
    const Scene *second = *(Scene *const *)b;
    if (first->layer != second->layer) {
        return first->layer < second->layer ? -1 : 1;
    }
    return first->id < second->id ? -1 : first->id > second->id;
}

static void sort_scene_layers(Vm *vm)
{
    if (vm->scene_sort && vm->scene_count > 1) {
        qsort(vm->scenes, vm->scene_count, sizeof *vm->scenes, compare_layers);
    }
    vm->scene_sort = false;
}

static bool flush_scenes(Vm *vm, Frame caller)
{
    if (!vm->scene_count || vm->scene_dispatch || vm->dispatch_depth || vm->fiber != vm->foreground ||
        caller.scene) {
        return true;
    }
    vm->scene_dispatch = true;
    bool ok = true, changed = true;
    size_t changes = 0;
    while (ok && changed && !vm->exit_requested) {
        changed = false;
        sort_scene_layers(vm);
        size_t count = vm->scene_count;
        for (size_t i = 0; ok && i < count && !vm->exit_requested; ++i) {
            Scene *scene = vm->scenes[i];
            if (scene->retiring) {
                if (fiber_uses_scene(vm->foreground, scene)) {
                    continue;
                }
                cancel_scene_tasks(vm, scene);
                if (heap_root_iterating(&vm->heap, scene->id)) {
                    ok = !vm->fiber->diag.code;
                    continue;
                }
                vm->scenes[i] = NULL;
                retire_scene(vm, caller, scene, true);
                ok = !vm->fiber->diag.code;
            } else if (!scene->entered) {
                ok = enter_scene(vm, caller, scene);
                if (!ok) {
                    scene->retiring = true;
                }
            } else if (scene->was_active != scene->active) {
                scene->was_active = scene->active;
                ok = call_scene(vm, caller, scene, scene->active ? SCENE_RESUME : SCENE_PAUSE, 0);
            } else {
                continue;
            }
            changed = true;
            if (++changes == SCENE_BOUNDARY_LIMIT && ok) {
                ok = runtime_error(vm, &caller, "scene changes exceeded the limit for one callback boundary");
            }
        }
        size_t count_live = 0;
        for (size_t i = 0; i < vm->scene_count; ++i) {
            if (vm->scenes[i]) {
                vm->scenes[count_live++] = vm->scenes[i];
            }
        }
        vm->scene_count = count_live;
    }
    vm->scene_dispatch = false;
    return ok;
}

static bool scene_phase(Vm *vm, Frame caller, Lifecycle role, double seconds)
{
    if (!vm->scene_count) {
        return true;
    }
    if (!flush_scenes(vm, caller)) {
        return false;
    }
    vm->scene_dispatch = true;
    bool ok = true;
    size_t count = vm->scene_count;
    for (size_t i = 0; ok && i < count && !vm->exit_requested; ++i) {
        Scene *scene = vm->scenes[i];
        if (scene->entered && !scene->retiring && (role == LIFECYCLE_DRAW ? scene->visible : scene->active)) {
            ok = call_scene(vm, caller, scene, role, seconds);
        }
    }
    vm->scene_dispatch = false;
    return ok && flush_scenes(vm, caller);
}

static bool scene_compose_custom(Vm *vm, Frame frame, const Slot *args, Rect bounds)
{
    Value effect = args[10].value;
    if (effect.kind != VALUE_FN && effect.kind != VALUE_CLOSURE) {
        return runtime_error(vm, &frame, "scene.transition: custom effect must be a Blit function");
    }
    const Function *fn = vm->program->functions.data[value_script_function(effect)];
    if (fn->may_await || fn->parameter_count != 4 || (!fn->implicit_result && fn->result != TYPE_VOID)) {
        return runtime_error(vm, &frame, "scene.transition: custom effect takes two canvases, progress and bounds");
    }
    CallArgument arguments[4] = {0};
    for (size_t i = 0; i < sizeof arguments / sizeof *arguments; ++i) {
        arguments[i].span = active_span(&frame);
    }
    Value values[] = {args[0].value, args[1].value, args[2].value, {VALUE_RECT, {.rect = bounds}}};
    CallSite site = {arguments, sizeof arguments / sizeof *arguments};
    size_t frames = vm->fiber->frames.count;
    size_t scopes = vm->fiber->scopes.count;
    bool ok = invoke_function(vm, frame, effect, fn, site, NO_INDEX, values) &&
              execute_guarded(vm, frames, scopes, false);
    if (!ok) {
        save_trace(vm);
        while (vm->fiber->frames.count > frames) {
            pop_frame(vm, true);
        }
    }
    return ok;
}

static bool scene_transition(Vm *vm, Frame frame, const Slot *args)
{
    static const Vec2 axes[SCENE_DIRECTION_COUNT] = {
        [SCENE_LEFT] = {1, 0}, [SCENE_RIGHT] = {-1, 0}, [SCENE_UP] = {0, 1}, [SCENE_DOWN] = {0, -1},
    };
    TextureSource from = {0}, to = {0};
    if (!texture_source(vm, &frame, args[0].value, &from) || !texture_source(vm, &frame, args[1].value, &to)) {
        return false;
    }
    Vec2 size;
    if (!graphics_target_size(vm->graphics, &size)) {
        return runtime_error(vm, &frame, "scene.transition: no drawing target");
    }
    Rect bounds = args[4].bound ? args[4].value.as.rect : (Rect){0, 0, size.x, size.y};
    double progress = args[2].value.as.decimal;
    if (!(progress >= 0 && progress <= 1 && fabs(bounds.x) <= 1e9 && fabs(bounds.y) <= 1e9 &&
          bounds.width > 0 && bounds.width <= 1e9 && bounds.height > 0 && bounds.height <= 1e9)) {
        return runtime_error(vm, &frame, "scene.transition: progress needs 0..1 and bounds must be finite and positive in size");
    }
    if (graphics_target_is(vm->graphics, from.canvas) || graphics_target_is(vm->graphics, to.canvas)) {
        return runtime_error(vm, &frame, "scene.transition: cannot sample the active drawing target");
    }
    SceneTransition style = args[3].bound ? (SceneTransition)args[3].value.as.enumeration.integer : SCENE_CROSSFADE;
    SceneDirection direction = args[5].bound ? (SceneDirection)args[5].value.as.enumeration.integer : SCENE_LEFT;
    double block = args[7].bound ? args[7].value.as.decimal : 24;
    int64_t seed = args[8].bound ? args[8].value.as.integer : 0;
    if (!(block >= 1 && block <= 1024) || seed < 0 || seed > UINT32_MAX) {
        return runtime_error(vm, &frame, "scene.transition: block size needs 1..1024 and seed must be an unsigned 32-bit integer");
    }
    TextureDraw options = {
        .mode = TEXTURE_TRANSITION, .bounds = bounds, .tint = UINT32_MAX,
        .linear = texture_filter(vm->graphics, from, &args[9]),
        .map_linear = texture_filter(vm->graphics, to, &args[9]),
        .parameters = {{(float)progress, (float)style, (float)axes[direction].x, (float)axes[direction].y},
                       {(float)block, (float)((uint32_t)seed & UINT32_C(65535)), (float)((uint32_t)seed >> 16)}},
    };
    texture_color(args[6].bound ? args[6].value.as.color : UINT32_C(0x000000ff), options.parameters[2], true);
    ObjectHandle camera = vm->active_camera;
    vm->active_camera = (ObjectHandle){0};
    const char *failure = graphics_set_camera(vm->graphics, NULL);
    bool ok = true;
    if (!failure) {
        if (args[10].bound) {
            ok = scene_compose_custom(vm, frame, args, bounds);
        } else {
            failure = graphics_draw_texture(vm->graphics, from, to, &options);
        }
    }
    vm->active_camera = camera;
    const char *restore = graphics_set_camera(vm->graphics, heap_camera(&vm->heap, camera));
    if (!ok) {
        return false;
    }
    failure = failure ? failure : restore;
    return !failure || vm_error(vm, &frame, active_span(&frame), "BL5001", "scene.transition: %s", failure);
}

static bool native_scene(Vm *vm, const Frame *frame, NativeId operation, const Slot *args, Value *result)
{
    switch (operation) {
    case NATIVE_SCENE_ADD: return scene_add(vm, frame, args, NULL, result);
    case NATIVE_SCENE_GET: return scene_get(vm, frame, value_string_text(args[0].value), result);
    case NATIVE_SCENE_REPLACE: {
        Scene *previous = find_scene(vm, args[0].value.as.scene);
        if (!previous || previous->retiring) {
            return runtime_error(vm, frame, "scene.replace: scene instance has been removed");
        }
        if (!scene_add(vm, frame, args + 1, previous, result)) {
            return false;
        }
        previous->retiring = true;
        return true;
    }
    case NATIVE_SCENE_TRANSITION: return scene_transition(vm, *frame, args);
    case NATIVE_SCENE_CURRENT:
        *result = frame->scene ? (Value){VALUE_SCENE, {.scene = frame->scene->id}} : (Value){.kind = VALUE_NIL};
        return true;
    case NATIVE_SCENE_CLEAR:
        for (size_t i = 0; i < vm->scene_count; ++i) {
            if (vm->scenes[i]) {
                vm->scenes[i]->retiring = true;
            }
        }
        return true;
    case NATIVE_SCENE_REMOVE: case NATIVE_SCENE_ALIVE: case NATIVE_SCENE_CONFIGURE: {
        Scene *scene = find_scene(vm, args[0].value.as.scene);
        bool alive = scene && !scene->retiring;
        if (operation == NATIVE_SCENE_ALIVE || operation == NATIVE_SCENE_REMOVE) {
            if (alive && operation == NATIVE_SCENE_REMOVE) {
                scene->retiring = true;
            }
            *result = value_bool(alive);
            return true;
        }
        if (!alive) {
            return runtime_error(vm, frame, "scene.configure: scene instance has been removed");
        }
        if (args[1].bound && scene->layer != args[1].value.as.integer) {
            scene->layer = args[1].value.as.integer;
            vm->scene_sort = true;
        }
        if (args[2].bound) {
            scene->active = args[2].value.as.boolean;
        }
        if (args[3].bound) {
            scene->visible = args[3].value.as.boolean;
        }
        if (args[4].bound) {
            scene->input_enabled = args[4].value.as.boolean;
        }
        return true;
    }
    case NATIVE_SCENE_FLUSH:
        return flush_scenes(vm, *frame);
    case NATIVE_SCENE_FIXED_UPDATE: case NATIVE_SCENE_UPDATE: case NATIVE_SCENE_DRAW: {
        if (vm->automatic_frames || vm->scene_dispatch || frame->scene || vm->dispatch_depth ||
            vm->fiber != vm->foreground) {
            return runtime_error(vm, frame, "manual scene phases require the host's manual loop");
        }
        double seconds = operation == NATIVE_SCENE_DRAW ? 0 : args[0].value.as.decimal;
        if (!(seconds >= 0 && isfinite(seconds))) {
            return runtime_error(vm, frame, "scene phases need finite, nonnegative delta seconds");
        }
        Lifecycle role = operation == NATIVE_SCENE_DRAW ? LIFECYCLE_DRAW :
                         operation == NATIVE_SCENE_UPDATE ? LIFECYCLE_UPDATE : LIFECYCLE_FIXED_UPDATE;
        return scene_phase(vm, *frame, role, seconds);
    }
    default: return runtime_error(vm, frame, "invalid scene operation");
    }
}

static void record_fiber_origin(Fiber *child, const Fiber *parent)
{
    size_t inner = parent->frames.count;
    size_t outer = parent->origin.count;
    if (outer + inner > MAX_CALL_DEPTH) {
        outer = MAX_CALL_DEPTH - inner;
    }
    child->origin.count = 0;
    if (!outer && !inner) return;
    if (!reserve(&child->origin.data, &child->origin.capacity, outer + inner, sizeof *child->origin.data)) return;
    if (outer) {
        memcpy(child->origin.data, parent->origin.data + parent->origin.count - outer,
               outer * sizeof *child->origin.data);
    }
    for (size_t i = 0; i < inner; ++i) {
        child->origin.data[outer + i] = describe_frame(&parent->frames.data[i], true);
    }
    child->origin.count = outer + inner;
}

static bool inherit_scene(SceneContexts *scenes, const Scene *scene)
{
    if (!scene) {
        return true;
    }
    for (size_t i = 0; i < scenes->count; ++i) {
        if (scenes->data[i] == scene) {
            return true;
        }
    }
    return VECTOR_PUSH(scenes, scene);
}

static bool inherit_launch_scenes(Fiber *child, const Fiber *parent, const Scene *caller)
{
    SceneContexts *scenes = &child->launch_scenes;
    if (parent->launch_scenes.count) {
        if (!reserve(&scenes->data, &scenes->capacity, parent->launch_scenes.count, sizeof *scenes->data)) {
            return false;
        }
        scenes->count = parent->launch_scenes.count;
        memcpy(scenes->data, parent->launch_scenes.data, scenes->count * sizeof *scenes->data);
    }
    for (size_t i = 0; i < parent->frames.count; ++i) {
        if (!inherit_scene(scenes, parent->frames.data[i].scene)) {
            return false;
        }
    }
    return inherit_scene(scenes, caller);
}

static bool spawn_function(Vm *vm, Frame caller, Value value, const Function *fn,
                           CallSite site, uint32_t destination, const Value *captured)
{
    if (vm->startup_depth >= 256) {
        return runtime_error(vm, &caller, "coroutine startup depth exceeds 256");
    }
    Value local[16];
    Value *arguments = site.count <= sizeof local / sizeof *local ? local :
        malloc((size_t)site.count * sizeof *arguments);
    Fiber *child = calloc(1, sizeof *child);
    Fiber *parent = vm->fiber;
    if (!arguments || !child || (vm->scene_count && !inherit_launch_scenes(child, parent, caller.scene))) {
        if (arguments != local) {
            free(arguments);
        }
        if (child) {
            free(child->launch_scenes.data);
            free(child);
        }
        return vm_error(vm, &caller, active_span(&caller), "BL0001", "cannot allocate coroutine");
    }
    for (uint32_t i = 0; i < site.count; ++i) {
        arguments[i] = captured ? captured[i] : read_value(vm, &caller, site.arguments[i].reg);
    }
    record_fiber_origin(child, parent);
    vm->fiber = child;
    ++vm->startup_depth;
    bool ok = invoke_function(vm, caller, value, fn, site, NO_INDEX, site.count ? arguments : NULL);
    if (arguments != local) {
        free(arguments);
    }
    if (ok) {
        ok = execute_guarded(vm, 0, 0, false);
    }
    --vm->startup_depth;
    if (!ok) {
        save_trace(vm);
        Failure failure = dispose_fiber(vm, child);
        vm->fiber = parent;
        restore_failure(vm, failure);
        free(child);
        return false;
    }
    if (vm->exit_requested) {
        Failure failure = dispose_fiber(vm, child);
        vm->fiber = parent;
        free(child);
        if (failure.diag.code) {
            restore_failure(vm, failure);
            return false;
        }
        discard_failure(failure);
        return true;
    }
    if (child->waiting) {
        if (!VECTOR_PUSH(&vm->pending, child)) {
            discard_failure(dispose_fiber(vm, child));
            free(child);
            vm->fiber = parent;
            return vm_error(vm, &caller, active_span(&caller), "BL0001", "cannot queue coroutine");
        }
        vm->fiber = parent;
        if (destination != NO_INDEX) {
            write_value(vm, &caller, destination, (Value){.kind = VALUE_PENDING});
        }
        return true;
    }
    vm->fiber = parent;
    Value result;
    ok = check_heap(vm, &caller, active_span(&caller),
                    heap_return(&vm->heap, child->result_frame, caller.id, child->result, &result));
    if (ok && destination != NO_INDEX) {
        heap_root_scope(&vm->heap, result, active_scope(vm)->id);
        write_value(vm, &caller, destination, result);
    }
    discard_failure(dispose_fiber(vm, child));
    free(child);
    vm->fiber = parent;
    return ok;
}

static bool complete_dialog(Vm *vm, Fiber *fiber, uint64_t now)
{
    Text text = {0};
    DialogReply reply = dialog_poll(fiber->dialog, &text);
    if (reply == DIALOG_WAIT) {
        fiber->wake = now <= UINT64_MAX - DIALOG_POLL_NANOSECONDS ? now + DIALOG_POLL_NANOSECONDS : UINT64_MAX;
        return true;
    }
    fiber->waiting = false;
    const Frame *frame = &fiber->frames.data[fiber->frames.count - 1];
    Value result = {.kind = VALUE_NIL};
    bool ok = true;
    if (reply == DIALOG_ERROR) {
        const char *name = natives[fiber->dialog_operation].name.data;
        ok = vm_error(vm, frame, active_span(frame), "BL5001", "system.%s: %.*s", name, (int)text.length, text.data);
    } else if (reply == DIALOG_PATH) {
        ok = valid_utf8(text) ? owned_string(vm, frame, text, &result) :
             runtime_error(vm, frame, "selected dialog path is not UTF-8");
    } else if (reply == DIALOG_ACCEPTED || reply == DIALOG_DECLINED) {
        result = value_bool(reply == DIALOG_ACCEPTED);
    }
    dialog_destroy(fiber->dialog);
    fiber->dialog = NULL;
    if (ok && fiber->dialog_destination != NO_INDEX) {
        write_value(vm, frame, fiber->dialog_destination, result);
    }
    value_release(result);
    if (!ok) {
        save_trace(vm);
        return recover_error(vm, 0);
    }
    return true;
}

static bool rpc_disconnected(Vm *vm, const Fiber *fiber)
{
    const RpcWait *wait = &fiber->rpc;
    return wait->id && !wait->reply.data && !wait->failure && !rpc_live_peer(vm, wait->peer);
}

static bool complete_rpc(Vm *vm, Fiber *fiber, bool disconnected)
{
    Frame *frame = &fiber->frames.data[fiber->frames.count - 1];
    RpcWait *wait = &fiber->rpc;
    const char *failure = wait->failure;
    RpcMessage message;
    Value result = {0};
    if (!failure) {
        failure = wait->reply.data ? rpc_decode(wait->reply.data, wait->reply.count, &message) :
                  disconnected ? "peer disconnected before replying" : "request timed out";
    }
    bool ok;
    if (failure) {
        ok = rpc_error(vm, frame, NATIVE_RPC_CALL, failure);
    } else if (message.kind == RPC_ERROR) {
        Text error = value_string_text(message.fields[0].value);
        ok = vm_error(vm, frame, active_span(frame), "BL5001", "rpc.call: remote error: %.*s", (int)error.length, error.data);
    } else {
        ok = rpc_value(vm, frame, message.fields[0], &result);
        if (ok && wait->destination != NO_INDEX) {
            heap_root_scope(&vm->heap, result, active_scope(vm)->id);
            write_value(vm, frame, wait->destination, result);
        } else if (value_is_managed(result)) {
            heap_free(&vm->heap, result);
        }
        value_release(result);
    }
    clear_rpc_wait(vm, fiber);
    if (!ok) {
        save_trace(vm);
        return recover_error(vm, 0);
    }
    return true;
}

static bool resume_due(Vm *vm, Fiber *fiber, uint64_t now)
{
    if (!fiber->waiting) {
        return true;
    }
    bool disconnected = rpc_disconnected(vm, fiber);
    if (!disconnected && (fiber->wait_signal.generation ? heap_signal(&vm->heap, fiber->wait_signal) != NULL
        : (fiber->wait_tick > vm->game_clock.ticks ||
           (fiber->scaled_wait ? fiber->scaled_deadline > vm->game_clock.elapsed : fiber->wake > now)))) {
        return true;
    }
    vm->fiber = fiber;
    if (fiber->dialog) {
        if (!complete_dialog(vm, fiber, now)) {
            return false;
        }
        return fiber->waiting || execute_guarded(vm, 0, 0, false);
    }
    fiber->waiting = false;
    fiber->wait_tick = 0;
    if (fiber->rpc.id && !complete_rpc(vm, fiber, disconnected)) {
        return false;
    }
    if (fiber->wait_signal.generation) {
        fiber->wait_signal = (ObjectHandle){0};
        const Frame *frame = &fiber->frames.data[fiber->frames.count - 1];
        runtime_error(vm, frame, "awaited signal was destroyed");
        save_trace(vm);
        if (!recover_error(vm, 0)) {
            return false;
        }
    }
    return execute_guarded(vm, 0, 0, false);
}

static bool scene_allows_tasks(const Scene *scene)
{
    return !scene || (scene->active && (!scene->entered || scene->was_active) && !scene->retiring);
}

static bool scene_task_running(const Fiber *fiber)
{
    for (size_t i = 0; i < fiber->launch_scenes.count; ++i) {
        if (!scene_allows_tasks(fiber->launch_scenes.data[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < fiber->frames.count; ++i) {
        if (!scene_allows_tasks(fiber->frames.data[i].scene)) {
            return false;
        }
    }
    return true;
}

static bool available_deadline(Vm *vm, Fiber *fiber, uint64_t now, uint64_t *deadline)
{
    if (!fiber->waiting) {
        return false;
    }
    if (fiber->wait_signal.generation) {
        if (heap_signal(&vm->heap, fiber->wait_signal)) {
            return false;
        }
        fiber->wake = now;
    }
    uint64_t wake = rpc_disconnected(vm, fiber) ? now : fiber->wake;
    if (fiber->scaled_wait && !game_clock_deadline(&vm->game_clock, true, fiber->scaled_deadline, &wake)) {
        return false;
    }
    if (wake < *deadline) {
        *deadline = wake;
    }
    return true;
}

static bool timer_deadlines(Vm *vm, uint64_t *deadline, bool *scaled)
{
    size_t active = 0;
    bool scheduled = false;
    for (size_t i = 0; i < vm->timers.count; ++i) {
        ObjectHandle handle = vm->timers.data[i];
        TimerState *timer = heap_timer(&vm->heap, handle);
        if (!timer) {
            continue;
        }
        if (!timer->running) {
            timer->queued = false;
            continue;
        }
        vm->timers.data[active++] = handle;
        *scaled |= timer->scaled;
        uint64_t when;
        if (game_clock_deadline(&vm->game_clock, timer->scaled, timer->deadline, &when)) {
            scheduled = true;
            if (when < *deadline) {
                *deadline = when;
            }
        }
    }
    vm->timers.count = active;
    return scheduled;
}

static bool dispatch_native_signal(Vm *vm, Fiber *origin, Frame caller, ObjectHandle handle, CallSite site,
                                    const Value *arguments)
{
    SignalState *signal = heap_signal(&vm->heap, handle);
    if (!signal) {
        return true;
    }
    if (!signal->count && !signal->forward_count) {
        vm->fiber = origin;
        return wake_signal_waiters(vm, &caller, handle);
    }
    Fiber dispatch = {0};
    record_fiber_origin(&dispatch, origin);
    vm->fiber = &dispatch;
    bool ok = dispatch_signal(vm, caller, handle, signal, site, arguments);
    Failure failure = dispose_fiber(vm, &dispatch);
    vm->fiber = origin;
    if (ok && !failure.diag.code) {
        discard_failure(failure);
    } else {
        restore_failure(vm, failure);
    }
    return ok && !failure.diag.code;
}

static bool fire_timers(Vm *vm, Fiber *origin, Frame caller)
{
    size_t limit = vm->timers.count;
    for (size_t i = 0; i < limit && !vm->exit_requested; ++i) {
        TimerState *timer = heap_timer(&vm->heap, vm->timers.data[i]);
        if (!timer || !timer->running) {
            continue;
        }
        long double elapsed = game_clock_elapsed(&vm->game_clock, timer->scaled);
        if (timer->deadline > elapsed) {
            continue;
        }
        ObjectHandle finished = timer->finished;
        if (timer->repeating) {
            long double period = (long double)timer->period;
            long double late = fmodl(elapsed - timer->deadline, period);
            long double next = elapsed + (period - late);
            timer->deadline = next > elapsed ? next : nextafterl(elapsed, INFINITY);
            if (!isfinite(timer->deadline)) {
                timer->running = false;
                vm->fiber = origin;
                return runtime_error(vm, &caller, "repeating timer exceeded the scheduler clock range");
            }
        } else {
            timer->running = false;
        }
        if (!dispatch_native_signal(vm, origin, caller, finished, (CallSite){0}, NULL)) {
            return false;
        }
    }
    return true;
}

static bool scheduler_step(Vm *vm, Fiber *foreground, uint64_t now, Fiber *origin, Frame caller)
{
#ifdef __EMSCRIPTEN__
    preload_browser_step(vm->preloads);
    const char *audio_error = audio_browser_step(vm->audio);
    if (audio_error) {
        return runtime_error(vm, &caller, audio_error);
    }
#endif
    if (vm->ui.editor.generation && (!ui_focusable(heap_ui_node(&vm->heap, vm->ui.focused)) || !ui_scene_accepts_input(vm))) {
        const char *failure = update_ui_ime(vm);
        if (failure) {
            return runtime_error(vm, &caller, failure);
        }
    }
    Profiler *profile = vm->options->profile;
    uint64_t start = 0;
    bool profile_particles = profile && vm->particles.emitters;
    bool timed = profile_particles && profiler_cpu(profile, &start);
    const char *particle_error = particles_tick(&vm->particles, &vm->game_clock);
    if (profile_particles) {
        profiler_call(profile, &profile->particle_ticks, start, timed);
    }
    if (particle_error) {
        return runtime_error(vm, &caller, particle_error);
    }
    if (!dispatch_audio_finishes(vm, origin, caller) || !fire_timers(vm, origin, caller)) {
        return false;
    }
    bool profile_animation = profile && vm->animations.players;
    timed = profile_animation && profiler_cpu(profile, &start);
    const char *animation_error = animation_tick(&vm->animations, &vm->game_clock);
    if (profile_animation) {
        profiler_call(profile, &profile->animation_ticks, start, timed);
    }
    if (animation_error || !dispatch_animation_notices(vm, origin, caller)) {
        return animation_error ? runtime_error(vm, &caller, animation_error) : false;
    }
    TweenVm context = {vm, caller};
    TweenHost host = tween_host(&context);
    const char *tween_error = NULL;
    if (!tween_tick(&vm->tweens, &vm->game_clock, &host, &tween_error) || !dispatch_tween_notices(vm, origin, caller)) {
        return tween_error ? runtime_error(vm, &caller, tween_error) : false;
    }
    if (vm->exit_requested) {
        return true;
    }
    // Resuming the foreground can cancel pending tasks before their turn.
    size_t ready = vm->pending.count;
    vm->dispatching_tasks = true;
    bool ok = resume_due(vm, foreground, now);
    for (size_t i = 0; ok && i < ready && !vm->exit_requested; ++i) {
        Fiber *task = vm->pending.data[i];
        if (!task || (vm->scene_count && !scene_task_running(task))) {
            continue;
        }
        ok = resume_due(vm, task, now);
        if (ok && !task->frames.count) {
            discard_failure(dispose_fiber(vm, task));
            free(task);
            vm->pending.data[i] = NULL;
            vm->fiber = foreground;
        }
    }
    vm->dispatching_tasks = false;
    compact_pending(&vm->pending);
    if (ok) {
        vm->fiber = foreground;
    }
    return ok;
}

static bool drive_scheduler(Vm *vm, Fiber *foreground, bool drain)
{
    while (!vm->exit_requested && (foreground->waiting || (drain && vm->pending.count))) {
        if (vm->scene_count && vm->program->entry) {
            vm->fiber = foreground;
            Frame caller = {.fn = vm->program->functions.data[vm->program->entry->initializer]};
            if (!flush_scenes(vm, caller)) {
                return false;
            }
        }
        Fiber *waiting = foreground->waiting ? foreground : NULL;
        for (size_t i = 0; !waiting && i < vm->pending.count; ++i) {
            if (!vm->scene_count || scene_task_running(vm->pending.data[i])) {
                waiting = vm->pending.data[i];
            }
        }
        if (vm->exit_requested || !waiting) {
            break;
        }
        platform_reap(&vm->host_processes);
        uint64_t now;
        vm->fiber = waiting;
        if (vm->options->debugger && !debug_checkpoint(vm, true)) {
            break;
        }
        if (!scheduler_now(vm, &now)) {
            return runtime_error(vm, &waiting->frames.data[waiting->frames.count - 1],
                                 "cannot read scheduler clock");
        }
        uint64_t deadline = UINT64_MAX;
        bool scheduled = available_deadline(vm, foreground, now, &deadline);
        bool scaled = foreground->waiting && foreground->scaled_wait;
        for (size_t i = 0; i < vm->pending.count; ++i) {
            Fiber *task = vm->pending.data[i];
            if (!vm->scene_count || scene_task_running(task)) {
                scheduled |= available_deadline(vm, task, now, &deadline);
                scaled |= task->waiting && task->scaled_wait;
            }
        }
        scheduled |= timer_deadlines(vm, &deadline, &scaled);
        scheduled |= animation_deadlines(&vm->animations, &vm->game_clock, &deadline, &scaled);
        scheduled |= tween_deadlines(&vm->tweens, &vm->game_clock, &deadline, &scaled);
        if (audio_has_finish_deadline(vm->audio, !vm->virtual_time)) {
            uint64_t interval = UINT64_C(5000000);
            uint64_t poll = vm->virtual_time || now > UINT64_MAX - interval ? now : now + interval;
            if (poll < deadline) {
                deadline = poll;
            }
            scheduled = true;
        }
        if (!scheduled) {
            const char *failure = scaled ? "scaled waits have no reachable deadline" :
                                           "no runnable coroutine can emit the awaited signal";
            return runtime_error(vm, &waiting->frames.data[waiting->frames.count - 1],
                                 failure);
        }
        if (vm->options->debugger && !vm->virtual_time && deadline > now && deadline - now > UINT64_C(20000000)) {
            if (!runtime_clock_sleep_until(now + UINT64_C(20000000))) {
                return runtime_error(vm, &waiting->frames.data[waiting->frames.count - 1], "cannot wait on debugger clock");
            }
            continue;
        }
        if (vm->virtual_time) {
            if (deadline > vm->clock) {
                vm->clock = deadline;
            }
        } else {
            uint64_t expiry = asset_cache_deadline(&vm->asset_cache);
            if (!runtime_clock_sleep_until(expiry < deadline ? expiry : deadline)) {
                vm->fiber = waiting;
                const Frame *frame = &vm->fiber->frames.data[vm->fiber->frames.count - 1];
                return runtime_error(vm, frame, "cannot wait on scheduler clock");
            }
            if (expiry < deadline) {
                continue;
            }
        }
        if (!scheduler_now(vm, &now)) {
            vm->fiber = waiting;
            const Frame *frame = &vm->fiber->frames.data[vm->fiber->frames.count - 1];
            return runtime_error(vm, frame, "cannot read scheduler clock");
        }
        game_clock_frame(&vm->game_clock);
        Frame caller = waiting->frames.data[waiting->frames.count - 1];
        if (!scheduler_step(vm, foreground, now, waiting, caller)) {
            return false;
        }
    }
    vm->fiber = foreground;
    return true;
}

static bool call_lifecycle(Vm *vm, Lifecycle role, double delta)
{
    const Symbol *symbol = vm->program->lifecycle[role];
    if (!symbol) {
        return true;
    }
    const Function *fn = vm->program->functions.data[symbol->function];
    Frame caller = {.fn = fn};
    CallArgument argument = {0};
    CallSite site = {.arguments = &argument, .count = fn->parameter_count};
    Value parameter = {VALUE_FLOAT, {.decimal = delta}};
    vm->fiber = vm->foreground;
    if (!invoke_function(vm, caller, value_function(symbol->function), fn, site, NO_INDEX, &parameter) ||
        !execute_guarded(vm, 0, 0, false) ||
        (vm->foreground->waiting && !drive_scheduler(vm, vm->foreground, false))) {
        return false;
    }
    return (vm->exit_requested && vm->foreground->frames.count) || vm->foreground->result.kind == VALUE_VOID ||
           runtime_error(vm, &caller, "entry callback returned a value");
}

static bool frame_running(const Vm *vm)
{
    return !vm->exit_requested && graphics_is_open(vm->graphics);
}

static Frame entry_frame(const Vm *vm)
{
    return (Frame){.fn = vm->program->functions.data[vm->program->entry->initializer]};
}

static bool frames_begin(Vm *vm)
{
    uint64_t now;
    vm->automatic_frames = true;
    input_track_fixed(vm->input, true);
    if (!scheduler_now(vm, &now)) {
        Frame caller = entry_frame(vm);
        return runtime_error(vm, &caller, "cannot read frame clock");
    }
    vm->game_clock.frame_now = now;
    vm->game_clock.frame_elapsed = vm->game_clock.elapsed;
    return true;
}

static void frames_end(Vm *vm)
{
    vm->automatic_frames = false;
    input_track_fixed(vm->input, false);
}

static bool run_frame(Vm *vm, long double *accumulator, bool *open)
{
    Frame caller = entry_frame(vm);
    const double fixed_hz = 60.0;
    const unsigned max_fixed_steps = 8;
    // Use fixed_hz units per nanosecond so each full step is exactly representable.
    const long double step_units = 1e9L;
    const double step_seconds = 1.0 / fixed_hz;
    uint64_t now;
    const char *poll_failure = poll_platform(vm, open);
    if (poll_failure) {
        return runtime_error(vm, &caller, poll_failure);
    }
    if (!*open) {
        return true;
    }
    platform_reap(&vm->host_processes);
    if (vm->virtual_time) {
        uint64_t interval = graphics_frame_interval(vm->graphics);
        interval = interval ? interval : FRAME_NANOSECONDS;
        if (vm->input_trace.mode == INPUT_TRACE_REPLAY && vm->input_trace.started) {
            interval = vm->input_trace.duration;
        }
        if (interval > UINT64_MAX - vm->clock) {
            return runtime_error(vm, &caller, "frame clock range exceeded");
        }
        vm->clock += interval;
    }
    if (!scheduler_now(vm, &now)) {
        return runtime_error(vm, &caller, "cannot read frame clock");
    }
    if (vm->input_trace.mode == INPUT_TRACE_RECORD) {
        input_trace_duration(&vm->input_trace, now - vm->game_clock.frame_now);
    }
    game_clock_frame(&vm->game_clock);
    service_asset_watches(vm, now);
    uint64_t ignore_deadline = UINT64_MAX;
    bool ignore_scaled = false;
    heap_update_cameras(&vm->heap, (double)(vm->game_clock.delta / 1e9L));
    timer_deadlines(vm, &ignore_deadline, &ignore_scaled);
    if (!scheduler_step(vm, vm->foreground, now, vm->foreground, caller)) {
        return false;
    }
    *accumulator = fminl(*accumulator + vm->game_clock.delta * fixed_hz, step_units * max_fixed_steps);
    CpuMark fixed = {0};
    if (frame_running(vm) && *accumulator >= step_units) {
        fixed = begin_measurement(&vm->stats);
    }
    while (frame_running(vm) && *accumulator >= step_units) {
        input_begin_fixed(vm->input);
        bool stepped = call_lifecycle(vm, LIFECYCLE_FIXED_UPDATE, step_seconds);
        if (stepped && frame_running(vm)) {
            stepped = scene_phase(vm, caller, LIFECYCLE_FIXED_UPDATE, step_seconds);
        }
        if (stepped && frame_running(vm)) {
            const char *failure = physics_auto_step(&vm->physics, step_seconds);
            stepped = failure ? runtime_error(vm, &caller, failure) : dispatch_physics_contacts(vm, caller);
        }
        input_end_fixed(vm->input);
        if (!stepped) {
            return false;
        }
        *accumulator -= step_units;
    }
    measure_phase(&vm->stats, fixed, PHASE_FIXED);
    double delta = (double)(vm->game_clock.delta / 1e9L);
    CpuMark update = begin_measurement(&vm->stats);
    if (frame_running(vm) && !call_lifecycle(vm, LIFECYCLE_UPDATE, delta)) {
        return false;
    }
    if (frame_running(vm) && !scene_phase(vm, caller, LIFECYCLE_UPDATE, delta)) {
        return false;
    }
    measure_phase(&vm->stats, update, PHASE_UPDATE);
    CpuMark draw = begin_measurement(&vm->stats);
    if (frame_running(vm) && !call_lifecycle(vm, LIFECYCLE_DRAW, 0)) {
        return false;
    }
    if (frame_running(vm) && !scene_phase(vm, caller, LIFECYCLE_DRAW, 0)) {
        return false;
    }
    measure_phase(&vm->stats, draw, PHASE_DRAW);
    if (frame_running(vm) && !window_present(vm, &caller, false)) {
        return false;
    }
    return true;
}

static bool run_frames(Vm *vm)
{
    if (!frames_begin(vm)) {
        return false;
    }
    long double accumulator = 0.0L;
    while (frame_running(vm)) {
#ifdef __EMSCRIPTEN__
        if (!vm->virtual_time) {
            runtime_clock_wait_frame();
        }
#endif
        bool open;
        if (!run_frame(vm, &accumulator, &open)) {
            return false;
        }
        if (!open) {
            break;
        }
    }
    frames_end(vm);
    return true;
}

static void report_startup_error(const Vm *vm, const char *code, const char *message)
{
    Diagnostic diag = {0};
    diagnostic_set(&diag, NULL, (Span){0}, code, "%s", message);
    diagnostic_write(vm->errors, vm->options->diagnostics, &diag, NULL, 0);
}

static bool execute_test(Vm *vm, Fiber *foreground, const BlitTest *expected)
{
    vm->fiber = foreground;
    if (vm->test_callback.kind == VALUE_VOID) {
        diagnostic_set(&foreground->diag, expected->source, expected->span, "BL5001", "test no longer registers");
        return false;
    }
    vm->test_running = true;
    if (!invoke(vm, vm->test_origin, vm->test_callback, (CallSite){0}, NO_INDEX, NULL, true) ||
        !execute_guarded(vm, 0, 0, false) || !drive_scheduler(vm, foreground, true)) {
        return false;
    }
    return foreground->result.kind == VALUE_VOID ||
           runtime_error(vm, &vm->test_origin, "test callback returned a value");
}

static bool vm_prepare(Vm *vm, Fiber *foreground, const Program *program, FILE *output, FILE *errors,
                       const VmOptions *options)
{
    *vm = (Vm){.program = program, .options = options, .output = output, .errors = errors, .fiber = foreground,
               .foreground = foreground, .virtual_time = options->virtual_time, .random = random_seed(0),
               .game_clock = {.scale = 1.0}};
    vm->asset_cache.virtual_time = options->virtual_time;
    vm->images.idle = &vm->asset_cache;
    vm->sounds.idle = &vm->asset_cache;
    vm->fonts.idle = &vm->asset_cache;
    vm->heap.debug = options->debug_memory;
    if (options->profile) {
        vm->heap.track_usage = true;
        vm->heap.metrics = &options->profile->heap;
        vm->physics.metrics = &options->profile->physics;
    }
    if (!options->debugger && !options->crash_report) {
        vm->aot = options->aot;
        vm->jit_enabled = !vm->aot && options->jit && jit_available();
    }
    if (options->profile) {
        options->profile->jit_enabled = vm->jit_enabled;
        options->profile->aot_enabled = vm->aot != NULL;
    }
    vm->heap.lifecycle_context = vm;
    vm->heap.lifecycle_callback = run_record_callback;
    if (!types_clone(&vm->heap.types, &program->types)) {
        report_startup_error(vm, "BL0001", "out of memory");
        return false;
    }
    const char *vfs_failure = vfs_init(&vm->vfs, program->root);
    if (!vfs_failure && options->base_archive) {
        vfs_failure = vfs_mount_base(&vm->vfs, options->base_archive);
    }
    if (vfs_failure) {
        report_startup_error(vm, "BL0001", vfs_failure);
        vfs_destroy(&vm->vfs);
        heap_destroy(&vm->heap);
        return false;
    }
    uint64_t origin;
    if (!scheduler_now(vm, &origin)) {
        report_startup_error(vm, "BL5001", "cannot read scheduler clock");
        vfs_destroy(&vm->vfs);
        heap_destroy(&vm->heap);
        return false;
    }
    vm->globals_capacity = program->globals.count;
    vm->module_capacity = program->order.count;
    vm->globals = vm->globals_capacity ? calloc(vm->globals_capacity, sizeof *vm->globals) : NULL;
    vm->module_states = calloc(vm->module_capacity, sizeof *vm->module_states);
    if ((vm->globals_capacity && !vm->globals) || !vm->module_states) {
        report_startup_error(vm, "BL0001", "out of memory");
        free(vm->globals);
        free(vm->module_states);
        vfs_destroy(&vm->vfs);
        heap_destroy(&vm->heap);
        return false;
    }
    const char *trace_error = input_trace_open(&vm->input_trace, options->record_input, options->replay_input);
    if (trace_error) {
        report_startup_error(vm, "BL5001", trace_error);
        input_trace_close(&vm->input_trace);
        free(vm->globals);
        free(vm->module_states);
        vfs_destroy(&vm->vfs);
        heap_destroy(&vm->heap);
        return false;
    }
    for (size_t i = 0; i < program->order.count; ++i) {
        bind_module_functions(vm, program->order.data[i], NULL);
    }
    return true;
}

static bool vm_enter(Vm *vm, bool *started_entry)
{
    const Program *program = vm->program;
    Fiber *foreground = vm->foreground;
    bool ok = true;
    size_t startup = program->startup_count ? program->startup_count : program->order.count;
    for (size_t i = 0; i < startup && !vm->exit_requested; ++i) {
        const Module *module = program->order.data[i];
        if (vm->module_states[i] == MODULE_READY) {
            continue;
        }
        const Function *start = program->functions.data[module->initializer];
        *started_entry |= module == program->entry;
        vm->module_states[i] = MODULE_INITIALIZING;
        if (!push_frame(vm, start, NO_INDEX, NULL) || !execute_guarded(vm, 0, 0, false) ||
            !drive_scheduler(vm, foreground, false)) {
            ok = false;
            break;
        }
        if (vm->exit_requested) break;
        if (module == program->entry) vm->module_states[i] = MODULE_READY;
        else if (!complete_shared_module(vm, (Frame){.fn = start}, module)) {
            ok = false;
            break;
        }
    }
    if (ok && !vm->exit_requested && !vm->options->test) {
        ok = call_lifecycle(vm, LIFECYCLE_ENTER, 0) && flush_scenes(vm, entry_frame(vm));
    }
    return ok;
}

static bool vm_automatic_frames(const Vm *vm)
{
    const Program *program = vm->program;
    return graphics_is_open(vm->graphics) &&
           (vm->scene_count || program->lifecycle[LIFECYCLE_FIXED_UPDATE] ||
            program->lifecycle[LIFECYCLE_UPDATE] || program->lifecycle[LIFECYCLE_DRAW]);
}

static int vm_finish(Vm *vm, bool ok, bool started_entry)
{
    const Program *program = vm->program;
    const VmOptions *options = vm->options;
    FILE *errors = vm->errors;
    Fiber *foreground = vm->foreground;
    Frame caller = entry_frame(vm);
    if (ok && options->test && options->test->expected) {
        ok = execute_test(vm, foreground, options->test->expected);
    }
    Fiber *failed = ok ? NULL : vm->fiber;
    Failure failure = {0};
    if (failed) {
        save_trace(vm);
        failure = dispose_fiber(vm, failed);
    }
    if (failed != foreground) {
        Failure cleanup = dispose_fiber(vm, foreground);
        if (ok && !failure.diag.code && cleanup.diag.code) {
            failure = cleanup;
        } else {
            discard_failure(cleanup);
        }
    }
    for (size_t i = 0; i < vm->pending.count; ++i) {
        Fiber *fiber = vm->pending.data[i];
        if (fiber && fiber != failed) {
            Failure cleanup = dispose_fiber(vm, fiber);
            if (ok && !failure.diag.code && cleanup.diag.code) {
                failure = cleanup;
            } else {
                discard_failure(cleanup);
            }
        }
        free(fiber);
    }
    free(vm->pending.data);
    vm->pending = (Fibers){0};
    vm->fiber = foreground;
    vm->scene_shutdown = true;
    bool graceful = ok && !vm->debugger_stopped;
    while (vm->scene_count) {
        Scene *scene = vm->scenes[--vm->scene_count];
        scene->retiring = true;
        retire_scene(vm, caller, scene, graceful && !failure.diag.code);
        keep_scene_failure(&failure, take_failure(vm));
    }
    keep_scene_failure(&failure, dispose_fiber(vm, foreground));
    free(vm->scenes);
    if (graceful && !failure.diag.code && started_entry && !options->test && program->lifecycle[LIFECYCLE_EXIT]) {
        ++vm->cleanup_depth;
        ok = call_lifecycle(vm, LIFECYCLE_EXIT, 0);
        --vm->cleanup_depth;
        if (!ok) {
            save_trace(vm);
        }
        failure = dispose_fiber(vm, foreground);
    }
    release_ui_drag(vm);
    keep_scene_failure(&failure, take_failure(vm));
    // Shared imports outlive scenes and the entry, and retire in actual completion order.
    for (size_t i = vm->initialized_modules.count; i; --i) {
        const Module *module = vm->initialized_modules.data[i - 1];
        if (!vm->debugger_stopped && vm->module_states[module->order_index] == MODULE_READY) {
            exit_shared_module(vm, caller, module);
            keep_scene_failure(&failure, take_failure(vm));
        }
    }
    free(vm->initialized_modules.data);
    keep_scene_failure(&failure, dispose_fiber(vm, &vm->lifecycle_fiber));
    vm->fiber = foreground;
    free(vm->timers.data);
    platform_close_processes(&vm->host_processes);
    instance_stop(&vm->instance);
    ok = ok && !failure.diag.code;
    if (!ok) {
        diagnostic_write(errors, options->diagnostics, &failure.diag, failure.trace.data, failure.trace.count);
    }
    discard_failure(failure);
    for (size_t i = 0; i < vm->program->globals.count; ++i) {
        value_release(vm->globals[i].value);
    }
    free(vm->globals);
    free(vm->module_states);
    value_release(vm->test_callback);
    Fiber *previous_fiber = vm->fiber;
    discard_failure(dispose_fiber(vm, &vm->ui_drag_fiber));
    vm->fiber = previous_fiber;
    if (ok && !vm->debugger_stopped && (!options->test || !options->test->discovered)) {
        size_t leaks = heap_report_leaks(&vm->heap, errors, options->diagnostics);
        if (options->test) {
            options->test->leaks = leaks;
            ok = ok && !leaks;
        }
    }
    if (options->profile) {
        profiler_before_teardown(options->profile, vm->graphics, &vm->heap);
    }
    if (ok && options->record_input) {
        const char *trace_error = input_trace_save(&vm->input_trace, options->record_input);
        if (trace_error) {
            report_startup_error(vm, "BL5001", trace_error);
            ok = false;
        }
    }
    input_trace_close(&vm->input_trace);
    asset_watches_destroy(&vm->watches);
    preload_service_destroy(vm->preloads);
    asset_cache_close(&vm->asset_cache);
    steam_unload(&vm->steam);
    free(vm->steam_actions);
    ui_dispose_interaction(&vm->ui);
    audio_destroy(vm->audio);
    xpacks_destroy(&vm->xpacks);
    vfs_destroy(&vm->vfs);
    heap_destroy(&vm->heap);
    web_runtime_destroy(vm->web);
    if (vm->network_started) {
        network_stop();
    }
    if (vm->internet_started) {
        internet_stop();
    }
    animation_system_destroy(&vm->animations);
    tween_system_destroy(&vm->tweens);
    physics_simulation_destroy(&vm->physics);
#ifdef BLIT_ENABLE_LOCALE
    localization_destroy(&vm->localization);
    free(vm->localized_nodes);
#endif
    font_store_destroy(&vm->fonts);
    input_destroy(vm->input);
    graphics_destroy(vm->graphics);
    if (vm->monitor_video_started) {
        graphics_stop_video();
    }
    free(vm->video_events.monitors.data);
    free(vm->video_events.window.data);
    program_destroy(&vm->scene_program);
    jit_destroy(&vm->jit);
    return ok ? vm->exit_code : EXIT_FAILURE;
}

int vm_run(const Program *program, FILE *output, FILE *errors, const VmOptions *options)
{
    Fiber foreground = {0};
    Vm vm;
    if (!vm_prepare(&vm, &foreground, program, output, errors, options)) {
        return EXIT_FAILURE;
    }
    bool started_entry = false;
    bool ok = vm_enter(&vm, &started_entry);
    if (ok && !vm.exit_requested) {
        ok = vm_automatic_frames(&vm) ? run_frames(&vm) : drive_scheduler(&vm, &foreground, true);
    }
    return vm_finish(&vm, ok, started_entry);
}

#ifdef __EMSCRIPTEN__
typedef struct {
    Vm vm;
    Fiber foreground;
    long double accumulator;
    uint64_t next_frame;
    uint64_t previous_interval;
    bool started_entry;
    VmBrowserDone done;
    void *context;
} BrowserVm;

EM_JS_DEPS(browser_vm_js, "$ccall,$runtimeKeepalivePush,$runtimeKeepalivePop,$exitJS,$handleException")

EM_JS(void, schedule_browser_frames, (BrowserVm *game), {
    runtimeKeepalivePush();
    const next = async () => {
        try {
            const status = await ccall("blit_browser_frame", "number", ["pointer"], [game], {async: true});
            if (status < 0) {
                requestAnimationFrame(next);
            } else {
                runtimeKeepalivePop();
                exitJS(status);
            }
        } catch (error) {
            handleException(error);
        }
    };
    requestAnimationFrame(next);
})

EMSCRIPTEN_KEEPALIVE
int blit_browser_frame(BrowserVm *game)
{
    Vm *vm = &game->vm;
    bool ok = true;
    bool open = false;
    if (frame_running(vm)) {
        uint64_t now;
        if (!scheduler_now(vm, &now)) {
            Frame caller = entry_frame(vm);
            ok = runtime_error(vm, &caller, "cannot read frame clock");
        } else {
            uint64_t interval = graphics_frame_interval(vm->graphics);
            if (interval != game->previous_interval) {
                game->next_frame = now;
                game->previous_interval = interval;
            }
            // Display callbacks can arrive just before their nominal timestamp.
            if (interval && game->next_frame > now && game->next_frame - now > UINT64_C(500000)) {
                return -1;
            }
            uint64_t base = now > game->next_frame && now - game->next_frame >= interval ? now : game->next_frame;
            game->next_frame = interval > UINT64_MAX - base ? now : base + interval;
            ok = run_frame(vm, &game->accumulator, &open);
        }
    }
    if (ok && open && frame_running(vm)) {
        return -1;
    }
    if (ok) {
        frames_end(vm);
    }
    int status = vm_finish(vm, ok, game->started_entry);
    VmBrowserDone done = game->done;
    void *context = game->context;
    free(game);
    return done(context, status);
}

int vm_run_browser(const Program *program, FILE *output, FILE *errors, const VmOptions *options,
                   VmBrowserDone done, void *context, bool *deferred)
{
    *deferred = false;
    BrowserVm *game = calloc(1, sizeof *game);
    if (!game) {
        Vm vm = {.errors = errors, .options = options};
        report_startup_error(&vm, "BL0001", "out of memory");
        return EXIT_FAILURE;
    }
    Vm *vm = &game->vm;
    if (!vm_prepare(vm, &game->foreground, program, output, errors, options)) {
        free(game);
        return EXIT_FAILURE;
    }
    bool ok = vm_enter(vm, &game->started_entry);
    if (ok && !vm->exit_requested) {
        if (!vm_automatic_frames(vm)) {
            ok = drive_scheduler(vm, &game->foreground, true);
        } else if (options->virtual_time) {
            ok = run_frames(vm);
        } else if ((ok = frames_begin(vm))) {
            vm->browser_frames = true;
            game->done = done;
            game->context = context;
            *deferred = true;
            schedule_browser_frames(game);
            return EXIT_SUCCESS;
        }
    }
    int status = vm_finish(vm, ok, game->started_entry);
    free(game);
    return status;
}
#endif

static Fiber *debug_fiber(Vm *vm, size_t index)
{
    if (!index) {
        return vm->foreground;
    }
    if (index == 1) {
        return vm->fiber != vm->foreground ? vm->fiber : NULL;
    }
    Fiber *fiber = vm->pending.data[index - 2];
    return fiber != vm->fiber && fiber != vm->foreground ? fiber : NULL;
}

static const char *debug_thread_state(Vm *vm, const Fiber *fiber)
{
    if (fiber->dialog) {
        return "waiting for dialog";
    }
    if (fiber->wait_signal.generation) {
        return "waiting for signal";
    }
    if (!scene_task_running(fiber)) {
        return "paused scene";
    }
    if (fiber->waiting) {
        return fiber->scaled_wait ? "waiting for game time" : "waiting for frame or timer";
    }
    return fiber == vm->fiber ? "current" : "ready";
}

bool vm_debug_thread(Vm *vm, size_t *index, DebugThread *thread)
{
    while (*index < vm->pending.count + 2) {
        Fiber *fiber = debug_fiber(vm, (*index)++);
        if (fiber && fiber->frames.count && fiber->debug_id) {
            *thread = (DebugThread){fiber->debug_id, fiber->frames.count, debug_thread_state(vm, fiber)};
            return true;
        }
    }
    return false;
}

static DebugFrame debug_frame(const Fiber *fiber, size_t level, bool current)
{
    size_t depth = fiber->frames.count - level;
    const Frame *frame = &fiber->frames.data[depth - 1];
    const Function *fn = frame->fn;
    bool next = current && level == 0 && !fiber->waiting && frame->ip < fn->spans.count;
    Span span = next ? fn->spans.data[frame->ip] : active_span(frame);
    Opcode op = next ? (Opcode)fn->instructions.data[frame->ip].op : OP_SCOPE_ENTER;
    bool executable = next && span.start < span.end && op != OP_SCOPE_ENTER && op != OP_SCOPE_EXIT &&
                      op != OP_DEFER_END && op != OP_JUMP_UNWIND;
    return (DebugFrame){fn, span, frame->id, fiber->debug_id, frame->scene ? frame->scene->id : 0,
                       depth, frame->ip, executable};
}

bool vm_debug_current(Vm *vm, bool idle, DebugFrame *view)
{
    if (!vm->fiber->frames.count) {
        return false;
    }
    *view = debug_frame(vm->fiber, 0, !idle);
    return true;
}

bool vm_debug_stack(Vm *vm, uint64_t thread, size_t level, DebugFrame *view)
{
    for (size_t i = 0; i < vm->pending.count + 2; ++i) {
        Fiber *fiber = debug_fiber(vm, i);
        if (fiber && fiber->debug_id == thread && level < fiber->frames.count) {
            *view = debug_frame(fiber, level, fiber == vm->fiber);
            return true;
        }
    }
    return false;
}

static const Frame *find_live_frame(Vm *vm, uint64_t id, const Fiber **owner)
{
    for (const Fiber *fiber = vm->active_fibers; fiber; fiber = fiber->active_next) {
        for (size_t j = fiber->frames.count; j; --j) {
            if (fiber->frames.data[j - 1].id == id) {
                *owner = fiber;
                return &fiber->frames.data[j - 1];
            }
        }
    }
    return NULL;
}

static bool debug_local(const Frame *frame, const Fiber *fiber, size_t index, DebugVariable *variable)
{
    DebugLocal local = frame->fn->debug_locals.data[index];
    if (frame->ip < local.first || frame->ip >= local.past_last) {
        return false;
    }
    Slot slot = fiber->registers[frame->base + local.slot];
    Value value = slot.cell ? slot.cell->value : slot.value;
    if (value.kind == VALUE_VOID) {
        return false;
    }
    *variable = (DebugVariable){local.name, value, slot.cell ? slot.cell->type : local.type};
    return true;
}

const Module *vm_debug_frame_module(Vm *vm, uint64_t id)
{
    const Fiber *fiber = NULL;
    const Frame *frame = find_live_frame(vm, id, &fiber);
    return frame ? frame->fn->module : NULL;
}

bool vm_debug_variable(Vm *vm, uint64_t id, DebugScope scope, const Module *module,
                       size_t *index, DebugVariable *variable)
{
    const Fiber *fiber = NULL;
    const Frame *frame = find_live_frame(vm, id, &fiber);
    if (!frame) {
        return false;
    }
    if (scope == DEBUG_LOCALS) {
        size_t count = frame->fn->debug_locals.count;
        while (*index < count) {
            size_t candidate = count - 1 - (*index)++;
            if (debug_local(frame, fiber, candidate, variable)) {
                return true;
            }
        }
    } else if (scope == DEBUG_CAPTURED && frame->self.kind == VALUE_CLOSURE) {
        const Closure *closure = frame->self.as.closure;
        if (*index < closure->count) {
            size_t i = (*index)++;
            const Cell *cell = closure->cells[i];
            *variable = (DebugVariable){frame->fn->captures.data[i].name, cell->value, cell->type};
            return true;
        }
    } else if (scope == DEBUG_GLOBALS) {
        module = module ? module : frame->fn->module;
        if (*index < module->global_count) {
            uint32_t global = module->global_first + (uint32_t)(*index)++;
            const Symbol *symbol = vm->program->globals.data[global];
            uint64_t owner;
            const Slot *slot = global_slot(vm, frame, global, &owner);
            *variable = (DebugVariable){symbol->name, slot->value, symbol->type};
            return true;
        }
    }
    return false;
}

bool vm_debug_find(Vm *vm, uint64_t frame, Text name, DebugVariable *variable)
{
    for (DebugScope scope = DEBUG_LOCALS; scope <= DEBUG_GLOBALS; ++scope) {
        size_t index = 0;
        while (vm_debug_variable(vm, frame, scope, NULL, &index, variable)) {
            if (text_equal(name, variable->name)) {
                return true;
            }
        }
    }
    return false;
}

bool vm_debug_properties(Vm *vm, Value value, ResourceInfo *info)
{
    if (value.kind != VALUE_SCENE) {
        return resource_info(&vm->heap, vm->audio, value, info);
    }
    const Scene *scene = find_scene(vm, value.as.scene);
    if (!scene) {
        return false;
    }
    *info = (ResourceInfo){{
        {"id", value_integer((int64_t)scene->id)},
        {"source", value_string(text_from_cstr(scene->module->source.path))},
        {"layer", value_integer(scene->layer)},
        {"active", value_bool(scene->active)},
        {"visible", value_bool(scene->visible)},
        {"input_enabled", value_bool(scene->input_enabled)},
        {"entered", value_bool(scene->entered)},
        {"retiring", value_bool(scene->retiring)},
    }};
    return true;
}

const Program *vm_debug_program(const Vm *vm)
{
    return vm->program;
}

Heap *vm_debug_heap(Vm *vm)
{
    return &vm->heap;
}
