#include "text_draw.h"
#include "font_internal.h"
#include "game_value.h"

const char *text_draw_glyph(Graphics *graphics, const TextGlyph *placement, double size,
                            Vec2 origin, uint32_t color, double stroke, bool sdf)
{
    FontGlyph glyph;
    bool distance_field = sdf && font_can_use_sdf(placement->face);
    const char *failure = font_glyph(placement->face, placement->index, size, stroke, distance_field, &glyph);
    if (failure || !glyph.image) {
        return failure;
    }
    SpriteDraw drawing = {
        .position = {origin.x + placement->x + glyph.left, origin.y + placement->y - glyph.top},
        .scale = {glyph.scale, glyph.scale}, .tint = color,
        .linear = distance_field || glyph.scale != 1, .distance_field = distance_field,
    };
    return graphics_blit_image(graphics, glyph.image, &drawing);
}

const char *text_draw_layout(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color)
{
    const char *failure = NULL;
    if (color & 255) {
        for (size_t i = 0; i < layout->count && !failure; ++i) {
            failure = text_draw_glyph(graphics, layout->glyphs + i, layout->size, origin, color, 0, false);
        }
    }
    return failure;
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
                            const TextColorRun *runs, size_t count, uint32_t tint, uint64_t visible, double stroke, bool sdf)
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
        if (tint != UINT32_MAX) {
            paint = color_multiply(tint, paint);
        }
        const char *failure = text_draw_glyph(graphics, glyph, layout->size, origin, paint, stroke, sdf);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}
