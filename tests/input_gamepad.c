#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "graphics.h"
#include "input.h"
#include "vm.h"

#include <math.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #expression, SDL_GetError()); \
        return 1; \
    } \
} while (0)

typedef struct {
    Uint16 low;
    Uint16 high;
    unsigned calls;
} VirtualGamepad;

static bool SDLCALL rumble(void *data, Uint16 low, Uint16 high)
{
    VirtualGamepad *motor = data;
    motor->low = low;
    motor->high = high;
    ++motor->calls;
    return true;
}

static bool pad_present(Input *input, SDL_JoystickID id)
{
    for (size_t i = 0; i < input_gamepad_count(input); ++i) {
        if (input_gamepad_id(input, i) == id) {
            return true;
        }
    }
    return false;
}

static bool has_change(Input *input, SDL_JoystickID id, bool connected)
{
    size_t count;
    const InputPadChange *changes = input_gamepad_changes(input, &count);
    for (size_t i = 0; i < count; ++i) {
        if (changes[i].id == id && changes[i].connected == connected) {
            return true;
        }
    }
    return false;
}

static bool run_gamepad_script(const char *entry, SDL_JoystickID id)
{
    Program program = {0};
    Diagnostic diagnostic = {0};
    bool ok = program_load(&program, entry, NULL, &diagnostic) && program_compile(&program, &diagnostic);
    if (ok) {
        char name[16];
        snprintf(name, sizeof name, "%u", (unsigned)id);
        char *arguments[] = {name};
        VmOptions options = {.argument_count = 1, .arguments = arguments};
        ok = vm_run(&program, stdout, stderr, &options) == 0;
    } else {
        diagnostic_print(stderr, &diagnostic);
    }
    program_destroy(&program);
    return ok;
}

enum VirtualButton {
    PAD_SOUTH, PAD_EAST, PAD_LEFT_SHOULDER, PAD_RIGHT_SHOULDER, PAD_UP, PAD_DOWN, PAD_RIGHT, PAD_BUTTON_COUNT,
};

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    Input *input = NULL;
    CHECK(input_create(&input) && !input_start_gamepads(input));
    input_track_fixed(input, true);
    CHECK(SDL_WasInit(SDL_INIT_VIDEO) == 0);
    VirtualGamepad motor = {0};
    SDL_VirtualJoystickDesc device;
    SDL_INIT_INTERFACE(&device);
    device.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    device.naxes = 2;
    device.nbuttons = PAD_BUTTON_COUNT;
    device.axis_mask = (1u << SDL_GAMEPAD_AXIS_LEFTX) | (1u << SDL_GAMEPAD_AXIS_LEFTY);
    device.button_mask = (1u << SDL_GAMEPAD_BUTTON_SOUTH) | (1u << SDL_GAMEPAD_BUTTON_EAST) |
                         (1u << SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) | (1u << SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) |
                         (1u << SDL_GAMEPAD_BUTTON_DPAD_UP) | (1u << SDL_GAMEPAD_BUTTON_DPAD_DOWN) |
                         (1u << SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    device.name = "Blit virtual gamepad";
    device.userdata = &motor;
    device.Rumble = rumble;
    SDL_JoystickID first = SDL_AttachVirtualJoystick(&device);
    SDL_JoystickID second = SDL_AttachVirtualJoystick(&device);
    CHECK(first && second && first != second);
    bool open;
    CHECK(!graphics_poll(NULL, input, NULL, &open) && !open);
    CHECK(pad_present(input, first) && pad_present(input, second));
    CHECK(has_change(input, first, true) && has_change(input, second, true));
    CHECK(!input_gamepad_assign(input, first, 1) && !input_gamepad_assign(input, second, 2));
    Text gameplay = text_from_cstr("gameplay");
    InputActionKey first_jump = {text_from_cstr("jump"), gameplay, 1};
    InputActionKey second_jump = {first_jump.action, gameplay, 2};
    InputActionKey steer = {text_from_cstr("steer"), gameplay, 1};
    Text jump_control = text_from_cstr("pad:south");
    InputActionKey any_jump = {first_jump.action, gameplay, 0};
    CHECK(!input_bind(input, any_jump, &jump_control, 1, 0.5, 0.2));
    Text steer_control = text_from_cstr("axis:leftx-");
    CHECK(!input_bind(input, first_jump, &jump_control, 1, 0.5, 0.2));
    CHECK(!input_bind(input, second_jump, &jump_control, 1, 0.5, 0.2));
    CHECK(!input_bind(input, steer, &steer_control, 1, 0.5, 0.2));
    Text name, label;
    SDL_GamepadType type;
    int64_t player;
    bool supported;
    CHECK(!input_gamepad_info(input, first, &name, &type, &player, &supported));
    CHECK(text_equal(name, text_from_cstr(device.name)) && player == 1 && supported);
    SDL_Gamepad *pad = SDL_GetGamepadFromID(first);
    CHECK(pad && type == SDL_GetGamepadType(pad));
    CHECK(!input_gamepad_info(input, second, &name, &type, &player, &supported) && player == 2);
    Text south = text_from_cstr("south");
    CHECK(!input_gamepad_label(input, first, south, &label) && label.length);
    CHECK(!input_gamepad_rumble(input, first, 0.5, 0.25, 0.15));
    CHECK(motor.calls && motor.low == 32768 && motor.high == 16384);

    CHECK(!input_gamepad_rumble(input, first, 0.5, 0.25, 0));
    CHECK(!motor.low && !motor.high);
    CHECK(!input_gamepad_rumble(input, first, 1, 1, 60));
    CHECK(motor.low == UINT16_MAX && motor.high == UINT16_MAX);
    CHECK(input_gamepad_rumble(input, first, 0, 0, -1));
    CHECK(input_gamepad_rumble(input, first, 0, 0, NAN));
    CHECK(input_gamepad_rumble(input, first, 0, 0, INFINITY));
    CHECK(input_gamepad_rumble(input, first, 0, 0, 60.001));
    CHECK(input_gamepad_rumble(input, first, -1, 0, 0));
    CHECK(motor.low == UINT16_MAX && motor.high == UINT16_MAX);
    CHECK(!input_gamepad_rumble(input, first, 0.5, 0.25, 0.0001));
    CHECK(motor.low == 32768 && motor.high == 16384);
    SDL_Delay(10);
    SDL_UpdateGamepads();
    CHECK(!motor.low && !motor.high);

    // A slow sweep can cross the prompt threshold without a single large event.
    SDL_Event ramp = {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .which = second,
                                 .axis = SDL_GAMEPAD_AXIS_LEFTX}};
    for (int sample = 1; sample <= 12; ++sample) {
        ramp.gaxis.value = (Sint16)(sample * 2048);
        CHECK(!input_handle_event(input, 0, &ramp));
        CHECK(input_prompt_gamepad(input) == (sample < 4 ? 0 : second));
    }
    SDL_Event choose = {.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .which = first,
                                     .button = SDL_GAMEPAD_BUTTON_EAST}};
    CHECK(!input_handle_event(input, 0, &choose) && input_prompt_gamepad(input) == first);
    choose.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    CHECK(!input_handle_event(input, 0, &choose));
    // Noise around a held position must not win back the prompt.
    for (int sample = 0; sample < 40; ++sample) {
        ramp.gaxis.value = (Sint16)(24576 + (sample % 2 ? 512 : -512));
        CHECK(!input_handle_event(input, 0, &ramp) && input_prompt_gamepad(input) == first);
    }
    for (int sample = 1; sample <= 4; ++sample) {
        ramp.gaxis.value = (Sint16)(24576 + sample * 1024);
        CHECK(!input_handle_event(input, 0, &ramp));
        CHECK(input_prompt_gamepad(input) == (sample < 4 ? first : second));
    }
    ramp.gaxis.value = 0;
    CHECK(!input_handle_event(input, 0, &ramp));
    // A key takes over just before the stick reaches the activation boundary.
    ramp.gaxis.value = 8180;
    CHECK(!input_handle_event(input, 0, &ramp));
    SDL_Event typing = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = 34, .scancode = SDL_SCANCODE_X}};
    CHECK(!input_handle_event(input, 34, &typing) && input_prompt_gamepad(input) == 0);
    typing.type = SDL_EVENT_KEY_UP;
    CHECK(!input_handle_event(input, 34, &typing));
    ramp.gaxis.value = 8204;
    CHECK(!input_handle_event(input, 0, &ramp) && input_prompt_gamepad(input) == 0);
    ramp.gaxis.value = 0;
    CHECK(!input_handle_event(input, 0, &ramp));
    ramp.gaxis.axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
    for (int sample = 1; sample <= 8; ++sample) {
        ramp.gaxis.value = (Sint16)(sample * 1024);
        CHECK(!input_handle_event(input, 0, &ramp));
    }
    CHECK(input_prompt_gamepad(input) == second);
    ramp.gaxis.value = 0;
    CHECK(!input_handle_event(input, 0, &ramp));

    SDL_Event motion = {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .which = second,
                                   .axis = SDL_GAMEPAD_AXIS_LEFTY, .value = 26000}};
    CHECK(!input_handle_event(input, 0, &motion));
    CHECK(!input_capture_control(input, 2, 0.6));
    motion.gaxis.value = 25000;
    CHECK(!input_handle_event(input, 0, &motion) && !input_captured_control(input).length);
    motion.gaxis.which = first;
    motion.gaxis.value = -27000;
    CHECK(!input_handle_event(input, 0, &motion) && !input_captured_control(input).length);
    motion.gaxis.value = 0;
    CHECK(!input_handle_event(input, 0, &motion));
    motion.gaxis.which = second;
    motion.gaxis.value = 10000;
    CHECK(!input_handle_event(input, 0, &motion) && !input_captured_control(input).length);
    motion.gaxis.value = -27000;
    CHECK(!input_handle_event(input, 0, &motion));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("axis:lefty-")));
    input_cancel_capture(input);
    motion.gaxis.value = 0;
    CHECK(!input_handle_event(input, 0, &motion));

    CHECK(!input_capture_control(input, 2, 0.6));
    SDL_Event menu = {.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .which = second,
                                  .button = SDL_GAMEPAD_BUTTON_DPAD_UP}};
    CHECK(!input_handle_event(input, 0, &menu));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("pad:dpup")));
    input_cancel_capture(input);
    menu.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    CHECK(!input_handle_event(input, 0, &menu));

    SDL_Joystick *joystick = SDL_OpenJoystick(first);
    CHECK(joystick && SDL_SetJoystickVirtualButton(joystick, PAD_SOUTH, true));
    CHECK(SDL_SetJoystickVirtualAxis(joystick, 0, 16384));
    CHECK(!graphics_poll(NULL, input, NULL, &open));
    bool pressed;
    CHECK(!input_gamepad_button(input, first, south, INPUT_PRESSED, &pressed) && pressed);
    CHECK(!input_gamepad_button(input, second, south, INPUT_PRESSED, &pressed) && !pressed);
    double action;
    CHECK(!input_action(input, first_jump, INPUT_PRESSED, &action) && action == 1);
    CHECK(!input_action(input, second_jump, INPUT_DOWN, &action) && action == 0);
    bool used;
    CHECK(!input_consume_press(input, any_jump, 0, &used) && used);
    CHECK(!input_gamepad_assign(input, first, 2));
    CHECK(!input_consume_press(input, first_jump, 0, &used) && !used);
    CHECK(!input_consume_press(input, second_jump, 0, &used) && !used);
    CHECK(!input_action(input, first_jump, INPUT_RELEASED, &action) && action == 1);
    CHECK(!input_action(input, second_jump, INPUT_PRESSED, &action) && action == 1);
    CHECK(!input_gamepad_assign(input, first, 1));
    CHECK(input_prompt_gamepad(input) == first);
    double axis;
    CHECK(!input_gamepad_axis(input, first, text_from_cstr("leftx"), 0.2, &axis) && fabs(axis - 0.375) < 0.001);
    CHECK(!input_gamepad_axis(input, first, text_from_cstr("leftx"), 0.6, &axis) && axis == 0);

    CHECK(!graphics_poll(NULL, input, NULL, &open));
    CHECK(!input_gamepad_button(input, first, south, INPUT_PRESSED, &pressed) && !pressed);
    input_begin_fixed(input);
    CHECK(has_change(input, second, true));
    CHECK(!input_gamepad_button(input, first, south, INPUT_PRESSED, &pressed) && pressed);
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(!has_change(input, second, true));
    CHECK(!input_gamepad_button(input, first, south, INPUT_PRESSED, &pressed) && !pressed);
    input_end_fixed(input);

    SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = 34, .scancode = SDL_SCANCODE_Z}};
    CHECK(!input_handle_event(input, 34, &key) && input_prompt_gamepad(input) == 0);
    CHECK(SDL_SetJoystickVirtualButton(joystick, PAD_SOUTH, false));
    CHECK(SDL_SetJoystickVirtualAxis(joystick, 0, -32768));
    CHECK(SDL_SetJoystickVirtualAxis(joystick, 1, 32767));
    CHECK(!graphics_poll(NULL, input, NULL, &open));
    CHECK(!input_gamepad_button(input, first, south, INPUT_RELEASED, &pressed) && pressed);
    CHECK(!input_gamepad_axis(input, first, text_from_cstr("leftx"), 0, &axis) && axis == -1);
    Vec2 stick;
    CHECK(!input_gamepad_stick(input, first, text_from_cstr("left"), 0.2, &stick));
    CHECK(stick.x < -0.7 && stick.y > 0.7 && fabs(hypot(stick.x, stick.y) - 1) < 1e-6);
    CHECK(input_prompt_gamepad(input) == first);
    CHECK(!input_action(input, steer, INPUT_VALUE, &action) && action == 1);
    CHECK(!input_consume_press(input, steer, 0, &used) && used);
    CHECK(!input_consume_press(input, steer, 0, &used) && !used);
    CHECK(run_gamepad_script(argv[1], first));

    SDL_Event tap = {.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .which = first,
                                  .button = SDL_GAMEPAD_BUTTON_SOUTH}};
    CHECK(!input_handle_event(input, 0, &tap));
    tap.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    CHECK(!input_handle_event(input, 0, &tap));
    tap.gbutton.which = second;
    tap.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    CHECK(!input_handle_event(input, 0, &tap));
    tap.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    CHECK(!input_handle_event(input, 0, &tap));

    CHECK(input_prompt_gamepad(input) == second);
    // Restore the first prompt without another jump edge.
    tap.gbutton.which = first;
    tap.gbutton.button = SDL_GAMEPAD_BUTTON_EAST;
    tap.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    CHECK(!input_handle_event(input, 0, &tap) && input_prompt_gamepad(input) == first);
    SDL_CloseJoystick(joystick);
    CHECK(SDL_DetachVirtualJoystick(first));
    CHECK(!graphics_poll(NULL, input, NULL, &open));
    CHECK(!pad_present(input, first) && pad_present(input, second) && has_change(input, first, false));
    CHECK(input_prompt_gamepad(input) == 0 && input_gamepad_button(input, first, south, INPUT_DOWN, &pressed));
    CHECK(!input_action(input, steer, INPUT_RELEASED, &action) && action == 1);
    CHECK(!input_consume_press(input, first_jump, UINT64_MAX, &used) && !used);
    CHECK(!input_consume_press(input, second_jump, UINT64_MAX, &used) && used);
    CHECK(!input_consume_press(input, any_jump, UINT64_MAX, &used) && used);
    CHECK(SDL_DetachVirtualJoystick(second));
    CHECK(!graphics_poll(NULL, input, NULL, &open) && has_change(input, second, false));
    input_destroy(input);
    CHECK(SDL_WasInit(SDL_INIT_GAMEPAD | SDL_INIT_VIDEO) == 0);
    return 0;
}
