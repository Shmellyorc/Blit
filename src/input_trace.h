#ifndef BLIT_INPUT_TRACE_H
#define BLIT_INPUT_TRACE_H

#include "file_system.h"
#include "input.h"

typedef enum { INPUT_TRACE_OFF, INPUT_TRACE_RECORD, INPUT_TRACE_REPLAY } InputTraceMode;

typedef struct InputTrace {
    InputTraceMode mode;
    FileBytes bytes;
    size_t offset;
    uint64_t last_time, duration;
    unsigned events;
    Vec2 position;
    bool started, has_position, finished;
} InputTrace;

const char *input_trace_open(InputTrace *trace, const char *record, const char *replay);
const char *input_trace_save(const InputTrace *trace, const char *path);
void input_trace_close(InputTrace *trace);
const char *input_trace_begin(InputTrace *trace, uint64_t now);
const char *input_trace_event(InputTrace *trace, SDL_WindowID window, const SDL_Event *event);
const char *input_trace_end(InputTrace *trace, bool has_position, Vec2 position, Vec2 movement, Vec2 wheel);
void input_trace_duration(InputTrace *trace, uint64_t duration);
const char *input_trace_replay(InputTrace *trace, Input *input);

#endif
