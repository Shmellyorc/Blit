#ifndef BLIT_GAME_CLOCK_H
#define BLIT_GAME_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    long double elapsed;
    long double frame_elapsed;
    long double delta;
    double scale;
    uint64_t origin;
    uint64_t now;
    uint64_t frame_now;
    uint64_t unscaled_delta;
    int64_t ticks;
    bool initialized;
} GameClock;

bool game_clock_observe(GameClock *clock, uint64_t now);
void game_clock_frame(GameClock *clock);
long double game_clock_elapsed(const GameClock *clock, bool scaled);
bool game_clock_deadline(const GameClock *clock, bool scaled, long double target, uint64_t *deadline);
bool game_clock_duration(double seconds, uint64_t *nanoseconds);

#endif
