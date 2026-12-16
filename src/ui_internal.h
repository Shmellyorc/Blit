#ifndef BLIT_UI_INTERNAL_H
#define BLIT_UI_INTERNAL_H

#include "ui.h"

typedef struct {
    UiNode *node;
    size_t index;
} UiPaintChild;

typedef struct {
    Image *images[UI_SKIN_COUNT];
    union {
        UiInsets borders;
        NinepatchValue patch;
    };
    bool defined;
    bool has_patch;
} UiSkin;

typedef struct UiPartRule {
    struct UiPartRule *next;
    Image *image;
    NinepatchValue patch;
    uint32_t color;
    UiPart part;
    UiPartState state;
    Text variation;
} UiPartRule;

typedef struct UiNodeOverrides {
    UiPartRule *rules;
    Text variation;
    UiLayoutOptions layout;
    bool has_layout;
} UiNodeOverrides;

struct UiNode {
    UiNode *parent;
    UiNode **children;
    size_t child_count;
    size_t child_capacity;
    UiPaintChild *paint;
    size_t paint_capacity;
    Text name;
    Text text;
    TextColorRun *text_colors;
    size_t text_color_count;
    Text composition;
    Font *font;
#ifdef BLIT_ENABLE_LOCALE
    LocaleBinding *localization;
    Font *locale_font;
    TextDirection locale_direction;
#endif
    const Font *measured_font;
    TextLayout glyphs;
    union {
        TextLayout composition_glyphs;
        Vec2 measured_offer; // Responsive containers never shape composition text.
    };
    double measured_size;
    double *columns;
    double *rows;
    size_t columns_capacity;
    size_t rows_capacity;
    size_t visible_children;
    UiStyle authored_style;
    UiStyle style;
    unsigned style_overrides;
    UiTheme theme;
    UiTheme themed_colors;
    UiThemeResource *theme_resource;
    UiNode *theme_previous;
    UiNode *theme_next;
    const Font *themed_font;
    const UiSkin *themed_skin;
    UiNodeOverrides *node_overrides;
    UiSkin skin;
    TextAlign themed_alignment;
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
    uint16_t responsive_children;
    bool measure_dirty;
    bool arrange_dirty;
    bool paint_dirty;
    bool has_background;
    bool has_themed_alignment;
    bool has_text_alignment;
    bool has_themed_parts;
    bool responsive_layout;
};

static inline const UiLayoutOptions *ui_layout_override(const UiNode *node)
{
    const UiNodeOverrides *overrides = node->node_overrides;
    return overrides && overrides->has_layout ? &overrides->layout : NULL;
}

static inline bool ui_wraps(UiKind kind)
{
    return kind == UI_FLOWPANEL || kind == UI_HFLOW || kind == UI_VFLOW;
}

static inline bool ui_split_kind(UiKind kind)
{
    return kind >= UI_SPLITPANEL && kind <= UI_VSPLIT;
}

bool ui_valid_style(UiStyle style);
bool ui_valid_insets(UiInsets insets);
void ui_dirty(UiNode *node, bool measure);
void ui_refresh_appearance(UiNode *node);
void ui_refresh_theme_tree(UiNode *node);
void ui_unlink_theme(UiNode *node);
void ui_merge_colors(UiTheme *target, const UiTheme *source, unsigned fields);
void ui_destroy_skin(UiSkin *skin);
const char *ui_replace_skin(UiSkin *skin, const UiSkinSpec *spec);
const UiSkin *ui_effective_skin(const UiNode *node);
const UiPartRule *ui_part_rule(const UiNode *node, UiPart part, UiPartState state, UiPartState fallback);
void ui_destroy_node_overrides(UiNodeOverrides *style);
TextAlign ui_text_alignment(const UiNode *node);
bool ui_paint_order(UiNode *node);
Rect ui_content_bounds(const UiNode *node);
Rect ui_split_divider(const UiNode *node);
bool ui_split_horizontal(const UiNode *node);
Vec2 ui_text_origin(const UiNode *node);
Rect ui_intersection(Rect first, Rect second);
bool ui_contains_point(Rect area, Vec2 point);

#endif
