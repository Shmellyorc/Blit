#ifndef BLIT_UI_INPUT_H
#define BLIT_UI_INPUT_H

#include "ui.h"

typedef struct {
    ObjectHandle node;
    ObjectHandle restore_focus;
    ObjectHandle restore_layer;
    ObjectHandle last_focus;
    bool reveal_focus;
    bool transient;
} UiOverlayEntry;

typedef struct {
    ObjectHandle node;
    UiPart part;
    Vec2 origin;
    Rect bounds;
} UiOverlayCapture;

typedef struct {
    ObjectHandle node;
    uint64_t since;
    bool shown;
    bool blocked;
} UiTooltipHover;

typedef struct {
    size_t first;
    size_t active;
    size_t pressed;
} UiChoicePopup;

typedef struct {
    ObjectHandle source;
    ObjectHandle target;
    ObjectHandle candidate;
    ObjectHandle root;
    Value payload;
    Value preview;
    Vec2 origin;
    Vec2 position;
    UiDropLocation location;
    int64_t item;
    uint64_t pointer_time;
    uint64_t hover_since;
    bool armed;
    bool active;
    bool begin;
    bool release;
    bool cancel;
    bool from_pointer;
    bool has_item;
    bool accepted;
    bool hide_preview;
    bool has_location;
    bool scrolled;
} UiDrag;

typedef struct {
    ObjectHandle root;
    ObjectHandle focused;
    ObjectHandle hovered;
    ObjectHandle pressed;
    ObjectHandle pressed_tab;
    ObjectHandle editor;
    UiChoicePopup choices;
    UiOverlayEntry *overlays;
    size_t overlay_count;
    size_t overlay_capacity;
    UiOverlayCapture overlay_capture;
    ObjectHandle overlay_pointer;
    UiTooltipHover tooltip;
    UiDrag drag;
    uint64_t epoch;
    uint64_t scene;
    int64_t touch;
    double pointer_grab;
    unsigned color_capture;
    UiPart range_capture;
    Vec2 pointer;
    bool pointer_present;
    bool pointer_outside;
    int64_t pressed_item;
    bool pressed_item_marker;
    bool preserve_focus_selection;
    bool processed;
} UiInteraction;

typedef struct {
    Vec2 pointer;
    Vec2 wheel;
    Rect viewport;
    uint64_t now;
    bool pointer_present;
    bool pointer_down;
    bool pointer_pressed;
    bool pointer_released;
    bool pointer_canceled;
    bool pointer_touch;
    bool pointer_outside;
    bool next;
    bool previous;
    bool left;
    bool right;
    bool up;
    bool down;
    bool activate;
    bool cancel;
    bool toggle_item;
    bool home;
    bool end;
} UiInputFrame;

typedef struct {
    Text text;
    bool left;
    bool right;
    bool up;
    bool down;
    bool shift;
    bool home;
    bool end;
    bool backspace;
    bool delete_key;
    bool activate;
    bool submit;
    bool cancel;
    bool select_all;
    bool cut;
} UiEditInput;

typedef struct {
    ObjectHandle signal;
    Value argument;
} UiNotice;

typedef struct {
    UiNotice local[8];
    UiNotice *overflow;
    size_t count;
    size_t capacity;
} UiNotices;

typedef UiNode *(*UiResolve)(void *context, ObjectHandle handle);

void ui_dispose_interaction(UiInteraction *interaction);
void ui_close_choice_popup(UiInteraction *interaction, const UiNode *node);
bool ui_picker_editing(const UiNode *node);
void ui_picker_clear_entry(UiNode *node);
Text ui_picker_selection(const UiNode *node);
Rect ui_picker_editing_area(UiNode *node, Rect viewport, double *caret);
const char *ui_apply_picker_edit(UiNode *node, const UiEditInput *input, UiNotices *notices, bool *consumed);
bool ui_overlay_path_visible(const UiNode *node, const UiNode *root, bool sample);
bool ui_overlay_previewable(const UiNode *node);
bool ui_overlay_visible(const UiNode *node, const UiNode *root);
bool ui_overlay_entry_visible(const UiInteraction *interaction, const UiOverlayEntry *entry, const UiNode *node,
                              const UiNode *root, UiResolve resolve, void *context);
UiPart ui_overlay_chrome_part(const UiNode *node, Vec2 pointer);
UiNode *ui_shown_tooltip(const UiInteraction *interaction, const UiNode *root, UiResolve resolve, void *context);
Rect ui_tooltip_anchor(const UiNode *owner, const Rect *viewport);
bool ui_focus_allowed(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context);
bool ui_drag_allowed(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context);
bool ui_drag_source_available(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context);
bool ui_drag_drop_point(const UiNode *node, Rect viewport, Vec2 *position, bool supplied);
const char *ui_drag_notice(UiNode *node, UiEvent event, bool success, UiNotices *notices);
const char *ui_prune_overlays(UiInteraction *interaction, UiNode *root, UiResolve resolve, void *context, UiNotices *notices);
const char *ui_open_overlay(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices);
const char *ui_close_overlay(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices);
const char *ui_draw_interaction(UiNode *root, Graphics *graphics, const UiInteraction *interaction,
                                UiResolve resolve, void *context);
bool ui_focusable(const UiNode *node);
bool ui_editable(const UiNode *node);
bool ui_editing_layout_stale(const UiNode *node);
bool ui_inside_tree(const UiNode *node, const UiNode *root);
const UiNode *ui_root(const UiNode *node);
bool ui_pressable(const UiNode *node);
Text ui_selection(const UiNode *node);
uint32_t ui_text_clusters(Text text);
Vec2 ui_reveal_editing_caret(UiNode *node, Rect content, Vec2 *origin, double width);
Rect ui_editing_area(UiNode *node, double *caret);
const char *ui_change_item_expansion(UiNode *node, int64_t id, bool expanded, UiNotices *notices);
const char *ui_emit_item_change(UiNode *node, int64_t id, UiNotices *notices);
const char *ui_change_item_selection(UiNode *node, int64_t id, bool selected, UiNotices *notices);
const char *ui_emit_value(UiNode *node, UiEvent event, UiNotices *notices);
const char *ui_set_toggle_value(UiNode *node, bool checked, UiNotices *notices);
const char *ui_trigger(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices);
const char *ui_activate(UiNode *node, UiNotices *notices);
const char *ui_apply_edit(UiNode *node, const UiEditInput *input, UiNotices *notices, bool *consumed);
const char *ui_set_composition(UiNode *node, Text text, int64_t start, int64_t length);
bool ui_composing(const UiNode *node);
void ui_clear_composition(UiNode *node);
const char *ui_change_focus(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices);
const char *ui_set_select_on_focus(UiNode *node, bool enabled);
bool ui_edit_cancel_first(const UiNode *node);
void ui_reveal_focus(const UiNode *node);
const char *ui_pick(const UiInteraction *interaction, UiNode *root, UiNode *sample, Vec2 point, Rect viewport,
                    UiResolve resolve, void *context, UiNode **result);
const char *ui_update(UiInteraction *interaction, UiNode *root, UiInputFrame input, UiResolve resolve, void *context,
                     UiNotices *notices, bool *consumed);
void ui_discard_notices(UiNotices *notices);
const UiNotice *ui_notice_items(const UiNotices *notices);

#endif
