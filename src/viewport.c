#include "viewport.h"

#include <math.h>

bool viewport_mode(Text name, ViewportMode *result)
{
    static const char *const names[VIEWPORT_MODE_COUNT] = {
        [VIEWPORT_FIT] = "fit", [VIEWPORT_STRETCH] = "stretch", [VIEWPORT_PIXEL_PERFECT] = "pixel_perfect",
        [VIEWPORT_NONE] = "none", [VIEWPORT_COVER] = "cover",
    };
    for (size_t i = 0; i < VIEWPORT_MODE_COUNT; ++i) {
        if (text_equal(name, text_from_cstr(names[i]))) {
            *result = (ViewportMode)i;
            return true;
        }
    }
    return false;
}

bool viewport_set(Viewport *viewport, int logical_width, int logical_height, int pixel_width, int pixel_height,
                  ViewportMode mode)
{
    if (logical_width <= 0 || logical_height <= 0 || pixel_width <= 0 || pixel_height <= 0 ||
        (unsigned)mode >= VIEWPORT_MODE_COUNT) {
        return false;
    }
    Vec2 scale = {(double)pixel_width / logical_width, (double)pixel_height / logical_height};
    bool snap = false;
    if (mode == VIEWPORT_NONE) {
        scale = (Vec2){1, 1};
        snap = true;
    } else if (mode != VIEWPORT_STRETCH) {
        double uniform = mode == VIEWPORT_COVER ? fmax(scale.x, scale.y) : fmin(scale.x, scale.y);
        if (mode == VIEWPORT_PIXEL_PERFECT && uniform >= 1) {
            uniform = floor(uniform);
            snap = true;
        }
        scale = (Vec2){uniform, uniform};
    }
    Rect frame = {.width = logical_width * scale.x, .height = logical_height * scale.y};
    frame.x = (pixel_width - frame.width) / 2.0;
    frame.y = (pixel_height - frame.height) / 2.0;
    if (snap) {
        frame.x = floor(frame.x);
        frame.y = floor(frame.y);
    }
    *viewport = (Viewport){frame, scale, pixel_width, pixel_height, logical_width, logical_height};
    return true;
}

Vec2 viewport_to_pixels(const Viewport *viewport, Vec2 point)
{
    return (Vec2){point.x * viewport->scale.x + viewport->frame.x, point.y * viewport->scale.y + viewport->frame.y};
}

Vec2 viewport_from_pixels(const Viewport *viewport, Vec2 point)
{
    return (Vec2){(point.x - viewport->frame.x) / viewport->scale.x,
                  (point.y - viewport->frame.y) / viewport->scale.y};
}

bool viewport_contains(const Viewport *viewport, Vec2 pixels)
{
    Vec2 logical = viewport_from_pixels(viewport, pixels);
    return pixels.x >= 0 && pixels.y >= 0 && pixels.x < viewport->pixel_width && pixels.y < viewport->pixel_height &&
           logical.x >= 0 && logical.y >= 0 && logical.x < viewport->logical_width && logical.y < viewport->logical_height;
}

void viewport_clip(const Viewport *viewport, Rect *source, Rect *destination)
{
    Rect frame = viewport->frame;
    Vec2 start = {fmax(0.0, frame.x), fmax(0.0, frame.y)};
    Vec2 limit = {fmin(viewport->pixel_width, frame.x + frame.width),
                  fmin(viewport->pixel_height, frame.y + frame.height)};
    *destination = (Rect){start.x, start.y, limit.x - start.x, limit.y - start.y};
    Vec2 first = viewport_from_pixels(viewport, start);
    Vec2 last = viewport_from_pixels(viewport, limit);
    *source = (Rect){first.x, first.y, last.x - first.x, last.y - first.y};
}
