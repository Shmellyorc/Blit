#include <plutovg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// Drive cancellation from the rasterizer itself so the test does not
// depend on worker scheduling or how long it takes to draw a path.
static int polls, cancel_at;

bool blit_image_decode_canceled(void)
{
    ++polls;
    return cancel_at && polls >= cancel_at;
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
    if (!stopped || !complete) {
        fprintf(stderr, "SVG band cancellation or redraw failed (%d polls on redraw)\n", polls);
        return 1;
    }
    return 0;
}
