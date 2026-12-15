#ifndef BLIT_MAXRECTS_H
#define BLIT_MAXRECTS_H

#include "source.h"

typedef struct {
    int x, y, width, height;
} PixelRect;

typedef struct {
    PixelRect rectangle;
    int short_side;
    int long_side;
    bool rotated;
} RectPlacement;

typedef struct {
    PixelRect *rectangles;
    size_t count;
    size_t capacity;
    PixelRect *scratch;
    size_t scratch_capacity;
    int width;
    int height;
} MaxRects;

bool maxrects_init(MaxRects *packing, int width, int height);
void maxrects_destroy(MaxRects *packing);
bool maxrects_find(const MaxRects *packing, int width, int height, RectPlacement *placement);
bool maxrects_better(RectPlacement a, RectPlacement b);
bool maxrects_commit(MaxRects *packing, RectPlacement placement);
/* The caller must release only an unused, committed rectangle. */
bool maxrects_release(MaxRects *packing, PixelRect rectangle);

#endif
