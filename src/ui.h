#ifndef BLIT_UI_H
#define BLIT_UI_H

#include "graphics.h"
#include "text_layout.h"
#include "value.h"

typedef struct UiNode UiNode;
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
    UI_TEXTBOX, UI_TEXTAREA, UI_OPTIONBUTTON, UI_NINEPATCH, UI_CUSTOM,
} UiKind;

typedef enum { UI_START, UI_MIDDLE, UI_END, UI_STRETCH } UiAlign;

typedef struct {
    double left;
    double top;
    double right;
    double bottom;
} UiInsets;

typedef struct {
    Vec2 size;
    Vec2 minimum;
    Vec2 offset;
    Vec2 anchor;
    UiInsets padding;
    UiInsets margin;
    double spacing;
    double font_size;
    UiAlign horizontal;
    UiAlign vertical;
    int columns;
    int layer;
    bool visible;
    bool enabled;
    bool clip;
} UiStyle;

enum { UI_CHILD_LIMIT = 4096, UI_DEPTH_LIMIT = 64 };

typedef enum {
    UI_TEXT_COLOR, UI_SURFACE_COLOR, UI_HOVER_COLOR, UI_PRESSED_COLOR,
    UI_DISABLED_COLOR, UI_ACCENT_COLOR, UI_FOCUS_COLOR, UI_COLOR_COUNT,
} UiThemeColor;

typedef struct {
    uint32_t colors[UI_COLOR_COUNT];
    unsigned defined;
} UiTheme;

typedef enum { UI_NORMAL, UI_HOVERED, UI_PRESSED, UI_DISABLED, UI_SKIN_COUNT } UiSkinState;
typedef enum { UI_EVENT_PRESSED, UI_EVENT_CHANGED, UI_EVENT_SUBMITTED, UI_EVENT_FOCUSED, UI_EVENT_BLURRED, UI_EVENT_COUNT } UiEvent;

typedef struct {
    const Image *images[UI_SKIN_COUNT];
    UiInsets borders;
} UiSkinSpec;

typedef struct {
    double minimum;
    double maximum;
    double step;
    double value;
} UiRange;

UiStyle ui_default_style(UiKind kind);
bool ui_alignment(Text text, UiAlign *result);
const char *ui_create(UiKind kind, Text name, Text text, UiStyle style, UiNode **result);
void ui_destroy(UiNode *node);
void ui_set_handle(UiNode *node, ObjectHandle handle);
ObjectHandle ui_handle(const UiNode *node);
UiKind ui_kind(const UiNode *node);
const UiNode *ui_parent(const UiNode *node);
UiNode *ui_child(const UiNode *node, size_t index);
size_t ui_child_count(const UiNode *node);
bool ui_is_container(const UiNode *node);
bool ui_is_text_control(const UiNode *node);
bool ui_can_focus(const UiNode *node);
bool ui_event_supported(UiKind kind, UiEvent event);
bool ui_event(Text name, UiEvent *result);
Text ui_event_name(size_t index);
void ui_set_signal(UiNode *node, UiEvent event, ObjectHandle handle);
ObjectHandle ui_signal(const UiNode *node, UiEvent event);
bool ui_accepts_child(const UiNode *parent, const UiNode *child);
bool ui_reserve_children(UiNode *parent, size_t count);
void ui_attach(UiNode *parent, UiNode *child);
void ui_detach(UiNode *child);
UiNode *ui_find(UiNode *node, Text name);
Text ui_name(const UiNode *node);
Text ui_text(const UiNode *node);
const char *ui_set_text(UiNode *node, Text text);
const char *ui_set_font(UiNode *node, const Font *font);
UiStyle ui_style(const UiNode *node);
const char *ui_set_style(UiNode *node, UiStyle style);
Rect ui_bounds(const UiNode *node);
Vec2 ui_local_position(const UiNode *node);
Vec2 ui_scroll(const UiNode *node);
const char *ui_set_scroll(UiNode *node, Vec2 scroll);
const char *ui_layout(UiNode *root, const Font *font, Vec2 position, Vec2 size);
void ui_set_theme(UiNode *node, const UiTheme *theme);
void ui_set_paint(UiNode *node, const uint32_t *tint, const uint32_t *background);
const char *ui_set_skin(UiNode *node, const UiSkinSpec *skin);
void ui_set_text_layout(UiNode *node, TextLayoutOptions options);
TextLayoutOptions ui_text_style(const UiNode *node);
const char *ui_set_range(UiNode *node, UiRange range);
UiRange ui_range(const UiNode *node);
const char *ui_set_checked(UiNode *node, bool checked);
bool ui_checked(const UiNode *node);
const char *ui_set_options(UiNode *node, const Text *options, size_t count, int64_t selected);
const char *ui_select(UiNode *node, int64_t selected);
int64_t ui_selected(const UiNode *node);
const char *ui_draw(UiNode *root, Graphics *graphics, ObjectHandle focused, ObjectHandle hovered, ObjectHandle pressed);

#endif
