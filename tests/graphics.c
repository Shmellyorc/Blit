#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "camera.h"
#include "graphics.h"
#include "draw_geometry.h"
#include "image.h"
#include "input.h"
#include "vm.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        goto done; \
    } \
} while (0)

#define OK(call) do { \
    const char *failure = (call); \
    if (failure) { \
        fprintf(stderr, "%s:%d: %s: %s\n", __FILE__, __LINE__, #call, failure); \
        goto done; \
    } \
} while (0)

static bool solid(const unsigned char *bytes, size_t size, uint32_t color, int tolerance)
{
    unsigned char expected[] = {(unsigned char)(color >> 24), (unsigned char)(color >> 16),
                                (unsigned char)(color >> 8), (unsigned char)color};
    for (size_t i = 0; i < size; i += sizeof expected) {
        for (size_t channel = 0; channel < 4; ++channel) {
            int limit = channel < 3 ? tolerance : 0;
            if (abs(bytes[i + channel] - expected[channel]) > limit) {
                fprintf(stderr, "wrong pixel at byte %zu: %02x%02x%02x%02x\n",
                        i, bytes[i], bytes[i + 1], bytes[i + 2], bytes[i + 3]);
                return false;
            }
        }
    }
    return true;
}

static bool pixel(const unsigned char *bytes, size_t x, size_t y, uint32_t color, int tolerance)
{
    bool match = solid(bytes + (y * 64 + x) * 4, 4, color, tolerance);
    if (!match) {
        fprintf(stderr, "at pixel (%zu, %zu), expected %08x\n", x, y, color);
    }
    return match;
}

static bool patch_pixel(Image *image, int x, int y, uint32_t expected)
{
    uint32_t actual = 0;
    if (image_get_pixel(image, x, y, &actual) || actual != expected) {
        fprintf(stderr, "pixel (%d, %d): expected %08x, got %08x\n", x, y, expected, actual);
        return false;
    }
    return true;
}

static bool light_intersections(void)
{
    bool passed = false;
    LightVisibility view = {0};
    // Fill a sector from its two ends, then close the gap exactly. A wall
    // behind all three intervals should not require any scratch storage.
    Vec2 lower[] = {{2, -2}, {2, -1}}, upper[] = {{2, 1}, {2, 2}};
    Vec2 middle[] = {{4, -2}, {4, 2}}, hidden[] = {{6, -6}, {6, 6}};
    OK(visibility_begin(&view, (Vec2){0}, 8));
    OK(visibility_wall(&view, lower, 2));
    OK(visibility_wall(&view, upper, 2));
    OK(visibility_wall(&view, middle, 2));
    OK(visibility_wall(&view, hidden, 2));
    CHECK(view.clipped && !view.blocked && view.sides[0].count == 3);
    CHECK(view.scratch.capacity == 0);
    // Only the middle of this wall is visible. Keep the hidden prefix
    // in place and preserve the last interval when updating the middle.
    Vec2 nearer[] = {{3, -3}, {3, 3}};
    for (unsigned i = 0; i < 2; ++i) {
        if (i) OK(visibility_wall(&view, nearer, 2));
        CHECK(view.sides[0].count == 3);
        const LightSpan *s = view.sides[0].data;
        CHECK(s[0].lo == -1 && s[0].hi == -0.5 && s[0].left == 4 && s[0].right == 4);
        CHECK(s[1].lo == -0.5 && s[1].hi == 0.5 && s[1].left == (i ? 8.0 / 3 : 2) && s[1].right == s[1].left);
        CHECK(s[2].lo == 0.5 && s[2].hi == 1 && s[2].left == 4 && s[2].right == 4);
    }
    // Two walls cross at (4, 1). They occupy the same angular interval
    // but the nearest one changes at slope 1/4. Test both insertion orders.
    Vec2 walls[][2] = {{{4, -2}, {4, 2}}, {{6, 3}, {2, -1}}};
    for (unsigned i = 0; i < 2; ++i) {
        OK(visibility_begin(&view, (Vec2){0}, 8));
        OK(visibility_wall(&view, walls[i], 2));
        OK(visibility_wall(&view, walls[1 - i], 2));
        CHECK(view.clipped && !view.blocked && view.sides[0].count == 4);
        const LightSpan *s = view.sides[0].data;
        CHECK(s[0].lo == -1 && s[0].hi == -0.5 && s[0].right == 1);
        CHECK(s[1].lo == -0.5 && s[1].left == 4 && fabs(s[1].hi - 0.25) < 1e-12);
        CHECK(s[1].hi == s[2].lo && fabs(s[1].right - 2) < 1e-12 && s[2].left == 2);
        CHECK(s[2].right == 2 && s[2].hi == 0.5 && s[3].lo == 0.5 && s[3].hi == 1);
    }
    // A long face crosses both diagonals and ends beyond the light.
    OK(visibility_begin(&view, (Vec2){0}, 8));
    OK(visibility_rect(&view, (Rect){2, -16, 1, 32}));
    CHECK(view.sides[0].count == 1 && view.sides[0].data[0].left == 4 && view.sides[0].data[0].right == 4);
    CHECK(view.sides[1].count == 2 && view.sides[1].data[0].left == 4);
    // The rounded ratio 3 / 3.5 gives the next lower double when the
    // multiply and add in -1 + 0.875 * ratio are fused.
    double split = view.sides[1].data[0].hi;
    CHECK(split == -0.25 || split == nextafter(-0.25, -1.0));
    CHECK(view.sides[1].data[1].lo == split);
    CHECK(view.sides[2].count == 1 && view.sides[2].data[0].left == 1);
    CHECK(view.sides[3].count == 2 && view.sides[3].data[1].right == 4 && view.sides[3].data[1].lo == 0.25);
    CHECK(view.sides[3].data[0].hi == view.sides[3].data[1].lo);

    // A translation must not turn a representable gap into contact.
    for (int sign = -1; sign <= 1; sign += 2) {
        double c = sign * 950000000.0, step = 0x1p-23, span = 1024 * step;
        Vec2 diagonal[] = {{c - span, c + span}, {c + span, c - span}};
        for (int i = 0; i <= 14; ++i) {
            Vec2 lamp = {c - i * step, c};
            OK(visibility_begin(&view, lamp, span));
            OK(visibility_wall(&view, diagonal, 2));
            CHECK(view.blocked == (i == 0));
            OK(visibility_begin(&view, lamp, span));
            OK(visibility_rect(&view, (Rect){c, c - span, 1, 2 * span}));
            CHECK(view.blocked == (i == 0));
        }
        Rect wall = {c, c - 1, 0.1, 2};
        double right = c + wall.width;
        OK(visibility_begin(&view, (Vec2){right, c}, 8));
        OK(visibility_rect(&view, wall));
        CHECK(view.blocked);
        OK(visibility_begin(&view, (Vec2){nextafter(right, INFINITY), c}, 8));
        OK(visibility_rect(&view, wall));
        CHECK(view.clipped && !view.blocked);
    }
    OK(visibility_begin(&view, (Vec2){nextafter(805306368.0, INFINITY), 0}, 8));
    OK(visibility_rect(&view, (Rect){0, -1, 805306368.0, 2}));
    CHECK(view.clipped && !view.blocked);
    passed = true;
done:
    visibility_destroy(&view);
    return passed;
}

static bool sprite_visibility(Graphics **graphics)
{
    Canvas *canvas = NULL;
    Image *sprite = NULL, *raster = NULL;
    bool passed = false;
    char error[256];
    GraphicsMetrics submitted = {0};
    RenderMetrics rendered = {0};
    CHECK(canvas_create(graphics, 24, 16, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &canvas, error, sizeof error));
    OK(graphics_set_target(*graphics, canvas));
    OK(graphics_clear(*graphics, 0));
    OK(image_create(6, 4, UINT32_MAX, &sprite));
    graphics_metrics(*graphics, &submitted);
    graphics_render_metrics(*graphics, &rendered);

    SpriteDraw draw = {.position = {-15, 3}, .origin = {1, 1}, .scale = {-1, 1},
                       .rotation = 90, .tint = 0x00ff00ff};
    OK(graphics_blit_image(*graphics, sprite, &draw));
    draw.position.x = 1e10;
    CHECK(graphics_blit_image(*graphics, sprite, &draw) != NULL);
    CHECK(submitted.sprites == 0 && rendered.texture_uploads == 0);
    draw.position = (Vec2){1.25, 3.25};
    OK(graphics_blit_image(*graphics, sprite, &draw));

    Rect clip = {8, 0, 4, 16};
    OK(graphics_set_scissor(*graphics, &clip));
    draw = (SpriteDraw){.position = {0, 6}, .scale = {1, 1}, .tint = 0xff0000ff};
    OK(graphics_blit_image(*graphics, sprite, &draw));
    CHECK(submitted.sprites == 1);
    draw.position.x = 10;
    OK(graphics_blit_image(*graphics, sprite, &draw));
    OK(graphics_set_scissor(*graphics, NULL));
    OK(canvas_to_image(canvas, &raster));
    CHECK(patch_pixel(raster, 0, 2, 0x00ff00ff));
    CHECK(patch_pixel(raster, 3, 2, 0));
    CHECK(patch_pixel(raster, 10, 6, 0xff0000ff));
    CHECK(patch_pixel(raster, 12, 6, 0));
    image_destroy(raster);
    raster = NULL;

    Camera camera;
    camera_init(&camera);
    CHECK(camera_set_position(&camera, (Vec2){100, 50}));
    CHECK(camera_set_zoom(&camera, 2));
    CHECK(camera_set_rotation(&camera, 90));
    OK(graphics_set_camera(*graphics, &camera));
    draw = (SpriteDraw){.position = {100, 90}, .origin = {3, 2}, .scale = {-1, 1}, .tint = 0x0000ffff};
    OK(graphics_blit_image(*graphics, sprite, &draw));
    CHECK(submitted.sprites == 2);
    uint64_t batches = rendered.batches;
    draw.position.y = 50;
    OK(graphics_blit_image(*graphics, sprite, &draw));
    OK(graphics_set_camera(*graphics, NULL));
    draw = (SpriteDraw){.position = {12, 8}, .scale = {1, 1}, .tint = 0xff000080};
    OK(graphics_blit_image(*graphics, sprite, &draw));
    OK(canvas_to_image(canvas, &raster));
    CHECK(patch_pixel(raster, 8, 2, 0x0000ffff));
    CHECK(patch_pixel(raster, 16, 2, 0));
    CHECK(patch_pixel(raster, 13, 9, 0x80007fff));
    CHECK(submitted.sprites == 4 && rendered.batches == batches + 1);
    image_destroy(raster);
    raster = NULL;

    batches = rendered.batches;
    OK(draw_circle(*graphics, (Vec2){60, 13}, 10, false, 2, UINT32_MAX));
    OK(canvas_to_image(canvas, &raster));
    CHECK(rendered.batches == batches);
    image_destroy(raster);
    raster = NULL;
    OK(draw_rect(*graphics, (Rect){-8, 13, 48, 2}, true, 1, 0xffff00ff));
    OK(canvas_to_image(canvas, &raster));
    CHECK(patch_pixel(raster, 0, 14, 0xffff00ff));
    CHECK(patch_pixel(raster, 23, 14, 0xffff00ff));

    // Neither opposite corner is inside the clip. A mirrored sprite can
    // span it completely, even on a translated camera at fractional zoom.
    image_destroy(raster);
    raster = NULL;
    OK(graphics_clear(*graphics, 0));
    CHECK(camera_set_rotation(&camera, 0));
    CHECK(camera_set_zoom(&camera, 1.25));
    CHECK(camera_set_position(&camera, (Vec2){800000000.5, -500000000.25}));
    OK(graphics_set_camera(*graphics, &camera));
    OK(graphics_set_scissor(*graphics, &clip));
    draw = (SpriteDraw){.position = {800000000.5, -500000000.25}, .scale = {-4, -4},
                        .origin = {3, 2}, .tint = 0x33ccffff};
    OK(graphics_blit_image(*graphics, sprite, &draw));
    draw.position.x += 40;
    OK(graphics_blit_image(*graphics, sprite, &draw));
    draw.position.x = -800000000;
    CHECK(graphics_blit_image(*graphics, sprite, &draw) != NULL);
    OK(graphics_set_scissor(*graphics, NULL));
    OK(graphics_set_camera(*graphics, NULL));
    OK(canvas_to_image(canvas, &raster));
    CHECK(submitted.sprites == 5);
    CHECK(patch_pixel(raster, 7, 7, 0));
    CHECK(patch_pixel(raster, 8, 0, 0x33ccffff));
    CHECK(patch_pixel(raster, 11, 15, 0x33ccffff));
    CHECK(patch_pixel(raster, 12, 7, 0));
    passed = true;
done:
    graphics_metrics(*graphics, NULL);
    graphics_render_metrics(*graphics, NULL);
    image_destroy(raster);
    image_destroy(sprite);
    if (canvas) {
        passed = graphics_set_camera(*graphics, NULL) == NULL && passed;
        passed = graphics_set_target(*graphics, NULL) == NULL && passed;
        canvas_destroy(canvas);
    }
    return passed;
}

static bool quad_projection(Graphics **graphics)
{
    Canvas *canvas = NULL;
    Image *images[2] = {0};
    RenderMetrics metrics[2] = {0};
    char error[256];
    bool passed = false;
    CHECK(canvas_create(graphics, 32, 24, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &canvas, error, sizeof error));
    OK(graphics_set_target(*graphics, canvas));
    Camera camera;
    camera_init(&camera);
    CHECK(camera_set_position(&camera, (Vec2){16, 12}));
    CHECK(camera_set_zoom(&camera, 1.25));
    CHECK(camera_set_rotation(&camera, 19));
    OK(graphics_set_camera(*graphics, &camera));
    for (int i = 0; i < 2; ++i) {
        OK(graphics_clear(*graphics, 0));
        graphics_render_metrics(*graphics, &metrics[i]);
        // The fourth corner is the only one inside the canvas.
        Vec2 p[] = {{-40, -30}, {50, -30}, {58, 0}, {16, 12}};
        Vec2 expanded[] = {p[0], p[1], p[2], p[0], p[2], p[3]};
        if (i == 0) {
            OK(graphics_triangles(*graphics, expanded, 6, 0xffcc3380));
        } else {
            OK(graphics_quad(*graphics, p, 0xffcc3380));
        }
        // A late validation error cannot commit a partial quad.
        Vec2 invalid[] = {{16, 12}, {18, 10}, {20, 12}, {1e10, 15}};
        if (i == 1) CHECK(graphics_quad(*graphics, invalid, UINT32_MAX));
        OK(draw_rect(*graphics, (Rect){15, 11, 3, 3}, true, 1, UINT32_MAX));
        OK(canvas_to_image(canvas, &images[i]));
        graphics_render_metrics(*graphics, NULL);
        CHECK(patch_pixel(images[i], 16, 12, UINT32_MAX));
        uint32_t sample;
        OK(image_get_pixel(images[i], 16, 5, &sample));
        CHECK((sample & 255) == 128);
    }
    ImageView a = image_view(images[0]), b = image_view(images[1]);
    for (size_t y = 0; y < 24; ++y) {
        CHECK(memcmp(a.pixels + y * a.stride, b.pixels + y * b.stride, 32 * 4) == 0);
    }
    CHECK(metrics[0].batches == 1 && metrics[1].batches == 1);
    CHECK(metrics[0].upload_bytes == metrics[1].upload_bytes);
    passed = true;
done:
    graphics_render_metrics(*graphics, NULL);
    image_destroy(images[0]);
    image_destroy(images[1]);
    if (canvas) {
        passed = graphics_set_camera(*graphics, NULL) == NULL && passed;
        passed = graphics_set_target(*graphics, NULL) == NULL && passed;
        canvas_destroy(canvas);
    }
    return passed;
}

static bool paired_mappings(Graphics **graphics)
{
    Canvas *target = NULL;
    Image *sprite = NULL, *field = NULL, *result = NULL;
    Image *sheet = NULL, *red = NULL, *green = NULL;
    bool passed = false;
    char error[256];
    RenderMetrics metrics = {0};
    CHECK(canvas_create(graphics, 16, 4, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &target, error, sizeof error));
    OK(graphics_set_target(*graphics, target));
    OK(graphics_clear(*graphics, 0));
    graphics_render_metrics(*graphics, &metrics);
    OK(image_create(1, 1, UINT32_MAX, &sprite));
    OK(image_create(1, 1, 0xff0000ff, &field));
    // An invalid draw may reserve a source slot before its last point fails.
    const Vec2 invalid[] = {{1, 1}, {2, 2}, {1e10, 3}};
    CHECK(graphics_triangles(*graphics, invalid, 3, UINT32_MAX));
    TextureSource source = {.image = sprite}, map = {.image = field};
    TextureDraw draw = {.mode = TEXTURE_LIGHTMAP, .bounds = {0, 0, 1, 1}, .tint = UINT32_MAX,
                        .parameters = {{1}}};
    for (int x = 0; x < 4; ++x) {
        draw.bounds = (Rect){x, 0, 1, x + 1};
        OK(graphics_draw_texture(*graphics, source, map, &draw));
    }
    // An upload to either texture must finish the reads of its previous contents.
    OK(image_set_pixel(field, 0, 0, 0x00ffffff));
    draw.bounds.x = 4;
    OK(graphics_draw_texture(*graphics, source, map, &draw));
    OK(image_set_pixel(sprite, 0, 0, 0xffff00ff));
    draw.bounds.x = 5;
    OK(graphics_draw_texture(*graphics, source, map, &draw));
    draw.parameters[0][0] = 0;
    draw.bounds.x = 6;
    OK(graphics_draw_texture(*graphics, source, map, &draw));
    draw.mode = TEXTURE_DISPLACE;
    for (int x = 7; x < 10; ++x) {
        draw.bounds.x = x;
        draw.parameters[0][0] = x == 8 ? -0.0f : 0.0f;
        OK(graphics_draw_texture(*graphics, source, map, &draw));
    }
    draw.bounds.x = 10;
    draw.parameters[0][1] = 1;
    OK(graphics_draw_texture(*graphics, source, map, &draw));
    // Both slots may name the same texture with different filters.
    draw.bounds.x = 11;
    draw.parameters[0][1] = 0;
    draw.map_linear = true;
    OK(graphics_draw_texture(*graphics, source, source, &draw));
    draw.bounds.x = 12;
    draw.map_linear = false;
    OK(graphics_draw_texture(*graphics, source, source, &draw));
    // Two views of one backing share a binding, but change the map UVs.
    OK(image_create(2, 1, 0xff0000ff, &sheet));
    OK(image_set_pixel(sheet, 1, 0, 0x00ff00ff));
    OK(image_slice(sheet, 0, 0, 1, 1, &red));
    OK(image_slice(sheet, 1, 0, 1, 1, &green));
    draw.mode = TEXTURE_LIGHTMAP;
    draw.parameters[0][0] = 1;
    draw.bounds.x = 13;
    OK(graphics_draw_texture(*graphics, source, (TextureSource){.image = red}, &draw));
    draw.bounds.x = 14;
    OK(graphics_draw_texture(*graphics, source, (TextureSource){.image = green}, &draw));
    image_destroy(sprite);
    sprite = NULL;
    image_destroy(field);
    field = NULL;
    OK(canvas_to_image(target, &result));
    for (int x = 0; x < 4; ++x) CHECK(patch_pixel(result, x, x, 0xff0000ff));
    CHECK(patch_pixel(result, 4, 0, 0x00ffffff));
    CHECK(patch_pixel(result, 5, 0, 0x00ff00ff));
    for (int x = 6; x <= 12; ++x) CHECK(patch_pixel(result, x, 0, x == 10 ? 0 : 0xffff00ff));
    CHECK(patch_pixel(result, 13, 0, 0xff0000ff));
    CHECK(patch_pixel(result, 14, 0, 0x00ff00ff));
    CHECK(metrics.batches == 10);
    passed = true;
done:
    graphics_render_metrics(*graphics, NULL);
    image_destroy(result);
    image_destroy(green);
    image_destroy(red);
    image_destroy(sheet);
    image_destroy(field);
    image_destroy(sprite);
    if (target) {
        passed = graphics_set_target(*graphics, NULL) == NULL && passed;
        canvas_destroy(target);
    }
    return passed;
}

static bool clip_regions(void)
{
    bool passed = false;
    ClipMask mask = {0}, inner = {0};
    Rect parent = {0, 0, 128, 15}, coverage;
    Vec2 origin = {0}, scale = {1, 1};
    ClipSpec frame = {.kind = CLIP_RECTANGLE, .bounds = {65, 1, 62, 12}, .feather = 0.25};
    ClipSpec hole = {.kind = CLIP_RECTANGLE, .bounds = {99, 3, 2, 4}, .subtract = true};
    for (int mode = CLIP_TIGHT; mode <= CLIP_WEBGPU_ROWS; ++mode) {
        ClipAlignment alignment = (ClipAlignment)mode;
        OK(clip_rasterize(&frame, 128, 15, origin, scale, parent, NULL, alignment, &mask, &coverage));
        CHECK(coverage.x == 65 && coverage.y == 1 && coverage.width == 62 && coverage.height == 12);
        OK(clip_rasterize(&hole, 128, 15, origin, scale, coverage, &mask, alignment, &inner, &coverage));
        CHECK(mask.pixels && inner.pixels);
        CHECK(inner.x == (alignment == CLIP_TIGHT ? 65 : 64));
        CHECK(inner.width == (alignment == CLIP_TIGHT ? 62 : 64));
        CHECK(inner.y == (alignment == CLIP_EVEN_EDGES ? 0 : 1));
        CHECK(inner.height == (alignment == CLIP_EVEN_EDGES ? 14 : 12));
        for (int y = 0; y < inner.height; ++y) {
            for (int x = 0; x < inner.width; ++x) {
                int px = x + inner.x, py = y + inner.y;
                bool inside = px >= 65 && px < 127 && py >= 1 && py < 13;
                bool removed = px >= 99 && px < 101 && py >= 3 && py < 7;
                CHECK(inner.pixels[4 * (y * inner.width + x) + 3] == (inside && !removed ? 255 : 0));
            }
        }
        free(mask.pixels);
        free(inner.pixels);
        mask = inner = (ClipMask){0};
    }
    passed = true;
done:
    free(mask.pixels);
    free(inner.pixels);
    return passed;
}

static bool feathered_rectangles(void)
{
    bool passed = false;
    Vec2 origin = {0}, scale = {1, 1};
    Rect target = {0, 0, 128, 15}, coverage;
    ClipMask mask = {0}, inner = {0};
    ClipSpec outer = {.kind = CLIP_RECTANGLE, .bounds = {65, 2, 61, 10}, .feather = 2};
    ClipSpec panel = {.kind = CLIP_RECTANGLE, .bounds = {63, 4, 63, 6}, .feather = 2};
    for (int mode = CLIP_TIGHT; mode <= CLIP_WEBGPU_ROWS; ++mode) {
        ClipAlignment alignment = (ClipAlignment)mode;
        OK(clip_rasterize(&outer, 128, 15, origin, scale, target, NULL, alignment, &mask, &coverage));
        CHECK(mask.pixels);
        for (int subtract = 0; subtract <= 1; ++subtract) {
            Rect bounds;
            panel.subtract = subtract != 0;
            OK(clip_rasterize(&panel, 128, 15, origin, scale, coverage, &mask, alignment, &inner, &bounds));
            CHECK(inner.pixels);
            // The solid span starts inside the translucent edge of the parent.
            const unsigned char *row = inner.pixels + 4 * ((6 - inner.y) * inner.width + 64 - inner.x);
            CHECK(row[3] == (subtract ? 0 : 40));
            CHECK(row[7] == (subtract ? 0 : 215));
            CHECK(row[11] == (subtract ? 0 : 255));
            // At x = 125 both edges contribute 0.84375 coverage.
            CHECK(row[61 * 4 + 3] == (subtract ? 34 : 181));
            free(inner.pixels);
            inner = (ClipMask){0};
        }
        free(mask.pixels);
        mask = (ClipMask){0};
    }
    // Half the smallest positive feather can round to zero. A center
    // exactly on the edge still has half coverage.
    ClipSpec tiny = {.kind = CLIP_RECTANGLE, .bounds = {1.5, 1, 9, 8}, .feather = nextafter(0, 1)};
    OK(clip_rasterize(&tiny, 128, 15, origin, scale, target, NULL, CLIP_TIGHT, &mask, &coverage));
    CHECK(mask.pixels && mask.x == 1 && mask.pixels[3] == 128 && mask.pixels[7] == 255);
    passed = true;
done:
    free(mask.pixels);
    free(inner.pixels);
    return passed;
}

static bool rectangle_clips(Graphics **graphics)
{
    Canvas *target = NULL;
    Image *raster = NULL;
    bool passed = false;
    char error[256];
    RenderMetrics metrics = {0};
    CHECK(canvas_create(graphics, 24, 16, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &target, error, sizeof error));
    OK(graphics_set_target(*graphics, target));
    OK(graphics_clear(*graphics, 0));
    graphics_render_metrics(*graphics, &metrics);
    ClipSpec outer = {.kind = CLIP_RECTANGLE, .bounds = {2, 2, 20, 12}};
    ClipSpec inner = {.kind = CLIP_RECTANGLE, .bounds = {0, 4, 16, 12}};
    ClipSpec hole = {.kind = CLIP_RECTANGLE, .bounds = {6, 6, 4, 4}, .subtract = true};
    const Vec2 face[] = {{0, 0}, {64, 0}, {0, 64}};
    OK(graphics_push_clip(*graphics, &outer));
    OK(graphics_push_clip(*graphics, &inner));
    CHECK(metrics.texture_uploads == 0);
    OK(graphics_pop_clip(*graphics));
    OK(graphics_push_clip(*graphics, &hole));
    OK(graphics_push_clip(*graphics, &inner));
    CHECK(metrics.texture_uploads == 1);
    // A new mask must still include the hole through the intervening rectangle.
    inner.bounds = (Rect){0, 0, 24, 16};
    inner.feather = 1;
    OK(graphics_push_clip(*graphics, &inner));
    CHECK(metrics.texture_uploads == 2);
    OK(graphics_triangles(*graphics, face, 3, UINT32_MAX));
    OK(graphics_pop_clip(*graphics));
    OK(graphics_pop_clip(*graphics));
    OK(canvas_to_image(target, &raster));
    CHECK(patch_pixel(raster, 1, 8, 0));
    CHECK(patch_pixel(raster, 3, 8, UINT32_MAX));
    CHECK(patch_pixel(raster, 8, 8, 0));
    CHECK(patch_pixel(raster, 16, 8, 0));
    image_destroy(raster);
    raster = NULL;
    OK(graphics_triangles(*graphics, face, 3, 0xff8800ff));
    OK(graphics_pop_clip(*graphics));
    OK(graphics_pop_clip(*graphics));
    OK(canvas_to_image(target, &raster));
    CHECK(patch_pixel(raster, 8, 8, 0));
    CHECK(patch_pixel(raster, 16, 8, 0xff8800ff));
    CHECK(patch_pixel(raster, 22, 8, 0));
    image_destroy(raster);
    raster = NULL;

    // A moving mask only uploads the part inside its parent. A scissor
    // may change independently after the push, so must not trim the mask.
    ClipSpec spot = {.kind = CLIP_CIRCLE, .center = {16, 10}, .radius = 5, .feather = 2};
    ClipSpec panel = {.kind = CLIP_RECTANGLE, .bounds = {14, 4, 10, 10}};
    Rect scissor = {18, 6, 2, 2};
    OK(graphics_clear(*graphics, 0));
    OK(graphics_set_scissor(*graphics, &scissor));
    metrics = (RenderMetrics){0};
    OK(graphics_push_clip(*graphics, &panel));
    OK(graphics_push_clip(*graphics, &spot));
    CHECK(metrics.texture_uploads == 1 && metrics.upload_bytes == 8 * 10 * 4);
    spot.center = (Vec2){4, 10};
    OK(graphics_push_clip(*graphics, &spot));
    CHECK(metrics.texture_uploads == 1);
    OK(graphics_set_scissor(*graphics, NULL));
    OK(graphics_triangles(*graphics, face, 3, 0xff8800ff));
    OK(graphics_pop_clip(*graphics));
    OK(graphics_triangles(*graphics, face, 3, UINT32_MAX));
    OK(graphics_pop_clip(*graphics));
    OK(graphics_pop_clip(*graphics));
    OK(canvas_to_image(target, &raster));
    CHECK(patch_pixel(raster, 13, 10, 0));
    CHECK(patch_pixel(raster, 14, 10, UINT32_MAX));
    CHECK(patch_pixel(raster, 19, 10, UINT32_MAX));
    CHECK(patch_pixel(raster, 22, 10, 0));
    CHECK(patch_pixel(raster, 16, 14, 0));
    passed = true;
done:
    graphics_render_metrics(*graphics, NULL);
    image_destroy(raster);
    if (target) {
        passed = graphics_set_target(*graphics, NULL) == NULL && passed;
        canvas_destroy(target);
    }
    return passed;
}

static bool mixed_filter_sizes(Graphics **graphics)
{
    Canvas *target = NULL;
    Image *light = NULL, *scene = NULL, *raster = NULL;
    bool passed = false;
    char error[256];
    GraphicsMetrics metrics = {0};
    CHECK(canvas_create(graphics, 360, 224, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &target, error, sizeof error));
    OK(graphics_set_target(*graphics, target));
    OK(image_create(320, 180, 0x224488ff, &scene));
    OK(image_create(24, 24, 0xffcc00ff, &light));
    graphics_metrics(*graphics, &metrics);
    for (int i = 0; i < 4; ++i) {
        OK(graphics_clear(*graphics, 0));
        // Only the larger scene radius exceeds the small target limit.
        BlurOptions blur = {.radius = i % 2 ? 4 : 12, .tint = UINT32_MAX, .intensity = 1};
        OK(graphics_blur_texture(*graphics, (TextureSource){.image = scene}, (Rect){20, 20, 320, 180}, blur));
        for (int j = 0; j < 2; ++j) {
            blur.radius = j ? 6 : 2;
            OK(graphics_blur_texture(*graphics, (TextureSource){.image = light}, (Rect){40 + j * 64, 40, 24, 24}, blur));
        }
        CHECK(metrics.filter_allocations == 3);
    }
    OK(canvas_to_image(target, &raster));
    CHECK(patch_pixel(raster, 52, 52, 0xffcc00ff));
    CHECK(patch_pixel(raster, 116, 52, 0xffcc00ff));
    CHECK(patch_pixel(raster, 160, 100, 0x224488ff));

    // A scaled pass needs its exact backing. It must leave the large target
    // available for the next full-size pass, even if a sprite intervenes.
    BlurOptions blur = {.radius = 4, .tint = UINT32_MAX, .intensity = 1};
    OK(graphics_blur_texture(*graphics, (TextureSource){.image = scene}, (Rect){0, 0, 160, 90}, blur));
    CHECK(metrics.filter_allocations == 4);
    blur.radius = 6;
    OK(graphics_blur_texture(*graphics, (TextureSource){.image = light}, (Rect){104, 40, 24, 24}, blur));
    blur.radius = 12;
    OK(graphics_blur_texture(*graphics, (TextureSource){.image = scene}, (Rect){20, 20, 320, 180}, blur));
    CHECK(metrics.filter_allocations == 4);
    passed = true;
done:
    graphics_metrics(*graphics, NULL);
    if (target) {
        passed = graphics_set_target(*graphics, NULL) == NULL && passed;
        canvas_destroy(target);
    }
    image_destroy(light);
    image_destroy(scene);
    image_destroy(raster);
    return passed;
}

static bool ninepatch_rendering(Graphics **graphics)
{
    Canvas *canvas = NULL;
    Image *sheet = NULL, *raster = NULL;
    bool passed = false;
    char error[256];
    CHECK(canvas_create(graphics, 24, 16, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &canvas, error, sizeof error));
    OK(graphics_set_target(*graphics, canvas));
    OK(graphics_clear(*graphics, 0));
    OK(image_create(6, 6, 0xff00ffff, &sheet));
    const uint32_t colors[] = {0xff0000ff, 0x00ff00ff, 0x0000ffff, 0xffffffff};
    for (int y = 1; y <= 4; ++y) {
        for (int x = 1; x <= 4; ++x) {
            OK(image_set_pixel(sheet, x, y, colors[x - 1]));
        }
    }
    TextureSource source = {.image = sheet};
    Ninepatch patch = {.source = {1, 1, 4, 4}, .borders = {1, 1, 1, 1},
                       .edges = PATCH_TILE, .center = PATCH_TILE};
    PatchDraw draw = {.bounds = {0, 0, 7, 7}, .tint = UINT32_MAX};
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    draw.bounds.x = 8;
    patch.edges = patch.center = PATCH_NONE;
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    draw.bounds = (Rect){16, 0, 7, 5};
    patch.mode = PATCH_HORIZONTAL;
    patch.center = PATCH_TILE;
    patch.borders.y = 20; // Unused by horizontal patches.
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    draw.bounds = (Rect){4, 8, 7, 4};
    draw.rotation = 90;
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    draw = (PatchDraw){.bounds = {16, 8, 3, 5}, .tint = UINT32_MAX};
    patch = (Ninepatch){.source = {1, 1, 4, 4}, .borders = {2, 1, 2, 1}};
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    canvas_set_filter(canvas, VIEWPORT_FILTER_LINEAR);
    draw = (PatchDraw){.bounds = {20, 8, 4, 7}, .tint = UINT32_MAX};
    patch.borders = (Rect){1, 1, 1, 1};
    patch.center = PATCH_NONE;
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    canvas_set_filter(canvas, VIEWPORT_FILTER_NEAREST);
    draw = (PatchDraw){.bounds = {9, 8, 4, 7}, .tint = 0xff00ffff};
    patch.mode = PATCH_VERTICAL;
    patch.center = PATCH_NONE;
    OK(graphics_draw_ninepatch(*graphics, source, patch, &draw));
    patch.mode = PATCH_NINE;
    patch.center = PATCH_TILE;
    draw.bounds = (Rect){0, 0, 1000, 1000};
    CHECK(graphics_draw_ninepatch(*graphics, source, patch, &draw) != NULL);
    patch.source.x = 6;
    CHECK(graphics_draw_ninepatch(*graphics, source, patch, &draw) != NULL);
    OK(canvas_to_image(canvas, &raster));
    CHECK(patch_pixel(raster, 0, 0, 0xff0000ff));
    CHECK(patch_pixel(raster, 2, 0, 0x0000ffff));
    CHECK(patch_pixel(raster, 5, 0, 0x00ff00ff));
    CHECK(patch_pixel(raster, 5, 5, 0x00ff00ff));
    CHECK(patch_pixel(raster, 6, 6, 0xffffffff));
    CHECK(patch_pixel(raster, 8, 0, 0xff0000ff));
    CHECK(patch_pixel(raster, 9, 0, 0));
    CHECK(patch_pixel(raster, 11, 3, 0));
    CHECK(patch_pixel(raster, 17, 4, 0x00ff00ff));
    CHECK(patch_pixel(raster, 18, 4, 0x0000ffff));
    CHECK(patch_pixel(raster, 21, 4, 0x00ff00ff));
    CHECK(patch_pixel(raster, 2, 8, 0xff0000ff));
    CHECK(patch_pixel(raster, 2, 10, 0x0000ffff));
    CHECK(patch_pixel(raster, 2, 14, 0xffffffff));
    CHECK(patch_pixel(raster, 12, 8, 0xff00ffff));
    CHECK(patch_pixel(raster, 12, 11, 0));
    CHECK(patch_pixel(raster, 12, 14, 0xff00ffff));
    CHECK(patch_pixel(raster, 15, 9, 0));
    CHECK(patch_pixel(raster, 16, 9, 0xff0000ff));
    CHECK(patch_pixel(raster, 18, 9, 0xffffffff));
    CHECK(patch_pixel(raster, 19, 9, 0));
    CHECK(patch_pixel(raster, 20, 11, 0xff0000ff));
    CHECK(patch_pixel(raster, 21, 11, 0));
    passed = true;
done:
    image_destroy(raster);
    image_destroy(sheet);
    if (canvas) {
        passed = graphics_set_target(*graphics, NULL) == NULL && passed;
        canvas_destroy(canvas);
    }
    return passed;
}

static bool fractional_window(void)
{
    Graphics *graphics = NULL;
    Canvas *canvas = NULL;
    Image *sheet = NULL, *slice = NULL, *result = NULL;
    bool passed = false;
    char error[256];
    WindowConfig window = {
        .title = "Blit fractional window test", .width = 1280, .height = 720,
        .logical_width = 320, .logical_height = 180, .mode = VIEWPORT_STRETCH,
        .filter = VIEWPORT_FILTER_NEAREST, .has_filter = true, .hidden = true, .vsync = true,
    };
    const uint32_t colors[] = {0xff0000ff, 0x00ff00ff, 0x0000ffff, 0xff8800ff};
    CHECK(graphics_open(&graphics, &window, error, sizeof error));
    uint8_t *pixels = malloc(6 * 6 * 4);
    CHECK(pixels);
    for (size_t y = 0; y < 6; ++y) {
        for (size_t x = 0; x < 6; ++x) {
            uint32_t color = x == 0 || y == 0 || x == 5 || y == 5 ? 0xff00ffff : colors[x - 1];
            uint8_t *pixel = pixels + (y * 6 + x) * 4;
            pixel[0] = (uint8_t)(color >> 24);
            pixel[1] = (uint8_t)(color >> 16);
            pixel[2] = (uint8_t)(color >> 8);
            pixel[3] = (uint8_t)color;
        }
    }
    OK(image_take_pixels(6, 6, pixels, &sheet));
    OK(image_slice(sheet, 1, 1, 4, 4, &slice));
    SpriteDraw sprite = {.scale = {1, 1}, .tint = UINT32_MAX};
    OK(graphics_blit_image(graphics, sheet, &sprite));
    CHECK(graphics_atlas_pages(graphics) == 1);
    TextureSource source = {.image = slice};
    const double offsets[] = {0, 0.25, 0.49, 0.51, 0.75, 1, -0.25, -0.75, -4.25};
    const int shifts[] = {0, 1, 2, 2, 3, 4, -1, -3, -1};
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; ++i) {
        OK(graphics_clear(graphics, 0));
        TextureDraw repeat = {
            .mode = TEXTURE_REPEAT, .bounds = {0, 0, 160, 4}, .tint = UINT32_MAX,
            .repeat_origin = {offsets[i], 0}, .parameters = {{1, 1}},
        };
        OK(graphics_draw_texture(graphics, source, (TextureSource){0}, &repeat));
        for (int tile = 0; tile < 6; ++tile) {
            sprite.position = (Vec2){160 + tile * 4 - offsets[i], 0};
            OK(graphics_blit_image(graphics, slice, &sprite));
        }
        OK(graphics_capture_raster(graphics, &result));
        ImageView view = image_view(result);
        CHECK(view.width == 1280 && view.height == 720);
        for (int x = 32; x < 48; ++x) {
            uint32_t expected = colors[((x + shifts[i]) / 4) % 4];
            CHECK(patch_pixel(result, x, 6, expected));
            CHECK(patch_pixel(result, 640 + x, 6, expected));
        }
        image_destroy(result);
        result = NULL;
    }

    CHECK(canvas_create(&graphics, 320, 180, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &canvas, error, sizeof error));
    OK(graphics_set_target(graphics, canvas));
    OK(graphics_clear(graphics, 0));
    TextureDraw repeat = {
        .mode = TEXTURE_REPEAT, .bounds = {0, 0, 160, 4}, .tint = UINT32_MAX,
        .repeat_origin = {0.25, 0}, .parameters = {{1, 1}},
    };
    OK(graphics_draw_texture(graphics, source, (TextureSource){0}, &repeat));
    OK(canvas_to_image(canvas, &result));
    ImageView view = image_view(result);
    CHECK(view.width == 320 && view.height == 180);
    for (int x = 0; x < 16; ++x) {
        CHECK(patch_pixel(result, x, 1, colors[x % 4]));
    }
    passed = true;
done:
    image_destroy(result);
    image_destroy(slice);
    image_destroy(sheet);
    canvas_destroy(canvas);
    graphics_destroy(graphics);
    return passed;
}

static int probe_device(void)
{
    enum { DEVICE_UNAVAILABLE = 77 };
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL video unavailable: %s\n", SDL_GetError());
        return DEVICE_UNAVAILABLE;
    }
    SDL_GPUDevice *device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                                               SDL_GPU_SHADERFORMAT_MSL, false, NULL);
    if (!device) {
        fprintf(stderr, "SDL %s video, GPU unavailable: %s\n", SDL_GetCurrentVideoDriver(), SDL_GetError());
        SDL_Quit();
        return DEVICE_UNAVAILABLE;
    }
    SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device);
    printf("SDL %s video, %s GPU, %s\n", SDL_GetCurrentVideoDriver(), SDL_GetGPUDeviceDriver(device),
           SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown device"));
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    return 0;
}

typedef enum { TEST_TOUCH_EVENTS, TEST_FIXED_INPUT } InputEventMode;

typedef struct {
    InputEventMode mode;
    bool sent;
} InputEventFixture;

static bool send_input_events(void *context, Vm *vm, bool idle)
{
    (void)vm;
    (void)idle;
    InputEventFixture *fixture = context;
    if (fixture->sent || !SDL_WasInit(SDL_INIT_VIDEO)) {
        return true;
    }
    int count;
    SDL_Window **windows = SDL_GetWindows(&count);
    if (!windows) {
        return false;
    }
    SDL_WindowID id = count == 1 ? SDL_GetWindowID(windows[0]) : 0;
    SDL_free(windows);
    if (!id) {
        return true;
    }
    if (fixture->mode == TEST_FIXED_INPUT) {
        SDL_Event tap = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = id, .scancode = SDL_SCANCODE_F8}};
        if (!SDL_PushEvent(&tap)) {
            return false;
        }
        tap.type = SDL_EVENT_KEY_UP;
        fixture->sent = SDL_PushEvent(&tap);
        return fixture->sent;
    }
    const SDL_EventType phases[] = {SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_MOTION, SDL_EVENT_FINGER_UP,
                                   SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED};
    for (size_t i = 0; i < sizeof phases / sizeof *phases; ++i) {
        SDL_Event finger = {.tfinger = {.type = phases[i], .touchID = 11, .fingerID = i < 3 ? 23 : 24,
                                        .windowID = id, .x = 0.5f, .y = 0.5f, .pressure = 0.75f}};
        if (!SDL_PushEvent(&finger)) {
            return false;
        }
    }
    fixture->sent = true;
    return true;
}

static int run_input_events(const char *entry, InputEventMode mode)
{
    Program program = {0};
    Diagnostic diagnostic = {0};
    InputEventFixture fixture = {.mode = mode};
    bool ok = program_load(&program, entry, NULL, &diagnostic) && program_compile(&program, &diagnostic);
    if (ok) {
        VmDebugger debugger = {.checkpoint = send_input_events, .context = &fixture};
        VmOptions options = {.virtual_time = true, .debugger = &debugger};
        ok = vm_run(&program, stdout, stderr, &options) == 0 && fixture.sent;
    } else {
        diagnostic_print(stderr, &diagnostic);
    }
    program_destroy(&program);
    return ok ? 0 : 1;
}

static int run_monitor_events(const char *entry)
{
    if (!graphics_start_video()) {
        fprintf(stderr, "monitor event video initialization: %s\n", SDL_GetError());
        return 1;
    }
    Program program = {0};
    Diagnostic diagnostic = {0};
    int status = 1;
    SDL_FlushEvents(SDL_EVENT_DISPLAY_FIRST, SDL_EVENT_DISPLAY_LAST);
    static const SDL_EventType events[] = {
        SDL_EVENT_DISPLAY_ADDED, SDL_EVENT_DISPLAY_ORIENTATION, SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED,
        SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED, SDL_EVENT_DISPLAY_MOVED, SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED,
        SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED, SDL_EVENT_DISPLAY_REMOVED,
    };
    for (size_t i = 0; i < sizeof events / sizeof *events; ++i) {
        SDL_Event event = {.display = {.type = events[i], .displayID = UINT32_MAX - 1}};
        CHECK(SDL_PushEvent(&event));
    }
    if (!program_load(&program, entry, NULL, &diagnostic) || !program_compile(&program, &diagnostic)) {
        diagnostic_print(stderr, &diagnostic);
        goto done;
    }
    char *arguments[] = {"events"};
    VmOptions options = {.argument_count = 1, .arguments = arguments, .virtual_time = true};
    status = vm_run(&program, stdout, stderr, &options);
done:
    program_destroy(&program);
    graphics_stop_video();
    return status;
}

typedef struct {
    SDL_WindowID window;
    unsigned sent;
} WindowEventFixture;

static bool send_window_events(void *context, Vm *vm, bool idle)
{
    (void)vm;
    (void)idle;
    WindowEventFixture *fixture = context;
    if (fixture->sent == 2 || !SDL_WasInit(SDL_INIT_VIDEO)) {
        return true;
    }
    int count;
    SDL_Window **windows = SDL_GetWindows(&count);
    if (!windows) {
        return false;
    }
    SDL_WindowID id = count == 1 ? SDL_GetWindowID(windows[0]) : 0;
    SDL_DisplayID display = count == 1 ? SDL_GetDisplayForWindow(windows[0]) : 0;
    SDL_free(windows);
    if (!id || id == fixture->window) {
        return true;
    }
    SDL_Event events[] = {
        {.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = id}},
        {.quit = {.type = SDL_EVENT_QUIT}},
        {.window = {.type = SDL_EVENT_WINDOW_FOCUS_GAINED, .windowID = id}},
        {.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST, .windowID = id}},
        {.window = {.type = SDL_EVENT_WINDOW_RESIZED, .windowID = id, .data1 = 117, .data2 = 83}},
        {.window = {.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, .windowID = id, .data1 = 234, .data2 = 166}},
        {.window = {.type = SDL_EVENT_WINDOW_DISPLAY_CHANGED, .windowID = id, .data1 = (Sint32)display}},
    };
    size_t length = fixture->sent ? 1 : sizeof events / sizeof *events;
    for (size_t i = 0; i < length; ++i) {
        if (!SDL_PushEvent(&events[i])) {
            return false;
        }
    }
    fixture->window = id;
    ++fixture->sent;
    return true;
}

static int run_window_events(const char *entry)
{
    Program program = {0};
    Diagnostic diagnostic = {0};
    WindowEventFixture fixture = {0};
    bool ok = program_load(&program, entry, NULL, &diagnostic) && program_compile(&program, &diagnostic);
    if (ok) {
        VmDebugger debugger = {.checkpoint = send_window_events, .context = &fixture};
        VmOptions options = {.virtual_time = true, .debugger = &debugger};
        ok = vm_run(&program, stdout, stderr, &options) == 0 && fixture.sent == 2;
    } else {
        diagnostic_print(stderr, &diagnostic);
    }
    program_destroy(&program);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--fractional-window")) {
        return fractional_window() ? 0 : 1;
    }

    if (argc == 2 && strcmp(argv[1], "--probe-device") == 0) {
        return probe_device();
    }
    if (argc == 3 && strcmp(argv[1], "--touch-input") == 0) return run_input_events(argv[2], TEST_TOUCH_EVENTS);
    if (argc == 3 && strcmp(argv[1], "--fixed-input") == 0) return run_input_events(argv[2], TEST_FIXED_INPUT);
    if (argc == 3 && strcmp(argv[1], "--monitor-events") == 0) {
        return run_monitor_events(argv[2]);
    }
    if (argc == 3 && strcmp(argv[1], "--window-events") == 0) {
        return run_window_events(argv[2]);
    }
    int status = 1;
    Graphics *graphics = NULL;
    Input *input = NULL;
    Image *art = NULL, *art_slice = NULL;
    Image *layers[5] = {0};
    Image *atlas_anchor = NULL, *atlas_pattern = NULL, *atlas_plug = NULL, *atlas_extra = NULL;
    Image *atlas_replacement = NULL, *atlas_slice = NULL, *atlas_queued = NULL;
    Image *atlas_growth[9] = {0};
    uint8_t *atlas_pixels = NULL;
    Canvas *offscreen = NULL;
    bool hidden = !(argc == 2 && !strcmp(argv[1], "--visible"));
    WindowConfig config = {.title = "Blit graphics test", .width = 160, .height = 120,
                           .logical_width = 17, .logical_height = 11, .mode = VIEWPORT_PIXEL_PERFECT,
                           .hidden = hidden, .resizable = true, .high_dpi = true, .vsync = true};
    char error[256];
    bool open;
    if (!canvas_create(&graphics, 9, 7, CANVAS_FIXED, VIEWPORT_FILTER_NEAREST, &offscreen, error, sizeof error)) {
        fprintf(stderr, "canvas_create: %s\n", error);
        goto done;
    }
    OK(graphics_set_target(graphics, offscreen));
    OK(graphics_clear(graphics, UINT32_C(0x4499aaff)));
    CHECK(!graphics_is_open(graphics));
    if (!graphics_open(&graphics, &config, error, sizeof error)) {
        fprintf(stderr, "graphics_open: %s\n", error);
        goto done;
    }
    printf("SDL %s video, %s GPU\n", SDL_GetCurrentVideoDriver(), graphics_driver(graphics));
    OK(graphics_set_target(graphics, NULL));
    OK(graphics_poll(graphics, NULL, NULL, &open));
    CHECK(open);
    CHECK(!graphics_open(&graphics, &config, error, sizeof error));
    CHECK(strstr(error, "already open"));

    unsigned char first[17 * 11 * 4];
    OK(graphics_capture(graphics, first, sizeof first));
    CHECK(solid(first, sizeof first, 0, 0));
    OK(canvas_to_image(offscreen, &art));
    uint32_t offscreen_color;
    OK(image_get_pixel(art, 4, 3, &offscreen_color));
    CHECK(offscreen_color == UINT32_C(0x4499aaff));
    if (!strcmp(SDL_GetCurrentVideoDriver(), "x11")) {
        OK(graphics_icon(graphics, art));
    }
    image_destroy(art);
    art = NULL;
    CHECK(graphics_capture(graphics, first, sizeof first - 1));
    OK(graphics_set_letterbox(graphics, UINT32_C(0x1a284aff)));
    OK(graphics_clear(graphics, UINT32_C(0x2b7ce5a9)));
    OK(graphics_present(graphics));
    OK(graphics_capture(graphics, first, sizeof first));
    CHECK(solid(first, sizeof first, UINT32_C(0x2b7ce5a9), 1));

    unsigned char pixels[64 * 64 * 4];
    // Exact source sampling assertions below use one destination pixel per logical pixel.
    OK(graphics_set_viewport(graphics, 64, 64, VIEWPORT_NONE));
    OK(draw_rect(graphics, (Rect){2, 2, 13, 10}, true, 1, UINT32_C(0xff0000ff)));
    OK(draw_rect(graphics, (Rect){20, 2, 12, 12}, false, 2, UINT32_C(0x00ff00ff)));
    OK(draw_triangle(graphics, (Vec2){36, 3}, (Vec2){52, 3}, (Vec2){36, 14}, true, 1, UINT32_MAX));
    OK(draw_triangle(graphics, (Vec2){38, 18}, (Vec2){56, 18}, (Vec2){38, 33}, false, 2, UINT32_C(0xff00ffff)));
    OK(draw_circle(graphics, (Vec2){10, 23}, 6, true, 1, UINT32_C(0x0000ffff)));
    OK(draw_circle(graphics, (Vec2){26, 23}, 6, false, 2, UINT32_C(0x00ffffff)));
    OK(draw_line(graphics, (Vec2){2, 38}, (Vec2){16, 38}, 3, UINT32_C(0xffff00ff)));
    OK(draw_pixel(graphics, (Vec2){4.7, 48.7}, UINT32_MAX));
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(pixel(pixels, 2, 2, UINT32_C(0xff0000ff), 0));
    CHECK(pixel(pixels, 15, 2, 0, 0));
    CHECK(pixel(pixels, 20, 2, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 24, 6, 0, 0));
    CHECK(pixel(pixels, 38, 5, UINT32_MAX, 0));
    CHECK(pixel(pixels, 38, 22, UINT32_C(0xff00ffff), 0));
    CHECK(pixel(pixels, 41, 21, 0, 0));
    CHECK(pixel(pixels, 10, 23, UINT32_C(0x0000ffff), 0));
    CHECK(pixel(pixels, 26, 23, 0, 0));
    CHECK(pixel(pixels, 31, 23, UINT32_C(0x00ffffff), 0));
    CHECK(pixel(pixels, 8, 38, UINT32_C(0xffff00ff), 0));
    CHECK(pixel(pixels, 16, 38, 0, 0));
    CHECK(pixel(pixels, 4, 48, UINT32_MAX, 0));
    CHECK(pixel(pixels, 5, 48, 0, 0));

    OK(draw_rect(graphics, (Rect){0, 0, 64, 64}, true, 1, UINT32_MAX));
    OK(graphics_clear(graphics, 0));
    OK(draw_rect(graphics, (Rect){4, 4, 4, 4}, true, 1, UINT32_C(0xff000080)));
    OK(draw_rect(graphics, (Rect){6, 6, 4, 4}, true, 1, UINT32_C(0x0000ff80)));
    for (size_t i = 0; i < 5500; ++i) {
        OK(draw_pixel(graphics, (Vec2){30, 30}, UINT32_C(0x007f00ff)));
    }
    OK(draw_pixel(graphics, (Vec2){31, 30}, UINT32_C(0x00ff00ff)));
    OK(graphics_present(graphics));
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(pixel(pixels, 0, 0, 0, 0));
    CHECK(pixel(pixels, 5, 5, UINT32_C(0xff000080), 0));
    CHECK(pixel(pixels, 7, 7, UINT32_C(0x5500aac0), 1));
    CHECK(pixel(pixels, 9, 9, UINT32_C(0x0000ff80), 0));
    CHECK(pixel(pixels, 30, 30, UINT32_C(0x007f00ff), 0));
    CHECK(pixel(pixels, 31, 30, UINT32_C(0x00ff00ff), 0));

    OK(graphics_clear(graphics, 0));
    OK(image_create(3, 1, UINT32_C(0xff0000ff), &art));
    OK(image_set_pixel(art, 1, 0, UINT32_C(0x00ff00ff)));
    OK(image_set_pixel(art, 2, 0, UINT32_C(0x0000ffff)));
    SpriteDraw sprite = {.position = {2, 2}, .scale = {2, 2}, .tint = UINT32_MAX};
    OK(graphics_blit_image(graphics, art, &sprite));
    OK(image_set_pixel(art, 0, 0, UINT32_C(0xff00ffff)));
    sprite.position = (Vec2){2, 6};
    OK(graphics_blit_image(graphics, art, &sprite));
    OK(image_slice(art, 1, 0, 1, 1, &art_slice));
    sprite.position = (Vec2){10, 2};
    sprite.scale = (Vec2){4, 4};
    sprite.linear = true;
    OK(graphics_blit_image(graphics, art_slice, &sprite));
    sprite.position = (Vec2){20, 4};
    sprite.scale = (Vec2){2, 2};
    sprite.rotation = 90;
    sprite.tint = UINT32_C(0xffffff80);
    OK(graphics_blit_image(graphics, art, &sprite));
    image_destroy(art_slice);
    art_slice = NULL;
    image_destroy(art);
    art = NULL;
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(pixel(pixels, 2, 2, UINT32_C(0xff0000ff), 0));
    CHECK(pixel(pixels, 4, 2, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 6, 2, UINT32_C(0x0000ffff), 0));
    CHECK(pixel(pixels, 2, 6, UINT32_C(0xff00ffff), 0));
    CHECK(pixel(pixels, 10, 2, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 13, 5, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 19, 4, UINT32_C(0xff00ff80), 1));
    CHECK(pixel(pixels, 19, 7, UINT32_C(0x00bf4080), 1));
    CHECK(pixel(pixels, 19, 9, UINT32_C(0x0000ff80), 1));

    OK(graphics_clear(graphics, 0));
    uint64_t batches = graphics_draw_count(graphics);
    uint32_t layer_colors[] = {UINT32_C(0xff000080), UINT32_C(0x00ff0080), UINT32_C(0xffccffff),
                               UINT32_C(0x2222ffff), UINT32_C(0x00ffffff)};
    SpriteDraw square = {.scale = {1, 1}, .tint = UINT32_MAX};
    for (size_t i = 0; i < 5; ++i) {
        OK(image_create(1, 1, 0, &layers[i]));
        OK(image_set_pixel(layers[i], 0, 0, layer_colors[i]));
        square.position = (Vec2){(double)i, 0};
        OK(graphics_blit_image(graphics, layers[i], &square));
    }
    square.position = (Vec2){16, 16};
    OK(graphics_blit_image(graphics, layers[0], &square));
    OK(graphics_blit_image(graphics, layers[1], &square));
    OK(graphics_blit_image(graphics, layers[0], &square));
    for (size_t i = 0; i < 5; ++i) {
        image_destroy(layers[i]);
        layers[i] = NULL;
    }
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(graphics_draw_count(graphics) == batches + 2);
    for (size_t i = 0; i < 5; ++i) {
        CHECK(pixel(pixels, i, 0, layer_colors[i], 0));
    }
    CHECK(pixel(pixels, 16, 16, UINT32_C(0xb64900e0), 1));

    CHECK(graphics_atlas_pages(graphics) == 0);
    RenderMetrics atlas_metrics = {0};
    graphics_render_metrics(graphics, &atlas_metrics);
    OK(graphics_clear(graphics, 0));
    OK(image_create(1000, 900, UINT32_C(0xc02030ff), &atlas_anchor));
    size_t atlas_pixels_size = 1100 * 600 * 4;
    atlas_pixels = calloc(atlas_pixels_size, 1);
    CHECK(atlas_pixels);
    memcpy(atlas_pixels, (uint8_t[]){255, 0, 0, 255, 0, 255, 0, 255}, 8);
    memcpy(atlas_pixels + 1100 * 4, (uint8_t[]){0, 0, 255, 255, 255, 255, 255, 255}, 8);
    OK(image_from_pixels(1100, 600, atlas_pixels, atlas_pixels_size, &atlas_pattern));
    free(atlas_pixels);
    atlas_pixels = NULL;
    SpriteDraw crop = {.position = {19, 18}, .region = {0, 0, 2, 2}, .has_region = true,
                       .scale = {1, 1}, .tint = UINT32_MAX};
    OK(graphics_blit_image(graphics, atlas_anchor, &crop));
    crop.position = (Vec2){22, 22};
    OK(graphics_blit_image(graphics, atlas_pattern, &crop));
    OK(image_create(1024, 1024, UINT32_C(0x6b391aff), &atlas_plug));
    crop.position = (Vec2){50, 40};
    OK(graphics_blit_image(graphics, atlas_plug, &crop));
    CHECK(graphics_atlas_pages(graphics) == 1);
    image_destroy(atlas_anchor);
    atlas_anchor = NULL;
    OK(image_create(1024, 1024, UINT32_C(0x33ee22ff), &atlas_extra));
    crop.position = (Vec2){28, 32};
    OK(graphics_blit_image(graphics, atlas_extra, &crop));
    OK(image_create(1000, 900, UINT32_C(0x4165d4ff), &atlas_queued));
    crop.position = (Vec2){31, 32};
    OK(graphics_blit_image(graphics, atlas_queued, &crop));
    CHECK(graphics_atlas_pages(graphics) == 2);
    uint64_t reclaims = graphics_atlas_reclaims(graphics);
    uint64_t uploads = atlas_metrics.texture_uploads;
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(graphics_atlas_reclaims(graphics) == reclaims + 1);
    CHECK(atlas_metrics.texture_uploads == uploads);
    CHECK(pixel(pixels, 19, 18, UINT32_C(0xc02030ff), 0));
    CHECK(pixel(pixels, 22, 22, UINT32_C(0xff0000ff), 0));
    CHECK(pixel(pixels, 23, 22, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 22, 23, UINT32_C(0x0000ffff), 0));
    CHECK(pixel(pixels, 23, 23, UINT32_MAX, 0));
    CHECK(pixel(pixels, 29, 33, UINT32_C(0x33ee22ff), 0));
    CHECK(pixel(pixels, 32, 33, UINT32_C(0x4165d4ff), 0));

    OK(graphics_clear(graphics, 0));
    crop.position = (Vec2){22, 22};
    OK(graphics_blit_image(graphics, atlas_pattern, &crop));
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    uint64_t switches = atlas_metrics.texture_switches;
    OK(image_create(1000, 900, UINT32_C(0xd88240ff), &atlas_replacement));
    crop.position = (Vec2){19, 18};
    OK(graphics_blit_image(graphics, atlas_replacement, &crop));
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(graphics_atlas_pages(graphics) == 2);
    CHECK(atlas_metrics.texture_uploads == uploads + 1);
    CHECK(atlas_metrics.texture_switches == switches);
    OK(image_slice(atlas_pattern, 0, 0, 2, 2, &atlas_slice));
    SpriteDraw linear_slice = {.position = {24, 20}, .scale = {2, 2}, .tint = UINT32_MAX, .linear = true};
    OK(graphics_blit_image(graphics, atlas_slice, &linear_slice));
    CHECK(atlas_metrics.texture_uploads == uploads + 1);
    image_destroy(atlas_slice);
    atlas_slice = NULL;
    crop.position = (Vec2){31, 26};
    OK(graphics_blit_image(graphics, atlas_pattern, &crop));
    OK(image_set_pixel(atlas_pattern, 0, 0, UINT32_C(0xff00ffff)));
    crop.position = (Vec2){34, 26};
    OK(graphics_blit_image(graphics, atlas_pattern, &crop));
    OK(image_set_pixel(atlas_pattern, 1, 0, UINT32_C(0xcd7103ff)));
    crop.position = (Vec2){37, 26};
    OK(graphics_blit_image(graphics, atlas_pattern, &crop));
    image_destroy(atlas_pattern);
    atlas_pattern = NULL;
    image_destroy(atlas_extra);
    atlas_extra = NULL;
    image_destroy(atlas_plug);
    atlas_plug = NULL;
    image_destroy(atlas_replacement);
    atlas_replacement = NULL;
    image_destroy(atlas_queued);
    atlas_queued = NULL;
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(pixel(pixels, 19, 18, UINT32_C(0xd88240ff), 0));
    CHECK(pixel(pixels, 24, 20, UINT32_C(0xff0000ff), 0));
    CHECK(pixel(pixels, 27, 20, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 24, 23, UINT32_C(0x0000ffff), 0));
    CHECK(pixel(pixels, 27, 23, UINT32_MAX, 0));
    CHECK(pixel(pixels, 31, 26, UINT32_C(0xff0000ff), 0));
    CHECK(pixel(pixels, 34, 26, UINT32_C(0xff00ffff), 0));
    CHECK(pixel(pixels, 35, 26, UINT32_C(0x00ff00ff), 0));
    CHECK(pixel(pixels, 38, 26, UINT32_C(0xcd7103ff), 0));
    CHECK(pixel(pixels, 32, 26, UINT32_C(0x00ff00ff), 0));
    CHECK(graphics_atlas_pages(graphics) == 0);

    OK(graphics_clear(graphics, 0));
    for (size_t i = 0; i < sizeof atlas_growth / sizeof *atlas_growth; ++i) {
        OK(image_create(1024, 1024, UINT32_C(0x606baaff), &atlas_growth[i]));
        crop.position = (Vec2){(double)(i * 2), 8};
        OK(graphics_blit_image(graphics, atlas_growth[i], &crop));
    }
    CHECK(graphics_atlas_pages(graphics) == sizeof atlas_growth / sizeof *atlas_growth);
    for (size_t i = 0; i < sizeof atlas_growth / sizeof *atlas_growth; ++i) {
        image_destroy(atlas_growth[i]);
        atlas_growth[i] = NULL;
    }
    OK(graphics_capture(graphics, pixels, sizeof pixels));
    CHECK(pixel(pixels, 16, 8, UINT32_C(0x606baaff), 0));
    CHECK(graphics_atlas_pages(graphics) == 0);
    graphics_render_metrics(graphics, NULL);
    OK(graphics_set_viewport(graphics, 17, 11, VIEWPORT_PIXEL_PERFECT));

    Viewport viewport;
    Vec2 size;
    OK(graphics_window_size(graphics, false, &size));
    CHECK(size.x == 160 && size.y == 120);
    OK(graphics_viewport(graphics, &viewport));
    CHECK(viewport.logical_width == 17 && viewport.logical_height == 11);
    CHECK(viewport.scale.x == viewport.scale.y && viewport.scale.x == floor(viewport.scale.x));
    uint32_t monitor = graphics_monitor(graphics);
    SDL_Rect monitor_bounds;
    CHECK(monitor && SDL_GetDisplayBounds(monitor, &monitor_bounds));
    CHECK(graphics_set_monitor(graphics, UINT32_MAX));
    OK(graphics_set_title(graphics, "Blit graphics resize test"));
    OK(graphics_set_size_limit(graphics, false, 64, 64));
    OK(graphics_set_size_limit(graphics, true, 512, 512));
    OK(graphics_resize(graphics, 180, 128));
    CHECK(graphics_set_viewport(graphics, 0, 32, VIEWPORT_FILL));
    OK(graphics_set_viewport(graphics, 35, 8, VIEWPORT_FILL));
    OK(graphics_set_fps_cap(graphics, 60));
    CHECK(graphics_frame_interval(graphics) == UINT64_C(16666667));
    CHECK(graphics_set_fps_cap(graphics, 1001));
    OK(graphics_set_fps_cap(graphics, 0));
    CHECK(!graphics_frame_interval(graphics));

    unsigned char second[35 * 8 * 4];
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t color = UINT32_C(0x892d70ff) + (i << 16);
        OK(graphics_poll(graphics, NULL, NULL, &open));
        CHECK(open);
        OK(graphics_clear(graphics, color));
        OK(graphics_present(graphics));
        OK(graphics_capture(graphics, second, sizeof second));
        CHECK(solid(second, sizeof second, color, 0));
    }
    OK(graphics_clear(graphics, UINT32_C(0x12345678)));
    int count;
    SDL_Window **windows = SDL_GetWindows(&count);
    CHECK(windows && count == 1);
    SDL_WindowID id = SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    CHECK(input_create(&input));
    SDL_Event finger = {.tfinger = {.type = SDL_EVENT_FINGER_DOWN, .touchID = 11, .fingerID = 23, .windowID = id,
                                    .x = 0.5f, .y = 0.5f, .pressure = 0.75f}};
    CHECK(SDL_PushEvent(&finger));
    OK(graphics_poll(graphics, input, NULL, &open));
    CHECK(open && input_touch_count(input) == 1);
    InputTouch touch = input_touch_at(input, 0);
    CHECK(touch.kind == INPUT_TOUCH_DOWN && fabs(touch.position.x - 17.5) < 0.001 && fabs(touch.position.y - 4) < 0.001);
    SDL_Event close = {.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = id}};
    CHECK(SDL_PushEvent(&close));
    OK(graphics_poll(graphics, input, NULL, &open));
    CHECK(!open && !graphics_is_open(graphics));
    size_t changes;
    const InputTouch *touch_events = input_touch_changes(input, &changes);
    CHECK(input_touch_count(input) == 0 && changes == 1 && touch_events[0].kind == INPUT_TOUCH_CANCEL &&
          touch_events[0].id == touch.id);
    CHECK(graphics_present(graphics));
    CHECK(graphics_open(&graphics, &config, error, sizeof error));
    OK(graphics_capture(graphics, first, sizeof first));
    CHECK(solid(first, sizeof first, 0, 0));
    CHECK(light_intersections());
    CHECK(ninepatch_rendering(&graphics));
    CHECK(sprite_visibility(&graphics));
    CHECK(mixed_filter_sizes(&graphics));
    CHECK(clip_regions());
    CHECK(feathered_rectangles());
    CHECK(rectangle_clips(&graphics));
    CHECK(quad_projection(&graphics));
    CHECK(paired_mappings(&graphics));
    status = 0;

done:
    input_destroy(input);
    free(atlas_pixels);
    image_destroy(atlas_anchor);
    image_destroy(atlas_pattern);
    image_destroy(atlas_plug);
    image_destroy(atlas_extra);
    image_destroy(atlas_slice);
    image_destroy(atlas_replacement);
    image_destroy(atlas_queued);
    for (size_t i = 0; i < sizeof atlas_growth / sizeof *atlas_growth; ++i) {
        image_destroy(atlas_growth[i]);
    }
    for (size_t i = 0; i < 5; ++i) {
        image_destroy(layers[i]);
    }
    image_destroy(art_slice);
    image_destroy(art);
    canvas_destroy(offscreen);
    graphics_destroy(graphics);
    return status;
}
