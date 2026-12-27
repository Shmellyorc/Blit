#include "viewport.h"

#include <math.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        return 1; \
    } \
} while (0)

static bool near(double first, double second)
{
    return fabs(first - second) < 1.0e-9;
}

int main(void)
{
    Viewport view;
    CHECK(!viewport_set(&view, 320, 180, 1280, 1000, VIEWPORT_V3_PIXEL_PERFECT + 1));
    CHECK(viewport_set(&view, 320, 180, 1280, 1000, VIEWPORT_FIT));
    CHECK(view.frame.y == 140 && view.frame.height == 720 && view.scale.x == 4);
    CHECK(!viewport_contains(&view, (Vec2){128, 139.9}) && viewport_contains(&view, (Vec2){128, 140}));
    CHECK(!viewport_contains(&view, (Vec2){1280, 140}) && !viewport_contains(&view, (Vec2){0, 860}));
    Vec2 pixels = viewport_to_pixels(&view, (Vec2){120.5, 70.5});
    Vec2 logical = viewport_from_pixels(&view, pixels);
    CHECK(logical.x == 120.5 && logical.y == 70.5);

    CHECK(viewport_set(&view, 320, 180, 1250, 1000, VIEWPORT_STRETCH));
    CHECK(view.frame.x == 0 && view.frame.y == 0 && view.frame.width == 1250 && view.frame.height == 1000);
    CHECK(view.scale.x != view.scale.y);

    CHECK(viewport_set(&view, 320, 180, 1000, 831, VIEWPORT_PIXEL_PERFECT));
    CHECK(view.scale.x == 3 && view.frame.x == 20 && view.frame.y == 145);
    CHECK(viewport_set(&view, 320, 180, 160, 120, VIEWPORT_PIXEL_PERFECT));
    CHECK(view.scale.x == 1 && view.scale.y == 1 && view.frame.x == -80 && view.frame.y == -30);
    CHECK(viewport_contains(&view, (Vec2){0, 0}) && !viewport_contains(&view, (Vec2){160, 120}));
    logical = viewport_from_pixels(&view, (Vec2){0, 0});
    CHECK(logical.x == 80 && logical.y == 30);

    Rect source, destination;
    viewport_clip(&view, &source, &destination);
    CHECK(source.x == 80 && source.y == 30 && source.width == 160 && source.height == 120);
    CHECK(destination.x == 0 && destination.y == 0 && destination.width == 160 && destination.height == 120);

    CHECK(viewport_set(&view, 320, 180, 160, 120, VIEWPORT_V3_PIXEL_PERFECT));
    CHECK(view.scale.x == 0.5 && view.frame.y == 15);

    CHECK(viewport_set(&view, 320, 180, 640, 200, VIEWPORT_FILL));
    viewport_clip(&view, &source, &destination);
    CHECK(destination.x == 0 && destination.y == 0 && destination.width == 640 && destination.height == 200);
    CHECK(near(source.x, 0) && near(source.y, 40) && near(source.height, 100));

    CHECK(viewport_set(&view, 320, 180, 321, 179, VIEWPORT_NONE));
    CHECK(view.scale.x == 1 && view.frame.x == 0 && view.frame.y == -1);
    viewport_clip(&view, &source, &destination);
    CHECK(source.y == 1 && destination.width == 320 && destination.height == 179);
    CHECK(!viewport_set(&view, 320, 180, 0, 179, VIEWPORT_FIT));
    CHECK(view.pixel_width == 321);

    // A 1280×720 drawable on a 2× display receives a pointer in 640×360 window units.
    Viewport world, ui;
    CHECK(viewport_set(&world, 160, 90, 1280, 720, VIEWPORT_PIXEL_PERFECT));
    CHECK(viewport_set(&ui, 640, 360, 1280, 720, VIEWPORT_PIXEL_PERFECT));
    pixels = viewport_window_to_pixels(&ui, (Vec2){640, 360}, (Vec2){80, 45});
    CHECK(pixels.x == 160 && pixels.y == 90);
    logical = viewport_from_pixels(&ui, pixels);
    CHECK(logical.x == 80 && logical.y == 45 && viewport_contains(&ui, pixels));
    logical = viewport_from_pixels(&world, pixels);
    CHECK(logical.x == 20 && logical.y == 11.25);
    CHECK(viewport_set(&ui, 640, 360, 1280, 800, VIEWPORT_FIT));
    pixels = viewport_window_to_pixels(&ui, (Vec2){640, 400}, (Vec2){80, 19.5});
    CHECK(!viewport_contains(&ui, pixels));
    logical = viewport_from_pixels(&ui, pixels);
    CHECK(logical.y == -0.5);
    return 0;
}
