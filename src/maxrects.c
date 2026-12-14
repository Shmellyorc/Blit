#include "maxrects.h"

#include <limits.h>
#include <stdlib.h>

bool maxrects_init(MaxRects *packing, int width, int height)
{
    if (width <= 0 || height <= 0 || !reserve(&packing->rectangles, &packing->capacity, 1,
                                              sizeof *packing->rectangles)) {
        return false;
    }
    packing->rectangles[0] = (PixelRect){0, 0, width, height};
    packing->count = 1;
    return true;
}

void maxrects_destroy(MaxRects *packing)
{
    free(packing->rectangles);
    free(packing->scratch);
    *packing = (MaxRects){0};
}

bool maxrects_better(RectPlacement a, RectPlacement b)
{
    if (a.short_side != b.short_side) {
        return a.short_side < b.short_side;
    }
    if (a.long_side != b.long_side) {
        return a.long_side < b.long_side;
    }
    if (a.rectangle.y != b.rectangle.y) {
        return a.rectangle.y < b.rectangle.y;
    }
    if (a.rectangle.x != b.rectangle.x) {
        return a.rectangle.x < b.rectangle.x;
    }
    return !a.rotated && b.rotated;
}

static void consider(PixelRect free, int width, int height, bool rotated, RectPlacement *best)
{
    if (width > free.width || height > free.height) {
        return;
    }
    int horizontal = free.width - width;
    int vertical = free.height - height;
    RectPlacement candidate = {{free.x, free.y, width, height}, horizontal < vertical ? horizontal : vertical,
                               horizontal > vertical ? horizontal : vertical, rotated};
    if (!best->rectangle.width || maxrects_better(candidate, *best)) {
        *best = candidate;
    }
}

bool maxrects_find(const MaxRects *packing, int width, int height, RectPlacement *placement)
{
    *placement = (RectPlacement){0};
    if (width <= 0 || height <= 0) {
        return false;
    }
    for (size_t i = 0; i < packing->count; ++i) {
        PixelRect free = packing->rectangles[i];
        consider(free, width, height, false, placement);
        if (width != height) {
            consider(free, height, width, true, placement);
        }
    }
    return placement->rectangle.width != 0;
}

static bool contains(PixelRect a, PixelRect b)
{
    return a.x <= b.x && a.y <= b.y && a.x + a.width >= b.x + b.width && a.y + a.height >= b.y + b.height;
}

static size_t split(PixelRect free, PixelRect used, PixelRect *out)
{
    int free_right = free.x + free.width, free_bottom = free.y + free.height;
    int used_right = used.x + used.width, used_bottom = used.y + used.height;
    size_t count = 0;
    if (used.x >= free_right || used_right <= free.x || used.y >= free_bottom || used_bottom <= free.y) {
        out[count++] = free;
        return count;
    }
    if (used.x > free.x) {
        out[count++] = (PixelRect){free.x, free.y, used.x - free.x, free.height};
    }
    if (used_right < free_right) {
        out[count++] = (PixelRect){used_right, free.y, free_right - used_right, free.height};
    }
    if (used.y > free.y) {
        out[count++] = (PixelRect){free.x, free.y, free.width, used.y - free.y};
    }
    if (used_bottom < free_bottom) {
        out[count++] = (PixelRect){free.x, used_bottom, free.width, free_bottom - used_bottom};
    }
    return count;
}

bool maxrects_commit(MaxRects *packing, RectPlacement placement)
{
    PixelRect used = placement.rectangle;
    if (used.width <= 0 || used.height <= 0 || used.x < 0 || used.y < 0 ||
        used.x > INT_MAX - used.width || used.y > INT_MAX - used.height) {
        return false;
    }
    bool fits = false;
    for (size_t i = 0; i < packing->count && !fits; ++i) {
        fits = contains(packing->rectangles[i], used);
    }
    if (!fits || packing->count > SIZE_MAX / 4 ||
        !reserve(&packing->scratch, &packing->scratch_capacity, packing->count * 4, sizeof *packing->scratch)) {
        return false;
    }
    size_t count = 0;
    for (size_t i = 0; i < packing->count; ++i) {
        count += split(packing->rectangles[i], used, packing->scratch + count);
    }
    for (size_t i = 0; i < count; ++i) {
        if (!packing->scratch[i].width) {
            continue;
        }
        for (size_t j = i + 1; j < count; ++j) {
            if (!packing->scratch[j].width) {
                continue;
            }
            if (contains(packing->scratch[i], packing->scratch[j])) {
                packing->scratch[j].width = 0;
            } else if (contains(packing->scratch[j], packing->scratch[i])) {
                packing->scratch[i].width = 0;
                break;
            }
        }
    }
    size_t active = 0;
    for (size_t i = 0; i < count; ++i) {
        if (packing->scratch[i].width) {
            packing->scratch[active++] = packing->scratch[i];
        }
    }
    PixelRect *prior = packing->rectangles;
    size_t prior_capacity = packing->capacity;
    packing->rectangles = packing->scratch;
    packing->count = active;
    packing->capacity = packing->scratch_capacity;
    packing->scratch = prior;
    packing->scratch_capacity = prior_capacity;
    return true;
}
