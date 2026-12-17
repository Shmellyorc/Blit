#ifndef BLIT_TEXT_LAYOUT_H
#define BLIT_TEXT_LAYOUT_H

#include "font.h"

typedef struct {
    uint32_t start;
    uint32_t color;
    bool inherited;
} TextColorRun;

typedef struct {
    uint32_t position;
    bool previous_cr;
    TextColorRun last;
} TextColorCursor;

bool text_color_run(TextColorCursor *cursor, Text chunk, TextColorRun *style, bool *changed);

typedef enum { TEXT_ALIGN_LEFT, TEXT_ALIGN_CENTER, TEXT_ALIGN_RIGHT, TEXT_ALIGN_COUNT } TextAlign;
typedef enum { TEXT_DIRECTION_AUTO, TEXT_DIRECTION_LTR, TEXT_DIRECTION_RTL, TEXT_DIRECTION_COUNT } TextDirection;

typedef struct {
    double size;
    double wrap;
    double spacing;
    double line_spacing;
    TextAlign align;
    TextDirection direction;
} TextLayoutOptions;

typedef struct {
    FontBacking *face;
    uint32_t index;
    uint32_t cluster;
    uint32_t through;
    bool rtl;
    double x;
    double y;
    double advance;
} TextGlyph;

typedef struct {
    TextGlyph *glyphs;
    size_t count;
    size_t capacity;
    double width;
    double height;
    double size;
    double ascent;
    double line_height;
} TextLayout;

const char *text_layout(const Font *font, Text input, const TextLayoutOptions *options, TextLayout *result);
void text_layout_destroy(TextLayout *layout);

#endif
