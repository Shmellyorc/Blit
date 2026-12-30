#include <plutovg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Drive cancellation from the rasterizer itself so the test does not
// depend on worker scheduling or how long it takes to draw a path.
static int polls, cancel_at;

bool blit_image_decode_canceled(void)
{
    ++polls;
    return cancel_at && polls >= cancel_at;
}

// Separate draws of disjoint contours give an independent reference. Both
// ends of the arch are below bands crossed by its control points.
static bool compound_path(void)
{
    enum { width = 12, height = 512 };
    static uint32_t pixels[2][height][width];
    for (int single = 0; single < 2; ++single) {
        plutovg_surface_t *surface = plutovg_surface_create_for_data(
            (unsigned char *)pixels[single], width, height, width * 4);
        plutovg_canvas_t *canvas = plutovg_canvas_create(surface);
        plutovg_canvas_set_rgba(canvas, 1, 1, 1, 1);
        plutovg_canvas_rect(canvas, -2, -4, 4, height + 8);
        if (single) plutovg_canvas_fill(canvas);
        plutovg_canvas_move_to(canvas, 3, 410);
        plutovg_canvas_cubic_to(canvas, 3, 10, 9, 10, 9, 410);
        plutovg_canvas_close_path(canvas);
        if (single) plutovg_canvas_fill(canvas);
        for (int y = 0; y < height; y += 8) {
            plutovg_canvas_rect(canvas, 10, (float)y, 2, 4);
            if (single) plutovg_canvas_fill(canvas);
        }
        if (!single) plutovg_canvas_fill(canvas);
        plutovg_canvas_destroy(canvas);
        plutovg_surface_destroy(surface);
    }
    return pixels[0][200][6] == UINT32_MAX && pixels[0][height - 1][0] == UINT32_MAX &&
        pixels[0][height - 8][10] == UINT32_MAX && !memcmp(pixels[0], pixels[1], sizeof pixels[0]);
}

int main(void)
{
    enum { height = 2048 };
    uint32_t pixels[height] = {0};
    plutovg_surface_t *surface = plutovg_surface_create_for_data((unsigned char *)pixels, 1, height, 4);
    plutovg_canvas_t *canvas = plutovg_canvas_create(surface);
    plutovg_canvas_set_rgba(canvas, 1, 1, 1, 1);
    plutovg_canvas_rect(canvas, -1, 0, 3, height);
    // Stop after the rasterizer has delivered some rows, before the last band.
    const int stop = 20;
    cancel_at = stop;
    plutovg_canvas_fill_preserve(canvas);
    bool stopped = polls == stop && pixels[0] == UINT32_MAX && pixels[height - 1] == 0;

    cancel_at = polls = 0;
    plutovg_canvas_fill(canvas);
    bool complete = polls > stop;
    for (int y = 0; y < height; ++y) {
        if (pixels[y] != UINT32_MAX) complete = false;
    }
    plutovg_canvas_destroy(canvas);
    plutovg_surface_destroy(surface);
    if (!compound_path()) {
        fprintf(stderr, "Compound path differs from separate contours\n");
        return 1;
    }
    if (!stopped || !complete) {
        fprintf(stderr, "SVG band cancellation or redraw failed (%d polls on redraw)\n", polls);
        return 1;
    }
    return 0;
}
