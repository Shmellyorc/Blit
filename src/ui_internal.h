#ifndef BLIT_UI_INTERNAL_H
#define BLIT_UI_INTERNAL_H

#include "ui.h"
#include "ui_registry.h"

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

typedef struct {
    TextLayout caption;
    size_t child_index;
    double width;
} UiHeader;

typedef struct {
    UiNode *active;
    UiHeader *headers;
    size_t count;
    size_t hovered;
    double width;
    double height;
    uint64_t font_revision;
    double font_size;
    TextAlign align;
    bool headers_dirty;
    bool expanded;
} UiPageLayout;

typedef struct {
    CanvasObserver observer;
    Canvas *canvas;
    UiNode *node;
    Vec2 pan;
    double zoom;
    bool stretch;
} UiCanvasBinding;

enum { UI_COLOR_CHANNELS = 4, UI_PICKER_HEX = UI_COLOR_CHANNELS + 1 };

typedef struct {
    TextLayout labels[UI_PICKER_HEX];
    TextLayout captions[UI_COLOR_CHANNELS];
    TextLayout mode_labels[UI_PICKER_MODE_COUNT];
    TextLayout entry_layout;
    TextCaretMap entry_carets;
    TextLayoutOptions typography;
    const Font *font;
    uint64_t font_revision;
    uint32_t color;
    UiPickerMode *shared_mode;
    UiPickerMode label_mode;
    double hue;
    unsigned active;
    unsigned entry_field;
    size_t entry_length, entry_caret, entry_anchor;
    char entry[16];
    bool entry_invalid;
} UiColorPicker;

static inline bool ui_color_kind(UiKind kind)
{
    return kind == UI_COLORPICKER || kind == UI_COLORPICKERBUTTON;
}

typedef struct {
    int64_t id;
    Text text;
    uint64_t label_revision;
    uint32_t retained_slot;
    bool disabled;
    bool selected;
    bool owns_caption;
} UiItem;

typedef struct {
    size_t references;
    char bytes[];
} UiItemCaptions;

typedef struct {
    int64_t id;
    size_t index;
} UiItemIndex;

typedef struct {
    size_t index;
    uint64_t revision;
    TextLayout label;
} UiItemSlot;

typedef struct {
    size_t parent;
    size_t child;
    size_t next;
    size_t previous;
    size_t row;
    unsigned depth;
    bool expanded;
} UiTreeLink;

typedef struct {
    UiTreeLink *links;
    size_t *visible;
    size_t first;
    size_t visible_count;
} UiTree;

typedef struct {
    UiItem *items;
    UiItemIndex *by_id;
    UiItemSlot *slots;
    UiItemSlot *preview_caption;
    UiTree *tree;
    UiItemCaptions *captions;
    size_t count;
    size_t slot_count;
    size_t columns;
    size_t active;
    size_t hovered;
    size_t single;
    size_t pending_reveal;
    Vec2 item_size;
    double pitch_y;
    double pitch_x;
    double width;
    const Font *font;
    uint64_t font_revision;
    TextLayoutOptions typography;
    bool multiple;
    bool retained_rows;
} UiCollection;

struct UiItemTemplate {
    Value factory;
    Value binder;
    Text caption;
    UiPreparedBlueprint *blueprint;
    uint32_t blueprint_root, blueprint_caption;
    uint64_t generation;
    size_t first;
    size_t end;
    size_t columns;
    UiNode **active_rows;
    size_t active_row_count;
    size_t active_row_capacity;
    bool reset_rows;
};

typedef struct UiFileDialog UiFileDialog;
typedef struct UiBlueprintRefs UiBlueprintRefs;

typedef struct {
    UiDragCallbacks callbacks;
    ObjectHandle signals[UI_EVENT_DRAG_ENDED - UI_EVENT_DRAG_STARTED + 1];
} UiDragBinding;

typedef struct UiNodeOverrides {
    UiPartRule *rules;
    Text variation;
    UiLayoutOptions layout;
    UiPageLayout *pages;
    UiCanvasBinding *canvas;
    Animator *animator;
    ObjectHandle animator_handle;
    UiColorPicker *color_picker;
    UiCollection *collection;
    UiItemTemplate *item_template;
    UiDragBinding *drag;
    UiFileDialog *file_dialog;
    UiBlueprintRefs *blueprint_refs;
    struct UiComponentInstance *component_instance;
    UiNode *binding_caption;
    UiNode *tooltip;
    uint64_t tooltip_delay;
    bool overlay_open;
    bool overlay_modal;
    bool dismiss_outside;
    bool window_resizable;
    uint64_t binding_generation;
    uint64_t binding_revision;
    int64_t binding_id;
    unsigned binding_flags;
    ObjectHandle collection_signals[UI_EVENT_DRAG_STARTED - UI_EVENT_ACTIVATED];
    UiRangeStyle range_style;
    Text toggle_group;
    UiImageMode image_mode;
    const Font *choice_font;
    uint64_t choice_font_revision;
    TextLayoutOptions choice_style;
    TextLayout *choice_labels;
    bool has_layout;
    bool has_range_style;
    bool toggle_button;
    bool dropdown;
    bool authored_canvas_stretch;
} UiNodeOverrides;

typedef struct {
    Rect bounds;
    bool above;
} UiPopupPlacement;

typedef struct {
    Rect bounds;
    size_t count;
    double row_height;
} UiChoiceGeometry;

UiPopupPlacement ui_popup_placement(Rect anchor, Rect viewport, Vec2 size, double minimum_height);

void ui_set_choice_typography(UiNode *node, const Font *font, TextLayoutOptions options);
const char *ui_choice_label(UiNode *node, size_t index, const TextLayout **label);
UiChoiceGeometry ui_choice_geometry(const UiNode *node, Rect viewport);
size_t ui_choice_row(const UiChoiceGeometry *geometry, Vec2 point);

typedef struct {
    Text text;
    Text preview;
    TextLayout glyphs;
    TextCaretMap carets;
    Vec2 scroll;
    size_t first;
    size_t replaced;
    size_t cursor;
    size_t selection_end;
} UiComposition;

typedef struct {
    UiComposition *composition;
    TextCaretMap carets;
    size_t caret_index;
    size_t anchor_index;
    double column;
    bool vertical;
} UiEditor;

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
    UiEditor *editor;
    Font *font;
#ifdef BLIT_ENABLE_LOCALE
    LocaleBinding *localization;
    Font *locale_font;
    TextDirection locale_direction;
#endif
    uint64_t measured_font_revision;
    TextLayout glyphs;
    Vec2 measured_offer;
    double measured_size;
    double *grid_tracks;
    size_t grid_track_capacity;
    size_t visible_children;
    UiStyle authored_style;
    UiStyle style;
    unsigned style_overrides;
    UiTheme theme;
    UiTheme themed_colors;
    uint32_t item_template_children;
    UiThemeResource *theme_resource;
    UiNode *theme_previous;
    UiNode *theme_next;
    const Font *themed_font;
    const UiSkin *themed_skin;
    UiNodeOverrides *node_overrides;
    UiSkin skin;
    TextAlign themed_alignment;
    uint32_t active_item_row;
    uint32_t private_children;
    TextLayoutOptions text_style;
    UiRange range;
    Text *choices;
    size_t choice_count;
    size_t caret;
    size_t selection;
    bool select_on_focus;
    uint32_t tint;
    uint32_t background;
    Rect bounds;
    Vec2 measured;
    Vec2 content;
    Vec2 scroll;
    Vec2 text_scroll;
    ObjectHandle handle;
    ObjectHandle signals[UI_EVENT_ACTIVATED];
    UiKind kind;
    uint16_t responsive_children;
    bool measure_dirty;
    bool arrange_dirty;
    bool paint_dirty;
    bool has_background;
    uint8_t themed_text_fields;
    uint8_t text_layout_fields;
    bool has_themed_parts;
    bool responsive_layout;
    bool suppressed;
    bool private_child;
    bool has_item_templates : 1;
    bool has_theme_ancestor : 1;
};

static inline UiComposition *ui_composition(const UiNode *node)
{
    return node->editor ? node->editor->composition : NULL;
}

static inline const TextLayout *ui_display_glyphs(const UiNode *node)
{
    const UiComposition *composition = ui_composition(node);
    return composition && composition->preview.length ? &composition->glyphs : &node->glyphs;
}

static inline const TextCaretMap *ui_display_carets(const UiNode *node)
{
    const UiComposition *composition = ui_composition(node);
    return composition && composition->preview.length ? &composition->carets : &node->editor->carets;
}

UiEditor *ui_create_editor(UiNode *node);
void ui_reset_caret_affinity(UiNode *node);

static inline bool ui_participates(const UiNode *node)
{
    return node->style.visible && !node->suppressed;
}

static inline bool ui_in_flow(const UiNode *node)
{
    return ui_participates(node) && !ui_control_has(node->kind, UI_CONTROL_FLOATING);
}

Rect ui_clip_child(const UiNode *child, Rect clip);

static inline UiCollection *ui_collection(const UiNode *node)
{
    return node && node->node_overrides ? node->node_overrides->collection : NULL;
}

static inline const UiSkin *ui_effective_skin(const UiNode *node)
{
    return node->skin.defined ? &node->skin : node->has_background ? NULL : node->themed_skin;
}

static inline bool ui_titled_overlay(UiKind kind)
{
    return ui_control_has(kind, UI_CONTROL_TITLED);
}

static inline UiNode *ui_submenu(const UiNode *node)
{
    if (node && node->kind == UI_MENUITEM) {
        for (size_t i = 0; i < node->child_count; ++i)
            if (node->children[i]->kind == UI_POPUPMENU) return node->children[i];
    }
    return NULL;
}

static inline bool ui_has_header(UiKind kind)
{
    return kind == UI_TABPANEL || kind == UI_FOLDPANEL;
}

static inline UiPageLayout *ui_pages(const UiNode *node)
{
    return node->node_overrides ? node->node_overrides->pages : NULL;
}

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
    return (unsigned)kind < UI_CONTROL_COUNT && ui_control_specs[kind].children == UI_CHILD_SPLIT;
}

bool ui_valid_style(UiStyle style);
bool ui_valid_insets(UiInsets insets);
void ui_dirty(UiNode *node, bool measure);
void ui_refresh_appearance(UiNode *node);
void ui_refresh_theme_tree(UiNode *node);
bool ui_same_ancestor_themes(const UiNode *first, const UiNode *second);
void ui_unlink_theme(UiNode *node);
void ui_merge_colors(UiTheme *target, const UiTheme *source, unsigned fields);
void ui_destroy_skin(UiSkin *skin);
const char *ui_replace_skin(UiSkin *skin, const UiSkinSpec *spec);
const UiPartRule *ui_part_rule(const UiNode *node, UiPart part, UiPartState state, UiPartState fallback);
double ui_part_line_thickness(const UiPartRule *rule, bool horizontal);
void ui_destroy_node_overrides(UiNodeOverrides *style);
TextAlign ui_text_alignment(const UiNode *node);
TextLayoutOptions ui_resolved_text_style(const UiNode *node);
static inline size_t ui_paint_child_count(const UiNode *node)
{
    return ui_collection(node) ? node->child_count - node->private_children : node->child_count;
}

static inline bool ui_paints_over_negative_children(const UiNode *node)
{
    // Layout containers and collections paint their backdrop below their child stack.
    return ui_control_specs[node->kind].children == UI_CHILD_FREE && !ui_collection(node);
}

bool ui_paint_order(UiNode *node);
Rect ui_content_bounds(const UiNode *node);
Rect ui_overlay_body(const UiNode *node);
Rect ui_overlay_title(const UiNode *node);
Rect ui_overlay_close(const UiNode *node);
Rect ui_menu_caption(const UiNode *node);
Rect ui_submenu_indicator(const UiNode *node);
Rect ui_window_grip(const UiNode *node);
const char *ui_move_window(UiNode *node, Vec2 position, Rect viewport);
const char *ui_resize_window(UiNode *node, Vec2 size, Rect viewport);
bool ui_make_node_overrides(UiNode *node);
void ui_refresh_item_templates(UiNode *node);
const char *ui_install_item_template(UiNode *view, const UiItemTemplate *source);
void ui_destroy_item_template(UiItemTemplate *template);
void ui_free_collection(UiCollection *collection);
void ui_release_item_captions(UiItemCaptions *captions);
struct UiBlueprintItem;
const char *ui_prepare_items(UiKind kind, const struct UiBlueprintItem *items, size_t count,
                             const Text *labels, UiItemCaptions *captions, Vec2 size, bool multiple, bool virtualized,
                             UiCollection **result);
const char *ui_set_prepared_items(UiNode *node, const UiCollection *prepared);
void ui_free_file_dialog(UiFileDialog *dialog);
const char *ui_refresh_file_dialog(UiNode *node);
UiNode *ui_file_dialog_initial_focus(const UiNode *node);
const char *ui_file_dialog_action(UiNode *dialog, UiNode *part, bool *close);
void ui_collection_typography(UiNode *node, const Font *font, TextLayoutOptions options);
void ui_collection_arrange(UiNode *node, Rect content);
size_t ui_collection_visible_count(const UiCollection *collection);
size_t ui_collection_index(const UiCollection *collection, size_t row);
size_t ui_collection_row(const UiCollection *collection, size_t index);
Rect ui_collection_rect(const UiNode *node, size_t row);
size_t ui_collection_item_index(const UiNode *node, int64_t id);
Rect ui_collection_drop_marker(const UiNode *node, UiDropLocation location, double thickness);
double ui_collection_scroll_limit(const UiNode *node, Rect content);
Rect ui_collection_item_area(const UiNode *view, size_t position);
Rect ui_tree_marker(Rect row, unsigned depth);
bool ui_tree_hit_marker(const UiNode *node, size_t index, Vec2 point);
void ui_collection_range(const UiNode *node, Rect clip, size_t *first, size_t *end);
size_t ui_collection_at(const UiNode *node, Vec2 point);
const char *ui_collection_label(UiNode *node, size_t index, const TextLayout **label);
const char *ui_collection_preview_label(UiNode *node, size_t index, const TextLayout **label);
void ui_collection_reveal(UiNode *node, size_t index);

typedef struct {
    Rect track;
    Rect fill;
    Rect thumb;
    double travel;
    double button_length;
    bool horizontal;
    bool reverse;
} UiRangeGeometry;
UiRangeGeometry ui_range_geometry(const UiNode *node);
UiRangeGeometry ui_range_box(Rect area, UiRange range, UiRangeStyle style, UiKind kind);
Rect ui_scrollbar_button(const UiRangeGeometry *geometry, bool increment);
UiPart ui_range_part_at(const UiRangeGeometry *geometry, Vec2 point);
Rect ui_picker_popup_bounds(const UiNode *node, Rect viewport);
typedef struct {
    Rect modes[UI_PICKER_MODE_COUNT];
    Rect swatch;
    Rect rows[UI_COLOR_CHANNELS];
    Rect tracks[UI_COLOR_CHANNELS];
    Rect fields[UI_PICKER_HEX];
    Rect captions[UI_COLOR_CHANNELS];
} UiPickerGeometry;
UiPickerGeometry ui_picker_geometry(const UiNode *node, Rect bounds);
unsigned ui_picker_channel(uint32_t color, unsigned channel);
bool ui_picker_has_modes(const UiNode *node);
UiPickerMode ui_picker_mode(const UiNode *node);
void ui_picker_sync_mode(UiNode *node);
void ui_picker_select_mode(UiNode *node, UiPickerMode mode);
double ui_picker_component(const UiNode *node, unsigned channel);
double ui_picker_maximum(const UiNode *node, unsigned channel);
const char *ui_picker_set_component(UiNode *node, unsigned channel, double value);
int ui_picker_format(const UiNode *node, unsigned channel, char *buffer, size_t size);
void ui_picker_typography(UiNode *node, const Font *font, TextLayoutOptions options);
const char *ui_picker_label(const UiNode *node, unsigned channel, const TextLayout **result);
const char *ui_picker_caption(const UiNode *node, unsigned channel, const TextLayout **result);
const char *ui_picker_mode_label(const UiNode *node, UiPickerMode mode, const TextLayout **result);
void ui_picker_invalidate_entry(UiColorPicker *picker);
const char *ui_picker_entry_layout(UiColorPicker *picker);
double ui_picker_entry_position(const UiColorPicker *picker, size_t offset);
Rect ui_spin_button(const UiNode *node, bool increment);
Rect ui_page_body(const UiNode *node);
Rect ui_header_bounds(const UiNode *node, size_t index, double offset);
size_t ui_header_at(const UiNode *node, Vec2 point);
Rect ui_split_divider(const UiNode *node);
bool ui_split_horizontal(const UiNode *node);
Vec2 ui_text_origin(const UiNode *node);
Rect ui_intersection(Rect first, Rect second);
bool ui_contains_point(Rect area, Vec2 point);

#endif
