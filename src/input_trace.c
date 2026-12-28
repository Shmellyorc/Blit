#include "input_trace.h"
#include "binary.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { TRACE_FRAME_BYTES = 60, TRACE_FRAME_EVENTS = 4096, TRACE_TEXT_LIMIT = 4096, TRACE_WINDOW = 1,
       TRACE_VERSION_OFFSET = 8, TRACE_COMPOSITION_VERSION = 2 };
#define TRACE_BYTES ((size_t)16 * 1024 * 1024)

static const uint8_t header[] = {'B', 'L', 'I', 'T', 'I', 'N', 'P', 'T', 1, 0, 0, 0};
static const char trace_limit[] = "input trace exceeds its limits or cannot allocate storage";
static const char invalid_trace[] = "input trace has an invalid or truncated frame";

enum { TRACE_KEY_DOWN = 1, TRACE_KEY_UP, TRACE_BUTTON_DOWN, TRACE_BUTTON_UP, TRACE_TEXT, TRACE_FOCUS_LOST,
       TRACE_COMPOSITION };

static bool append(InputTrace *trace, const void *data, size_t size)
{
    FileBytes *bytes = &trace->bytes;
    if (size > TRACE_BYTES - bytes->count || !reserve(&bytes->data, &bytes->capacity, bytes->count + size, 1)) {
        return false;
    }
    memcpy(bytes->data + bytes->count, data, size);
    bytes->count += size;
    return true;
}

static bool trace_text_valid(const char *data, size_t size)
{
    for (size_t i = 0; i < size;) {
        size_t width = utf8_width(data + i, size - i);
        if (!width || data[i] == '\0') {
            return false;
        }
        i += width;
    }
    return true;
}

static void store_pair(uint8_t *bytes, Vec2 vector)
{
    uint64_t x, y;
    memcpy(&x, &vector.x, sizeof x);
    memcpy(&y, &vector.y, sizeof y);
    binary_store_word(bytes, 8, true, x);
    binary_store_word(bytes + 8, 8, true, y);
}

static bool load_pair(const uint8_t *bytes, Vec2 *vector)
{
    uint64_t x = binary_load_word(bytes, 8, true);
    uint64_t y = binary_load_word(bytes + 8, 8, true);
    memcpy(&vector->x, &x, sizeof x);
    memcpy(&vector->y, &y, sizeof y);
    return isfinite(vector->x) && isfinite(vector->y) && fabs(vector->x) <= 1e9 && fabs(vector->y) <= 1e9;
}

const char *input_trace_begin(InputTrace *trace, uint64_t now)
{
    if (trace->started && now < trace->last_time) {
        return "input recording clock moved backwards";
    }
    uint64_t duration = trace->started ? now - trace->last_time : 0;
    uint8_t frame[TRACE_FRAME_BYTES] = {0};
    binary_store_word(frame, 8, true, duration);
    trace->offset = trace->bytes.count;
    trace->events = 0;
    trace->last_time = now;
    trace->started = true;
    return append(trace, frame, sizeof frame) ? NULL : trace_limit;
}

const char *input_trace_event(InputTrace *trace, SDL_WindowID window, const SDL_Event *event)
{
    if (!window) {
        return NULL;
    }
    uint8_t field[11];
    size_t size;
    const char *text = NULL;
    size_t length = 0;
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
        if (event->key.windowID != window || event->key.scancode <= SDL_SCANCODE_UNKNOWN ||
            event->key.scancode >= SDL_SCANCODE_COUNT) {
            return NULL;
        }
        field[0] = event->type == SDL_EVENT_KEY_DOWN ? TRACE_KEY_DOWN : TRACE_KEY_UP;
        binary_store_word(field + 1, 2, true, (uint64_t)event->key.scancode);
        binary_store_word(field + 3, 2, true, event->key.mod);
        field[5] = (uint8_t)event->key.repeat;
        size = 6;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event->button.windowID != window || event->button.which == SDL_TOUCH_MOUSEID ||
            event->button.button < SDL_BUTTON_LEFT || event->button.button > SDL_BUTTON_X2) {
            return NULL;
        }
        field[0] = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN ? TRACE_BUTTON_DOWN : TRACE_BUTTON_UP;
        field[1] = event->button.button;
        size = 2;
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (event->text.windowID != window || !event->text.text) {
            return NULL;
        }
        text = event->text.text;
        length = strlen(text);
        if (length > TRACE_TEXT_LIMIT || !trace_text_valid(text, length)) {
            return "recorded text input is invalid or too long";
        }
        field[0] = TRACE_TEXT;
        binary_store_word(field + 1, 2, true, length);
        size = 3;
        break;
    case SDL_EVENT_TEXT_EDITING:
        if (event->edit.windowID != window) return NULL;
        text = event->edit.text ? event->edit.text : "";
        length = strlen(text);
        if (length > TRACE_TEXT_LIMIT || !trace_text_valid(text, length)) {
            return "recorded text composition is invalid or too long";
        }
        field[0] = TRACE_COMPOSITION;
        binary_store_word(field + 1, 2, true, length);
        binary_store_word(field + 3, 4, true, (uint32_t)event->edit.start);
        binary_store_word(field + 7, 4, true, (uint32_t)event->edit.length);
        size = 11;
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (event->window.windowID != window) {
            return NULL;
        }
        field[0] = TRACE_FOCUS_LOST;
        size = 1;
        break;
    default: return NULL;
    }
    if (trace->events == TRACE_FRAME_EVENTS || !append(trace, field, size) || (length && !append(trace, text, length))) {
        return trace_limit;
    }
    if (field[0] == TRACE_COMPOSITION) trace->bytes.data[TRACE_VERSION_OFFSET] = TRACE_COMPOSITION_VERSION;
    ++trace->events;
    return NULL;
}

const char *input_trace_end(InputTrace *trace, bool has_position, Vec2 position, Vec2 movement, Vec2 wheel)
{
    uint8_t *frame = trace->bytes.data + trace->offset;
    binary_store_word(frame + 8, 2, true, trace->events);
    frame[10] = (uint8_t)has_position;
    store_pair(frame + 12, position);
    store_pair(frame + 28, movement);
    store_pair(frame + 44, wheel);
    Vec2 checked;
    return load_pair(frame + 12, &checked) && load_pair(frame + 28, &checked) && load_pair(frame + 44, &checked) ?
        NULL : "input recording contains an invalid pointer measurement";
}

void input_trace_duration(InputTrace *trace, uint64_t duration)
{
    binary_store_word(trace->bytes.data + trace->offset, 8, true, duration);
}

static int32_t load_edit_offset(const uint8_t *data)
{
    int64_t offset = (int64_t)binary_load_word(data, 4, true);
    return (int32_t)(offset > INT32_MAX ? offset - (INT64_C(1) << 32) : offset);
}

static const char *replay_event(Input *input, const uint8_t *body, size_t limit, size_t *offset)
{
    const uint8_t *data = body + *offset;
    size_t left = limit - *offset;
    if (!left) {
        return invalid_trace;
    }
    SDL_Event event = {0};
    char text[TRACE_TEXT_LIMIT + 1];
    size_t size = 1;
    switch (data[0]) {
    case TRACE_KEY_DOWN: case TRACE_KEY_UP: {
        if (left < 6 || data[5] > 1) {
            return invalid_trace;
        }
        uint64_t code = binary_load_word(data + 1, 2, true);
        if (code <= SDL_SCANCODE_UNKNOWN || code >= SDL_SCANCODE_COUNT) {
            return invalid_trace;
        }
        event.type = data[0] == TRACE_KEY_DOWN ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = TRACE_WINDOW;
        event.key.scancode = (SDL_Scancode)code;
        event.key.mod = (SDL_Keymod)binary_load_word(data + 3, 2, true);
        event.key.repeat = data[5] != 0;
        size = 6;
        break;
    }
    case TRACE_BUTTON_DOWN: case TRACE_BUTTON_UP:
        if (left < 2 || data[1] < SDL_BUTTON_LEFT || data[1] > SDL_BUTTON_X2) {
            return invalid_trace;
        }
        // The input handler filters SDL's synthetic touch mouse. Replay
        // represents an ordinary mouse without a recorded SDL device ID.
        event.button = (SDL_MouseButtonEvent){
            .type = data[0] == TRACE_BUTTON_DOWN ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP,
            .windowID = TRACE_WINDOW,
            .which = 0,
            .button = data[1],
        };
        size = 2;
        break;
    case TRACE_TEXT: case TRACE_COMPOSITION: {
        bool composing = data[0] == TRACE_COMPOSITION;
        size_t prefix = composing ? 11 : 3;
        if (left < prefix || (composing && body[TRACE_VERSION_OFFSET] < TRACE_COMPOSITION_VERSION)) return invalid_trace;
        size_t length = (size_t)binary_load_word(data + 1, 2, true);
        if (length > TRACE_TEXT_LIMIT || length > left - prefix || !trace_text_valid((const char *)data + prefix, length)) {
            return invalid_trace;
        }
        memcpy(text, data + prefix, length);
        text[length] = '\0';
        if (composing) {
            event.edit = (SDL_TextEditingEvent){.type = SDL_EVENT_TEXT_EDITING, .windowID = TRACE_WINDOW, .text = text,
                .start = load_edit_offset(data + 3), .length = load_edit_offset(data + 7)};
        } else {
            event.text = (SDL_TextInputEvent){.type = SDL_EVENT_TEXT_INPUT, .windowID = TRACE_WINDOW, .text = text};
        }
        size = prefix + length;
        break;
    }
    case TRACE_FOCUS_LOST:
        event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
        event.window.windowID = TRACE_WINDOW;
        break;
    default: return invalid_trace;
    }
    *offset += size;
    return input_handle_event(input, TRACE_WINDOW, &event);
}

static const char *read_frame(InputTrace *trace, Input *input)
{
    size_t limit = trace->bytes.count;
    size_t offset = trace->offset;
    if (limit - offset < TRACE_FRAME_BYTES) {
        return invalid_trace;
    }
    const uint8_t *frame = trace->bytes.data + offset;
    unsigned count = (unsigned)binary_load_word(frame + 8, 2, true);
    Vec2 movement, wheel;
    trace->duration = binary_load_word(frame, 8, true);
    if (count > TRACE_FRAME_EVENTS || frame[10] > 1 || frame[11] ||
        !load_pair(frame + 12, &trace->position) || !load_pair(frame + 28, &movement) || !load_pair(frame + 44, &wheel)) {
        return invalid_trace;
    }
    trace->has_position = frame[10] != 0;
    offset += TRACE_FRAME_BYTES;
    for (unsigned i = 0; i < count; ++i) {
        const char *error = replay_event(input, trace->bytes.data, limit, &offset);
        if (error) {
            return error;
        }
    }
    trace->offset = offset;
    input_replay_pointer(input, movement, wheel);
    return NULL;
}

const char *input_trace_replay(InputTrace *trace, Input *input)
{
    if (trace->offset == trace->bytes.count) {
        trace->started = false;
        if (!trace->finished) {
            trace->finished = true;
            return input_window_closed(input);
        }
        return NULL;
    }
    trace->started = true;
    const char *failure = read_frame(trace, input);
    if (!failure) {
        // The sum of all poll durations was validated when opening the trace.
        trace->last_time += trace->duration;
    }
    return failure;
}

const char *input_trace_open(InputTrace *trace, const char *record, const char *replay)
{
    if (record && replay) {
        return "select input recording or replay";
    }
    if (record) {
        trace->mode = INPUT_TRACE_RECORD;
        return append(trace, header, sizeof header) ? NULL : trace_limit;
    }
    if (!replay) {
        return NULL;
    }
    FileStream file;
    int failure = file_open(replay, FILE_MODE_READ, &file);
    if (!failure) {
        failure = file_read(&file, TRACE_BYTES, true, &trace->bytes);
        int closed = file_close(&file);
        failure = failure ? failure : closed;
    }
    if (failure) {
        return strerror(failure);
    }
    const uint8_t *bytes = trace->bytes.data;
    if (trace->bytes.count < sizeof header || memcmp(bytes, header, TRACE_VERSION_OFFSET) ||
        (bytes[TRACE_VERSION_OFFSET] != 1 && bytes[TRACE_VERSION_OFFSET] != TRACE_COMPOSITION_VERSION) ||
        memcmp(bytes + TRACE_VERSION_OFFSET + 1, header + TRACE_VERSION_OFFSET + 1,
               sizeof header - TRACE_VERSION_OFFSET - 1)) {
        return "input trace header is invalid or uses an unsupported version";
    }
    trace->offset = sizeof header;
    uint64_t total = 0;
    while (trace->offset < trace->bytes.count) {
        const char *error = read_frame(trace, NULL);
        if (error || trace->duration > UINT64_MAX - total) {
            return invalid_trace;
        }
        total += trace->duration;
    }
    trace->offset = sizeof header;
    trace->has_position = false;
    trace->duration = 0;
    trace->mode = INPUT_TRACE_REPLAY;
    return NULL;
}

const char *input_trace_save(const InputTrace *trace, const char *path)
{
    int failure = file_replace_bytes(path, trace->bytes.data, trace->bytes.count);
    return failure ? strerror(failure) : NULL;
}

void input_trace_close(InputTrace *trace)
{
    free(trace->bytes.data);
    *trace = (InputTrace){0};
}
