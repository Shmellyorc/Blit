#include "text_draw.h"
#include "font_internal.h"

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
