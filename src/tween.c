#include "tween.h"
#include "easing.h"
#include "game_value.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>

typedef struct {
    TweenSpec spec;
    uint64_t start;
    size_t order;
    Value beginning;
} TweenTrack;

// Only an awaited play shares a result with its caller. Neither side retains
// the other, so callbacks may release or restart the timeline during a sample.
struct TweenPlayback {
    TweenState state;
    unsigned references;
};

struct Tween {
    TweenSystem *system;
    Tween *previous;
    Tween *next;
    TweenTrack *tracks;
    uint64_t *boundaries;
    size_t *active;
    size_t track_count;
    size_t boundary_count;
    size_t next_boundary;
    size_t next_track;
    size_t active_count;
    size_t references;
    long double elapsed;
    long double synced;
    uint64_t duration;
    ObjectHandle signal;
    TweenOptions options;
    TweenState state;
    bool callbacks;
    bool updating;
    bool retired;
    TweenPlayback *playback;
};

enum { TWEEN_NOTICE_LIMIT = 8192 };

bool tween_values_compatible(Value from, Value to)
{
    Type type = value_type(from);
    return type == value_type(to) && (type == TYPE_NUMBER || type == TYPE_VEC2 || type == TYPE_COLOR);
}

static long double number_value(Value number)
{
    int64_t integer;
    return number.kind != VALUE_FLOAT && value_as_integer(number, &integer) ? (long double)integer : number.as.decimal;
}

static long double mix(long double from, long double to, long double ratio)
{
    return from * (1 - ratio) + to * ratio;
}

static double mix_decimal(long double from, long double to, double ratio)
{
    // Back and Elastic can overshoot. Leave headroom for both weighted
    // terms even where long double has the same exponent range as double.
    if (fabsl(from) > DBL_MAX / 4 || fabsl(to) > DBL_MAX / 4) {
        if (ratio == 0) return (double)from;
        if (ratio == 1) return (double)to;
        from /= 4;
        to /= 4;
        // Starting at the nearer endpoint preserves small changes between
        // large same-sign numbers, including a constant at the limit.
        long double scaled;
        if (signbit(from) != signbit(to)) {
            scaled = mix(from, to, ratio);
        } else if (ratio <= 0.5) {
            scaled = from + (to - from) * ratio;
        } else {
            scaled = to + (from - to) * (1.0L - ratio);
        }
        if (scaled > DBL_MAX / 4) return DBL_MAX;
        if (scaled < -DBL_MAX / 4) return -DBL_MAX;
        return (double)(scaled * 4);
    }
    return (double)mix(from, to, ratio);
}

static bool mix_value(Value from, Value to, double ratio, Value *result)
{
    switch (value_type(from)) {
    case TYPE_NUMBER: {
        if (from.kind != VALUE_FLOAT && to.kind != VALUE_FLOAT) {
            long double rounded = roundl(mix(number_value(from), number_value(to), ratio));
            int64_t integer = rounded >= 0x1p63L ? INT64_MAX : rounded <= -0x1p63L ? INT64_MIN : (int64_t)rounded;
            *result = value_integer(integer);
            return true;
        }
        double decimal = mix_decimal(number_value(from), number_value(to), ratio);
        *result = (Value){VALUE_FLOAT, {.decimal = decimal}};
        return isfinite(decimal);
    }
    case TYPE_VEC2: {
        double x = mix_decimal(from.as.vec2.x, to.as.vec2.x, ratio);
        double y = mix_decimal(from.as.vec2.y, to.as.vec2.y, ratio);
        *result = value_vec2(x, y);
        return isfinite(x) && isfinite(y);
    }
    case TYPE_COLOR:
        *result = (Value){VALUE_COLOR, {.color = color_lerp(from.as.color, to.as.color, ratio)}};
        return true;
    default:
        return false;
    }
}

static void retain_track(const TweenTrack *track)
{
    value_retain(track->spec.key);
    value_retain(track->spec.callback);
}

static void release_tween(Tween *tween)
{
    if (--tween->references) {
        return;
    }
    for (size_t i = 0; i < tween->track_count; ++i) {
        value_release(tween->tracks[i].spec.key);
        value_release(tween->tracks[i].spec.callback);
    }
    free(tween->tracks);
    free(tween->boundaries);
    free(tween->active);
    free(tween);
}

static Tween *new_tween(TweenSystem *system, size_t tracks, TweenOptions options)
{
    Tween *tween = calloc(1, sizeof *tween);
    if (!tween) {
        return NULL;
    }
    tween->system = system;
    tween->options = options;
    tween->references = 1;
    if (tracks) {
        tween->tracks = calloc(tracks, sizeof *tween->tracks);
        tween->boundaries = malloc(2 * tracks * sizeof *tween->boundaries);
        tween->active = malloc(tracks * sizeof *tween->active);
        if (!tween->tracks || !tween->boundaries || !tween->active) {
            release_tween(tween);
            return NULL;
        }
    }
    return tween;
}

static void link_tween(Tween *tween)
{
    TweenSystem *system = tween->system;
    tween->next = system->players;
    if (system->players) {
        system->players->previous = tween;
    }
    system->players = tween;
    ++system->count;
}

TweenState tween_playback_state(const TweenPlayback *playback)
{
    return playback->state;
}

void tween_playback_release(TweenPlayback *playback)
{
    if (playback && !--playback->references) free(playback);
}

static void resolve_playback(Tween *tween, TweenState state)
{
    if (tween->playback) {
        tween->playback->state = state;
        tween_playback_release(tween->playback);
        tween->playback = NULL;
    }
}

void tween_destroy(Tween *tween)
{
    if (!tween) {
        return;
    }
    if (tween->previous) {
        tween->previous->next = tween->next;
    } else {
        tween->system->players = tween->next;
    }
    if (tween->next) {
        tween->next->previous = tween->previous;
    }
    --tween->system->count;
    tween->retired = true;
    resolve_playback(tween, TWEEN_CANCELED);
    tween->state = TWEEN_CANCELED;
    release_tween(tween);
}

static int compare_times(const void *left, const void *right)
{
    uint64_t a = *(const uint64_t *)left;
    uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static int compare_tracks(const void *left, const void *right)
{
    const TweenTrack *a = left;
    const TweenTrack *b = right;
    return a->start != b->start ? compare_times(&a->start, &b->start) : (a->order > b->order) - (a->order < b->order);
}

static void build_boundaries(Tween *tween)
{
    if (!tween->track_count) {
        return;
    }
    for (size_t i = 0; i < tween->track_count; ++i) {
        const TweenTrack *track = tween->tracks + i;
        tween->boundaries[i * 2] = track->start;
        tween->boundaries[i * 2 + 1] = track->start + track->spec.duration;
        tween->callbacks |= track->spec.kind == TWEEN_CALLBACK;
    }
    size_t count = tween->track_count * 2;
    qsort(tween->boundaries, count, sizeof *tween->boundaries, compare_times);
    tween->boundary_count = 1;
    for (size_t i = 1; i < count; ++i) {
        if (tween->boundaries[i] != tween->boundaries[tween->boundary_count - 1]) {
            tween->boundaries[tween->boundary_count++] = tween->boundaries[i];
        }
    }
}

const char *tween_create(TweenSystem *system, const TweenSpec *spec, TweenOptions options, Tween **result)
{
    bool wait = spec->kind == TWEEN_WAIT;
    if (!wait && !tween_values_compatible(spec->from, spec->to)) {
        return "tween endpoints must both be numbers, vec2 or colors of the same type";
    }
    Tween *tween = new_tween(system, wait ? 0 : 1, options);
    if (!tween) {
        return "out of memory creating tween";
    }
    tween->duration = spec->duration;
    if (!wait) {
        tween->tracks[tween->track_count++] = (TweenTrack){.spec = *spec};
        retain_track(tween->tracks);
        build_boundaries(tween);
    }
    link_tween(tween);
    *result = tween;
    return NULL;
}

static bool overlaps_property(const Tween *tween)
{
    for (size_t i = 0; i < tween->track_count; ++i) {
        const TweenTrack *track = tween->tracks + i;
        if (track->spec.kind != TWEEN_PROPERTY) {
            continue;
        }
        uint64_t end = track->start + track->spec.duration;
        for (size_t j = i + 1; j < tween->track_count && tween->tracks[j].start < end; ++j) {
            const TweenTrack *other = tween->tracks + j;
            if (other->spec.kind == TWEEN_PROPERTY && other->spec.duration && value_equal(track->spec.target, other->spec.target) &&
                value_equal(track->spec.key, other->spec.key)) {
                return true;
            }
        }
    }
    return false;
}

const char *tween_group(TweenSystem *system, Tween *const *children, size_t count, bool parallel,
                       TweenOptions options, Tween **result)
{
    if (!count || count > TWEEN_TRACK_LIMIT) {
        return "a tween group needs 1..4096 children";
    }
    size_t tracks = 0;
    uint64_t duration = 0;
    for (size_t i = 0; i < count; ++i) {
        const Tween *child = children[i];
        if (child->track_count > TWEEN_TRACK_LIMIT - tracks || (!parallel && child->duration > UINT64_MAX - duration)) {
            return "tween group exceeds the track or clock limit";
        }
        tracks += child->track_count;
        if (!parallel) {
            duration += child->duration;
        } else if (child->duration > duration) {
            duration = child->duration;
        }
    }
    Tween *group = new_tween(system, tracks, options);
    if (!group) {
        return "out of memory creating tween group";
    }
    group->duration = duration;
    uint64_t offset = 0;
    for (size_t i = 0; i < count; ++i) {
        const Tween *child = children[i];
        for (size_t j = 0; j < child->track_count; ++j) {
            TweenTrack track = child->tracks[j];
            track.start += offset;
            track.order = group->track_count;
            group->tracks[group->track_count++] = track;
            retain_track(&track);
        }
        if (!parallel) {
            offset += child->duration;
        }
    }
    if (parallel && group->track_count) {
        qsort(group->tracks, group->track_count, sizeof *group->tracks, compare_tracks);
        if (overlaps_property(group)) {
            release_tween(group);
            return "parallel tweens cannot overlap on the same property";
        }
    }
    build_boundaries(group);
    link_tween(group);
    *result = group;
    return NULL;
}

void tween_set_signal(Tween *tween, ObjectHandle signal)
{
    tween->signal = signal;
}

static bool terminate_tween(Tween *tween, TweenState state, const char **failure)
{
    resolve_playback(tween, state);
    tween->state = state;
    tween->active_count = 0;
    TweenSystem *system = tween->system;
    if (tween->signal.generation) {
        if (system->notice_count == TWEEN_NOTICE_LIMIT || !reserve(&system->notices, &system->notice_capacity,
            system->notice_count + 1, sizeof *system->notices)) {
            *failure = "tween completion queue capacity exceeded";
            return false;
        }
        system->notices[system->notice_count++] = (TweenNotice){tween->signal, state};
    }
    return true;
}

static bool target_alive(const TweenSpec *spec, const TweenHost *host)
{
    return spec->kind != TWEEN_PROPERTY || host->alive(host->context, spec->target);
}

static bool targets_live(const Tween *tween, const TweenHost *host)
{
    for (size_t i = 0; i < tween->track_count; ++i) {
        if (!target_alive(&tween->tracks[i].spec, host)) {
            return false;
        }
    }
    return true;
}

static bool playing(const Tween *tween)
{
    return tween->state == TWEEN_PLAYING && !tween->retired;
}

static bool sample_track(Tween *tween, const TweenHost *host, TweenTrack *track, long double time, const char **failure)
{
    // update_tween checked all targets. Only callbacks can release one
    // between samples while the same update is in progress.
    if (tween->callbacks && !target_alive(&track->spec, host)) {
        return terminate_tween(tween, TWEEN_CANCELED, failure);
    }
    long double elapsed = time - (long double)track->start;
    Value mixed;
    if (elapsed >= (long double)track->spec.duration) {
        mixed = track->spec.to;
    } else if (elapsed <= 0) {
        mixed = track->beginning;
    } else {
        double ratio = (double)(elapsed / (long double)track->spec.duration);
        if (!mix_value(track->beginning, track->spec.to, easing_sample(track->spec.ease, ratio), &mixed)) {
            *failure = "tween produced a value outside the supported range";
            return false;
        }
    }
    // Easing may overshoot even when both endpoints fit a narrow variable.
    if (track->spec.storage == TYPE_BYTE || track->spec.storage == TYPE_SHORT) {
        int64_t limit = track->spec.storage == TYPE_BYTE ? UINT8_MAX : UINT16_MAX;
        int64_t sample;
        if (value_as_integer(mixed, &sample)) {
            mixed = value_integer(sample < 0 ? 0 : sample > limit ? limit : sample);
        }
    }
    return host->apply(host->context, &track->spec, mixed);
}

static bool step_tracks(Tween *tween, const TweenHost *host, long double time, const char **failure)
{
    if (time != tween->elapsed) {
        tween->elapsed = time;
        size_t active = 0;
        for (size_t i = 0; i < tween->active_count && playing(tween); ++i) {
            size_t index = tween->active[i];
            TweenTrack *track = tween->tracks + index;
            if (!sample_track(tween, host, track, time, failure)) {
                return false;
            }
            if (time < (long double)(track->start + track->spec.duration)) {
                tween->active[active++] = index;
            }
        }
        tween->active_count = playing(tween) ? active : 0;
    }
    while (playing(tween) && tween->next_track < tween->track_count &&
           (long double)tween->tracks[tween->next_track].start <= time) {
        size_t index = tween->next_track++;
        TweenTrack *track = tween->tracks + index;
        if (!target_alive(&track->spec, host)) {
            return terminate_tween(tween, TWEEN_CANCELED, failure);
        }
        track->beginning = track->spec.from;
        if (track->spec.kind == TWEEN_PROPERTY && !host->read(host->context, &track->spec, &track->beginning)) {
            return false;
        }
        if (!tween_values_compatible(track->beginning, track->spec.to)) {
            *failure = "tween property no longer matches its endpoint type";
            return false;
        }
        if (!sample_track(tween, host, track, time, failure)) {
            return false;
        }
        if (playing(tween) && track->spec.duration) {
            tween->active[tween->active_count++] = index;
        }
    }
    return true;
}

static bool update_tween(Tween *tween, const TweenHost *host, long double elapsed, const char **failure)
{
    if ((tween->state == TWEEN_PLAYING || tween->state == TWEEN_PAUSED) && !targets_live(tween, host)) {
        return terminate_tween(tween, TWEEN_CANCELED, failure);
    }
    if (!playing(tween)) {
        return true;
    }
    if (tween->updating) {
        *failure = "a tween cannot advance recursively";
        return false;
    }
    long double time = fminl(tween->elapsed + elapsed, (long double)tween->duration);
    ++tween->references;
    tween->updating = true;
    bool ok = true;
    while (ok && playing(tween) && tween->next_boundary < tween->boundary_count &&
           (long double)tween->boundaries[tween->next_boundary] <= time) {
        ok = step_tracks(tween, host, (long double)tween->boundaries[tween->next_boundary++], failure);
    }
    if (ok && playing(tween)) {
        ok = step_tracks(tween, host, time, failure);
    }
    if (ok && playing(tween) && time >= (long double)tween->duration) {
        ok = terminate_tween(tween, TWEEN_FINISHED, failure);
    } else if (!ok && playing(tween)) {
        resolve_playback(tween, TWEEN_CANCELED);
        tween->state = TWEEN_CANCELED;
        tween->active_count = 0;
    }
    tween->updating = false;
    release_tween(tween);
    return ok;
}

bool tween_play(Tween *tween, const GameClock *clock, const TweenHost *host,
                TweenPlayback **playback, const char **failure)
{
    if (tween->updating) {
        *failure = "a tween cannot restart during its own callback";
        return false;
    }
    TweenPlayback *next = NULL;
    if (playback) {
        next = malloc(sizeof *next);
        if (!next) {
            *failure = "out of memory awaiting tween playback";
            return false;
        }
        *next = (TweenPlayback){TWEEN_PLAYING, 2};
        *playback = next;
    }
    resolve_playback(tween, TWEEN_CANCELED);
    tween->playback = next;
    tween->elapsed = 0;
    tween->synced = game_clock_elapsed(clock, !tween->options.unscaled);
    tween->next_boundary = 0;
    tween->next_track = 0;
    tween->active_count = 0;
    tween->state = TWEEN_PLAYING;
    return update_tween(tween, host, 0, failure);
}

bool tween_change(Tween *tween, TweenState state, const GameClock *clock, const TweenHost *host, const char **failure)
{
    if (tween->updating && state != TWEEN_STOPPED) {
        *failure = "a tween cannot pause or resume during its own callback";
        return false;
    }
    if (tween->state != TWEEN_PLAYING && tween->state != TWEEN_PAUSED) {
        return true;
    }
    if (state == TWEEN_STOPPED) {
        return terminate_tween(tween, state, failure);
    }
    ++tween->references;
    bool ok = tween_sync(tween, clock, host, failure);
    if (ok && !tween->retired && (tween->state == TWEEN_PLAYING || tween->state == TWEEN_PAUSED)) {
        tween->state = state;
        tween->synced = game_clock_elapsed(clock, !tween->options.unscaled);
    }
    release_tween(tween);
    return ok;
}

bool tween_sync(Tween *tween, const GameClock *clock, const TweenHost *host, const char **failure)
{
    if (tween->retired || tween->updating || (tween->state != TWEEN_PLAYING && tween->state != TWEEN_PAUSED)) {
        return true;
    }
    long double now = game_clock_elapsed(clock, !tween->options.unscaled);
    long double elapsed = tween->options.automatic && playing(tween) ? now - tween->synced : 0;
    tween->synced = now;
    return tween->options.automatic ? update_tween(tween, host, elapsed, failure) :
           targets_live(tween, host) || terminate_tween(tween, TWEEN_CANCELED, failure);
}

bool tween_update(Tween *tween, double seconds, const TweenHost *host, const char **failure)
{
    uint64_t nanos;
    if (tween->options.automatic || !game_clock_duration(seconds, &nanos)) {
        *failure = tween->options.automatic ? "manual tween updates require automatic = false" : "invalid tween update duration";
        return false;
    }
    return update_tween(tween, host, (long double)nanos, failure);
}

bool tween_read_state(Tween *tween, const GameClock *clock, const TweenHost *host, TweenState *state, const char **failure)
{
    ++tween->references;
    bool ok = tween_sync(tween, clock, host, failure);
    *state = tween->state;
    release_tween(tween);
    return ok;
}

bool tween_tick(TweenSystem *system, const GameClock *clock, const TweenHost *host, const char **failure)
{
    if (!system->count) {
        return true;
    }
    if (!reserve(&system->batch, &system->batch_capacity, system->count, sizeof *system->batch)) {
        *failure = "out of memory scheduling tweens";
        return false;
    }
    size_t count = 0;
    for (Tween *tween = system->players; tween; tween = tween->next) {
        if (tween->state == TWEEN_PLAYING || tween->state == TWEEN_PAUSED) {
            ++tween->references;
            system->batch[count++] = tween;
        }
    }
    bool ok = true;
    for (size_t i = 0; i < count; ++i) {
        Tween *tween = system->batch[i];
        if (ok) {
            ok = tween_sync(tween, clock, host, failure);
        }
        release_tween(tween);
    }
    return ok;
}

bool tween_deadlines(const TweenSystem *system, const GameClock *clock, uint64_t *deadline, bool *scaled)
{
    bool scheduled = false;
    for (const Tween *tween = system->players; tween; tween = tween->next) {
        bool awaited = tween->playback && tween->playback->references > 1;
        if (!tween->options.automatic || !playing(tween) ||
            (!tween->signal.generation && !tween->callbacks && !awaited)) {
            continue;
        }
        *scaled |= !tween->options.unscaled;
        long double remaining = (long double)tween->duration - tween->elapsed;
        if (tween->callbacks) {
            remaining = fminl(remaining, 16666667);
        }
        uint64_t when;
        if (game_clock_deadline(clock, !tween->options.unscaled, tween->synced + remaining, &when)) {
            scheduled = true;
            if (when < *deadline) {
                *deadline = when;
            }
        }
    }
    return scheduled;
}

void tween_system_destroy(TweenSystem *system)
{
    free(system->batch);
    free(system->notices);
    *system = (TweenSystem){0};
}
