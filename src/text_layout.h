#ifndef BLIT_TEXT_LAYOUT_H
#define BLIT_TEXT_LAYOUT_H

#include "font.h"
#include "value.h"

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

typedef enum {
    TEXT_ALIGN_TOP_LEFT, TEXT_ALIGN_TOP_CENTER, TEXT_ALIGN_TOP_RIGHT,
    TEXT_ALIGN_CENTER_LEFT, TEXT_ALIGN_CENTER, TEXT_ALIGN_CENTER_RIGHT,
    TEXT_ALIGN_BOTTOM_LEFT, TEXT_ALIGN_BOTTOM_CENTER, TEXT_ALIGN_BOTTOM_RIGHT, TEXT_ALIGN_COUNT,
} TextAlign;
typedef enum { TEXT_DIRECTION_AUTO, TEXT_DIRECTION_LTR, TEXT_DIRECTION_RTL, TEXT_DIRECTION_COUNT } TextDirection;

typedef struct {
    double size;
    double width;
    double height;
    bool bounded;
    bool legacy;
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
    bool bottom_relative;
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
    double offset_y;
    double ascent;
    double line_height;
} TextLayout;

typedef struct {
    Vec2 position;
    uint32_t offset;
    bool leading;
    bool paragraph_rtl;
    // The byte length belongs to the logical break. The edge is its paint position.
    uint8_t break_bytes;
    bool break_edge;
} TextCaretStop;

typedef struct {
    TextCaretStop *stops;
    size_t count;
    size_t capacity;
} TextCaretMap;

const char *text_layout(const Font *font, Text input, const TextLayoutOptions *options, TextLayout *result);
// The result borrows scratch or the font store's last layout until the next
// display layout or font change. Always destroy scratch after using the result.
const char *text_display_layout(const Font *font, Text input, const TextLayoutOptions *options,
                                TextLayout *scratch, const TextLayout **result);
// Same lifetime as text_display_layout. Adjust the reveal to a complete grapheme.
const char *text_display_reveal(const Font *font, Text input, const TextLayoutOptions *options,
                                TextLayout *scratch, const TextLayout **result, int64_t *visible);
void text_layout_forget(const Font *font);
// Adjust the visible character count to the last complete grapheme.
const char *text_reveal_layout(const Font *font, Text input, const TextLayoutOptions *options,
                               TextLayout *result, int64_t *visible);
const char *text_edit_layout(const Font *font, Text input, const TextLayoutOptions *options,
                            TextLayout *result, TextCaretMap *carets);
const char *text_grapheme_step(Text text, size_t offset, bool forward, size_t *result);
const char *text_grapheme_snap(Text text, size_t offset, size_t *result);
void text_layout_destroy(TextLayout *layout);
void text_caret_map_destroy(TextCaretMap *carets);

#endif
