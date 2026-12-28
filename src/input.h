#ifndef BLIT_INPUT_H
#define BLIT_INPUT_H

#include "viewport.h"

#include <SDL3/SDL_events.h>

typedef struct Input Input;
typedef struct InputProfile InputProfile;

typedef enum { INPUT_DOWN, INPUT_PRESSED, INPUT_RELEASED, INPUT_VALUE } InputQuery;
typedef enum { CONTROL_KEY, CONTROL_MOUSE, CONTROL_PAD_BUTTON, CONTROL_PAD_AXIS } ControlKind;

Text input_control_name(ControlKind kind, size_t index);

typedef struct {
    SDL_JoystickID id;
    bool connected;
} InputPadChange;

typedef struct {
    SDL_Scancode key;
    SDL_Keymod modifiers;
    size_t offset;
    size_t length;
} InputEditEvent;

const InputEditEvent *input_edit_events(const Input *input, size_t *count, Text *committed);
void input_track_edits(Input *input, bool enabled);

typedef struct {
    Text action;
    Text context;
    int64_t player;
} InputActionKey;

typedef struct {
    InputActionKey key;
    const Text *controls;
    size_t count;
    double threshold;
    double deadzone;
} InputBinding;

typedef enum { INPUT_KEYBOARD_MOUSE, INPUT_GAMEPAD, INPUT_DEVICE_COUNT } InputDevice;
typedef enum { INPUT_TOUCH_DOWN, INPUT_TOUCH_MOVE, INPUT_TOUCH_UP, INPUT_TOUCH_CANCEL, INPUT_TOUCH_COUNT } InputTouchKind;

typedef struct {
    int64_t id;
    Vec2 position;
    Vec2 delta;
    Vec2 normalized;
    double pressure;
    InputTouchKind kind;
} InputTouch;

enum { INPUT_BINDING_LIMIT = 32, INPUT_ACTION_LIMIT = 512, INPUT_GAMEPAD_TYPE_COUNT = SDL_GAMEPAD_TYPE_STEAM + 1 };

bool input_create(Input **input);
void input_destroy(Input *input);
void input_begin_frame(Input *input);
bool input_has_pending_presses(const Input *input);
void input_set_poll_time(Input *input, uint64_t now);
void input_replay_pointer(Input *input, Vec2 movement, Vec2 wheel);
uint64_t input_epoch(const Input *input);
void input_begin_fixed(Input *input);
void input_end_fixed(Input *input);
void input_track_fixed(Input *input, bool enabled);
const char *input_handle_event(Input *input, SDL_WindowID window, const SDL_Event *event);
#ifdef __EMSCRIPTEN__
struct InputTrace;
const char *input_browser_gamepad_axes(Input *input, struct InputTrace *trace);
#endif
const char *input_handle_touch(Input *input, const SDL_TouchFingerEvent *event, const Viewport *viewport);
const char *input_window_closed(Input *input);
const char *input_key(const Input *input, Text name, InputQuery query, bool *result);
bool input_key_chord(const Input *input, Text name, SDL_Keymod modifiers);
const char *input_mouse_button(const Input *input, Text name, InputQuery query, bool *result);
bool input_pointer_canceled(const Input *input);
const Text *input_dropped_files(const Input *input, size_t *count);
Vec2 input_mouse_delta(const Input *input);
Vec2 input_mouse_wheel(const Input *input);
const char *input_start_gamepads(Input *input);
bool input_gamepads_started(const Input *input);
size_t input_gamepad_count(const Input *input);
SDL_JoystickID input_gamepad_id(const Input *input, size_t index);
const InputPadChange *input_gamepad_changes(const Input *input, size_t *count);
SDL_JoystickID input_prompt_gamepad(const Input *input);
const char *input_gamepad_button(const Input *input, int64_t id, Text name, InputQuery query, bool *result);
const char *input_gamepad_axis(const Input *input, int64_t id, Text name, double deadzone, double *value);
const char *input_gamepad_stick(const Input *input, int64_t id, Text name, double deadzone, Vec2 *value);
const char *input_gamepad_info(const Input *input, int64_t id, Text *name, SDL_GamepadType *type,
                               int64_t *player, bool *rumble);
const char *input_gamepad_label(const Input *input, int64_t id, Text button, Text *label);
const char *input_gamepad_assign(Input *input, int64_t id, int64_t player);
const char *input_gamepad_rumble(Input *input, int64_t id, double low, double high, double seconds);
const char *input_bind(Input *input, InputActionKey key, const Text *bindings, size_t count, double threshold, double deadzone);
const char *input_rebind(Input *input, InputActionKey key, int64_t slot, Text control);
const char *input_unbind(Input *input, InputActionKey key);
const char *input_bindings(const Input *input, InputActionKey key, const Text **names, size_t *count);
size_t input_binding_count(const Input *input);
// The binding view borrows strings until the next profile change.
InputBinding input_binding_at(const Input *input, size_t index);
const char *input_profile_prepare(const Input *input, InputProfile **result);
const char *input_profile_bind(InputProfile *profile, InputBinding binding);
// On success, ownership of the staged profile's contents transfers to input.
const char *input_profile_apply(Input *input, InputProfile *profile);
void input_profile_destroy(InputProfile *profile);
const char *input_capture_defaults(Input *input);
const char *input_restore_defaults(Input *input);
const char *input_capture_control(Input *input, int64_t player, double axis_threshold);
void input_cancel_capture(Input *input);
Text input_captured_control(const Input *input);
const char *input_action(const Input *input, InputActionKey key, InputQuery query, double *value);
const char *input_consume_press(Input *input, InputActionKey key, uint64_t window, bool *consumed);
void input_map_external_action(Input *input, InputActionKey key, bool down);
void input_external_action(Input *input, InputActionKey key, bool down);
void input_clear_external_actions(Input *input);
const char *input_context_enable(Input *input, Text name, bool enabled);
const char *input_context_enabled(const Input *input, Text name, bool *enabled);
Text input_text(const Input *input);
Text input_text_editing(const Input *input, int64_t *start, int64_t *length);
bool input_composing(const Input *input);
bool input_composition_input(const Input *input);
void input_clear_editing(Input *input);
size_t input_touch_count(const Input *input);
InputTouch input_touch_at(const Input *input, size_t index);
const InputTouch *input_touch_changes(const Input *input, size_t *count);

#endif
