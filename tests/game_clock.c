#include "game_clock.h"

#include <math.h>
#include <stdio.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        return 1; \
    } \
} while (0)

int main(void)
{
    uint64_t ns;
    for (uint64_t ms = 1; ms <= 1000; ++ms) {
        double seconds = (double)ms / 1000.0;
        uint64_t expected = ms * 1000000;
        CHECK(game_clock_duration(seconds, &ns) && ns == expected);
        CHECK(game_clock_duration(nextafter(seconds, 0.0), &ns) && ns == expected);
        CHECK(game_clock_duration(nextafter(seconds, INFINITY), &ns) && ns == expected + 1);
    }
    CHECK(game_clock_duration(0.0, &ns) && ns == 0);
    CHECK(game_clock_duration(nextafter(0.0, 1.0), &ns) && ns == 1);
    CHECK(game_clock_duration(1.25e-9, &ns) && ns == 2);
    CHECK(game_clock_duration(85e-9, &ns) && ns == 85);
    // Multiplication alone rounds this input back down to exactly 85.
    CHECK(game_clock_duration(nextafter(85e-9, INFINITY), &ns) && ns == 86);
    CHECK(game_clock_duration(0x1p34, &ns) && ns == (UINT64_C(1000000000) << 34));
    double limit = 0x1p64 / 1e9;
    CHECK(game_clock_duration(nextafter(limit, 0.0), &ns) && ns > UINT64_MAX - 8192);
    CHECK(!game_clock_duration(limit, &ns));
    CHECK(!game_clock_duration(-1e-12, &ns));
    CHECK(!game_clock_duration(INFINITY, &ns));
    CHECK(!game_clock_duration(NAN, &ns));

    GameClock clock = {.scale = 0.5};
    CHECK(game_clock_observe(&clock, 13));
    CHECK(game_clock_duration(0.067, &ns));
    uint64_t deadline;
    CHECK(game_clock_deadline(&clock, true, (long double)ns, &deadline) && deadline == 134000013);
    clock.scale = 0;
    CHECK(!game_clock_deadline(&clock, true, (long double)ns, &deadline));
    CHECK(game_clock_deadline(&clock, false, (long double)ns, &deadline) && deadline == 67000013);
    CHECK(game_clock_observe(&clock, deadline));
    game_clock_frame(&clock);
    CHECK(clock.delta == 0 && clock.unscaled_delta == ns);
    CHECK(!game_clock_deadline(&clock, false, 0x1p65L, &deadline));
    clock = (GameClock){.now = UINT64_MAX - 4, .origin = UINT64_MAX - 4};
    CHECK(!game_clock_deadline(&clock, false, 5, &deadline));
    return 0;
}
