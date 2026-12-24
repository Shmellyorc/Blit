#ifndef BLIT_UI_H
#define BLIT_UI_H

#include "graphics.h"
#include "text_layout.h"
#include "value.h"

typedef struct UiNode UiNode;
typedef struct Animator Animator;
typedef struct UiThemeResource UiThemeResource;
typedef struct UiPreparedBlueprint UiPreparedBlueprint;
typedef struct UiItemTemplate UiItemTemplate;
#ifdef BLIT_ENABLE_LOCALE
typedef struct LocaleBinding LocaleBinding;

typedef struct {
    Text text;
    Font *font;
    TextDirection direction;
    bool replace_text;
} UiLocaleUpdate;

const LocaleBinding *ui_localization(const UiNode *node);
void ui_set_localization(UiNode *node, LocaleBinding *binding);
const char *ui_prepare_locale(const UiNode *node, Text text, const Font *font, TextDirection direction, UiLocaleUpdate *update);
void ui_commit_locale(UiNode *node, UiLocaleUpdate *update);
void ui_discard_locale(UiLocaleUpdate *update);
#endif

typedef enum {
    UI_PANEL, UI_STACK, UI_HBOX, UI_VBOX, UI_GRID, UI_ANCHOR, UI_CENTER, UI_PADDING, UI_SCROLL, UI_LISTVIEW,
    UI_LABEL, UI_IMAGE, UI_BUTTON, UI_TEXTUREBUTTON, UI_CHECKBOX, UI_SLIDER, UI_PROGRESSBAR,
    UI_TEXTBOX, UI_TEXTAREA, UI_OPTIONBUTTON, UI_NINEPATCH, UI_CUSTOM, UI_ALL,
    UI_STACKPANEL, UI_FLOWPANEL, UI_HFLOW, UI_VFLOW, UI_ASPECTRATIOPANEL,
    UI_SPLITPANEL, UI_HSPLIT, UI_VSPLIT, UI_TABPANEL, UI_FOLDPANEL, UI_CANVASVIEW,
    UI_TOGGLESWITCH, UI_HSLIDER, UI_VSLIDER, UI_SCROLLBAR, UI_HSCROLLBAR, UI_VSCROLLBAR,
    UI_SEPARATOR, UI_HSEPARATOR, UI_VSEPARATOR, UI_SPINBOX, UI_MENUBUTTON, UI_COLORPICKER, UI_COLORPICKERBUTTON, UI_GRIDVIEW, UI_TREEVIEW, UI_POPUP, UI_DIALOG, UI_WINDOW,
    UI_POPUPMENU, UI_MENUBAR, UI_MENUITEM, UI_FILEDIALOG, UI_TOOLTIP, UI_ANIMATEDIMAGE, UI_CONTROL_COUNT,
} UiKind;

typedef enum { UI_START, UI_MIDDLE, UI_END, UI_STRETCH, UI_ALIGN_UNSET } UiAlign;
enum { UI_ALIGN_COUNT = UI_ALIGN_UNSET };
typedef enum { UI_AXIS_HORIZONTAL, UI_AXIS_VERTICAL, UI_AXIS_COUNT } UiAxis;
typedef enum {
    UI_IMAGE_STRETCH, UI_IMAGE_FIT, UI_IMAGE_COVER, UI_IMAGE_CENTER, UI_IMAGE_TILE, UI_IMAGE_MODE_COUNT,
} UiImageMode;

static inline bool ui_scroll_viewport(UiKind kind)
{
    return kind == UI_SCROLL || kind == UI_LISTVIEW || kind == UI_POPUPMENU;
}

static inline bool ui_scrollbar_kind(UiKind kind)
{
    return kind >= UI_SCROLLBAR && kind <= UI_VSCROLLBAR;
}

static inline bool ui_slider_kind(UiKind kind)
{
    return kind == UI_SLIDER || kind == UI_HSLIDER || kind == UI_VSLIDER;
}

static inline bool ui_range_kind(UiKind kind)
{
    return ui_slider_kind(kind) || ui_scrollbar_kind(kind) || kind == UI_PROGRESSBAR || kind == UI_SPINBOX;
}

static inline bool ui_separator_kind(UiKind kind)
{
    return kind >= UI_SEPARATOR && kind <= UI_VSEPARATOR;
}

static inline bool ui_boolean_kind(UiKind kind)
{
    return kind == UI_CHECKBOX || kind == UI_TOGGLESWITCH;
}

typedef struct {
    UiAxis axis;
    bool reversed;
    bool arrows;
    double page;
} UiRangeStyle;

typedef struct {
    Vec2 maximum;
    Vec2 weight;
    UiAxis axis;
    double ratio;
    double split;
} UiLayoutOptions;

typedef struct {
    double left;
    double top;
    double right;
    double bottom;
} UiInsets;

typedef enum { UI_PICKER_RGBA255, UI_PICKER_RGBA1, UI_PICKER_HSV, UI_PICKER_HSL, UI_PICKER_MODE_COUNT } UiPickerMode;

typedef struct {
    Vec2 size;
    Vec2 minimum;
    Vec2 offset;
    Vec2 anchor;
    Vec2 shadow_offset;
    uint32_t shadow_color;
    UiInsets padding;
    UiInsets margin;
    double spacing;
    double font_size;
    UiAlign horizontal;
    UiAlign vertical;
    UiAlign child_horizontal;
    UiAlign child_vertical;
    UiAlign text_valign;
    int columns;
    int layer;
    bool visible;
    bool enabled;
    bool clip;
} UiStyle;

enum {
    UI_STYLE_SIZE = 1u << 0, UI_STYLE_MINIMUM = 1u << 1, UI_STYLE_PADDING = 1u << 2,
    UI_STYLE_MARGIN = 1u << 3, UI_STYLE_SPACING = 1u << 4, UI_STYLE_HORIZONTAL = 1u << 5,
    UI_STYLE_VERTICAL = 1u << 6, UI_STYLE_FONT_SIZE = 1u << 7,
    UI_STYLE_CHILD_HORIZONTAL = 1u << 8, UI_STYLE_CHILD_VERTICAL = 1u << 9,
    UI_STYLE_TEXT_VALIGN = 1u << 10,
    UI_STYLE_SHADOW_COLOR = 1u << 11, UI_STYLE_SHADOW_OFFSET = 1u << 12,
    UI_STYLE_FIELDS = (UI_STYLE_SHADOW_OFFSET << 1) - 1,
};

enum { UI_CHILD_LIMIT = 4096, UI_DEPTH_LIMIT = 64 };

typedef enum {
    UI_TEXT_COLOR, UI_SURFACE_COLOR, UI_HOVER_COLOR, UI_PRESSED_COLOR,
    UI_DISABLED_COLOR, UI_ACCENT_COLOR, UI_FOCUS_COLOR, UI_BACKGROUND_COLOR, UI_COLOR_COUNT,
} UiThemeColor;

typedef struct {
    uint32_t colors[UI_COLOR_COUNT];
    unsigned defined;
} UiTheme;

typedef enum { UI_NORMAL, UI_HOVERED, UI_PRESSED, UI_DISABLED, UI_FOCUSED, UI_SKIN_COUNT } UiSkinState;
/* Theme assets store part IDs. Append new parts before UI_PART_COUNT. */
typedef enum {
    UI_PART_BACKGROUND, UI_PART_FOCUS, UI_PART_INDICATOR, UI_PART_TRACK, UI_PART_FILL, UI_PART_THUMB,
    UI_PART_ARROW, UI_PART_SELECTION, UI_PART_CARET, UI_PART_COMPOSITION, UI_PART_DIVIDER,
    UI_PART_TAB, UI_PART_PAGE, UI_PART_FOLD_HEADER, UI_PART_CANVAS, UI_PART_INCREMENT, UI_PART_DECREMENT,
    UI_PART_POPUP, UI_PART_ITEM, UI_PART_SWATCH, UI_PART_EXPANDER, UI_PART_BACKDROP, UI_PART_TITLE_BAR, UI_PART_CLOSE,
    UI_PART_RESIZE, UI_PART_SUBMENU, UI_PART_DROP_INDICATOR, UI_PART_CONNECTOR, UI_PART_HANDLE, UI_PART_SWATCH_COLOR,
    UI_PART_FRAME, UI_PART_COUNT,
} UiPart;
typedef enum {
    UI_PART_NORMAL, UI_PART_HOVERED, UI_PART_PRESSED, UI_PART_DISABLED, UI_PART_FOCUSED,
    UI_PART_SELECTED, UI_PART_CHECKED, UI_PART_UNCHECKED, UI_PART_DRAG_ACCEPTED, UI_PART_DRAG_REJECTED,
    UI_PART_STATE_COUNT,
} UiPartState;

typedef struct {
    const Image *image;
    const NinepatchValue *patch;
    uint32_t color;
} UiPartPaint;
typedef enum {
    UI_EVENT_PRESSED, UI_EVENT_CHANGED, UI_EVENT_SUBMITTED, UI_EVENT_FOCUSED, UI_EVENT_BLURRED,
    UI_EVENT_ACTIVATED, UI_EVENT_EXPANSION_CHANGED, UI_EVENT_DRAG_STARTED, UI_EVENT_DRAG_ENTERED,
    UI_EVENT_DRAG_EXITED, UI_EVENT_DRAG_ENDED, UI_EVENT_ANIMATION_FINISHED, UI_EVENT_COUNT,
} UiEvent;

typedef struct {
    Value get_data;
    Value can_drop;
    Value on_drop;
    Value preview;
    uint64_t expand_delay;
    bool hide_preview;
    bool expand_on_hover;
} UiDragCallbacks;

typedef struct {
    const Image *images[UI_SKIN_COUNT];
    UiInsets borders;
    const NinepatchValue *patch;
} UiSkinSpec;

typedef struct {
    UiStyle style;
    unsigned fields;
    const Font *font;
    TextLayoutOptions text;
    unsigned text_fields;
    bool set_font;
} UiThemeStyle;

enum {
    UI_TEXT_ALIGN = 1u << 0, UI_TEXT_WRAP = 1u << 1, UI_TEXT_SPACING = 1u << 2,
    UI_TEXT_LINE_SPACING = 1u << 3, UI_TEXT_DIRECTION = 1u << 4,
    UI_TEXT_FIELDS = (1u << 5) - 1,
};

typedef struct {
    double minimum;
    double maximum;
    double step;
    double value;
} UiRange;

UiStyle ui_default_style(UiKind kind);
const char *ui_create(UiKind kind, Text name, Text text, UiStyle style, unsigned fields, UiNode **result);
void ui_destroy(UiNode *node);
void ui_set_handle(UiNode *node, ObjectHandle handle);
ObjectHandle ui_handle(const UiNode *node);
UiKind ui_kind(const UiNode *node);
const UiNode *ui_parent(const UiNode *node);
Animator *ui_animator(const UiNode *node);
ObjectHandle ui_animator_handle(const UiNode *node);
const char *ui_bind_animator(UiNode *node, Animator *player, ObjectHandle handle);
UiNode *ui_child(const UiNode *node, size_t index);
size_t ui_child_count(const UiNode *node);
size_t ui_public_child_count(const UiNode *node);
UiNode *ui_public_child(const UiNode *node, size_t index);
size_t ui_private_child_count(const UiNode *node);
bool ui_is_private_child(const UiNode *node);
bool ui_is_container(const UiNode *node);
bool ui_is_text_control(const UiNode *node);
bool ui_can_focus(const UiNode *node);
bool ui_event_supported(UiKind kind, UiEvent event);
bool ui_event(Text name, UiEvent *result);
Text ui_event_name(size_t index);
void ui_set_signal(UiNode *node, UiEvent event, ObjectHandle handle);
bool ui_prepare_signal(UiNode *node, UiEvent event);
ObjectHandle ui_signal(const UiNode *node, UiEvent event);
bool ui_accepts_child(const UiNode *parent, const UiNode *child);
size_t ui_child_limit(const UiNode *node);
bool ui_reserve_children(UiNode *parent, size_t count);
void ui_attach(UiNode *parent, UiNode *child);
void ui_attach_private(UiNode *parent, UiNode *child);
void ui_detach(UiNode *child);
UiNode *ui_find(UiNode *node, Text name);
Text ui_name(const UiNode *node);
Text ui_text(const UiNode *node);
const char *ui_set_text(UiNode *node, Text text);
// Takes ownership of runs on success.
const char *ui_set_styled_text(UiNode *node, Text text, TextColorRun *runs, size_t count);
const char *ui_set_font(UiNode *node, const Font *font);
UiStyle ui_style(const UiNode *node);
UiStyle ui_authored_style(const UiNode *node);
const char *ui_set_style(UiNode *node, UiStyle style, unsigned fields);
UiLayoutOptions ui_layout_options(const UiNode *node);
const char *ui_configure_layout(UiNode *node, UiStyle style, unsigned fields, UiLayoutOptions options);
bool ui_is_split(const UiNode *node);
const char *ui_set_split(UiNode *node, double position);
int64_t ui_tab_index(const UiNode *node);
const char *ui_select_tab(UiNode *node, int64_t index);
bool ui_expanded(const UiNode *node);
void ui_set_expanded(UiNode *node, bool expanded);
const char *ui_set_canvas(UiNode *node, Canvas *canvas, bool stretch);
const char *ui_set_canvas_transform(UiNode *node, double zoom, Vec2 pan);
bool ui_canvas_destination(const UiNode *node, Rect *bounds, Vec2 *scale);
bool ui_canvas_stretch_default(const UiNode *node);
typedef struct {
    Rect bounds, content, margin_bounds, visible_bounds;
    Vec2 size, minimum, maximum, alignment, anchor, offset;
    bool has_anchor, independent_position;
} UiLayoutDetails;
UiLayoutDetails ui_layout_details(const UiNode *node, const UiNode *preview_overlay);
Rect ui_visible_bounds(const UiNode *node, const UiNode *preview_overlay);
enum { UI_ALIGNMENT_GUIDE_LIMIT = 6 };
size_t ui_alignment_guides(const UiNode *node, Vec2 tolerance, const UiNode *preview_overlay,
                           Rect guides[UI_ALIGNMENT_GUIDE_LIMIT]);
const char *ui_set_image_mode(UiNode *node, UiImageMode mode);
Rect ui_bounds(const UiNode *node);
Vec2 ui_local_position(const UiNode *node);
Vec2 ui_scroll(const UiNode *node);
Vec2 ui_scroll_limit(const UiNode *node);
const char *ui_set_scroll(UiNode *node, Vec2 scroll);
const char *ui_layout(UiNode *root, const Font *font, Vec2 position, Vec2 size);
void ui_set_theme(UiNode *node, const UiTheme *theme);
UiThemeResource *ui_theme_create(void);
void ui_theme_retain(UiThemeResource *theme);
void ui_theme_release(UiThemeResource *theme);
size_t ui_theme_rule_count(const UiThemeResource *theme);
void ui_set_theme_resource(UiNode *node, UiThemeResource *theme);
const char *ui_theme_set_style(UiThemeResource *theme, UiKind kind, Text variation, const UiThemeStyle *style);
const char *ui_theme_set_colors(UiThemeResource *theme, UiKind kind, Text variation, const UiTheme *colors);
const char *ui_theme_set_skin(UiThemeResource *theme, UiKind kind, const UiSkinSpec *skin);
void ui_set_paint(UiNode *node, const uint32_t *tint, const uint32_t *background);
const char *ui_set_skin(UiNode *node, const UiSkinSpec *skin);
const char *ui_set_part(UiNode *node, UiPart part, UiPartState state, const UiPartPaint *paint);
const char *ui_theme_set_part(UiThemeResource *theme, UiKind kind, UiPart part, UiPartState state, Text variation,
                              const UiPartPaint *paint);
const char *ui_set_variation(UiNode *node, Text variation);
void ui_set_text_layout(UiNode *node, TextLayoutOptions options, unsigned fields);
TextLayoutOptions ui_text_style(const UiNode *node);
const char *ui_set_range(UiNode *node, UiRange range);
UiRange ui_range(const UiNode *node);
UiRangeStyle ui_range_style(const UiNode *node);
const char *ui_set_range_style(UiNode *node, UiRangeStyle style);
bool ui_toggleable(const UiNode *node);
const char *ui_configure_toggle(UiNode *node, bool enabled, Text group);
const char *ui_set_checked(UiNode *node, bool checked);
const char *ui_change_checked(UiNode *node, bool checked, UiNode **cleared);
bool ui_checked(const UiNode *node);
typedef struct {
    int64_t id;
    Text text;
    bool disabled;
    int64_t parent;
    bool has_parent;
    bool expanded;
    bool has_expanded;
} UiItemSpec;

typedef enum { UI_TREE_BEFORE, UI_TREE_AFTER, UI_TREE_INSIDE } UiTreePlacement;

enum { UI_ITEM_LIMIT = 1000000, UI_ITEM_CAPTION_BYTES = 4096 };

const char *ui_set_items(UiNode *node, const UiItemSpec *items, size_t count, Vec2 item_size, bool multiple);
const char *ui_set_items_mode(UiNode *node, const UiItemSpec *items, size_t count, Vec2 item_size, bool multiple,
                             bool virtualized);
bool ui_items_virtualized(const UiNode *node);
const char *ui_set_item(UiNode *node, int64_t id, const Text *caption, const bool *disabled, bool *changed);
bool ui_is_collection_kind(UiKind kind);
bool ui_has_items(const UiNode *node);
bool ui_item_content(const UiNode *node);
bool ui_has_item_templates(const UiNode *node);
bool ui_has_item_template_children(const UiNode *node);
bool ui_accepts_item_content(const UiNode *view, const UiNode *child);
const char *ui_set_item_template(UiNode *view, Value factory, Value binder, Text caption);
Value ui_item_binder(const UiNode *view);
const UiItemTemplate *ui_item_template(const UiNode *view);
size_t ui_next_item_row(const UiNode *view, size_t position);
UiNode *ui_item_row_node(const UiNode *view, size_t position);
void ui_invalidate_item_rows(UiNode *view);
UiNode *ui_visible_item_row(const UiNode *view, const int64_t *id, const Vec2 *point, int64_t *item);
bool ui_needs_item_binding(const UiNode *view, size_t position, int64_t *id);
const char *ui_record_item_binding(UiNode *view, size_t position);
const char *ui_invalidate_item(UiNode *view, int64_t id);
Value ui_item_factory(const UiNode *view);
size_t ui_prepare_item_rows(UiNode *view, Rect clip);
bool ui_item_rows_need_reset(const UiNode *view);
const char *ui_layout_item_rows(UiNode *view);
Rect ui_child_viewport(const UiNode *node, Rect clip);
const char *ui_item_expanded(const UiNode *node, int64_t id, bool *expanded);
const char *ui_set_item_expanded(UiNode *node, int64_t id, bool expanded, bool *changed);
const char *ui_move_tree_item(UiNode *node, int64_t id, int64_t target, UiTreePlacement placement);
typedef struct {
    int64_t id;
    UiTreePlacement placement;
    bool has_item;
} UiDropLocation;

bool ui_collection_drop_target(const UiNode *node, Rect viewport, Vec2 point, UiDropLocation *location);
bool ui_collection_can_move(const UiNode *source, int64_t id, const UiNode *destination, UiDropLocation location);
const char *ui_collection_move(UiNode *source, int64_t id, UiNode *destination, UiDropLocation location);
bool ui_collection_can_expand(const UiNode *node, int64_t id);
bool ui_tree_drop_target(const UiNode *node, Rect viewport, Vec2 point, int64_t *id, UiTreePlacement *placement);
size_t ui_item_count(const UiNode *node);
size_t ui_next_item(const UiNode *node, size_t index);
int64_t ui_item_id(const UiNode *node, size_t index);
bool ui_item_enabled(const UiNode *node, int64_t id);
bool ui_item_selected(const UiNode *node, size_t index);
const char *ui_select_item(UiNode *node, int64_t id, bool selected, bool *changed);
bool ui_overlay_kind(UiKind kind);
bool ui_overlay_open(const UiNode *node);
bool ui_overlay_modal(const UiNode *node);
bool ui_overlay_dismiss_outside(const UiNode *node);
UiNode *ui_tooltip(const UiNode *owner);
bool ui_accepts_tooltip(const UiNode *owner, const UiNode *tooltip);
bool ui_prepare_tooltip(UiNode *owner);
void ui_bind_tooltip(UiNode *owner, UiNode *tooltip, uint64_t delay);
UiNode *ui_file_dialog_owner(const UiNode *part);
Text ui_file_dialog_location(const UiNode *node);
Text ui_file_dialog_result(const UiNode *node);
const char *ui_set_file_dialog_location(UiNode *node, Text location);
const char *ui_configure_overlay(UiNode *node, bool modal, bool dismiss_outside);
void ui_set_window_resizable(UiNode *node, bool enabled);
const char *ui_layout_overlay(UiNode *node, const Font *font, Rect viewport);
const char *ui_layout_tooltip(UiNode *node, const Font *font, Rect viewport, Vec2 pointer);
bool ui_has_popup(const UiNode *node);
UiDragCallbacks ui_drag_callbacks(const UiNode *node);
bool ui_drag_registered(const UiNode *node, bool source);
const char *ui_set_drag_callbacks(UiNode *node, UiDragCallbacks callbacks);
bool ui_has_choice_popup(const UiNode *node);
const char *ui_set_color(UiNode *node, uint32_t color);
uint32_t ui_color(const UiNode *node);
const char *ui_enable_color_picker_modes(UiNode *node, UiPickerMode *mode);
const char *ui_enable_dropdown(UiNode *node);
const char *ui_set_options(UiNode *node, const Text *options, size_t count, int64_t selected);
const char *ui_select(UiNode *node, int64_t selected);
int64_t ui_selected(const UiNode *node);
const char *ui_draw(UiNode *root, Graphics *graphics, ObjectHandle focused, ObjectHandle hovered, ObjectHandle pressed);

#endif
