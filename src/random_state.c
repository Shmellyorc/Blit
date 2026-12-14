#include "random_state.h"

/* xoroshiro128++ by David Blackman and Sebastiano Vigna.
   Seed expansion uses Sebastiano Vigna's SplitMix64. See THIRD_PARTY.md. */

uint64_t random_mix(uint64_t word)
{
    word = (word ^ (word >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    word = (word ^ (word >> 27)) * UINT64_C(0x94d049bb133111eb);
    return word ^ (word >> 31);
}

RandomState random_seed(uint64_t seed)
{
    const uint64_t step = UINT64_C(0x9e3779b97f4a7c15);
    return (RandomState){random_mix(seed + step), random_mix(seed + step + step)};
}

static uint64_t rotate_left(uint64_t word, unsigned bits)
{
    return (word << bits) | (word >> (64 - bits));
}

uint64_t random_next(RandomState *state)
{
    uint64_t first = state->first;
    uint64_t second = state->second;
    uint64_t output = first + rotate_left(first + second, 17);
    second ^= first;
    state->first = rotate_left(first, 49) ^ second ^ (second << 21);
    state->second = rotate_left(second, 28);
    return output;
}

uint64_t random_below(RandomState *state, uint64_t exclusive)
{
    if (!exclusive) {
        return random_next(state);
    }
    uint64_t discard = (UINT64_C(0) - exclusive) % exclusive;
    uint64_t number;
    do {
        number = random_next(state);
    } while (number < discard);
    return number % exclusive;
}

int64_t random_integer(RandomState *state, int64_t minimum, int64_t maximum)
{
    const uint64_t sign = UINT64_C(1) << 63;
    uint64_t low = (uint64_t)minimum ^ sign;
    uint64_t high = (uint64_t)maximum ^ sign;
    uint64_t bits = (low + random_below(state, high - low + 1)) ^ sign;
    return bits <= INT64_MAX ? (int64_t)bits : -1 - (int64_t)(UINT64_MAX - bits);
}

double random_fraction(RandomState *state)
{
    return (double)(random_next(state) >> 11) * 0x1p-53;
}
