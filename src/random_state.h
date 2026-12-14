#ifndef BLIT_RANDOM_STATE_H
#define BLIT_RANDOM_STATE_H

#include <stdint.h>

typedef struct {
    uint64_t first;
    uint64_t second;
} RandomState;

RandomState random_seed(uint64_t seed);
uint64_t random_mix(uint64_t word);
uint64_t random_next(RandomState *state);
uint64_t random_below(RandomState *state, uint64_t exclusive);
int64_t random_integer(RandomState *state, int64_t minimum, int64_t maximum);
double random_fraction(RandomState *state);

#endif
