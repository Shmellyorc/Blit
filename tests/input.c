#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <limits.h>

#include "game_clock.h"
#include "input.h"
#include "input_trace.h"

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        return 1; \
    } \
} while (0)

static const SDL_WindowID window_id = 41;

static void poll_input(Input *input)
{
    input_begin_frame(input);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        input_handle_event(input, window_id, &event);
    }
}

static bool read_key(Input *input, InputQuery query, bool expected)
{
    bool actual;
    return !input_key(input, text_from_cstr("A"), query, &actual) && actual == expected;
}

static bool read_mouse(Input *input, InputQuery query, bool expected)
{
    bool actual;
    return !input_mouse_button(input, text_from_cstr("left"), query, &actual) && actual == expected;
}

static bool read_action(Input *input, InputActionKey key, InputQuery query, double expected)
{
    double actual;
    return !input_action(input, key, query, &actual) && actual == expected;
}

static int buffered_actions(void)
{
    Input *input = NULL;
    CHECK(input_create(&input));
    InputActionKey jump = {text_from_cstr("jump"), text_from_cstr("gameplay"), 0};
    InputActionKey menu = {jump.action, text_from_cstr("menu"), 0};
    Text space = text_from_cstr("key:Space");
    CHECK(!input_bind(input, jump, &space, 1, 0.5, 0.2));
    CHECK(!input_bind(input, menu, &space, 1, 0.5, 0.2));
    CHECK(!input_capture_defaults(input));
    SDL_Event down = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = SDL_SCANCODE_SPACE}};
    SDL_Event up = down;
    up.type = SDL_EVENT_KEY_UP;
    bool used;
    input_begin_frame(input);
    CHECK(!input_handle_event(input, window_id, &down));
    CHECK(!input_handle_event(input, window_id, &up));
    input_set_poll_time(input, 4000000);
    CHECK(!input_consume_press(input, menu, 0, &used) && used);
    CHECK(!input_consume_press(input, menu, UINT64_MAX, &used) && !used);
    CHECK(read_action(input, menu, INPUT_PRESSED, 1) && read_action(input, menu, INPUT_RELEASED, 1));
    input_begin_frame(input);
    input_set_poll_time(input, 4000000);
    CHECK(!input_consume_press(input, jump, 0, &used) && !used);
    input_begin_frame(input);
    input_set_poll_time(input, 84000000);
    CHECK(!input_consume_press(input, jump, 79999999, &used) && !used);
    CHECK(!input_consume_press(input, jump, 80000000, &used) && used);

    uint64_t window;
    CHECK(game_clock_duration(0.067, &window));
    input_begin_frame(input);
    CHECK(!input_handle_event(input, window_id, &down));
    CHECK(!input_handle_event(input, window_id, &up));
    input_set_poll_time(input, 90000000);
    input_begin_frame(input);
    input_set_poll_time(input, 157000000);
    CHECK(!input_consume_press(input, jump, window, &used) && used);
    input_begin_frame(input);
    input_set_poll_time(input, 157000001);
    CHECK(!input_consume_press(input, menu, window, &used) && !used);

    // Reconfiguration while held must not queue a press.
    CHECK(!input_handle_event(input, window_id, &down));
    CHECK(!input_context_enable(input, jump.context, false));
    CHECK(!input_context_enable(input, jump.context, true));
    CHECK(read_action(input, jump, INPUT_DOWN, 1));
    CHECK(!input_consume_press(input, jump, UINT64_MAX, &used) && !used);
    CHECK(input_rebind(input, menu, 0, text_from_cstr("invalid")));
    CHECK(!input_consume_press(input, menu, 0, &used) && used);
    CHECK(!input_handle_event(input, window_id, &up));
    CHECK(!input_handle_event(input, window_id, &down));
    CHECK(!input_rebind(input, jump, 0, space));
    CHECK(!input_consume_press(input, jump, 0, &used) && !used);
    CHECK(!input_restore_defaults(input));
    CHECK(!input_consume_press(input, menu, 0, &used) && !used);
    CHECK(!input_handle_event(input, window_id, &up));

    input_external_action(input, jump, true);
    input_external_action(input, jump, false);
    CHECK(!input_consume_press(input, jump, 0, &used) && used);
    input_external_action(input, jump, true);
    input_clear_external_actions(input);
    CHECK(!input_consume_press(input, jump, 0, &used) && !used);
    CHECK(!input_handle_event(input, window_id, &down));
    input_map_external_action(input, jump, true);
    input_map_external_action(input, jump, false);
    input_clear_external_actions(input);
    CHECK(!input_consume_press(input, jump, 0, &used) && used);
    CHECK(!input_window_closed(input));
    CHECK(!input_consume_press(input, menu, UINT64_MAX, &used) && !used);
    CHECK(!input_gamepads_started(input));
    input_destroy(input);
    return 0;
}

static int portable_modifier_keys(void)
{
    static const struct {
        SDL_Scancode code;
        const char *name, *platform_name, *binding;
    } cases[] = {
        {SDL_SCANCODE_LALT, "Left Alt", "Left Option", "key:Left Alt"},
        {SDL_SCANCODE_RALT, "Right Alt", "Right Option", "key:Right Alt"},
        {SDL_SCANCODE_LGUI, "Left GUI", "Left Windows", "key:Left GUI"},
        {SDL_SCANCODE_RGUI, "Right GUI", "Right Windows", "key:Right GUI"},
    };
    Input *input = NULL;
    CHECK(input_create(&input));
    InputActionKey action = {text_from_cstr("shortcut"), text_from_cstr("gameplay"), 1};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        SDL_Scancode code = cases[i].code;
        const char *original = SDL_GetScancodeName(code);
        CHECK(SDL_SetScancodeName(code, cases[i].platform_name));
        Text binding = text_from_cstr(cases[i].binding);
        CHECK(!input_bind(input, action, &binding, 1, 0.5, 0.2));
        CHECK(!input_capture_control(input, 1, 0.6));
        SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = code}};
        CHECK(!input_handle_event(input, window_id, &key));
        bool down;
        CHECK(!input_key(input, text_from_cstr(cases[i].name), INPUT_DOWN, &down) && down);
        CHECK(!input_key(input, text_from_cstr(cases[i].platform_name), INPUT_DOWN, &down) && down);
        CHECK(read_action(input, action, INPUT_DOWN, 1));
        CHECK(text_equal(input_captured_control(input), binding));
        CHECK(text_equal(input_control_name(CONTROL_KEY, code), text_from_cstr(cases[i].name)));
        key.type = SDL_EVENT_KEY_UP;
        CHECK(!input_handle_event(input, window_id, &key));
        CHECK(read_action(input, action, INPUT_DOWN, 0));
        CHECK(SDL_SetScancodeName(code, original));
    }
    input_destroy(input);
    return 0;
}

static int trace_roundtrip(void)
{
    InputTrace trace = {0};
    CHECK(!input_trace_open(&trace, "record.inp", NULL));
    CHECK(!input_trace_begin(&trace, 50));
    SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = SDL_SCANCODE_A}};
    SDL_Event button = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = window_id, .button = SDL_BUTTON_LEFT}};
    SDL_Event text = {.text = {.type = SDL_EVENT_TEXT_INPUT, .windowID = window_id, .text = "caf\xc3\xa9"}};
    CHECK(!input_trace_event(&trace, window_id, &key));
    CHECK(!input_trace_event(&trace, window_id, &button));
    CHECK(!input_trace_event(&trace, window_id, &text));
    SDL_Event editing = {.edit = {.type = SDL_EVENT_TEXT_EDITING, .windowID = window_id,
                                  .text = "\xe6\xa3\xae", .start = 0, .length = -1}};
    CHECK(!input_trace_event(&trace, window_id, &editing) && trace.bytes.data[8] == 2);
    key.key.scancode = SDL_SCANCODE_RETURN;
    CHECK(!input_trace_event(&trace, window_id, &key));
    CHECK(!input_trace_end(&trace, true, (Vec2){71.5, 24}, (Vec2){2, -5}, (Vec2){0.25, 1}));
    input_trace_duration(&trace, 4000000);
    CHECK(!input_trace_begin(&trace, 20000050));
    SDL_Event focus = {.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST, .windowID = window_id}};
    CHECK(!input_trace_event(&trace, window_id, &focus));
    CHECK(!input_trace_end(&trace, true, (Vec2){71.5, 24}, (Vec2){0}, (Vec2){0}));

    Input *input = NULL;
    CHECK(input_create(&input));
    input_track_edits(input, true);
    trace.mode = INPUT_TRACE_REPLAY;
    trace.offset = 12;
    CHECK(!input_trace_replay(&trace, input) && trace.duration == 4000000);
    CHECK(trace.has_position && trace.position.x == 71.5 && trace.position.y == 24);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_mouse(input, INPUT_PRESSED, true) && !input_pointer_canceled(input));
    CHECK(input_mouse_delta(input).x == 2 && input_mouse_delta(input).y == -5);
    CHECK(input_mouse_wheel(input).x == 0.25 && text_equal(input_text(input), text_from_cstr("caf\xc3\xa9")));
    int64_t start, length;
    Text composition = input_text_editing(input, &start, &length);
    CHECK(text_equal(composition, text_from_cstr("\xe6\xa3\xae")) && start == 0 && length == -1);
    size_t edit_count;
    Text committed;
    const InputEditEvent *edits = input_edit_events(input, &edit_count, &committed);
    CHECK(edit_count == 1 && edits[0].length == committed.length);
    input_begin_frame(input);
    CHECK(!input_trace_replay(&trace, input) && trace.duration == 20000000);
    CHECK(read_key(input, INPUT_RELEASED, true) && read_mouse(input, INPUT_RELEASED, true));
    CHECK(input_pointer_canceled(input));
    CHECK(!input_text_editing(input, &start, &length).length && start == -1 && length == -1);
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_key(input, INPUT_RELEASED, true));
    CHECK(input_mouse_delta(input).y == -5 && input_pointer_canceled(input));
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(!input_pointer_canceled(input));
    input_end_fixed(input);
    CHECK(!input_trace_replay(&trace, input) && trace.finished);
    input_destroy(input);
    input_trace_close(&trace);
    return 0;
}

int main(void)
{
    SDL_SetMainReady();
    CHECK(SDL_InitSubSystem(SDL_INIT_EVENTS));
    Input *input = NULL;
    CHECK(input_create(&input));
    CHECK(SDL_WasInit(SDL_INIT_VIDEO) == 0);
    InputActionKey jump = {text_from_cstr("jump"), text_from_cstr("gameplay"), 1};
    Text mixed[] = {text_from_cstr("key:A"), text_from_cstr("mouse:left")};
    CHECK(!input_bind(input, jump, mixed, sizeof mixed / sizeof *mixed, 0.5, 0.2));

    SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = SDL_SCANCODE_A}};
    SDL_Event button = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = window_id, .button = SDL_BUTTON_LEFT}};
    SDL_Event motion = {.motion = {.type = SDL_EVENT_MOUSE_MOTION, .windowID = window_id, .xrel = 6, .yrel = -4}};
    SDL_Event wheel = {.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .windowID = window_id, .x = 0.5f, .y = -3.0f,
                                 .direction = SDL_MOUSEWHEEL_FLIPPED}};
    SDL_Event another = key;
    another.key.windowID = window_id + 1;
    another.key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&button) && SDL_PushEvent(&motion) && SDL_PushEvent(&wheel));
    CHECK(SDL_PushEvent(&another));
    poll_input(input);
    CHECK(read_key(input, INPUT_DOWN, true) && read_key(input, INPUT_PRESSED, true));
    CHECK(read_mouse(input, INPUT_DOWN, true) && read_mouse(input, INPUT_PRESSED, true));
    CHECK(read_action(input, jump, INPUT_DOWN, 1) && read_action(input, jump, INPUT_PRESSED, 1));
    CHECK(input_mouse_delta(input).x == 6 && input_mouse_delta(input).y == -4);
    CHECK(input_mouse_wheel(input).x == -0.5 && input_mouse_wheel(input).y == 3.0);

    key.key.repeat = true;
    motion.motion.xrel = 2;
    wheel.wheel.which = SDL_TOUCH_MOUSEID;
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&motion) && SDL_PushEvent(&wheel));
    poll_input(input);
    CHECK(read_key(input, INPUT_DOWN, true) && read_key(input, INPUT_PRESSED, false));
    CHECK(input_mouse_wheel(input).y == 0);
    CHECK(input_mouse_delta(input).x == 2);
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_mouse(input, INPUT_PRESSED, true));
    CHECK(read_action(input, jump, INPUT_PRESSED, 1));
    CHECK(input_mouse_delta(input).x == 8 && input_mouse_delta(input).y == -8);
    CHECK(input_mouse_wheel(input).y == 3);
    input_end_fixed(input);
    CHECK(input_mouse_delta(input).x == 2 && read_key(input, INPUT_PRESSED, false));
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, false) && read_mouse(input, INPUT_PRESSED, false));
    CHECK(read_action(input, jump, INPUT_PRESSED, 0));
    CHECK(input_mouse_delta(input).x == 0 && input_mouse_wheel(input).y == 0);
    input_end_fixed(input);

    SDL_Event lost = {.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST, .windowID = window_id}};
    CHECK(SDL_PushEvent(&lost));
    poll_input(input);
    CHECK(read_key(input, INPUT_DOWN, false) && read_key(input, INPUT_RELEASED, true));
    CHECK(read_mouse(input, INPUT_DOWN, false) && read_mouse(input, INPUT_RELEASED, true));
    CHECK(input_pointer_canceled(input));
    CHECK(read_action(input, jump, INPUT_DOWN, 0) && read_action(input, jump, INPUT_RELEASED, 1));
    key.key.repeat = false;
    CHECK(SDL_PushEvent(&key));
    key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_key(input, INPUT_RELEASED, true) && read_key(input, INPUT_DOWN, false));
    CHECK(!input_pointer_canceled(input));
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_key(input, INPUT_RELEASED, true));
    input_end_fixed(input);

    InputActionKey menu = {text_from_cstr("accept"), text_from_cstr("ui"), 0};
    CHECK(!input_bind(input, menu, mixed, 1, 0.5, 0.2));
    CHECK(!input_context_enable(input, menu.context, false));
    key.type = SDL_EVENT_KEY_DOWN;
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&button));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 1) && read_action(input, menu, INPUT_DOWN, 0));
    key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 1) && read_action(input, jump, INPUT_RELEASED, 0));
    key.type = SDL_EVENT_KEY_DOWN;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(!input_context_enable(input, menu.context, true));
    CHECK(read_action(input, menu, INPUT_DOWN, 1) && read_action(input, menu, INPUT_PRESSED, 1));
    Text rebound = text_from_cstr("key:B");
    CHECK(!input_bind(input, jump, &rebound, 1, 0.5, 0.2));
    CHECK(read_action(input, jump, INPUT_DOWN, 0) && read_action(input, jump, INPUT_RELEASED, 1));
    Text bad = text_from_cstr("axis:leftx");
    CHECK(input_bind(input, jump, &bad, 1, 0.5, 0.2));
    const Text *names;
    size_t binding_count;
    CHECK(!input_bindings(input, jump, &names, &binding_count) && binding_count == 1 && text_equal(names[0], rebound));
    key.key.scancode = SDL_SCANCODE_B;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 1));
    CHECK(!input_unbind(input, jump));
    CHECK(read_action(input, jump, INPUT_DOWN, 0));

    input_track_fixed(input, true);
    SDL_Event composing = {.edit = {.type = SDL_EVENT_TEXT_EDITING, .windowID = window_id,
                                    .text = "\xe6\xa3\xae", .start = 0, .length = 1}};
    CHECK(SDL_PushEvent(&composing));
    poll_input(input);
    int64_t start, length;
    Text text = input_text_editing(input, &start, &length);
    CHECK(text_equal(text, text_from_cstr("\xe6\xa3\xae")) && start == 0 && length == 1);
    SDL_Event committed = {.text = {.type = SDL_EVENT_TEXT_INPUT, .windowID = window_id, .text = "\xc3\xa9"}};
    CHECK(SDL_PushEvent(&committed));
    committed.text.text = "\xf0\x9f\x8c\x8a";
    CHECK(SDL_PushEvent(&committed));
    poll_input(input);
    Text expected = text_from_cstr("\xc3\xa9\xf0\x9f\x8c\x8a");
    CHECK(text_equal(input_text(input), expected));
    text = input_text_editing(input, &start, &length);
    CHECK(!text.length && start == -1 && length == -1);
    poll_input(input);
    CHECK(!input_text(input).length);
    input_begin_fixed(input);
    CHECK(text_equal(input_text(input), expected));
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(!input_text(input).length);
    input_end_fixed(input);

    Viewport viewport;
    CHECK(viewport_set(&viewport, 320, 180, 640, 480, VIEWPORT_FIT));
    SDL_TouchFingerEvent finger = {.type = SDL_EVENT_FINGER_DOWN, .touchID = 1, .fingerID = 2, .x = 0.25f,
                                  .y = 0.5f, .pressure = 0.8f, .windowID = window_id};
    CHECK(!input_handle_touch(input, &finger, &viewport));
    InputTouch first = input_touch_at(input, 0);
    CHECK(first.kind == INPUT_TOUCH_DOWN && first.position.x == 80 && first.position.y == 90);
    finger.touchID = 3;
    CHECK(!input_handle_touch(input, &finger, &viewport));
    CHECK(input_touch_count(input) == 2 && input_touch_at(input, 1).id != first.id);
    finger.type = SDL_EVENT_FINGER_MOTION;
    finger.touchID = 1;
    finger.x = 0.375f;
    finger.dx = 0.125f;
    CHECK(!input_handle_touch(input, &finger, &viewport));
    InputTouch moved = input_touch_at(input, 0);
    CHECK(moved.id == first.id && moved.kind == INPUT_TOUCH_MOVE && moved.position.x == 120 && moved.delta.x == 40);
    finger.type = SDL_EVENT_FINGER_UP;
    CHECK(!input_handle_touch(input, &finger, &viewport));
    CHECK(input_touch_count(input) == 1);
    finger.type = SDL_EVENT_FINGER_DOWN;
    finger.touchID = SDL_MOUSE_TOUCHID;
    CHECK(!input_handle_touch(input, &finger, &viewport) && input_touch_count(input) == 1);
    CHECK(!input_window_closed(input) && input_touch_count(input) == 0);
    size_t changes;
    const InputTouch *events = input_touch_changes(input, &changes);
    CHECK(changes == 5 && events[2].kind == INPUT_TOUCH_MOVE && events[3].kind == INPUT_TOUCH_UP &&
          events[4].kind == INPUT_TOUCH_CANCEL && events[4].pressure == 0);
    input_begin_fixed(input);
    events = input_touch_changes(input, &changes);
    CHECK(changes == 5 && events[0].id == first.id);
    input_end_fixed(input);
    input_begin_fixed(input);
    input_touch_changes(input, &changes);
    CHECK(changes == 0);
    input_end_fixed(input);

    CHECK(!input_capture_control(input, 1, 0.6));
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.scancode = SDL_SCANCODE_D;
    key.key.repeat = true;
    CHECK(!input_handle_event(input, window_id, &key));
    CHECK(!input_captured_control(input).length);
    key.key.repeat = false;
    CHECK(!input_handle_event(input, window_id, &key));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("key:D")));
    key.key.scancode = SDL_SCANCODE_E;
    CHECK(!input_handle_event(input, window_id, &key));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("key:D")));
    input_cancel_capture(input);
    CHECK(!input_captured_control(input).length);

    CHECK(!input_capture_control(input, 1, 0.6));
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.which = SDL_TOUCH_MOUSEID;
    CHECK(!input_handle_event(input, window_id, &button) && !input_captured_control(input).length);
    button.button.which = 0;
    CHECK(!input_handle_event(input, window_id, &button));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("mouse:right")));
    input_cancel_capture(input);

    Text tap_control = text_from_cstr("key:F8");
    CHECK(!input_bind(input, jump, &tap_control, 1, 0.8, 0.4));
    CHECK(!input_capture_defaults(input));
    key.key.scancode = SDL_SCANCODE_F8;
    CHECK(SDL_PushEvent(&key));
    key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_PRESSED, 1) && read_action(input, jump, INPUT_RELEASED, 1));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_PRESSED, 0) && read_action(input, jump, INPUT_RELEASED, 0));
    CHECK(!input_rebind(input, jump, 1, text_from_cstr("key:F9")));
    CHECK(!input_restore_defaults(input));
    input_begin_fixed(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 0));
    CHECK(read_action(input, jump, INPUT_PRESSED, 1) && read_action(input, jump, INPUT_RELEASED, 1));
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(read_action(input, jump, INPUT_PRESSED, 0) && read_action(input, jump, INPUT_RELEASED, 0));
    input_end_fixed(input);
    CHECK(!input_bindings(input, jump, &names, &binding_count) && binding_count == 1 && text_equal(names[0], tap_control));
    for (size_t i = 0; i < input_binding_count(input); ++i) {
        InputBinding binding = input_binding_at(input, i);
        if (text_equal(binding.key.action, jump.action)) {
            CHECK(binding.threshold == 0.8 && binding.deadzone == 0.4);
        }
    }
    CHECK(SDL_WasInit(SDL_INIT_VIDEO) == 0);
    input_destroy(input);
    CHECK(!buffered_actions());
    CHECK(!portable_modifier_keys());
    CHECK(!trace_roundtrip());
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    return 0;
}
