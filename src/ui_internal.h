#ifndef BLIT_UI_INTERNAL_H
#define BLIT_UI_INTERNAL_H

#include "ui.h"

typedef struct {
    UiNode *node;
    size_t index;
} UiPaintChild;

struct UiNode {
    UiNode *parent;
    UiNode **children;
    size_t child_count;
    size_t child_capacity;
    UiPaintChild *paint;
    size_t paint_capacity;
    Text name;
    Text text;
    Text composition;
    Font *font;
#ifdef BLIT_ENABLE_LOCALE
    LocaleBinding *localization;
    Font *locale_font;
    TextDirection locale_direction;
#endif
    const Font *measured_font;
    TextLayout glyphs;
    TextLayout composition_glyphs;
    double measured_size;
    double *columns;
    double *rows;
    size_t columns_capacity;
    size_t rows_capacity;
    size_t visible_children;
    UiStyle style;
    UiTheme theme;
    Image *skin[UI_SKIN_COUNT];
    UiInsets borders;
    TextLayoutOptions text_style;
    UiRange range;
    Text *choices;
    size_t choice_count;
    size_t caret;
    size_t selection;
    uint32_t tint;
    uint32_t background;
    Rect bounds;
    Vec2 measured;
    Vec2 content;
    Vec2 scroll;
    Vec2 text_scroll;
    ObjectHandle handle;
    ObjectHandle signals[UI_EVENT_COUNT];
    UiKind kind;
    bool measure_dirty;
    bool arrange_dirty;
    bool paint_dirty;
    bool has_background;
};

void ui_dirty(UiNode *node, bool measure);
bool ui_paint_order(UiNode *node);
Rect ui_content_bounds(const UiNode *node);
Vec2 ui_text_origin(const UiNode *node);
Rect ui_intersection(Rect first, Rect second);
bool ui_contains_point(Rect area, Vec2 point);

#endif
