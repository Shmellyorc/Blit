#ifndef BLIT_TEXT_DRAW_H
#define BLIT_TEXT_DRAW_H

#include "graphics.h"
#include "text_layout.h"

const char *text_draw_glyph(Graphics *graphics, const TextGlyph *placement, double size,
                            Vec2 origin, uint32_t color, double stroke, bool sdf);
const char *text_draw_layout_clipped(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color,
                                     const Rect *clip);
const char *text_draw_layout(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color);
const char *text_draw_styled(Graphics *graphics, const TextLayout *layout, Vec2 origin, uint32_t color,
                            const TextColorRun *runs, size_t count, uint32_t tint, uint64_t visible, double stroke, bool sdf);

#endif
