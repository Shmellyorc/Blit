#ifndef BLIT_PALETTE_H
#define BLIT_PALETTE_H

#include "image.h"

enum { PALETTE_LIMIT = 256 };

// Take the high bits so that changes to any channel, including red,
// contribute even when only a few slots are needed.
static inline size_t palette_slot(uint32_t color, unsigned bits)
{
    return (color * UINT32_C(0x9e3779b9)) >> (32 - bits);
}

const char *palette_swap(const Image *source, const uint32_t *from, const uint32_t *to, size_t count,
                         bool preserve_alpha, Image **result);
const char *palette_cycle(const Image *source, const uint32_t *colors, size_t count, int64_t steps, Image **result);
uint32_t palette_lerp(uint32_t first, uint32_t second, double amount);
const char *palette_quantize(const Image *source, const uint32_t *colors, size_t count, bool dither, Image **result);

#endif
