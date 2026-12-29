#include "game_clock.h"

#include <math.h>

bool game_clock_observe(GameClock *clock, uint64_t now)
{
    if (!clock->initialized) {
        clock->origin = now;
        clock->frame_now = now;
        clock->now = now;
        clock->initialized = true;
        return true;
    }
    if (now < clock->now) {
        return false;
    }
    long double elapsed = clock->elapsed + (long double)(now - clock->now) * clock->scale;
    if (!isfinite(elapsed)) {
        return false;
    }
    clock->elapsed = elapsed;
    clock->now = now;
    return true;
}

void game_clock_frame(GameClock *clock)
{
    clock->unscaled_delta = clock->now - clock->frame_now;
    clock->frame_now = clock->now;
    clock->delta = clock->elapsed - clock->frame_elapsed;
    clock->frame_elapsed = clock->elapsed;
    if (clock->ticks < INT64_MAX) {
        ++clock->ticks;
    }
}

long double game_clock_elapsed(const GameClock *clock, bool scaled)
{
    return scaled ? clock->elapsed : (long double)(clock->now - clock->origin);
}

bool game_clock_deadline(const GameClock *clock, bool scaled, long double target, uint64_t *deadline)
{
    long double remaining = target - game_clock_elapsed(clock, scaled);
    if (remaining <= 0) {
        *deadline = clock->now;
        return true;
    }
    double rate = scaled ? clock->scale : 1.0;
    if (rate == 0.0) {
        return false;
    }
    long double delay = ceill(remaining / rate);
    if (!isfinite(delay) || delay >= 0x1p64L) {
        return false;
    }
    uint64_t nanos = delay < 1 ? 1 : (uint64_t)delay;
    if (nanos > UINT64_MAX - clock->now) {
        return false;
    }
    *deadline = clock->now + nanos;
    return true;
}

bool game_clock_duration(double seconds, uint64_t *nanoseconds)
{
    double nanos = seconds * 1.0e9;
    if (!(nanos >= 0 && nanos < 0x1p64)) {
        return false;
    }
    if (nanos < 0x1p53) {
        // Multiplication can put 0.067 just above 67000000, or round a
        // fraction down to an integer. Compare in the original units.
        int64_t whole = (int64_t)nanos;
        *nanoseconds = (uint64_t)whole + (seconds > (double)whole / 1.0e9);
    } else {
        // At this magnitude the product already has whole nanosecond spacing.
        *nanoseconds = (uint64_t)nanos;
    }
    return true;
}
