#define SDL_MAIN_HANDLED
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_main.h>

#include "input.h"
#ifdef __EMSCRIPTEN__
#include "input_trace.h"
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
    BUTTON_DOWN = 1 << 0,
    FRAME_PRESS = 1 << 1, FRAME_RELEASE = 1 << 2,
    PENDING_PRESS = 1 << 3, PENDING_RELEASE = 1 << 4,
    FIXED_PRESS = 1 << 5, FIXED_RELEASE = 1 << 6,
    MOUSE_BUTTON_COUNT = 6,
    PROMPT_AXIS_THRESHOLD = 8192, PROMPT_AXIS_TRAVEL = 4096,
};

typedef struct {
    Vec2 movement;
    Vec2 wheel;
    bool canceled;
} PointerChanges;

typedef struct {
    SDL_Gamepad *handle;
    SDL_JoystickID id;
    uint8_t buttons[SDL_GAMEPAD_BUTTON_COUNT];
    Sint16 axes[SDL_GAMEPAD_AXIS_COUNT];
    Sint16 prompt_origin[SDL_GAMEPAD_AXIS_COUNT];
    unsigned player;
} InputPad;

typedef struct {
    InputPadChange *data;
    size_t count;
    size_t capacity;
} PadChanges;

typedef struct {
    ControlKind kind;
    unsigned code;
    int direction;
} Control;

typedef struct {
    Text name;
    bool enabled;
} ActionContext;

typedef struct {
    Text name;
    Text *labels;
    Control *controls;
    size_t count;
    double threshold;
    double deadzone;
    double value;
    uint64_t press_time;
    SDL_JoystickID press_pad;
    uint8_t context;  // Input profiles allow 64 contexts and players 0 through 32.
    uint8_t player;
    bool buffered;
    bool fresh;
    bool external_press;
    uint8_t button;
    bool external_down;
} InputAction;

struct InputProfile {
    InputAction *actions;
    size_t action_count;
    size_t action_capacity;
    ActionContext *contexts;
    size_t context_count;
    size_t context_capacity;
};

typedef struct {
    char label[72];
    size_t length;
    double axis_threshold;
    unsigned player;
    bool armed;
} ControlCapture;

typedef struct {
    char *data;
    size_t count;
    size_t capacity;
} TextBuffer;

typedef struct {
    SDL_TouchID device;
    SDL_FingerID finger;
    InputTouch state;
} TouchFinger;

typedef struct {
    InputTouch *data;
    size_t count;
    size_t capacity;
} TouchChanges;

struct Input {
    uint8_t keys[SDL_SCANCODE_COUNT];
    SDL_Keymod key_modifiers[SDL_SCANCODE_COUNT];
    uint8_t mouse[MOUSE_BUTTON_COUNT];
    PointerChanges frame;
    PointerChanges pending;
    PointerChanges fixed;
    InputPad *pads;
    size_t pad_count;
    size_t pad_capacity;
    PadChanges frame_pads;
    PadChanges pending_pads;
    PadChanges fixed_pads;
    SDL_JoystickID prompt_pad;
    bool axes_moved;
    InputProfile bindings;
    InputProfile *defaults;
    ControlCapture capture;
    TextBuffer frame_text;
    InputEditEvent *edit_events;
    size_t edit_count;
    size_t edit_capacity;
    bool track_edits;
    TextBuffer pending_text;
    TextBuffer fixed_text;
    TextBuffer editing;
    int64_t editing_start;
    int64_t editing_length;
    bool composing;
    bool composition_input;
    TouchFinger *touches;
    size_t touch_count;
    size_t touch_capacity;
    int64_t last_touch;
    uint64_t epoch;
    uint64_t poll_time;
    bool pending_presses;
    bool presses_changed;  // Recompute pending presses only after an edge or cancellation.
    TouchChanges frame_touches;
    TouchChanges pending_touches;
    TouchChanges fixed_touches;
    bool track_fixed;
    bool in_fixed;
    bool pads_started;
    Text dropped[32];
    size_t dropped_count;
};

static void clear_dropped_files(Input *input)
{
    for (size_t i = 0; i < input->dropped_count; ++i) free((void *)input->dropped[i].data);
    input->dropped_count = 0;
}

const Text *input_dropped_files(const Input *input, size_t *count)
{
    *count = input ? input->dropped_count : 0;
    return input ? input->dropped : NULL;
}

enum { INPUT_CONTEXT_LIMIT = 64, INPUT_TEXT_LIMIT = 65536,
       INPUT_TOUCH_LIMIT = 256, INPUT_TOUCH_CHANGE_LIMIT = 4096 };

static void refresh_actions(Input *input, const Control *changed, SDL_JoystickID pad);
static void capture_control(Input *input, Control control, unsigned player);
static double axis_value(Sint16 value);

bool input_create(Input **input)
{
    if (!*input) {
        *input = calloc(1, sizeof **input);
    }
    return *input != NULL;
}

static void destroy_action(InputAction *action)
{
    for (size_t i = 0; i < action->count; ++i) {
        free((char *)action->labels[i].data);
    }
    free((char *)action->name.data);
    free(action->labels);
    free(action->controls);
}

static void clear_profile(InputProfile *profile)
{
    for (size_t i = 0; i < profile->action_count; ++i) {
        destroy_action(profile->actions + i);
    }
    for (size_t i = 0; i < profile->context_count; ++i) {
        free((char *)profile->contexts[i].name.data);
    }
    free(profile->actions);
    free(profile->contexts);
    *profile = (InputProfile){0};
}

void input_profile_destroy(InputProfile *profile)
{
    if (profile) {
        clear_profile(profile);
        free(profile);
    }
}

void input_destroy(Input *input)
{
    if (input) {
        for (size_t i = 0; i < input->pad_count; ++i) {
            SDL_CloseGamepad(input->pads[i].handle);
        }
        if (input->pads_started) {
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        free(input->pads);
        free(input->frame_pads.data);
        free(input->pending_pads.data);
        free(input->fixed_pads.data);
        clear_profile(&input->bindings);
        input_profile_destroy(input->defaults);
        free(input->frame_text.data);
        free(input->edit_events);
        free(input->pending_text.data);
        free(input->fixed_text.data);
        free(input->editing.data);
        free(input->touches);
        free(input->frame_touches.data);
        free(input->pending_touches.data);
        free(input->fixed_touches.data);
        clear_dropped_files(input);
        free(input);
    }
}

static void begin_buttons(uint8_t *buttons, size_t count, bool fixed)
{
    for (size_t i = 0; i < count; ++i) {
        unsigned state = buttons[i];
        if (fixed) {
            unsigned edges = (state & (PENDING_PRESS | PENDING_RELEASE)) << 2;
            buttons[i] = (uint8_t)((state & (BUTTON_DOWN | FRAME_PRESS | FRAME_RELEASE)) | edges);
        } else {
            buttons[i] = (uint8_t)(state & (BUTTON_DOWN | PENDING_PRESS | PENDING_RELEASE | FIXED_PRESS | FIXED_RELEASE));
        }
    }
}

void input_begin_frame(Input *input)
{
    if (input) {
        ++input->epoch;
        clear_dropped_files(input);
        begin_buttons(input->keys, SDL_SCANCODE_COUNT, false);
        begin_buttons(input->mouse, MOUSE_BUTTON_COUNT, false);
        for (size_t i = 0; i < input->pad_count; ++i) {
            begin_buttons(input->pads[i].buttons, SDL_GAMEPAD_BUTTON_COUNT, false);
        }
        if (input->presses_changed) {
            bool pending = false;
            for (size_t i = 0; i < input->bindings.action_count; ++i) {
                InputAction *action = input->bindings.actions + i;
                begin_buttons(&action->button, 1, false);
                // Stamp the previous poll after its replay duration is known.
                if (action->fresh) {
                    action->press_time = input->poll_time;
                    action->fresh = false;
                }
                pending |= action->buffered;
            }
            input->pending_presses = pending;
            input->presses_changed = false;
        } else {
            for (size_t i = 0; i < input->bindings.action_count; ++i) {
                begin_buttons(&input->bindings.actions[i].button, 1, false);
            }
        }
        input->frame = (PointerChanges){0};
        input->frame_pads.count = 0;
        input->frame_text.count = 0;
        input->edit_count = 0;
        input->composing = input->editing.count > 0;
        input->composition_input = false;
        input->frame_touches.count = 0;
    }
}

bool input_has_pending_presses(const Input *input)
{
    return input && input->pending_presses;
}

void input_set_poll_time(Input *input, uint64_t now)
{
    if (input) {
        input->poll_time = now;
    }
}

uint64_t input_epoch(const Input *input)
{
    return input ? input->epoch : 0;
}

static void select_prompt(Input *input, SDL_JoystickID id)
{
    // Motion before another control took over must not count towards the next switch.
    if (input->axes_moved) {
        for (size_t i = 0; i < input->pad_count; ++i) {
            InputPad *pad = input->pads + i;
            memcpy(pad->prompt_origin, pad->axes, sizeof pad->axes);
        }
        input->axes_moved = false;
    }
    input->prompt_pad = id;
}

void input_replay_pointer(Input *input, Vec2 movement, Vec2 wheel)
{
    if (input) {
        input->frame.movement = movement;
        input->frame.wheel = wheel;
        input->pending.movement.x += movement.x;
        input->pending.movement.y += movement.y;
        input->pending.wheel.x += wheel.x;
        input->pending.wheel.y += wheel.y;
        if (fabs(movement.x) + fabs(movement.y) >= 1 || wheel.x || wheel.y) {
            select_prompt(input, 0);
        }
    }
}

void input_begin_fixed(Input *input)
{
    if (input) {
        begin_buttons(input->keys, SDL_SCANCODE_COUNT, true);
        begin_buttons(input->mouse, MOUSE_BUTTON_COUNT, true);
        for (size_t i = 0; i < input->pad_count; ++i) {
            begin_buttons(input->pads[i].buttons, SDL_GAMEPAD_BUTTON_COUNT, true);
        }
        for (size_t i = 0; i < input->bindings.action_count; ++i) {
            begin_buttons(&input->bindings.actions[i].button, 1, true);
        }
        input->fixed = input->pending;
        input->pending = (PointerChanges){0};
        PadChanges previous = input->fixed_pads;
        input->fixed_pads = input->pending_pads;
        input->pending_pads = previous;
        input->pending_pads.count = 0;
        TextBuffer previous_text = input->fixed_text;
        input->fixed_text = input->pending_text;
        input->pending_text = previous_text;
        input->pending_text.count = 0;
        TouchChanges previous_touches = input->fixed_touches;
        input->fixed_touches = input->pending_touches;
        input->pending_touches = previous_touches;
        input->pending_touches.count = 0;
        input->in_fixed = true;
    }
}

void input_track_fixed(Input *input, bool enabled)
{
    if (input) {
        input->track_fixed = enabled;
        if (!enabled) {
            input->pending_pads.count = 0;
            input->pending_text.count = 0;
            input->pending_touches.count = 0;
        }
    }
}

void input_end_fixed(Input *input)
{
    if (input) {
        input->in_fixed = false;
    }
}

static bool set_button(uint8_t *button, bool down)
{
    if (down && !(*button & BUTTON_DOWN)) {
        *button |= BUTTON_DOWN | FRAME_PRESS | PENDING_PRESS;
        return true;
    } else if (!down && (*button & BUTTON_DOWN)) {
        *button = (uint8_t)((*button & (uint8_t)~BUTTON_DOWN) | FRAME_RELEASE | PENDING_RELEASE);
    }
    return false;
}

static void release_buttons(Input *input)
{
    for (size_t i = 0; i < SDL_SCANCODE_COUNT; ++i) {
        set_button(input->keys + i, false);
    }
    for (size_t i = 0; i < MOUSE_BUTTON_COUNT; ++i) {
        set_button(input->mouse + i, false);
    }
    refresh_actions(input, NULL, 0);
    input->pending_presses = false;
    for (size_t i = 0; i < input->bindings.action_count; ++i) {
        input->bindings.actions[i].buffered = false;
    }
}

static void accumulate(Vec2 *target, double x, double y)
{
    target->x += x;
    target->y += y;
}

static InputPad *pad_by_id(const Input *input, int64_t id)
{
    for (size_t i = 0; i < input->pad_count; ++i) {
        if (input->pads[i].id == id) {
            return input->pads + i;
        }
    }
    return NULL;
}

static bool add_pad_change(Input *input, SDL_JoystickID id, bool connected)
{
    PadChanges *frame = &input->frame_pads;
    PadChanges *fixed = &input->pending_pads;
    if (!reserve(&frame->data, &frame->capacity, frame->count + 1, sizeof *frame->data) ||
        (input->track_fixed && !reserve(&fixed->data, &fixed->capacity, fixed->count + 1, sizeof *fixed->data))) {
        return false;
    }
    InputPadChange change = {.id = id, .connected = connected};
    frame->data[frame->count++] = change;
    if (input->track_fixed) {
        fixed->data[fixed->count++] = change;
    }
    return true;
}

static void sample_gamepad(InputPad *pad, bool edges)
{
    for (SDL_GamepadButton button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; ++button) {
        bool down = SDL_GetGamepadButton(pad->handle, button);
        if (edges) {
            set_button(pad->buttons + button, down);
        } else {
            pad->buttons[button] = down ? BUTTON_DOWN : 0;
        }
    }
    for (SDL_GamepadAxis axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis) {
        pad->axes[axis] = SDL_GetGamepadAxis(pad->handle, axis);
        pad->prompt_origin[axis] = pad->axes[axis];
    }
}

static const char *add_gamepad(Input *input, SDL_JoystickID id)
{
    if (pad_by_id(input, id) || !SDL_IsGamepad(id)) {
        return NULL;
    }
    SDL_Gamepad *handle = SDL_OpenGamepad(id);
    if (!handle) {
        return SDL_IsGamepad(id) ? SDL_GetError() : NULL;
    }
    if (!reserve(&input->pads, &input->pad_capacity, input->pad_count + 1, sizeof *input->pads) ||
        !add_pad_change(input, id, true)) {
        SDL_CloseGamepad(handle);
        return "out of memory connecting gamepad";
    }
    InputPad *pad = input->pads + input->pad_count++;
    *pad = (InputPad){.handle = handle, .id = id};
    sample_gamepad(pad, false);
    if (input->pads_started) {
        refresh_actions(input, NULL, 0);
    }
    return NULL;
}

static const char *remove_gamepad(Input *input, SDL_JoystickID id)
{
    InputPad *pad = pad_by_id(input, id);
    if (!pad) {
        return NULL;
    }
    bool recorded = add_pad_change(input, id, false);
    SDL_CloseGamepad(pad->handle);
    size_t index = (size_t)(pad - input->pads);
    --input->pad_count;
    memmove(pad, pad + 1, (input->pad_count - index) * sizeof *pad);
    if (input->prompt_pad == id) {
        select_prompt(input, 0);
    }
    refresh_actions(input, NULL, id);
    return recorded ? NULL : "out of memory recording gamepad disconnect";
}

static const char *handle_gamepad_event(Input *input, const SDL_Event *event)
{
    if (!input->pads_started) {
        return NULL;
    }
    switch (event->type) {
    case SDL_EVENT_GAMEPAD_ADDED: return add_gamepad(input, event->gdevice.which);
    case SDL_EVENT_GAMEPAD_REMOVED: return remove_gamepad(input, event->gdevice.which);
    case SDL_EVENT_GAMEPAD_REMAPPED: {
        InputPad *pad = pad_by_id(input, event->gdevice.which);
        if (pad) {
            sample_gamepad(pad, true);
            refresh_actions(input, NULL, pad->id);
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        InputPad *pad = pad_by_id(input, event->gbutton.which);
        if (pad && event->gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            bool down = event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            Control control = {CONTROL_PAD_BUTTON, event->gbutton.button, 0};
            if (set_button(pad->buttons + event->gbutton.button, down)) {
                capture_control(input, control, pad->player);
            }
            refresh_actions(input, &control, pad->id);
            if (down) {
                select_prompt(input, pad->id);
            }
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        InputPad *pad = pad_by_id(input, event->gaxis.which);
        if (pad && event->gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
            Sint16 previous = pad->axes[event->gaxis.axis];
            Sint16 value = event->gaxis.value;
            pad->axes[event->gaxis.axis] = value;
            Control control = {CONTROL_PAD_AXIS, event->gaxis.axis, value < 0 ? -1 : 1};
            if (input->capture.armed &&
                axis_value(value) * control.direction >= input->capture.axis_threshold &&
                axis_value(previous) * control.direction < input->capture.axis_threshold) {
                capture_control(input, control, pad->player);
            }
            refresh_actions(input, &control, pad->id);
            // Measure net travel across samples, so a slow sweep counts but jitter does not.
            Sint16 *origin = &pad->prompt_origin[event->gaxis.axis];
            input->axes_moved = true;
            if (abs(value) <= PROMPT_AXIS_TRAVEL) {
                *origin = value;
            } else if (abs(value) >= PROMPT_AXIS_THRESHOLD &&
                       (abs(value - previous) >= PROMPT_AXIS_TRAVEL || abs(value - *origin) >= PROMPT_AXIS_TRAVEL)) {
                select_prompt(input, pad->id);
            }
        }
        break;
    }
    default: break;
    }
    return NULL;
}

#ifdef __EMSCRIPTEN__
const char *input_browser_gamepad_axes(Input *input, InputTrace *trace)
{
    if (!input || (trace && trace->mode == INPUT_TRACE_REPLAY)) {
        return NULL;
    }
    for (size_t i = 0; i < input->pad_count; ++i) {
        InputPad *pad = &input->pads[i];
        for (SDL_GamepadAxis axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis) {
            Sint16 value = SDL_GetGamepadAxis(pad->handle, axis);
            if (value == pad->axes[axis]) {
                continue;
            }
            SDL_Event event = {.gaxis = {
                .type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .which = pad->id, .axis = (Uint8)axis, .value = value,
            }};
            if (trace && trace->mode == INPUT_TRACE_RECORD) {
                const char *failure = input_trace_event(trace, 0, &event);
                if (failure) {
                    return failure;
                }
            }
            handle_gamepad_event(input, &event);
        }
    }
    return NULL;
}
#endif

static const char *receive_text(Input *input, Text text)
{
    TextBuffer *frame = &input->frame_text;
    TextBuffer *fixed = &input->pending_text;
    if (!text.length) {
        return NULL;
    }
    if (text.length > INPUT_TEXT_LIMIT - frame->count || (input->track_fixed && text.length > INPUT_TEXT_LIMIT - fixed->count)) {
        return "committed text exceeds the 64 KiB input limit";
    }
    if (!reserve(&frame->data, &frame->capacity, frame->count + text.length, 1) ||
        (input->track_fixed && !reserve(&fixed->data, &fixed->capacity, fixed->count + text.length, 1))) {
        return "out of memory receiving text input";
    }
    memcpy(frame->data + frame->count, text.data, text.length);
    frame->count += text.length;
    if (input->track_fixed) {
        memcpy(fixed->data + fixed->count, text.data, text.length);
        fixed->count += text.length;
    }
    input_clear_editing(input);
    return NULL;
}

static const char *receive_editing(Input *input, const SDL_TextEditingEvent *event)
{
    size_t bytes = event->text ? strlen(event->text) : 0;
    if (bytes > INPUT_TEXT_LIMIT) {
        return "composition exceeds the 64 KiB input limit";
    }
    if (bytes) {
        if (!reserve(&input->editing.data, &input->editing.capacity, bytes, 1)) {
            return "out of memory receiving text composition";
        }
        memcpy(input->editing.data, event->text, bytes);
    }
    input->composition_input |= bytes > 0 || input->editing.count > 0;
    input->editing.count = bytes;
    input->editing_start = event->start;
    input->editing_length = event->length;
    input->composing |= bytes > 0;
    return NULL;
}

static const char *record_edit(Input *input, InputEditEvent event)
{
    if (event.length && input->edit_count) {
        InputEditEvent *last = &input->edit_events[input->edit_count - 1];
        if (last->length && last->offset + last->length == event.offset) {
            last->length += event.length;
            return NULL;
        }
    }
    if (input->edit_count == 4096) {
        return "native text edit queue exceeds 4096 events";
    }
    if (!reserve(&input->edit_events, &input->edit_capacity, input->edit_count + 1, sizeof *input->edit_events)) {
        return "out of memory receiving text edit events";
    }
    input->edit_events[input->edit_count++] = event;
    return NULL;
}

static const char *record_edit_key(Input *input, const SDL_KeyboardEvent *key)
{
    // A native IME can commit or clear its composition in the same batch as Return or Escape.
    if (input->composing) {
        input->composition_input = true;
        return NULL;
    }
    switch (key->scancode) {
    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_HOME: case SDL_SCANCODE_END: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_DELETE:
        break;
    case SDL_SCANCODE_A: case SDL_SCANCODE_C: case SDL_SCANCODE_X: case SDL_SCANCODE_V:
        if (!(key->mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) || key->repeat) {
            return NULL;
        }
        break;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_ESCAPE:
        if (key->repeat) {
            return NULL;
        }
        break;
    default:
        return NULL;
    }
    return record_edit(input, (InputEditEvent){.key = key->scancode, .modifiers = key->mod});
}

const InputEditEvent *input_edit_events(const Input *input, size_t *count, Text *committed)
{
    *count = input->edit_count;
    *committed = (Text){input->frame_text.data, input->frame_text.count};
    return input->edit_events;
}

void input_track_edits(Input *input, bool enabled)
{
    if (input) {
        input->track_edits = enabled;
    }
}

static const char *add_touch_change(Input *input, InputTouch touch)
{
    TouchChanges *frame = &input->frame_touches;
    TouchChanges *fixed = &input->pending_touches;
    if (frame->count == INPUT_TOUCH_CHANGE_LIMIT || (input->track_fixed && fixed->count == INPUT_TOUCH_CHANGE_LIMIT)) {
        return "touch change queue capacity exceeded";
    }
    if (!reserve(&frame->data, &frame->capacity, frame->count + 1, sizeof *frame->data) ||
        (input->track_fixed && !reserve(&fixed->data, &fixed->capacity, fixed->count + 1, sizeof *fixed->data))) {
        return "out of memory receiving touch input";
    }
    frame->data[frame->count++] = touch;
    if (input->track_fixed) {
        fixed->data[fixed->count++] = touch;
    }
    return NULL;
}

static const char *cancel_touches(Input *input)
{
    const char *failure = NULL;
    for (size_t i = 0; i < input->touch_count && !failure; ++i) {
        InputTouch touch = input->touches[i].state;
        touch.kind = INPUT_TOUCH_CANCEL;
        touch.delta = (Vec2){0};
        touch.pressure = 0;
        failure = add_touch_change(input, touch);
    }
    input->touch_count = 0;
    return failure;
}

const char *input_handle_event(Input *input, SDL_WindowID window, const SDL_Event *event)
{
    if (!input) {
        return NULL;
    }
    if (event->type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && event->type <= SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED) {
        return handle_gamepad_event(input, event);
    }
    if (!window) {
        return NULL;
    }
    switch (event->type) {
    case SDL_EVENT_DROP_FILE:
        if (event->drop.windowID == window && event->drop.data && input->dropped_count < 32) {
            Text path = text_from_cstr(event->drop.data);
            if (path.length && path.length <= 16384) {
                char *copy = malloc(path.length + 1);
                if (!copy) return "out of memory recording dropped file";
                memcpy(copy, path.data, path.length + 1);
                input->dropped[input->dropped_count++] = (Text){copy, path.length};
            }
        }
        break;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
        if (event->key.windowID == window && event->key.scancode > SDL_SCANCODE_UNKNOWN &&
            event->key.scancode < SDL_SCANCODE_COUNT && !event->key.repeat) {
            Control control = {CONTROL_KEY, (unsigned)event->key.scancode, 0};
            if (set_button(input->keys + event->key.scancode, event->type == SDL_EVENT_KEY_DOWN)) {
                capture_control(input, control, 0);
            }
            refresh_actions(input, &control, 0);
            if (event->type == SDL_EVENT_KEY_DOWN) {
                input->key_modifiers[event->key.scancode] = event->key.mod;
                select_prompt(input, 0);
            }
        }
        return input->track_edits && event->type == SDL_EVENT_KEY_DOWN && event->key.windowID == window ?
            record_edit_key(input, &event->key) : NULL;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event->button.windowID == window && event->button.which != SDL_TOUCH_MOUSEID &&
            event->button.button > 0 && event->button.button < MOUSE_BUTTON_COUNT) {
            Control control = {CONTROL_MOUSE, event->button.button, 0};
            if (set_button(input->mouse + event->button.button, event->type == SDL_EVENT_MOUSE_BUTTON_DOWN)) {
                capture_control(input, control, 0);
            }
            refresh_actions(input, &control, 0);
            if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                select_prompt(input, 0);
            }
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (event->motion.windowID == window && event->motion.which != SDL_TOUCH_MOUSEID) {
            accumulate(&input->frame.movement, event->motion.xrel, event->motion.yrel);
            accumulate(&input->pending.movement, event->motion.xrel, event->motion.yrel);
            if (fabsf(event->motion.xrel) + fabsf(event->motion.yrel) >= 1) {
                select_prompt(input, 0);
            }
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event->wheel.windowID == window && event->wheel.which != SDL_TOUCH_MOUSEID) {
            double direction = event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
            accumulate(&input->frame.wheel, event->wheel.x * direction, event->wheel.y * direction);
            accumulate(&input->pending.wheel, event->wheel.x * direction, event->wheel.y * direction);
            select_prompt(input, 0);
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (event->window.windowID == window) {
            release_buttons(input);
            input->frame.canceled = input->pending.canceled = true;
            input_clear_editing(input);
            return cancel_touches(input);
        }
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (event->text.windowID == window && event->text.text) {
            Text text = text_from_cstr(event->text.text);
            size_t offset = input->frame_text.count;
            const char *failure = receive_text(input, text);
            if (!failure && text.length && input->track_edits) {
                failure = record_edit(input, (InputEditEvent){.offset = offset, .length = text.length});
            }
            return failure;
        }
        break;
    case SDL_EVENT_TEXT_EDITING:
        if (event->edit.windowID == window) {
            return receive_editing(input, &event->edit);
        }
        break;
    default:
        break;
    }
    return NULL;
}

const char *input_handle_touch(Input *input, const SDL_TouchFingerEvent *event, const Viewport *viewport)
{
    if (!input || event->touchID == SDL_MOUSE_TOUCHID || !isfinite(event->x) || !isfinite(event->y) ||
        !isfinite(event->dx) || !isfinite(event->dy) || !isfinite(event->pressure)) {
        return NULL;
    }
    size_t index = 0;
    while (index < input->touch_count && (input->touches[index].device != event->touchID ||
           input->touches[index].finger != event->fingerID)) {
        ++index;
    }
    bool fresh = index == input->touch_count;
    if (fresh) {
        if (event->type != SDL_EVENT_FINGER_DOWN) {
            return NULL;
        }
        if (input->touch_count == INPUT_TOUCH_LIMIT || input->last_touch == INT64_MAX ||
            !reserve(&input->touches, &input->touch_capacity, index + 1, sizeof *input->touches)) {
            return "touch contact capacity exceeded";
        }
    }
    InputTouchKind kind = event->type == SDL_EVENT_FINGER_UP ? INPUT_TOUCH_UP :
                         event->type == SDL_EVENT_FINGER_CANCELED ? INPUT_TOUCH_CANCEL :
                         fresh ? INPUT_TOUCH_DOWN : INPUT_TOUCH_MOVE;
    Vec2 pixels = {(double)event->x * viewport->pixel_width, (double)event->y * viewport->pixel_height};
    InputTouch touch = {
        .id = fresh ? input->last_touch + 1 : input->touches[index].state.id,
        .position = viewport_from_pixels(viewport, pixels),
        .normalized = {event->x, event->y},
        .delta = {(double)event->dx * viewport->pixel_width / viewport->scale.x,
                  (double)event->dy * viewport->pixel_height / viewport->scale.y},
        .pressure = kind >= INPUT_TOUCH_UP ? 0 : fmin(1, fmax(0, event->pressure)),
        .kind = kind,
    };
    const char *failure = add_touch_change(input, touch);
    if (kind >= INPUT_TOUCH_UP) {
        --input->touch_count;
        memmove(input->touches + index, input->touches + index + 1, (input->touch_count - index) * sizeof *input->touches);
    } else if (!failure || !fresh) {
        input->touches[index] = (TouchFinger){event->touchID, event->fingerID, touch};
        if (fresh) {
            ++input->touch_count;
            ++input->last_touch;
        }
    }
    return failure;
}

const char *input_window_closed(Input *input)
{
    if (input) {
        release_buttons(input);
        input->frame = input->pending = input->fixed = (PointerChanges){.canceled = true};
        input_clear_editing(input);
        return cancel_touches(input);
    }
    return NULL;
}

bool input_pointer_canceled(const Input *input)
{
    return input->in_fixed ? input->fixed.canceled : input->frame.canceled;
}

static Text input_text_view(const TextBuffer *buffer)
{
    return (Text){buffer->count ? buffer->data : "", buffer->count};
}

Text input_text(const Input *input)
{
    return input_text_view(input->in_fixed ? &input->fixed_text : &input->frame_text);
}

Text input_text_editing(const Input *input, int64_t *start, int64_t *length)
{
    *start = input->editing.count ? input->editing_start : -1;
    *length = input->editing.count ? input->editing_length : -1;
    return input_text_view(&input->editing);
}

bool input_composing(const Input *input)
{
    return input && input->composing;
}

bool input_composition_input(const Input *input)
{
    return input && input->composition_input;
}

void input_clear_editing(Input *input)
{
    input->editing.count = 0;
}

size_t input_touch_count(const Input *input)
{
    return input->touch_count;
}

InputTouch input_touch_at(const Input *input, size_t index)
{
    return input->touches[index].state;
}

const InputTouch *input_touch_changes(const Input *input, size_t *count)
{
    const TouchChanges *changes = input->in_fixed ? &input->fixed_touches : &input->frame_touches;
    *count = changes->count;
    return changes->data;
}

static bool copy_control_name(Text name, char buffer[64])
{
    if (!name.length || name.length >= 64 || memchr(name.data, '\0', name.length)) {
        return false;
    }
    memcpy(buffer, name.data, name.length);
    buffer[name.length] = '\0';
    return true;
}

static bool read_button(const Input *input, uint8_t state, InputQuery query)
{
    switch (query) {
    case INPUT_DOWN: case INPUT_VALUE: return (state & BUTTON_DOWN) != 0;
    case INPUT_PRESSED: return (state & (input->in_fixed ? FIXED_PRESS : FRAME_PRESS)) != 0;
    case INPUT_RELEASED: return (state & (input->in_fixed ? FIXED_RELEASE : FRAME_RELEASE)) != 0;
    }
    return false;
}

// SDL uses platform-specific labels for these physical modifier keys.
static const struct {
    SDL_Scancode code;
    const char *name;
} portable_keys[] = {
    {SDL_SCANCODE_LALT, "Left Alt"},
    {SDL_SCANCODE_RALT, "Right Alt"},
    {SDL_SCANCODE_LGUI, "Left GUI"},
    {SDL_SCANCODE_RGUI, "Right GUI"},
};

static SDL_Scancode key_code(Text name)
{
    char buffer[64];
    if (!copy_control_name(name, buffer)) return SDL_SCANCODE_UNKNOWN;
    for (size_t i = 0; i < sizeof portable_keys / sizeof *portable_keys; ++i) {
        if (SDL_strcasecmp(buffer, portable_keys[i].name) == 0) return portable_keys[i].code;
    }
    return SDL_GetScancodeFromName(buffer);
}

const char *input_key(const Input *input, Text name, InputQuery query, bool *result)
{
    SDL_Scancode key = key_code(name);
    if (key <= SDL_SCANCODE_UNKNOWN || key >= SDL_SCANCODE_COUNT) {
        return "unknown physical key name";
    }
    *result = read_button(input, input->keys[key], query);
    return NULL;
}

bool input_key_chord(const Input *input, Text name, SDL_Keymod modifiers)
{
    SDL_Scancode key = key_code(name);
    return key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT &&
           read_button(input, input->keys[key], INPUT_PRESSED) &&
           (input->key_modifiers[key] & modifiers) != 0;
}

static const char *const mouse_names[MOUSE_BUTTON_COUNT] = {
    [SDL_BUTTON_LEFT] = "left", [SDL_BUTTON_MIDDLE] = "middle", [SDL_BUTTON_RIGHT] = "right",
    [SDL_BUTTON_X1] = "back", [SDL_BUTTON_X2] = "forward",
};

static unsigned mouse_code(Text name)
{
    for (size_t i = 1; i < MOUSE_BUTTON_COUNT; ++i) {
        if (text_equal(name, text_from_cstr(mouse_names[i]))) {
            return (unsigned)i;
        }
    }
    return 0;
}

const char *input_mouse_button(const Input *input, Text name, InputQuery query, bool *result)
{
    unsigned code = mouse_code(name);
    if (!code) {
        return "unknown mouse button name";
    }
    *result = read_button(input, input->mouse[code], query);
    return NULL;
}

Vec2 input_mouse_delta(const Input *input)
{
    return input->in_fixed ? input->fixed.movement : input->frame.movement;
}

Vec2 input_mouse_wheel(const Input *input)
{
    return input->in_fixed ? input->fixed.wheel : input->frame.wheel;
}

const char *input_start_gamepads(Input *input)
{
    if (input->pads_started) {
        return NULL;
    }
    SDL_SetMainReady();
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        return SDL_GetError();
    }
    int count;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    const char *failure = ids ? NULL : SDL_GetError();
    size_t frame_count = input->frame_pads.count;
    size_t pending_count = input->pending_pads.count;
    for (int i = 0; !failure && i < count; ++i) {
        failure = add_gamepad(input, ids[i]);
    }
    SDL_free(ids);
    if (failure) {
        for (size_t i = 0; i < input->pad_count; ++i) {
            SDL_CloseGamepad(input->pads[i].handle);
        }
        input->pad_count = 0;
        input->frame_pads.count = frame_count;
        input->pending_pads.count = pending_count;
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        refresh_actions(input, NULL, 0);
    } else {
        input->pads_started = true;
        refresh_actions(input, NULL, 0);
    }
    return failure;
}

bool input_gamepads_started(const Input *input)
{
    return input && input->pads_started;
}

size_t input_gamepad_count(const Input *input)
{
    return input->pad_count;
}

SDL_JoystickID input_gamepad_id(const Input *input, size_t index)
{
    return input->pads[index].id;
}

const InputPadChange *input_gamepad_changes(const Input *input, size_t *count)
{
    const PadChanges *changes = input->in_fixed ? &input->fixed_pads : &input->frame_pads;
    *count = changes->count;
    return changes->data;
}

SDL_JoystickID input_prompt_gamepad(const Input *input)
{
    return input->prompt_pad;
}

static const char *const face_buttons[] = {"south", "east", "west", "north"};

static SDL_GamepadButton gamepad_button(Text name)
{
    for (size_t i = 0; i < sizeof face_buttons / sizeof *face_buttons; ++i) {
        if (text_equal(name, text_from_cstr(face_buttons[i]))) {
            return (SDL_GamepadButton)i;
        }
    }
    char buffer[64];
    return copy_control_name(name, buffer) ? SDL_GetGamepadButtonFromString(buffer) : SDL_GAMEPAD_BUTTON_INVALID;
}

static SDL_GamepadAxis gamepad_axis(Text name)
{
    char buffer[64];
    return copy_control_name(name, buffer) ? SDL_GetGamepadAxisFromString(buffer) : SDL_GAMEPAD_AXIS_INVALID;
}

Text input_control_name(ControlKind kind, size_t index)
{
    const char *name;
    switch (kind) {
    case CONTROL_KEY:
        if (index >= SDL_SCANCODE_COUNT) return (Text){0};
        for (size_t i = 0; i < sizeof portable_keys / sizeof *portable_keys; ++i) {
            if (index == (size_t)portable_keys[i].code) return text_from_cstr(portable_keys[i].name);
        }
        name = SDL_GetScancodeName((SDL_Scancode)index);
        break;
    case CONTROL_MOUSE:
        if (index >= MOUSE_BUTTON_COUNT) return (Text){0};
        name = mouse_names[index];
        break;
    case CONTROL_PAD_BUTTON:
        if (index >= SDL_GAMEPAD_BUTTON_COUNT) return (Text){0};
        name = index < sizeof face_buttons / sizeof *face_buttons ? face_buttons[index] :
            SDL_GetGamepadStringForButton((SDL_GamepadButton)index);
        break;
    case CONTROL_PAD_AXIS:
        if (index >= SDL_GAMEPAD_AXIS_COUNT) return (Text){0};
        name = SDL_GetGamepadStringForAxis((SDL_GamepadAxis)index);
        break;
    default: return (Text){0};
    }
    return text_from_cstr(name ? name : "");
}

static double axis_value(Sint16 value)
{
    return value < 0 ? value / 32768.0 : value / 32767.0;
}

static double deadzone_value(double value, double deadzone)
{
    double magnitude = fabs(value);
    return magnitude <= deadzone ? 0 : copysign((magnitude - deadzone) / (1 - deadzone), value);
}

static const char *const missing_gamepad = "gamepad is not connected";

const char *input_gamepad_button(const Input *input, int64_t id, Text name, InputQuery query, bool *result)
{
    const InputPad *pad = pad_by_id(input, id);
    SDL_GamepadButton button = gamepad_button(name);
    if (!pad || button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) {
        return pad ? "unknown gamepad button name" : missing_gamepad;
    }
    *result = read_button(input, pad->buttons[button], query);
    return NULL;
}

const char *input_gamepad_axis(const Input *input, int64_t id, Text name, double deadzone, double *value)
{
    const InputPad *pad = pad_by_id(input, id);
    SDL_GamepadAxis axis = gamepad_axis(name);
    if (!pad || axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT) {
        return pad ? "unknown gamepad axis name" : missing_gamepad;
    }
    if (!(deadzone >= 0 && deadzone < 1)) {
        return "gamepad deadzone must be in [0, 1)";
    }
    *value = deadzone_value(axis_value(pad->axes[axis]), deadzone);
    return NULL;
}

const char *input_gamepad_stick(const Input *input, int64_t id, Text name, double deadzone, Vec2 *value)
{
    const InputPad *pad = pad_by_id(input, id);
    if (!pad) {
        return missing_gamepad;
    }
    SDL_GamepadAxis axis;
    if (text_equal(name, text_from_cstr("left"))) {
        axis = SDL_GAMEPAD_AXIS_LEFTX;
    } else if (text_equal(name, text_from_cstr("right"))) {
        axis = SDL_GAMEPAD_AXIS_RIGHTX;
    } else {
        return "gamepad stick must be left or right";
    }
    if (!(deadzone >= 0 && deadzone < 1)) {
        return "gamepad deadzone must be in [0, 1)";
    }
    double x = axis_value(pad->axes[axis]);
    double y = axis_value(pad->axes[axis + 1]);
    double magnitude = hypot(x, y);
    double scale = magnitude <= deadzone ? 0 : deadzone_value(fmin(magnitude, 1), deadzone) / magnitude;
    *value = (Vec2){x * scale, y * scale};
    return NULL;
}

const char *input_gamepad_info(const Input *input, int64_t id, Text *name, SDL_GamepadType *type,
                               int64_t *player, bool *rumble)
{
    const InputPad *pad = pad_by_id(input, id);
    if (!pad) {
        return missing_gamepad;
    }
    const char *device_name = SDL_GetGamepadName(pad->handle);
    SDL_GamepadType device_type = SDL_GetGamepadType(pad->handle);
    *name = text_from_cstr(device_name ? device_name : "Gamepad");
    *type = (unsigned)device_type < INPUT_GAMEPAD_TYPE_COUNT ? device_type : SDL_GAMEPAD_TYPE_UNKNOWN;
    *player = pad->player;
    *rumble = SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad->handle), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    return NULL;
}

const char *input_gamepad_label(const Input *input, int64_t id, Text button_name, Text *label)
{
    const InputPad *pad = pad_by_id(input, id);
    SDL_GamepadButton button = gamepad_button(button_name);
    if (!pad || button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) {
        return pad ? "unknown gamepad button name" : missing_gamepad;
    }
    static const char *const names[] = {NULL, "A", "B", "X", "Y", "Cross", "Circle", "Square", "Triangle"};
    SDL_GamepadButtonLabel type = SDL_GetGamepadButtonLabel(pad->handle, button);
    const char *text = type > 0 && (size_t)type < sizeof names / sizeof *names ? names[type] : SDL_GetGamepadStringForButton(button);
    *label = text_from_cstr(text ? text : "unknown");
    return NULL;
}

const char *input_gamepad_assign(Input *input, int64_t id, int64_t player)
{
    InputPad *pad = pad_by_id(input, id);
    if (!pad) {
        return missing_gamepad;
    }
    if (player < 0 || player > 32) {
        return "gamepad player must be in 0..32";
    }
    if (pad->player != (unsigned)player) {
        pad->player = (unsigned)player;
        refresh_actions(input, NULL, pad->id);
    }
    return NULL;
}

const char *input_gamepad_rumble(Input *input, int64_t id, double low, double high, double seconds)
{
    InputPad *pad = pad_by_id(input, id);
    if (!pad) {
        return missing_gamepad;
    }
    if (!(low >= 0 && low <= 1 && high >= 0 && high <= 1 && seconds >= 0 && seconds <= 60)) {
        return "rumble strength must be in 0..1 and duration in 0..60 seconds";
    }
    Uint16 low_strength = (Uint16)lround(low * 65535);
    Uint16 high_strength = (Uint16)lround(high * 65535);
    // SDL gives a nonzero motor request with zero milliseconds no expiry.
    Uint32 duration = (Uint32)lround(seconds * 1000);
    if (seconds == 0) {
        low_strength = high_strength = 0;
    } else if (!duration) {
        duration = 1;
    }
    return SDL_RumbleGamepad(pad->handle, low_strength, high_strength, duration) ? NULL : SDL_GetError();
}

static bool action_name_valid(Text name)
{
    return name.length && name.length <= 64 && !memchr(name.data, '\0', name.length);
}

static const char *check_action_key(InputActionKey key)
{
    if (!action_name_valid(key.action) || !action_name_valid(key.context)) {
        return "action and context names must contain 1..64 bytes and no NUL";
    }
    return key.player < 0 || key.player > 32 ? "action player must be in 0..32" : NULL;
}

static bool copy_text(Text source, Text *result)
{
    char *buffer = malloc(source.length);
    if (!buffer) {
        return false;
    }
    memcpy(buffer, source.data, source.length);
    *result = (Text){buffer, source.length};
    return true;
}

static size_t context_index(const InputProfile *profile, Text name)
{
    for (size_t i = 0; i < profile->context_count; ++i) {
        if (text_equal(profile->contexts[i].name, name)) {
            return i;
        }
    }
    return profile->context_count;
}

static const char *add_context(InputProfile *profile, Text name, size_t *index)
{
    if (profile->context_count == INPUT_CONTEXT_LIMIT) {
        return "input context capacity exceeded";
    }
    Text copy;
    if (!reserve(&profile->contexts, &profile->context_capacity, profile->context_count + 1, sizeof *profile->contexts) ||
        !copy_text(name, &copy)) {
        return "out of memory creating input context";
    }
    *index = profile->context_count++;
    profile->contexts[*index] = (ActionContext){.name = copy, .enabled = true};
    return NULL;
}

static size_t action_index(const InputProfile *profile, InputActionKey key, size_t context)
{
    for (size_t i = 0; i < profile->action_count; ++i) {
        const InputAction *action = profile->actions + i;
        if (action->context == context && action->player == key.player && text_equal(action->name, key.action)) {
            return i;
        }
    }
    return profile->action_count;
}

static const InputAction *find_action(const InputProfile *profile, InputActionKey key)
{
    size_t index = action_index(profile, key, context_index(profile, key.context));
    return index < profile->action_count ? profile->actions + index : NULL;
}

static const char *parse_control(Text binding, Control *result)
{
    const char *separator = binding.length ? memchr(binding.data, ':', binding.length) : NULL;
    if (!separator || separator == binding.data || separator == binding.data + binding.length - 1) {
        return "bindings need a key:, mouse:, pad: or axis: prefix and a control name";
    }
    Text prefix = {binding.data, (size_t)(separator - binding.data)};
    Text name = {separator + 1, binding.length - prefix.length - 1};
    if (text_equal(prefix, text_from_cstr("key"))) {
        SDL_Scancode code = key_code(name);
        if (code > SDL_SCANCODE_UNKNOWN && code < SDL_SCANCODE_COUNT) {
            *result = (Control){CONTROL_KEY, (unsigned)code, 0};
            return NULL;
        }
        return "unknown physical key name in binding";
    }
    if (text_equal(prefix, text_from_cstr("mouse"))) {
        unsigned code = mouse_code(name);
        if (code) {
            *result = (Control){CONTROL_MOUSE, code, 0};
            return NULL;
        }
        return "unknown mouse button name in binding";
    }
    if (text_equal(prefix, text_from_cstr("pad"))) {
        SDL_GamepadButton code = gamepad_button(name);
        if (code >= 0 && code < SDL_GAMEPAD_BUTTON_COUNT) {
            *result = (Control){CONTROL_PAD_BUTTON, (unsigned)code, 0};
            return NULL;
        }
        return "unknown gamepad button name in binding";
    }
    if (text_equal(prefix, text_from_cstr("axis"))) {
        char direction = name.data[--name.length];
        if (direction != '+' && direction != '-') {
            return "axis binding must end in + or -";
        }
        SDL_GamepadAxis code = gamepad_axis(name);
        if (code >= 0 && code < SDL_GAMEPAD_AXIS_COUNT) {
            *result = (Control){CONTROL_PAD_AXIS, (unsigned)code, direction == '+' ? 1 : -1};
            return NULL;
        }
        return "unknown gamepad axis name in binding";
    }
    return "binding prefix must be key, mouse, pad or axis";
}

static void capture_control(Input *input, Control control, unsigned player)
{
    ControlCapture *capture = &input->capture;
    bool gamepad = control.kind >= CONTROL_PAD_BUTTON;
    if (!capture->armed || (capture->player && (gamepad ? player != capture->player : capture->player != 1))) {
        return;
    }
    static const char *const prefixes[] = {"key:", "mouse:", "pad:", "axis:"};
    Text prefix = text_from_cstr(prefixes[control.kind]);
    Text name = input_control_name(control.kind, control.code);
    bool axis = control.kind == CONTROL_PAD_AXIS;
    size_t length = prefix.length + name.length + axis;
    if (!name.length || length > sizeof capture->label) {
        return;
    }
    memcpy(capture->label, prefix.data, prefix.length);
    memcpy(capture->label + prefix.length, name.data, name.length);
    if (axis) {
        capture->label[length - 1] = control.direction < 0 ? '-' : '+';
    }
    Control check;
    if (!parse_control((Text){capture->label, length}, &check) &&
        check.code == control.code && check.direction == control.direction) {
        capture->length = length;
        capture->armed = false;
    }
}

const char *input_capture_control(Input *input, int64_t player, double axis_threshold)
{
    if (player < 0 || player > 32 || !(axis_threshold > 0 && axis_threshold <= 1)) {
        return "capture player must be in 0..32 and axis threshold in (0, 1]";
    }
    const char *failure = input_start_gamepads(input);
    if (!failure) {
        input->capture = (ControlCapture){.axis_threshold = axis_threshold, .player = (unsigned)player, .armed = true};
    }
    return failure;
}

void input_cancel_capture(Input *input)
{
    input->capture = (ControlCapture){0};
}

Text input_captured_control(const Input *input)
{
    return (Text){input->capture.label, input->capture.length};
}

static double binding_value(const Input *input, Control control, unsigned player, double deadzone)
{
    if (control.kind == CONTROL_KEY || control.kind == CONTROL_MOUSE) {
        uint8_t state = control.kind == CONTROL_KEY ? input->keys[control.code] : input->mouse[control.code];
        return player <= 1 && (state & BUTTON_DOWN) ? 1 : 0;
    }
    double value = 0;
    for (size_t i = 0; i < input->pad_count && value < 1; ++i) {
        const InputPad *pad = input->pads + i;
        if (player && pad->player != player) {
            continue;
        }
        if (control.kind == CONTROL_PAD_BUTTON) {
            value = (pad->buttons[control.code] & BUTTON_DOWN) ? 1 : value;
        } else {
            double axis = deadzone_value(axis_value(pad->axes[control.code]), deadzone) * control.direction;
            value = fmax(value, axis);
        }
    }
    return value;
}

static bool refresh_action(const Input *input, InputAction *action)
{
    double value = 0;
    if (input->bindings.contexts[action->context].enabled) {
        value = action->external_down ? 1 : 0;
        for (size_t i = 0; i < action->count && value < 1; ++i) {
            value = fmax(value, binding_value(input, action->controls[i], action->player, action->deadzone));
        }
    }
    action->value = value;
    return set_button(&action->button, value >= action->threshold);
}

static void discard_press(Input *input, InputAction *action)
{
    if (action->buffered) {
        input->presses_changed = true;
        action->buffered = false;
        action->fresh = false;
    }
}

static void buffer_press(Input *input, InputAction *action, SDL_JoystickID pad, bool external)
{
    input->presses_changed = true;
    input->pending_presses = true;
    action->buffered = true;
    action->fresh = true;
    action->press_pad = pad;
    action->external_press = external;
}

void input_map_external_action(Input *input, InputActionKey key, bool down)
{
    InputProfile *profile = &input->bindings;
    size_t index = action_index(profile, key, context_index(profile, key.context));
    if (index < profile->action_count) {
        InputAction *action = profile->actions + index;
        if (action->external_press) {
            discard_press(input, action);
        }
        action->external_down = down;
        refresh_action(input, action);
    }
}

void input_external_action(Input *input, InputActionKey key, bool down)
{
    InputProfile *profile = &input->bindings;
    size_t index = action_index(profile, key, context_index(profile, key.context));
    if (index < profile->action_count && profile->actions[index].external_down != down) {
        profile->actions[index].external_down = down;
        if (refresh_action(input, profile->actions + index)) {
            buffer_press(input, profile->actions + index, 0, true);
        }
    }
}

void input_clear_external_actions(Input *input)
{
    if (input) {
        InputProfile *profile = &input->bindings;
        for (size_t i = 0; i < profile->action_count; ++i) {
            InputAction *action = profile->actions + i;
            if (action->external_press) {
                discard_press(input, action);
            }
            if (action->external_down) {
                action->external_down = false;
                refresh_action(input, action);
            }
        }
    }
}

static bool action_uses_control(const InputAction *action, const Control *changed)
{
    if (!changed) {
        return true;
    }
    for (size_t i = 0; i < action->count; ++i) {
        Control control = action->controls[i];
        if (control.kind == changed->kind && control.code == changed->code) {
            return true;
        }
    }
    return false;
}

static void refresh_actions(Input *input, const Control *changed, SDL_JoystickID pad)
{
    for (size_t i = 0; i < input->bindings.action_count; ++i) {
        InputAction *action = input->bindings.actions + i;
        // Device changes resample held controls without creating a new request.
        if (!changed && pad && action->press_pad == pad) {
            discard_press(input, action);
        }
        if (action_uses_control(action, changed)) {
            bool pressed = refresh_action(input, action);
            if (pressed && changed) {
                buffer_press(input, action, pad, false);
            }
        }
    }
}

static const char *store_binding(InputProfile *profile, InputBinding binding, Input *live)
{
    InputActionKey key = binding.key;
    size_t count = binding.count;
    const char *failure = check_action_key(key);
    if (failure) {
        return failure;
    }
    if (!count || count > INPUT_BINDING_LIMIT) {
        return "expected 1..32 bindings";
    }
    if (!(binding.threshold > 0 && binding.threshold <= 1 && binding.deadzone >= 0 && binding.deadzone < 1)) {
        return "action threshold must be in (0, 1] and deadzone in [0, 1)";
    }
    Control controls[INPUT_BINDING_LIMIT];
    bool uses_gamepad = false;
    for (size_t i = 0; i < count; ++i) {
        failure = parse_control(binding.controls[i], controls + i);
        if (failure) {
            return failure;
        }
        uses_gamepad |= controls[i].kind >= CONTROL_PAD_BUTTON;
    }
    size_t context = context_index(profile, key.context);
    size_t index = action_index(profile, key, context);
    bool replacing = index < profile->action_count;
    if (replacing && !live) {
        return "duplicate action, context and player in input profile";
    }
    if (!replacing && (profile->action_count == INPUT_ACTION_LIMIT ||
        !reserve(&profile->actions, &profile->action_capacity, profile->action_count + 1, sizeof *profile->actions))) {
        return "input action capacity exceeded";
    }
    InputAction action = {.player = (uint8_t)key.player, .threshold = binding.threshold, .deadzone = binding.deadzone};
    action.labels = calloc(count, sizeof *action.labels);
    action.controls = malloc(count * sizeof *action.controls);
    if (!action.labels || !action.controls || !copy_text(key.action, &action.name)) {
        destroy_action(&action);
        return "out of memory binding input action";
    }
    memcpy(action.controls, controls, count * sizeof *controls);
    for (; action.count < count; ++action.count) {
        if (!copy_text(binding.controls[action.count], action.labels + action.count)) {
            destroy_action(&action);
            return "out of memory copying input binding";
        }
    }
    if (uses_gamepad && live) {
        failure = input_start_gamepads(live);
    }
    if (!failure && context == profile->context_count) {
        failure = add_context(profile, key.context, &context);
    }
    if (failure) {
        destroy_action(&action);
        return failure;
    }
    action.context = (uint8_t)context;
    if (replacing) {
        discard_press(live, profile->actions + index);
        action.button = profile->actions[index].button;
        action.external_down = profile->actions[index].external_down;
        destroy_action(profile->actions + index);
    } else {
        ++profile->action_count;
    }
    profile->actions[index] = action;
    if (live) {
        refresh_action(live, profile->actions + index);
    }
    return NULL;
}

const char *input_bind(Input *input, InputActionKey key, const Text *bindings, size_t count, double threshold, double deadzone)
{
    return store_binding(&input->bindings, (InputBinding){key, bindings, count, threshold, deadzone}, input);
}

const char *input_rebind(Input *input, InputActionKey key, int64_t slot, Text control)
{
    const char *failure = check_action_key(key);
    if (failure) {
        return failure;
    }
    const InputAction *previous = find_action(&input->bindings, key);
    if (!previous || slot < 0 || (uint64_t)slot > previous->count || slot >= INPUT_BINDING_LIMIT) {
        return "rebind requires an existing action and a binding slot within its range";
    }
    Text bindings[INPUT_BINDING_LIMIT];
    memcpy(bindings, previous->labels, previous->count * sizeof *bindings);
    size_t count = previous->count + ((size_t)slot == previous->count);
    bindings[(size_t)slot] = control;
    return input_bind(input, key, bindings, count, previous->threshold, previous->deadzone);
}

static InputBinding binding_at(const InputProfile *profile, size_t index)
{
    const InputAction *action = &profile->actions[index];
    InputActionKey key = {action->name, profile->contexts[action->context].name, action->player};
    return (InputBinding){key, action->labels, action->count, action->threshold, action->deadzone};
}

size_t input_binding_count(const Input *input)
{
    return input->bindings.action_count;
}

InputBinding input_binding_at(const Input *input, size_t index)
{
    return binding_at(&input->bindings, index);
}

const char *input_profile_prepare(const Input *input, InputProfile **result)
{
    InputProfile *profile = calloc(1, sizeof *profile);
    if (!profile) {
        return "out of memory creating input profile";
    }
    for (size_t i = 0; i < input->bindings.context_count; ++i) {
        ActionContext context = input->bindings.contexts[i];
        size_t index;
        const char *failure = add_context(profile, context.name, &index);
        if (failure) {
            input_profile_destroy(profile);
            return failure;
        }
        profile->contexts[index].enabled = context.enabled;
    }
    *result = profile;
    return NULL;
}

const char *input_profile_bind(InputProfile *profile, InputBinding binding)
{
    return store_binding(profile, binding, NULL);
}

const char *input_profile_apply(Input *input, InputProfile *profile)
{
    bool uses_gamepad = false;
    for (size_t i = 0; i < profile->action_count; ++i) {
        InputAction *action = profile->actions + i;
        for (size_t j = 0; j < action->count; ++j) {
            uses_gamepad |= action->controls[j].kind >= CONTROL_PAD_BUTTON;
        }
    }
    if (uses_gamepad) {
        const char *failure = input_start_gamepads(input);
        if (failure) {
            return failure;
        }
    }
    for (size_t i = 0; i < profile->action_count; ++i) {
        const InputAction *previous = find_action(&input->bindings, binding_at(profile, i).key);
        if (previous) {
            profile->actions[i].button = previous->button;
            profile->actions[i].external_down = previous->external_down;
        }
    }
    clear_profile(&input->bindings);
    input->bindings = *profile;
    input->pending_presses = false;
    *profile = (InputProfile){0};
    refresh_actions(input, NULL, 0);
    return NULL;
}

static const char *copy_profile(const Input *input, const InputProfile *source, InputProfile **result)
{
    const char *failure = input_profile_prepare(input, result);
    if (failure) {
        return failure;
    }
    for (size_t i = 0; i < source->action_count; ++i) {
        failure = input_profile_bind(*result, binding_at(source, i));
        if (failure) {
            input_profile_destroy(*result);
            return failure;
        }
    }
    return NULL;
}

const char *input_capture_defaults(Input *input)
{
    InputProfile *profile;
    const char *failure = copy_profile(input, &input->bindings, &profile);
    if (!failure) {
        input_profile_destroy(input->defaults);
        input->defaults = profile;
    }
    return failure;
}

const char *input_restore_defaults(Input *input)
{
    if (!input->defaults) {
        return "capture default bindings before restoring them";
    }
    InputProfile *profile;
    const char *failure = copy_profile(input, input->defaults, &profile);
    if (!failure) {
        failure = input_profile_apply(input, profile);
        input_profile_destroy(profile);
    }
    return failure;
}

const char *input_unbind(Input *input, InputActionKey key)
{
    const char *failure = check_action_key(key);
    if (failure) {
        return failure;
    }
    InputProfile *profile = &input->bindings;
    size_t index = action_index(profile, key, context_index(profile, key.context));
    if (index < profile->action_count) {
        discard_press(input, profile->actions + index);
        destroy_action(profile->actions + index);
        --profile->action_count;
        memmove(profile->actions + index, profile->actions + index + 1, (profile->action_count - index) * sizeof *profile->actions);
    }
    return NULL;
}

const char *input_bindings(const Input *input, InputActionKey key, const Text **names, size_t *count)
{
    const char *failure = check_action_key(key);
    if (!failure) {
        const InputAction *action = find_action(&input->bindings, key);
        *names = action ? action->labels : NULL;
        *count = action ? action->count : 0;
    }
    return failure;
}

const char *input_action(const Input *input, InputActionKey key, InputQuery query, double *value)
{
    const char *failure = check_action_key(key);
    if (!failure) {
        const InputAction *action = find_action(&input->bindings, key);
        *value = !action ? 0 : query == INPUT_VALUE ? action->value : read_button(input, action->button, query);
    }
    return failure;
}

const char *input_consume_press(Input *input, InputActionKey key, uint64_t window, bool *consumed)
{
    const char *failure = check_action_key(key);
    if (failure) {
        return failure;
    }
    InputProfile *profile = &input->bindings;
    size_t index = action_index(profile, key, context_index(profile, key.context));
    *consumed = false;
    if (index < profile->action_count) {
        InputAction *action = profile->actions + index;
        if (action->buffered && (action->fresh || (window && input->poll_time - action->press_time <= window))) {
            discard_press(input, action);
            *consumed = true;
        }
    }
    return NULL;
}

const char *input_context_enabled(const Input *input, Text name, bool *enabled)
{
    if (!action_name_valid(name)) {
        return "input context names must contain 1..64 bytes and no NUL";
    }
    const InputProfile *profile = &input->bindings;
    size_t index = context_index(profile, name);
    *enabled = index == profile->context_count || profile->contexts[index].enabled;
    return NULL;
}

const char *input_context_enable(Input *input, Text name, bool enabled)
{
    if (!action_name_valid(name)) {
        return "input context names must contain 1..64 bytes and no NUL";
    }
    InputProfile *profile = &input->bindings;
    size_t index = context_index(profile, name);
    if (index == profile->context_count) {
        const char *failure = add_context(profile, name, &index);
        if (failure) {
            return failure;
        }
    }
    profile->contexts[index].enabled = enabled;
    for (size_t i = 0; i < profile->action_count; ++i) {
        if (profile->actions[i].context == index) {
            if (!enabled) {
                discard_press(input, profile->actions + i);
            }
            refresh_action(input, profile->actions + i);
        }
    }
    return NULL;
}
