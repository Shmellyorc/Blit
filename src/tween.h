#ifndef BLIT_TWEEN_H
#define BLIT_TWEEN_H

#include "bytecode.h"
#include "game_clock.h"

typedef struct Tween Tween;
typedef struct TweenPlayback TweenPlayback;

typedef enum { TWEEN_PROPERTY, TWEEN_CALLBACK, TWEEN_WAIT } TweenKind;
typedef enum {
    TWEEN_IDLE, TWEEN_PLAYING, TWEEN_PAUSED, TWEEN_FINISHED, TWEEN_CANCELED, TWEEN_STOPPED, TWEEN_STATE_COUNT,
} TweenState;

typedef struct {
    TweenKind kind;
    uint64_t duration;
    NativeId ease;
    Type storage;
    Value target;
    Value key;
    Value callback;
    Value from;
    Value to;
} TweenSpec;

typedef struct {
    bool automatic;
    bool unscaled;
} TweenOptions;

typedef struct {
    ObjectHandle signal;
    TweenState state;
} TweenNotice;

typedef struct {
    Tween *players;
    Tween **batch;
    size_t count;
    size_t batch_capacity;
    TweenNotice *notices;
    size_t notice_count;
    size_t notice_capacity;
} TweenSystem;

typedef struct {
    void *context;
    bool (*alive)(void *context, Value target);
    bool (*read)(void *context, const TweenSpec *track, Value *result);
    bool (*apply)(void *context, const TweenSpec *track, Value value);
} TweenHost;

enum { TWEEN_TRACK_LIMIT = 4096 };

bool tween_values_compatible(Value from, Value to);
const char *tween_create(TweenSystem *system, const TweenSpec *spec, TweenOptions options, Tween **result);
const char *tween_group(TweenSystem *system, Tween *const *children, size_t count, bool parallel,
                       TweenOptions options, Tween **result);
void tween_destroy(Tween *tween);
void tween_system_destroy(TweenSystem *system);
void tween_set_signal(Tween *tween, ObjectHandle signal);
bool tween_play(Tween *tween, const GameClock *clock, const TweenHost *host,
                TweenPlayback **playback, const char **failure);
TweenState tween_playback_state(const TweenPlayback *playback);
void tween_playback_release(TweenPlayback *playback);
bool tween_change(Tween *tween, TweenState state, const GameClock *clock, const TweenHost *host, const char **failure);
bool tween_sync(Tween *tween, const GameClock *clock, const TweenHost *host, const char **failure);
bool tween_read_state(Tween *tween, const GameClock *clock, const TweenHost *host, TweenState *state, const char **failure);
bool tween_update(Tween *tween, double seconds, const TweenHost *host, const char **failure);
bool tween_tick(TweenSystem *system, const GameClock *clock, const TweenHost *host, const char **failure);
bool tween_deadlines(const TweenSystem *system, const GameClock *clock, uint64_t *deadline, bool *scaled);

#endif
