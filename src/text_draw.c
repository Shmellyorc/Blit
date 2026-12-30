#include "text_draw.h"
#include "font_internal.h"

#include <math.h>

static const char *draw_glyph(Graphics *graphics, const TextGlyph *placement, double size,
                              Vec2 origin, uint32_t color, double stroke, bool sdf, bool shadow, const Rect *clip)
{
    FontGlyph glyph;
    bool distance_field = sdf && font_can_use_sdf(placement->face);
    bool snap = !placement->face->face && !graphics_target_linear(graphics);
    const char *failure = font_glyph(placement->face, placement->index, size, stroke, distance_field,
                                     snap && stroke > 0, shadow && (color >> 8), &glyph);
    if (failure || !glyph.image) {
        return failure;
    }
    // Combine the row offset and bearing before adding the bottom anchor.
    // Rounding an intermediate baseline can move a half-pixel tie up a row.
    double y = placement->bottom_relative ? origin.y + (placement->y - glyph.top)
                                          : origin.y + placement->y - glyph.top;
    SpriteDraw drawing = {
        .position = {origin.x + placement->x + glyph.left, y},
        .scale = {glyph.scale, glyph.scale}, .tint = color,
        .linear = distance_field || (placement->face->face && glyph.scale != 1),
        .has_filter = placement->face->face != NULL, .distance_field = distance_field, .glyph = true,
    };
    if (snap) {
        // Align the glyph before offsetting the mask so every stroke shares the fill's sample grid.
        drawing.position = graphics_align_to_raster(graphics, drawing.position);
    }
    double border = glyph.padding * glyph.scale;
    drawing.position.x -= border;
    drawing.position.y -= border;
    if (clip) {
        ImageView image = image_view(glyph.image);
        Vec2 at = drawing.position;
        double left = fmax(0, (clip->x - at.x) / glyph.scale);
        double top = fmax(0, (clip->y - at.y) / glyph.scale);
        double right = fmin(image.width, (clip->x + clip->width - at.x) / glyph.scale);
        double bottom = fmin(image.height, (clip->y + clip->height - at.y) / glyph.scale);
        if (right <= left || bottom <= top) return NULL;
        if (left > 0 || top > 0 || right < image.width || bottom < image.height) {
            drawing.position = (Vec2){at.x + left * glyph.scale, at.y + top * glyph.scale};
            drawing.region = (Rect){left, top, right - left, bottom - top};
            drawing.has_region = true;
        }
    }
    return graphics_blit_image(graphics, glyph.image, &drawing);
}

const char *text_draw_glyph(Graphics *graphics, const TextGlyph *placement, double size,
                            Vec2 origin, uint32_t color, double stroke, bool sdf)
{
    return draw_glyph(graphics, placement, size, origin, color, stroke, sdf, false, NULL);
}

const char *text_draw_layout_clipped(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color,
                                     const Rect *clip)
{
    const char *failure = NULL;
    if (color & 255) {
        for (size_t i = 0; i < layout->count && !failure; ++i) {
            failure = draw_glyph(graphics, layout->glyphs + i, layout->size, origin, color, 0, false, false, clip);
        }
    }
    return failure;
}

const char *text_draw_layout(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color)
{
    return text_draw_layout_clipped(graphics, layout, origin, color, NULL);
}

static uint32_t span_color(const TextColorRun *runs, size_t count, uint32_t cluster, uint32_t fallback)
{
    size_t first = 0, end = count;
    while (first < end) {
        size_t middle = first + (end - first) / 2;
        if (runs[middle].start <= cluster) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }
    return first && !runs[first - 1].inherited ? runs[first - 1].color : fallback;
}

const char *text_draw_styled(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color,
                            const TextColorRun *runs, size_t count, bool shadow, uint64_t visible, double stroke, bool sdf)
{
    if (!(color & 255u) && !count) {
        return NULL;
    }
    for (size_t i = 0; i < layout->count; ++i) {
        const TextGlyph *glyph = layout->glyphs + i;
        if (glyph->through > visible) {
            continue;
        }
        uint32_t paint = span_color(runs, count, glyph->cluster, color);
        const char *failure = draw_glyph(graphics, glyph, layout->size, origin, paint, stroke, sdf, shadow, NULL);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}
