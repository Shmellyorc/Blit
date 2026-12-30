#include "tween.h"
#include "easing.h"
#include "game_value.h"
#include "integer_math.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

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
    uint16_t first_property;
    uint16_t property_end; // Exclusive end for target validation only.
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

// An integer track can span the entire unsigned 64-bit range. Keep its
// displacement separate from the signed start until the final rounding.
typedef struct {
    uint64_t high, low;
} WideProduct;

static WideProduct wide_product(uint64_t a, uint64_t b)
{
#if defined(__SIZEOF_INT128__)
    __uint128_t product = (__uint128_t)a * b;
    return (WideProduct){(uint64_t)(product >> 64), (uint64_t)product};
#else
    uint64_t left = (a >> 32) * (uint32_t)b;
    uint64_t right = (uint32_t)a * (b >> 32);
    uint64_t middle = ((uint64_t)(uint32_t)a * (uint32_t)b >> 32) + (uint32_t)left + (uint32_t)right;
    return (WideProduct){(a >> 32) * (b >> 32) + (left >> 32) + (right >> 32) + (middle >> 32), a * b};
#endif
}

// Multiply by an amount in [0, 1). Return the whole and fractional
// parts, keeping the last bit set for any discarded nonzero fraction.
static WideProduct fractional_distance(uint64_t distance, long double amount)
{
    int exponent;
    long double fraction = frexpl(amount, &exponent);
    if (exponent < -64) return (WideProduct){0, 1};
    WideProduct p = wide_product(distance, (uint64_t)(fraction * 0x1p64L));
#if LDBL_MANT_DIG > 64
    // A scaled clock may carry more than 64 significant bits. Fold the
    // tail into the product before deciding which side of a tie it is on.
    long double high = fraction * 0x1p64L;
    long double tail = high - (long double)(uint64_t)high;
    if (tail != 0) {
        WideProduct extra = wide_product(distance, (uint64_t)(tail * 0x1p64L));
        p.low += extra.high;
        p.high += p.low < extra.high;
        p.low |= extra.low != 0;
    }
#endif
    if (!exponent) return p;
    if (exponent == -64) return (WideProduct){0, p.high | (p.low != 0)};
    unsigned shift = (unsigned)-exponent;
    uint64_t low = (p.high << (64 - shift)) | (p.low >> shift);
    return (WideProduct){p.high >> shift, low | ((p.low << (64 - shift)) != 0)};
}

// The numerator is smaller than duration * 2^64, so the quotient fits.
static uint64_t divide_time(WideProduct p, uint64_t duration, uint64_t *rest)
{
    if (!p.high) {
        *rest = p.low % duration;
        return p.low / duration;
    }
#if defined(__SIZEOF_INT128__)
    __uint128_t numerator = ((__uint128_t)p.high << 64) | p.low;
    *rest = (uint64_t)(numerator % duration);
    return (uint64_t)(numerator / duration);
#else
    for (int i = 0; i < 64; ++i) {
        bool carry = (p.high >> 63) != 0;
        p.high = (p.high << 1) | (p.low >> 63);
        p.low <<= 1;
        if (carry || p.high >= duration) {
            p.high -= duration;
            ++p.low;
        }
    }
    *rest = p.high;
    return p.low;
#endif
}

static int64_t mix_integer(int64_t from, int64_t to, double ratio, long double elapsed, const TweenSpec *spec)
{
    if (from == to) return from;
    bool rising = to > from;
    uint64_t distance = rising ? (uint64_t)to - (uint64_t)from : (uint64_t)from - (uint64_t)to;
    int64_t base = from;
    uint64_t whole, fraction;
    if (spec->ease == NATIVE_EASE_LINEAR) {
        uint64_t duration = spec->duration;
        // Linear playback uses the clock directly. Rounding 300 ms of 1 s
        // to binary64 first would give 76 instead of 77 in a 0..255 fade.
        uint64_t ticks = (uint64_t)elapsed;
        WideProduct p = wide_product(distance, ticks);
        fraction = 0;
        if (elapsed != (long double)ticks) {
            WideProduct extra = fractional_distance(distance, elapsed - (long double)ticks);
            p.low += extra.high;
            p.high += p.low < extra.high;
            fraction = extra.low;
        }
        uint64_t rest;
        whole = divide_time(p, duration, &rest);
        // Compare rest + fraction to half the duration. Only an odd
        // duration with rest == floor(duration/2) needs all fraction bits.
        if (rest != duration / 2) {
            fraction = rest < duration / 2 ? 0 : UINT64_MAX;
        } else if (!(duration & 1)) {
            fraction = (UINT64_C(1) << 63) | (fraction != 0);
        }
    } else {
        // Measure overshoot from the nearer endpoint.
        if (ratio < 0) {
            rising = !rising;
            ratio = -ratio;
        } else if (ratio >= 1) {
            base = to;
            ratio -= 1;
        }
        WideProduct p = fractional_distance(distance, ratio);
        whole = p.high;
        fraction = p.low;
    }
    uint64_t room = rising ? (uint64_t)INT64_MAX - (uint64_t)base : (uint64_t)base - (uint64_t)INT64_MIN;
    if (whole >= room) return rising ? INT64_MAX : INT64_MIN;
    int64_t value = signed_word(rising ? (uint64_t)base + whole : (uint64_t)base - whole);
    const uint64_t half = UINT64_C(1) << 63;
    if (fraction > half || (fraction == half && (rising ? value >= 0 : value <= 0))) {
        value += rising ? 1 : -1;
    }
    return value;
}

static bool mix_value(const TweenTrack *track, long double elapsed, Value *result)
{
    const TweenSpec *spec = &track->spec;
    Value from = track->beginning, to = spec->to;
    double ratio = easing_sample(spec->ease, (double)(elapsed / (long double)spec->duration));
    switch (value_type(from)) {
    case TYPE_NUMBER: {
        if (from.kind != VALUE_FLOAT && to.kind != VALUE_FLOAT) {
            int64_t start, finish;
            if (!value_as_integer(from, &start) || !value_as_integer(to, &finish)) return false;
            *result = value_integer(mix_integer(start, finish, ratio, elapsed, spec));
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
    const TweenTrack *first = tween->tracks;
    bool ordered = true, uniform = true;
    for (size_t i = 0; i < tween->track_count; ++i) {
        const TweenTrack *track = tween->tracks + i;
        tween->boundaries[i * 2] = track->start;
        tween->boundaries[i * 2 + 1] = track->start + track->spec.duration;
        tween->callbacks |= track->spec.kind == TWEEN_CALLBACK;
        if (track->start != first->start || track->spec.duration != first->spec.duration) {
            uniform = false;
        }
        if (i && track->start < tween->boundaries[i * 2 - 1]) ordered = false;
    }
    if (uniform) {
        // The first pair already contains every distinct boundary.
        tween->boundary_count = first->spec.duration ? 2 : 1;
        return;
    }
    size_t count = tween->track_count * 2;
    if (!ordered) qsort(tween->boundaries, count, sizeof *tween->boundaries, compare_times);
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

static size_t property_slot(const TweenSpec *spec, size_t count)
{
    uint64_t id = spec->target.as.object.handle.index;
    int64_t index;
    // Equal numeric keys, including signed zero, must probe the same slot.
    if (value_as_integer(spec->key, &index)) {
        id = id * 33 + (uint64_t)index;
    } else if (spec->key.kind == VALUE_FLOAT) {
        uint64_t bits;
        memcpy(&bits, &spec->key.as.decimal, sizeof bits);
        id = id * 33 + bits;
    } else if (spec->key.kind == VALUE_ENUM) {
        id = id * 33 + (uint64_t)spec->key.as.enumeration.integer;
    } else if (spec->key.kind == VALUE_STRING || spec->key.kind == VALUE_DYNAMIC_STRING) {
        Text name = value_string_text(spec->key);
        for (size_t i = 0; i < name.length; ++i) id = id * 33 + (unsigned char)name.data[i];
    }
    // Spread strided array indices across the table as well as consecutive ones.
    id ^= id >> 32;
    id *= UINT64_C(0x9e3779b97f4a7c15);
    return (size_t)((id ^ (id >> 32)) % count);
}

static bool overlaps_property(Tween *tween)
{
    // The boundary buffer is unused until build_boundaries. Store one-based
    // track indices here while checking properties, with at least half the slots free.
    size_t count = 2 * tween->track_count;
    uint64_t *slots = tween->boundaries;
    memset(slots, 0, count * sizeof *slots);
    for (size_t i = 0; i < tween->track_count; ++i) {
        const TweenTrack *track = tween->tracks + i;
        if (track->spec.kind != TWEEN_PROPERTY || !track->spec.duration) continue;
        size_t slot = property_slot(&track->spec, count);
        while (slots[slot]) {
            const TweenTrack *previous = &tween->tracks[slots[slot] - 1];
            if (value_equal(track->spec.target, previous->spec.target) &&
                value_equal(track->spec.key, previous->spec.key)) {
                // In start order, only the latest interval can still overlap.
                if (track->start < previous->start + previous->spec.duration) return true;
                break;
            }
            if (++slot == count) slot = 0;
        }
        slots[slot] = i + 1;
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
    bool ordered = true;
    uint64_t offset = 0;
    for (size_t i = 0; i < count; ++i) {
        const Tween *child = children[i];
        for (size_t j = 0; j < child->track_count; ++j) {
            TweenTrack track = child->tracks[j];
            track.start += offset;
            track.order = group->track_count;
            // Equal starts are already in source order, the secondary sort key.
            if (track.order && group->tracks[track.order - 1].start > track.start) ordered = false;
            group->tracks[group->track_count++] = track;
            retain_track(&track);
        }
        if (!parallel) {
            offset += child->duration;
        }
    }
    if (parallel && group->track_count) {
        if (!ordered) qsort(group->tracks, group->track_count, sizeof *group->tracks, compare_tracks);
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

// Targets are fixed once the tracks have been copied and sorted. Classify
// them on first playback so unused child timelines need no extra scan.
static void classify_targets(Tween *tween)
{
    _Static_assert(TWEEN_TRACK_LIMIT <= UINT16_MAX, "property index must fit");
    size_t i = 0;
    while (i < tween->track_count && tween->tracks[i].spec.kind != TWEEN_PROPERTY) {
        ++i;
    }
    if (i == tween->track_count) return;
    tween->first_property = (uint16_t)i;
    tween->property_end = (uint16_t)(i + 1);

    const Value *target = &tween->tracks[i].spec.target;
    for (++i; i < tween->track_count; ++i) {
        const TweenSpec *spec = &tween->tracks[i].spec;
        if (spec->kind == TWEEN_PROPERTY &&
            (spec->target.kind != target->kind ||
             !object_handle_equal(spec->target.as.object.handle, target->as.object.handle))) {
            tween->property_end = (uint16_t)tween->track_count;
            return;
        }
    }
}

static bool targets_live(const Tween *tween, const TweenHost *host)
{
    size_t count = tween->property_end - tween->first_property;
    const TweenTrack *track = tween->tracks;
    if (!count) return true;
    track += tween->first_property;
    while (count--) {
        if (!target_alive(&track++->spec, host)) {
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
    } else if (!mix_value(track, elapsed, &mixed)) {
        *failure = "tween produced a value outside the supported range";
        return false;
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
    if (tween->state == TWEEN_IDLE) classify_targets(tween);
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
