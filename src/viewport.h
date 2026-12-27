#ifndef BLIT_VIEWPORT_H
#define BLIT_VIEWPORT_H

#include "value.h"

typedef enum {
    VIEWPORT_FIT, VIEWPORT_STRETCH, VIEWPORT_PIXEL_PERFECT, VIEWPORT_NONE, VIEWPORT_FILL, VIEWPORT_MODE_COUNT,
    VIEWPORT_V3_PIXEL_PERFECT = VIEWPORT_MODE_COUNT,
} ViewportMode;

typedef struct {
    Rect frame;
    Vec2 scale;
    int pixel_width;
    int pixel_height;
    int logical_width;
    int logical_height;
} Viewport;

bool viewport_set(Viewport *viewport, int logical_width, int logical_height, int pixel_width, int pixel_height,
                  ViewportMode mode);
Vec2 viewport_to_pixels(const Viewport *viewport, Vec2 point);
Vec2 viewport_window_to_pixels(const Viewport *viewport, Vec2 window_size, Vec2 point);
Vec2 viewport_from_pixels(const Viewport *viewport, Vec2 point);
bool viewport_contains(const Viewport *viewport, Vec2 pixels);
void viewport_clip(const Viewport *viewport, Rect *source, Rect *destination);

#endif
