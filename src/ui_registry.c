#include "ui_registry.h"
#include "animation.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>

#define P(part) (UINT32_C(1) << UI_PART_##part)
#define FOCUS UI_CONTROL_FOCUS
#define TEXTUAL UI_CONTROL_TEXT
#define CLIP UI_CONTROL_CLIP
#define FLOATING UI_CONTROL_FLOATING
#define COLLECTION UI_CONTROL_COLLECTION
#define WINDOWED (FLOATING | CLIP | UI_CONTROL_TITLED | TEXTUAL)
#define RANGE (P(TRACK) | P(FILL) | P(THUMB))
#define EDIT (P(SELECTION) | P(CARET) | P(COMPOSITION))
#define CHROME (P(TITLE_BAR) | P(CLOSE) | P(BACKDROP) | P(FRAME))

const UiControlSpec ui_control_specs[UI_CONTROL_COUNT] = {
#define CONTROL(kind, native, name, policy, flags, drawn) \
    [UI_##kind] = {NATIVE_UI_##native, UI_CHILD_##policy, (flags), (drawn)},
#include "ui_controls.def"
#undef CONTROL
    [UI_ALL] = {NATIVE_COUNT, UI_CHILD_NONE, 0, 0},
};
#undef FOCUS
#undef TEXTUAL
#undef CLIP
#undef FLOATING
#undef COLLECTION
#undef WINDOWED
#undef RANGE
#undef EDIT
#undef CHROME

const Text ui_control_names[UI_CONTROL_COUNT] = {
#define CONTROL(kind, native, name, policy, flags, drawn) [UI_##kind] = {#name, sizeof #name - 1},
#include "ui_controls.def"
#undef CONTROL
    [UI_ALL] = {"ALL", 3},
};

static const uint8_t constructor_controls[NATIVE_COUNT] = {
#define CONTROL(kind, native, name, policy, flags, drawn) [NATIVE_UI_##native] = UI_##kind + 1,
#include "ui_controls.def"
#undef CONTROL
    [NATIVE_V3_UI_LABEL] = UI_LABEL + 1,
};

_Static_assert(UI_CONTROL_COUNT <= UINT8_MAX, "UI kinds need to fit in the constructor index");
_Static_assert(UI_PART_COUNT < 32, "UI parts need to fit in the control bitset");

#define NAME(name) {#name, sizeof #name - 1}
const Text ui_part_names[UI_PART_COUNT] = {
    NAME(BACKGROUND), NAME(FOCUS), NAME(INDICATOR), NAME(TRACK), NAME(FILL), NAME(THUMB),
    NAME(ARROW), NAME(SELECTION), NAME(CARET), NAME(COMPOSITION), NAME(DIVIDER), NAME(TAB),
    NAME(PAGE), NAME(FOLD_HEADER), NAME(CANVAS), NAME(INCREMENT), NAME(DECREMENT), NAME(POPUP),
    NAME(ITEM), NAME(SWATCH), NAME(EXPANDER), NAME(BACKDROP), NAME(TITLE_BAR), NAME(CLOSE),
    NAME(RESIZE), NAME(SUBMENU), NAME(DROP_INDICATOR), NAME(CONNECTOR), NAME(HANDLE), NAME(SWATCH_COLOR),
    NAME(FRAME),
};

const Text ui_part_state_names[UI_PART_STATE_COUNT] = {
    NAME(NORMAL), NAME(HOVERED), NAME(PRESSED), NAME(DISABLED), NAME(FOCUSED), NAME(SELECTED),
    NAME(CHECKED), NAME(UNCHECKED), NAME(DRAG_ACCEPTED), NAME(DRAG_REJECTED),
};
#undef NAME

UiKind ui_control_from_constructor(NativeId constructor)
{
    unsigned index = (unsigned)constructor < NATIVE_COUNT ? constructor_controls[constructor] : 0;
    return index ? (UiKind)(index - 1) : UI_CONTROL_COUNT;
}

Text ui_child_policy_name(UiChildPolicy policy)
{
    static const char *const names[] = {"none", "nodes", "inline", "split", "list", "menu_bar", "menu_entry", "menu_rows", "private", "free"};
    return text_from_cstr(names[policy]);
}

bool ui_controls_accept_child(UiKind parent, UiKind child, bool authoring)
{
    if ((unsigned)parent >= UI_CONTROL_COUNT || (unsigned)child >= UI_CONTROL_COUNT || child == UI_ALL || child == UI_TOOLTIP)
        return false;
    (void)authoring;
    return ui_control_specs[parent].children != UI_CHILD_NONE;
}

static uint32_t control_part_mask(UiKind kind)
{
    if ((unsigned)kind >= UI_CONTROL_COUNT) return 0;
    if (kind == UI_ALL) return P(COUNT) - 1;
    uint32_t parts = ui_control_specs[kind].parts | P(BACKGROUND);
    if (ui_control_has(kind, UI_CONTROL_FLOATING)) parts |= P(POPUP);
    if (ui_control_has(kind, UI_CONTROL_FOCUS) || (ui_control_has(kind, UI_CONTROL_FLOATING) && kind != UI_TOOLTIP)) parts |= P(FOCUS);
    if (kind != UI_TOOLTIP) parts |= P(DROP_INDICATOR);
    return parts;
}

enum {
    NORMAL = 1u << UI_PART_NORMAL,
    HOVERED = 1u << UI_PART_HOVERED,
    PRESSED = 1u << UI_PART_PRESSED,
    DISABLED = 1u << UI_PART_DISABLED,
    FOCUSED = 1u << UI_PART_FOCUSED,
    SELECTED = 1u << UI_PART_SELECTED,
    CHECKED = (1u << UI_PART_CHECKED) | (1u << UI_PART_UNCHECKED),
    POINTER = NORMAL | HOVERED | PRESSED,
    INTERACTIVE = POINTER | DISABLED | FOCUSED,
    DROP = NORMAL | (1u << UI_PART_DRAG_ACCEPTED) | (1u << UI_PART_DRAG_REJECTED),
};

static unsigned drawn_part_states(UiKind kind, UiPart part)
{
    if (!(control_part_mask(kind) & (1u << part))) return 0;
    bool floating = ui_control_has(kind, UI_CONTROL_FLOATING);
    bool selectable = ui_control_has(kind, UI_CONTROL_COLLECTION);
    bool interactive = selectable || ui_control_has(kind, UI_CONTROL_FOCUS) ||
                       ui_control_specs[kind].children == UI_CHILD_SPLIT;
    unsigned visual = interactive ? INTERACTIVE : NORMAL | DISABLED;
    switch (part) {
    case UI_PART_BACKGROUND:
        if (kind == UI_TOOLTIP) return NORMAL;
        if (floating) return NORMAL | FOCUSED;
        if (kind == UI_MENUITEM) return INTERACTIVE | SELECTED;
        if (kind == UI_SCROLL) return visual | HOVERED;
        if (kind == UI_CHECKBOX || kind == UI_TOGGLESWITCH || kind == UI_BUTTON || kind == UI_TEXTUREBUTTON)
            return visual | CHECKED;
        return visual;
    case UI_PART_POPUP:
        if (kind == UI_TOOLTIP) return NORMAL;
        return floating ? NORMAL | FOCUSED : POINTER | FOCUSED;
    case UI_PART_TITLE_BAR: return NORMAL | HOVERED | FOCUSED | (kind == UI_WINDOW ? PRESSED : 0);
    case UI_PART_CLOSE: case UI_PART_RESIZE: return POINTER;
    case UI_PART_DROP_INDICATOR:
        // An active command menu owns input and cannot participate in a drag.
        return kind == UI_POPUPMENU ? 0 : DROP;
    case UI_PART_FOCUS: case UI_PART_CARET: case UI_PART_COMPOSITION: case UI_PART_FRAME: return NORMAL | FOCUSED;
    case UI_PART_SELECTION: return NORMAL | FOCUSED | SELECTED;
    case UI_PART_BACKDROP: return NORMAL;
    case UI_PART_ITEM:
        if (selectable || kind == UI_MENUITEM) return INTERACTIVE | SELECTED;
        if (kind == UI_COLORPICKER) return INTERACTIVE;
        return POINTER | FOCUSED | (kind == UI_OPTIONBUTTON ? SELECTED : 0);
    case UI_PART_TRACK: case UI_PART_THUMB:
        if (kind == UI_TOGGLESWITCH) return visual | CHECKED;
        if (kind == UI_COLORPICKERBUTTON) return POINTER | FOCUSED;
        return visual;
    case UI_PART_FILL: return kind == UI_COLORPICKERBUTTON ? POINTER | FOCUSED : visual;
    case UI_PART_TAB: case UI_PART_SUBMENU: case UI_PART_CONNECTOR: return INTERACTIVE | SELECTED;
    case UI_PART_EXPANDER: return INTERACTIVE | CHECKED | SELECTED;
    case UI_PART_INDICATOR: case UI_PART_FOLD_HEADER: return INTERACTIVE | CHECKED;
    default: return visual;
    }
}

unsigned ui_control_part_states(UiKind kind, UiPart part)
{
    if ((unsigned)kind >= UI_CONTROL_COUNT || (unsigned)part >= UI_PART_COUNT) return 0;
    if (kind != UI_ALL) return drawn_part_states(kind, part);
    unsigned states = 0;
    for (unsigned i = 0; i < UI_CONTROL_COUNT; ++i) {
        if (i != UI_ALL) states |= drawn_part_states((UiKind)i, part);
    }
    return states;
}

// Existing selectors remain readable and writable even when a control never drew the state.
static unsigned accepted_part_states(UiPart part)
{
    switch (part) {
    case UI_PART_DROP_INDICATOR: return DROP;
    case UI_PART_FOCUS: case UI_PART_CARET: case UI_PART_COMPOSITION: case UI_PART_FRAME: return NORMAL | FOCUSED;
    case UI_PART_SELECTION: return NORMAL | FOCUSED | SELECTED;
    case UI_PART_BACKDROP: return NORMAL;
    case UI_PART_ITEM: case UI_PART_TAB: case UI_PART_SUBMENU: case UI_PART_CONNECTOR: return INTERACTIVE | SELECTED;
    case UI_PART_EXPANDER: return INTERACTIVE | CHECKED | SELECTED;
    case UI_PART_INDICATOR: case UI_PART_FOLD_HEADER: case UI_PART_BACKGROUND:
    case UI_PART_TRACK: case UI_PART_THUMB: return INTERACTIVE | CHECKED;
    default: return INTERACTIVE;
    }
}

bool ui_control_part_accepts(UiKind kind, UiPart part, UiPartState state)
{
    return (unsigned)part < UI_PART_COUNT && (unsigned)state < UI_PART_STATE_COUNT &&
           (control_part_mask(kind) & (1u << part)) &&
           ((accepted_part_states(part) & (1u << state)) || (ui_control_part_states(kind, part) & (1u << state)));
}

UiLayoutOptions ui_default_layout_options(void)
{
    return (UiLayoutOptions){.maximum = {-1, -1}, .weight = {1, 1}, .ratio = 1, .split = 0.5};
}

UiRangeStyle ui_default_range_style(UiKind kind)
{
    return (UiRangeStyle){.axis = kind == UI_VSLIDER || kind == UI_VSCROLLBAR || kind == UI_VSEPARATOR ?
                                  UI_AXIS_VERTICAL : UI_AXIS_HORIZONTAL};
}

UiRange ui_default_range(UiKind kind, double minimum, double maximum)
{
    return (UiRange){.minimum = minimum, .maximum = maximum, .value = minimum,
                     .step = kind == UI_SPINBOX ? fmin(1, maximum - minimum) : 0};
}

const char *ui_validate_range(UiRange range)
{
    if (!ui_property_number_valid(UI_PROP_RANGE_MINIMUM, range.minimum) ||
        !ui_property_number_valid(UI_PROP_RANGE_MAXIMUM, range.maximum) || range.maximum <= range.minimum ||
        !ui_property_number_valid(UI_PROP_RANGE_STEP, range.step) || range.step > range.maximum - range.minimum ||
        !isfinite(range.value)) return "invalid UI value range, step or value";
    return NULL;
}

const char *ui_validate_choices(UiKind kind, size_t count, int64_t selected)
{
    bool menu = kind == UI_MENUBUTTON;
    if ((!menu && kind != UI_OPTIONBUTTON) || !count || count > UI_CHOICE_LIMIT ||
        (menu ? selected != -1 : selected < 0 || (uint64_t)selected >= count))
        return menu ? "menubutton needs 1..256 choices" : "optionbutton needs 1..256 choices and a valid selection";
    return NULL;
}

Text ui_default_title(UiKind kind, Text name, bool directories)
{
    if (kind == UI_FILEDIALOG) return text_from_cstr(directories ? "Choose folder" : "Open file");
    if (kind == UI_FOLDPANEL) return name;
    return (Text){0};
}

UiStyle ui_default_style(UiKind kind)
{
    UiStyle style = {.size = {-1, -1}, .anchor = {0.5, 0.5}, .columns = 1, .visible = true, .enabled = true,
                     .clip = ui_control_has(kind, UI_CONTROL_CLIP),
                     .child_horizontal = UI_ALIGN_UNSET, .child_vertical = UI_ALIGN_UNSET, .text_valign = UI_ALIGN_UNSET};
    switch (kind) {
    case UI_LABEL:
        style.shadow_offset = (Vec2){1, 1};
        break;
    case UI_SPLITPANEL: case UI_HSPLIT: case UI_VSPLIT:
        style.spacing = 6;
        break;
    case UI_BUTTON:
        style.minimum = (Vec2){32, 24};
        style.padding = (UiInsets){8, 4, 8, 4};
        break;
    case UI_POPUP:
        style.minimum = (Vec2){32, 24};
        style.padding = (UiInsets){4, 4, 4, 4};
        break;
    case UI_TOOLTIP:
        style.padding = (UiInsets){8, 6, 8, 6};
        style.offset = (Vec2){12, 14};
        break;
    case UI_DIALOG: case UI_WINDOW:
        style.minimum = (Vec2){100, 44};
        style.padding = (UiInsets){8, 5, 8, 8};
        break;
    case UI_FILEDIALOG:
        style.size = (Vec2){540, 380};
        style.minimum = (Vec2){300, 180};
        style.padding = (UiInsets){10, 6, 10, 10};
        break;
    case UI_POPUPMENU:
        style.minimum = (Vec2){120, 0};
        style.padding = (UiInsets){4, 4, 4, 4};
        style.spacing = 2;
        break;
    case UI_MENUBAR:
        style.minimum.y = 30;
        style.padding = (UiInsets){4, 3, 4, 3};
        style.spacing = 2;
        break;
    case UI_MENUITEM:
        style.minimum = (Vec2){36, 24};
        style.padding = (UiInsets){8, 4, 8, 4};
        break;
    case UI_GRIDVIEW: case UI_TREEVIEW:
        style.minimum = (Vec2){80, 48};
        break;
    case UI_COLORPICKER:
        style.minimum = (Vec2){184, 144};
        style.padding = (UiInsets){6, 6, 6, 6};
        break;
    case UI_COLORPICKERBUTTON:
        style.minimum = (Vec2){50, 24};
        style.padding = (UiInsets){34, 4, 8, 4};
        break;
    case UI_CHECKBOX:
        style.minimum = (Vec2){26, 23};
        style.padding = (UiInsets){25, 4, 6, 4};
        break;
    case UI_TOGGLESWITCH:
        style.minimum = (Vec2){48, 22};
        style.padding = (UiInsets){44, 3, 4, 3};
        break;
    case UI_SLIDER: case UI_HSLIDER: case UI_PROGRESSBAR:
        style.minimum = (Vec2){96, 16};
        break;
    case UI_VSLIDER:
        style.minimum = (Vec2){16, 96};
        break;
    case UI_SCROLLBAR: case UI_HSCROLLBAR:
        style.minimum = (Vec2){48, 12};
        break;
    case UI_VSCROLLBAR:
        style.minimum = (Vec2){12, 48};
        break;
    case UI_SEPARATOR: case UI_HSEPARATOR: case UI_VSEPARATOR:
        style.minimum = (Vec2){1, 1};
        if (kind == UI_VSEPARATOR) style.vertical = UI_STRETCH;
        else style.horizontal = UI_STRETCH;
        break;
    case UI_TEXTBOX: case UI_TEXTAREA:
        style.minimum = kind == UI_TEXTBOX ? (Vec2){128, 26} : (Vec2){144, 72};
        style.padding = (UiInsets){6, 4, 6, 4};
        break;
    case UI_SPINBOX:
        style.minimum = (Vec2){96, 26};
        style.padding = (UiInsets){6, 4, 22, 4};
        break;
    case UI_OPTIONBUTTON: case UI_MENUBUTTON:
        style.minimum = (Vec2){76, 24};
        style.padding = (UiInsets){8, 4, 22, 4};
        break;
    default: break;
    }
    return style;
}

#define K(kind) (UINT64_C(1) << UI_##kind)
#define ALL_NODES (UINT64_MAX & ~K(ALL))
#define COLLECTIONS (K(LISTVIEW) | K(GRIDVIEW) | K(TREEVIEW))
#define FLOW_CONTAINERS (K(HBOX) | K(VBOX) | K(HFLOW) | K(VFLOW) | K(STACKPANEL) | K(FLOWPANEL))
#define IMAGES (K(IMAGE) | K(NINEPATCH) | K(TEXTUREBUTTON))
#define SCROLLBARS (K(SCROLLBAR) | K(HSCROLLBAR) | K(VSCROLLBAR))
#define RANGES (K(SLIDER) | K(HSLIDER) | K(VSLIDER) | K(PROGRESSBAR) | K(SPINBOX) | SCROLLBARS)
#define TOGGLES (K(CHECKBOX) | K(TOGGLESWITCH))
#define BUTTONS (K(BUTTON) | K(TEXTUREBUTTON))
#define EDITOR_TEXT (K(LABEL) | K(BUTTON) | K(TEXTBOX) | K(TEXTAREA) | K(TOGGLESWITCH) | K(CHECKBOX) | \
                     K(MENUBUTTON) | K(MENUITEM) | K(COLORPICKERBUTTON))
#define PROPERTY(id, name, type, kinds, group) \
    [UI_PROP_##id] = {{name, sizeof name - 1}, TYPE_##type, (kinds), UI_GROUP_##group, UI_DOMAIN_NONE, 0, 0, 0, false}
#define BOUNDS(id, name, type, kinds, group, domain, lo, hi, special) \
    [UI_PROP_##id] = {{name, sizeof name - 1}, TYPE_##type, (kinds), UI_GROUP_##group, UI_DOMAIN_##domain, lo, hi, special, false}
#define NUMBER(id, name, type, kinds, group, lo, hi) BOUNDS(id, name, type, kinds, group, NUMBER, lo, hi, 0)
#define SENTINEL(id, name, type, kinds, group, lo, hi, special) BOUNDS(id, name, type, kinds, group, SENTINEL, lo, hi, special)
#define BYTES(id, name, kinds, group, limit) BOUNDS(id, name, STRING, kinds, group, BYTES, 0, limit, 0)

const UiPropertySpec ui_property_specs[UI_PROPERTY_COUNT] = {
#define STYLE(id, name, field, type, parameter, group, kinds, domain, lo, hi, special, flag, storage) \
    BOUNDS(id, #name, type, kinds, group, domain, lo, hi, special),
#include "ui_style_properties.def"
#undef STYLE
    PROPERTY(LAYOUT_AXIS, "layout_axis", UI_AXIS, K(STACKPANEL) | K(FLOWPANEL) | K(SPLITPANEL), LAYOUT),
    NUMBER(RATIO, "ratio", FLOAT, K(ASPECTRATIOPANEL), LAYOUT, 1e-6, 1e6),
    NUMBER(SPLIT, "split", FLOAT, K(SPLITPANEL) | K(HSPLIT) | K(VSPLIT), LAYOUT, 0, 1),
    BYTES(NAME, "name", ALL_NODES, CONTENT, 128),
    BYTES(TEXT, "text", EDITOR_TEXT, CONTENT, 65536),
    BYTES(TITLE, "title", K(DIALOG) | K(WINDOW) | K(FILEDIALOG) | K(FOLDPANEL), CONTENT, 65536),
    PROPERTY(FONT, "font", FONT, ALL_NODES, STYLE),
    PROPERTY(TEXT_ALIGN, "text_align", FONT_ALIGN, ALL_NODES, STYLE),
    NUMBER(TEXT_WRAP, "wrap", FLOAT, ALL_NODES, STYLE, 0, 1e6),
    NUMBER(LETTER_SPACING, "letter_spacing", FLOAT, ALL_NODES, STYLE, 0, 1024),
    NUMBER(LINE_SPACING, "line_spacing", FLOAT, ALL_NODES, STYLE, 0, 1024),
    PROPERTY(DIRECTION, "direction", FONT_DIRECTION, ALL_NODES, STYLE),
    PROPERTY(TINT, "tint", COLOR, ALL_NODES, STYLE),
    PROPERTY(BACKGROUND, "background", COLOR, ALL_NODES, STYLE),
    PROPERTY(THEME, "theme", UI_THEME, ALL_NODES, STYLE),
    BYTES(VARIATION, "variation", ALL_NODES, STYLE, 128),
    PROPERTY(IMAGE, "image", IMAGE, IMAGES, CONTENT),
    PROPERTY(HOVER_IMAGE, "hover_image", IMAGE, K(TEXTUREBUTTON), STYLE),
    PROPERTY(PRESSED_IMAGE, "pressed_image", IMAGE, K(TEXTUREBUTTON), STYLE),
    PROPERTY(DISABLED_IMAGE, "disabled_image", IMAGE, K(TEXTUREBUTTON), STYLE),
    PROPERTY(FOCUSED_IMAGE, "focused_image", IMAGE, K(TEXTUREBUTTON), STYLE),
    PROPERTY(IMAGE_MODE, "image_mode", UI_IMAGE_MODE, ALL_NODES & ~K(NINEPATCH), STYLE),
    PROPERTY(PATCH, "patch", NINEPATCH, K(NINEPATCH) | K(TEXTUREBUTTON), STYLE),
    [UI_PROP_CANVAS] = {{"canvas", 6}, TYPE_CANVAS, K(CANVASVIEW), UI_GROUP_CONTENT, UI_DOMAIN_NONE, 0, 0, 0, true},
    PROPERTY(STRETCH, "stretch", BOOL, K(CANVASVIEW), LAYOUT),
    NUMBER(RANGE_MINIMUM, "range_minimum", FLOAT, RANGES, VALUE, -1e9, 1e9),
    NUMBER(RANGE_MAXIMUM, "range_maximum", FLOAT, RANGES, VALUE, -1e9, 1e9),
    PROPERTY(RANGE_VALUE, "range_value", FLOAT, RANGES, VALUE),
    SENTINEL(RANGE_STEP, "range_step", FLOAT, RANGES, VALUE, 1e-9, 2e9, 0),
    PROPERTY(RANGE_AXIS, "range_axis", UI_AXIS, (RANGES & ~K(SPINBOX)) | K(SEPARATOR), STYLE),
    PROPERTY(RANGE_REVERSED, "range_reversed", BOOL, RANGES & ~K(SPINBOX), STYLE),
    NUMBER(PAGE_SIZE, "page_size", FLOAT, SCROLLBARS, VALUE, 0, 1e9),
    PROPERTY(CHECKED, "checked", BOOL, TOGGLES | BUTTONS, VALUE),
    PROPERTY(TOGGLE, "toggle", BOOL, BUTTONS, BEHAVIOR),
    BYTES(TOGGLE_GROUP, "toggle_group", TOGGLES | BUTTONS, BEHAVIOR, 128),
    BOUNDS(CHOICES, "choices", ARRAY, K(OPTIONBUTTON) | K(MENUBUTTON), CONTENT, COUNT, 1, UI_CHOICE_LIMIT, 0),
    NUMBER(SELECTED, "selected", INT, K(OPTIONBUTTON), VALUE, 0, UI_CHOICE_LIMIT - 1),
    PROPERTY(DROPDOWN, "dropdown", BOOL, K(OPTIONBUTTON), BEHAVIOR),
    PROPERTY(COLOR, "color", COLOR, K(COLORPICKER) | K(COLORPICKERBUTTON), VALUE),
    PROPERTY(EXPANDED, "expanded", BOOL, K(FOLDPANEL), VALUE),
    NUMBER(ACTIVE_TAB, "active_tab", INT, K(TABPANEL), VALUE, 0, UI_CHILD_LIMIT - 1),
    PROPERTY(MODAL, "modal", BOOL, K(POPUP) | K(WINDOW), BEHAVIOR),
    PROPERTY(DISMISS_OUTSIDE, "dismiss_outside", BOOL, K(POPUP) | K(DIALOG), BEHAVIOR),
    PROPERTY(RESIZABLE, "resizable", BOOL, K(WINDOW), BEHAVIOR),
    PROPERTY(LOCATION, "location", STRING, K(FILEDIALOG), CONTENT),
    PROPERTY(DIRECTORIES, "directories", BOOL, K(FILEDIALOG), BEHAVIOR),
    PROPERTY(EXTENSION, "extension", STRING, K(FILEDIALOG), BEHAVIOR),
    BOUNDS(ITEMS, "items", ARRAY, COLLECTIONS, CONTENT, COUNT, 0, UI_ITEM_LIMIT, 0),
    NUMBER(ITEM_SIZE, "item_size", VEC2, COLLECTIONS, LAYOUT, 1, 10000),
    PROPERTY(MULTIPLE, "multiple", BOOL, COLLECTIONS, BEHAVIOR),
    PROPERTY(TOOLTIP_DELAY, "tooltip_delay", FLOAT, ALL_NODES & ~K(TOOLTIP), BEHAVIOR),
    PROPERTY(SCROLLBAR_ARROWS, "arrows", BOOL, SCROLLBARS, STYLE),
    BOUNDS(TEXT_RUNS, "text_runs", ARRAY, K(LABEL), CONTENT, COUNT, 0, UI_TEXT_RUN_LIMIT, 0),
    PROPERTY(VIRTUALIZED, "virtualized", BOOL, COLLECTIONS, BEHAVIOR),
    BOUNDS(ANIMATIONS, "animations", ARRAY, K(ANIMATEDIMAGE), ANIMATION, COUNT, 1, ANIMATION_CLIP_LIMIT, 0),
    BYTES(ANIMATION, "animation", K(ANIMATEDIMAGE), ANIMATION, 128),
    PROPERTY(AUTOPLAY, "autoplay", BOOL, K(ANIMATEDIMAGE), ANIMATION),
    NUMBER(ANIMATION_SPEED, "speed", FLOAT, K(ANIMATEDIMAGE), ANIMATION, 0.01, 32),
};

_Static_assert(UI_CONTROL_COUNT <= 64, "UI controls need to fit in the property bitset");

bool ui_property_applies(UiKind kind, UiPropertyId property)
{
    return (unsigned)kind < UI_CONTROL_COUNT && (unsigned)property < UI_PROPERTY_COUNT &&
           (ui_property_specs[property].controls & (UINT64_C(1) << kind)) != 0;
}

bool ui_property_link_override(UiPropertyId property)
{
    if (property <= UI_PROP_STYLE_LAST) return ui_property_specs[property].name.length != 0;
    switch (property) {
    case UI_PROP_NAME: case UI_PROP_LAYOUT_AXIS: case UI_PROP_RATIO: case UI_PROP_SPLIT:
    case UI_PROP_FONT: case UI_PROP_TEXT_ALIGN: case UI_PROP_TEXT_WRAP: case UI_PROP_LETTER_SPACING:
    case UI_PROP_LINE_SPACING: case UI_PROP_DIRECTION: case UI_PROP_TINT: case UI_PROP_BACKGROUND:
    case UI_PROP_THEME: case UI_PROP_VARIATION: case UI_PROP_IMAGE_MODE:
    case UI_PROP_ANIMATION: case UI_PROP_AUTOPLAY: case UI_PROP_ANIMATION_SPEED:
        return true;
    default: return false;
    }
}

size_t ui_property_enum_count(UiPropertyId property)
{
    if ((unsigned)property >= UI_PROPERTY_COUNT) return 0;
    const NativeEnum *enumeration = native_enum(ui_property_specs[property].type);
    if (!enumeration) return 0;
    // Text can be placed at either edge or the center of its content area.
    return property == UI_PROP_TEXT_VALIGN ? UI_STRETCH : enumeration->count;
}

bool ui_property_number_valid(UiPropertyId property, double value)
{
    if ((unsigned)property >= UI_PROPERTY_COUNT) return false;
    const UiPropertySpec *spec = &ui_property_specs[property];
    if (spec->domain != UI_DOMAIN_NUMBER && spec->domain != UI_DOMAIN_SENTINEL) return false;
    return (value >= spec->minimum && value <= spec->maximum) || (spec->domain == UI_DOMAIN_SENTINEL && value == spec->sentinel);
}

UiPropertyId ui_property_lookup(Text name)
{
    for (unsigned i = 0; i < UI_PROPERTY_COUNT; ++i) {
        if (ui_property_specs[i].name.length && text_equal(ui_property_specs[i].name, name)) return (UiPropertyId)i;
    }
    return UI_PROPERTY_COUNT;
}

Text ui_property_group_name(UiPropertyGroup group)
{
    static const char *const names[] = {"layout", "content", "style", "value", "behavior", "text_shadow", "animation"};
    return text_from_cstr(names[group]);
}

typedef struct {
    size_t offset;
    unsigned flag;
    bool layout_options;
} UiStyleField;

#define OFFSET_NODE(field) offsetof(UiStyle, field)
#define OFFSET_OPTIONS(field) offsetof(UiLayoutOptions, field)
#define IS_LAYOUT_NODE false
#define IS_LAYOUT_OPTIONS true
static const UiStyleField style_fields[] = {
#define STYLE(id, name, field, type, parameter, group, kinds, domain, lo, hi, special, flag, storage) \
    [UI_PROP_##id] = {OFFSET_##storage(field), flag, IS_LAYOUT_##storage},
#include "ui_style_properties.def"
#undef STYLE
};

_Static_assert(UI_PROP_STYLE_LAST + 1 == sizeof style_fields / sizeof *style_fields && UI_PROP_STYLE_LAST < UI_PROP_LAYOUT_AXIS,
               "ui.style properties must stay in the reserved ID range");

bool ui_read_insets(Value value, UiInsets *insets)
{
    if (value.kind == VALUE_VEC2) {
        Vec2 pair = value.as.vec2;
        *insets = (UiInsets){pair.x, pair.y, pair.x, pair.y};
    } else if (value.kind == VALUE_RECT) {
        Rect values = value.as.rect;
        *insets = (UiInsets){values.x, values.y, values.width, values.height};
    } else {
        Value scalar;
        if (value_coerce(value, TYPE_FLOAT, &scalar)) return false;
        double inset = scalar.as.decimal;
        *insets = (UiInsets){inset, inset, inset, inset};
    }
    return true;
}

const char *ui_style_property(UiKind kind, UiPropertyId property, Value value, UiStyle *style,
                              UiLayoutOptions *options, unsigned *fields)
{
    if ((unsigned)property > UI_PROP_STYLE_LAST) return "expected a UI style property";
    const UiStyleField *member = &style_fields[property];
    const UiPropertySpec *spec = &ui_property_specs[property];
    if (!ui_property_applies(kind, property)) {
        if (property == UI_PROP_COLUMNS) return "columns apply to grids and must be in 1..256";
        if (property == UI_PROP_ANCHOR) return "anchor applies to anchor and aspect ratio containers";
        return "property does not apply to this UI control";
    }
    void *field = (char *)(member->layout_options ? (void *)options : (void *)style) + member->offset;
    Value input;
    if (spec->type != TYPE_RECT && value_coerce(value, spec->type, &input)) return "value does not match the UI style property type";
    switch (spec->type) {
    case TYPE_VEC2: *(Vec2 *)field = input.as.vec2; break;
    case TYPE_COLOR: *(uint32_t *)field = input.as.color; break;
    case TYPE_RECT:
        if (!ui_read_insets(value, field)) return "padding and margin require a number, vec2 or rect";
        break;
    case TYPE_UI_ALIGN:
        if ((uint64_t)input.as.enumeration.integer >= ui_property_enum_count(property))
            return "invalid UI alignment value";
        *(UiAlign *)field = (UiAlign)input.as.enumeration.integer;
        break;
    case TYPE_FLOAT: *(double *)field = input.as.decimal; break;
    case TYPE_BOOL: *(bool *)field = input.as.boolean; break;
    case TYPE_INT:
        if (!ui_property_number_valid(property, (double)input.as.integer))
            return property == UI_PROP_COLUMNS ? "columns apply to grids and must be in 1..256" : "UI layer exceeds the supported range";
        *(int *)field = (int)input.as.integer;
        break;
    default: return "invalid UI style property";
    }
    *fields |= member->flag;
    return NULL;
}

static Value style_property_default(UiKind kind, UiPropertyId property)
{
    UiStyle style = ui_default_style(kind);
    UiLayoutOptions options = ui_default_layout_options();
    const UiStyleField *member = &style_fields[property];
    const void *field = (const char *)(member->layout_options ? (const void *)&options : (const void *)&style) + member->offset;
    switch (ui_property_specs[property].type) {
    case TYPE_VEC2: return (Value){.kind = VALUE_VEC2, .as.vec2 = *(const Vec2 *)field};
    case TYPE_COLOR: return (Value){.kind = VALUE_COLOR, .as.color = *(const uint32_t *)field};
    case TYPE_RECT: {
        UiInsets insets = *(const UiInsets *)field;
        return (Value){.kind = VALUE_RECT, .as.rect = {insets.left, insets.top, insets.right, insets.bottom}};
    }
    case TYPE_UI_ALIGN: {
        UiAlign align = *(const UiAlign *)field;
        if (align == UI_ALIGN_UNSET) return (Value){.kind = VALUE_NIL};
        return (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_ALIGN, align}};
    }
    case TYPE_FLOAT: return (Value){.kind = VALUE_FLOAT, .as.decimal = *(const double *)field};
    case TYPE_BOOL: return value_bool(*(const bool *)field);
    case TYPE_INT: return value_integer(*(const int *)field);
    default: return (Value){.kind = VALUE_NIL};
    }
}

Value ui_property_default(UiKind kind, UiPropertyId property)
{
    if ((unsigned)property <= UI_PROP_STYLE_LAST) return style_property_default(kind, property);
    switch (property) {
    case UI_PROP_LAYOUT_AXIS: return (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_AXIS, ui_default_layout_options().axis}};
    case UI_PROP_RATIO: return (Value){.kind = VALUE_FLOAT, .as.decimal = ui_default_layout_options().ratio};
    case UI_PROP_SPLIT: return (Value){.kind = VALUE_FLOAT, .as.decimal = ui_default_layout_options().split};
    case UI_PROP_TITLE: return value_string(ui_default_title(kind, (Text){0}, false));
    case UI_PROP_NAME: case UI_PROP_TEXT: case UI_PROP_VARIATION:
    case UI_PROP_TOGGLE_GROUP: case UI_PROP_EXTENSION: return value_string((Text){0});
    case UI_PROP_TEXT_ALIGN: return (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_FONT_ALIGN, TEXT_ALIGN_LEFT}};
    case UI_PROP_DIRECTION: return (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_FONT_DIRECTION, TEXT_DIRECTION_AUTO}};
    case UI_PROP_TEXT_WRAP: case UI_PROP_LETTER_SPACING: case UI_PROP_LINE_SPACING:
    case UI_PROP_PAGE_SIZE: return (Value){.kind = VALUE_FLOAT, .as.decimal = 0};
    case UI_PROP_RANGE_STEP: return kind == UI_SPINBOX ? (Value){.kind = VALUE_NIL} :
                                                      (Value){.kind = VALUE_FLOAT, .as.decimal = 0};
    case UI_PROP_TINT: case UI_PROP_COLOR: return (Value){.kind = VALUE_COLOR, .as.color = UINT32_MAX};
    case UI_PROP_IMAGE_MODE: return (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_IMAGE_MODE, UI_IMAGE_STRETCH}};
    case UI_PROP_RANGE_AXIS: return (Value){.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_AXIS, ui_default_range_style(kind).axis}};
    case UI_PROP_STRETCH: case UI_PROP_RANGE_REVERSED: case UI_PROP_CHECKED: case UI_PROP_TOGGLE:
    case UI_PROP_DROPDOWN: case UI_PROP_MODAL: case UI_PROP_DIRECTORIES: case UI_PROP_MULTIPLE:
    case UI_PROP_SCROLLBAR_ARROWS: return value_bool(false);
    case UI_PROP_SELECTED: return value_integer(0);
    case UI_PROP_EXPANDED: case UI_PROP_RESIZABLE: case UI_PROP_VIRTUALIZED: case UI_PROP_AUTOPLAY: return value_bool(true);
    case UI_PROP_ANIMATION: return value_string(text_from_cstr("default"));
    case UI_PROP_ANIMATION_SPEED: return (Value){.kind = VALUE_FLOAT, .as.decimal = 1};
    case UI_PROP_DISMISS_OUTSIDE: return value_bool(kind == UI_POPUP);
    case UI_PROP_LOCATION: return value_string(text_from_cstr("."));
    case UI_PROP_ITEM_SIZE: return (Value){.kind = VALUE_VEC2, .as.vec2 = {96, 24}};
    case UI_PROP_TOOLTIP_DELAY: return (Value){.kind = VALUE_FLOAT, .as.decimal = 0.5};
    default: return (Value){.kind = VALUE_NIL};
    }
}

Text ui_property_default_rule(UiKind kind, UiPropertyId property)
{
    switch (property) {
    case UI_PROP_TITLE:
        if (kind == UI_FOLDPANEL) return text_from_cstr("name");
        if (kind == UI_FILEDIALOG) return text_from_cstr("directories");
        break;
    case UI_PROP_RANGE_VALUE: return text_from_cstr("range_minimum");
    case UI_PROP_RANGE_STEP:
        if (kind == UI_SPINBOX) return text_from_cstr("spinbox_increment");
        break;
    case UI_PROP_ACTIVE_TAB: return text_from_cstr("first_child");
    case UI_PROP_CHILD_HORIZONTAL: case UI_PROP_CHILD_VERTICAL: return text_from_cstr("child_alignment");
    case UI_PROP_TEXT_VALIGN: return text_from_cstr("control_text_alignment");
    default: break;
    }
    return (Text){0};
}

Vec2 ui_property_component_minimum(UiKind kind, UiPropertyId property)
{
    double lower = ui_property_specs[property].minimum;
    return (Vec2){property == UI_PROP_ITEM_SIZE && kind != UI_GRIDVIEW ? 0 : lower, lower};
}

bool ui_valid_insets(UiInsets insets)
{
    return ui_property_number_valid(UI_PROP_PADDING, insets.left) && ui_property_number_valid(UI_PROP_PADDING, insets.top) &&
           ui_property_number_valid(UI_PROP_PADDING, insets.right) && ui_property_number_valid(UI_PROP_PADDING, insets.bottom);
}

static bool valid_pair(UiPropertyId property, Vec2 value)
{
    return ui_property_number_valid(property, value.x) && ui_property_number_valid(property, value.y);
}

bool ui_valid_style(UiStyle style)
{
    return valid_pair(UI_PROP_SIZE, style.size) && valid_pair(UI_PROP_MINIMUM, style.minimum) &&
           valid_pair(UI_PROP_OFFSET, style.offset) && valid_pair(UI_PROP_ANCHOR, style.anchor) &&
           valid_pair(UI_PROP_SHADOW_OFFSET, style.shadow_offset) &&
           ui_valid_insets(style.padding) && ui_valid_insets(style.margin) &&
           ui_property_number_valid(UI_PROP_SPACING, style.spacing) && ui_property_number_valid(UI_PROP_FONT_SIZE, style.font_size) &&
           ui_property_number_valid(UI_PROP_COLUMNS, style.columns) &&
           (unsigned)style.child_horizontal <= UI_ALIGN_COUNT && (unsigned)style.child_vertical <= UI_ALIGN_COUNT &&
           ((unsigned)style.text_valign < UI_STRETCH || style.text_valign == UI_ALIGN_UNSET);
}

bool ui_valid_layout_options(UiLayoutOptions options)
{
    return valid_pair(UI_PROP_MAXIMUM, options.maximum) && valid_pair(UI_PROP_WEIGHT, options.weight) &&
           (unsigned)options.axis < UI_AXIS_COUNT && ui_property_number_valid(UI_PROP_RATIO, options.ratio) &&
           ui_property_number_valid(UI_PROP_SPLIT, options.split);
}

static const ParameterInfo ui_event_bool = {.name = {"value", 5}, .type = TYPE_BOOL};
static const ParameterInfo ui_event_float = {.name = {"value", 5}, .type = TYPE_FLOAT};
static const ParameterInfo ui_event_int = {.name = {"value", 5}, .type = TYPE_INT};
static const ParameterInfo ui_event_color = {.name = {"value", 5}, .type = TYPE_COLOR};
static const ParameterInfo ui_event_text = {.name = {"text", 4}, .type = TYPE_STRING};
static const SignalInfo ui_animation_finished_info = {.name = {"animation_finished", 18}};
static const SignalInfo ui_pressed_info = {.name = {"pressed", 7}};
static const SignalInfo ui_focused_info = {.name = {"focused", 7}};
static const SignalInfo ui_blurred_info = {.name = {"blurred", 7}};
static const SignalInfo ui_toggle_info = {.name = {"changed", 7}, .parameters = &ui_event_bool, .count = 1};
static const SignalInfo ui_range_info = {.name = {"changed", 7}, .parameters = &ui_event_float, .count = 1};
static const SignalInfo ui_expansion_info = {.name = {"expansion_changed", 17}, .parameters = &ui_event_int, .count = 1};
static const SignalInfo ui_drag_started_info = {.name = {"drag_started", 12}};
static const SignalInfo ui_drag_entered_info = {.name = {"drag_entered", 12}};
static const SignalInfo ui_drag_exited_info = {.name = {"drag_exited", 11}};
static const SignalInfo ui_drag_ended_info = {.name = {"drag_ended", 10}, .parameters = &ui_event_bool, .count = 1};
static const SignalInfo ui_item_activate_info = {.name = {"activated", 9}, .parameters = &ui_event_int, .count = 1};
static const SignalInfo ui_option_info = {.name = {"changed", 7}, .parameters = &ui_event_int, .count = 1};
static const SignalInfo ui_color_info = {.name = {"changed", 7}, .parameters = &ui_event_color, .count = 1};
static const SignalInfo ui_edit_info = {.name = {"changed", 7}, .parameters = &ui_event_text, .count = 1};
static const SignalInfo ui_submit_info = {.name = {"submitted", 9}, .parameters = &ui_event_text, .count = 1};

const SignalInfo *ui_event_definition(UiKind kind, UiEvent event)
{
    if (!ui_event_supported(kind, event)) return NULL;
    const SignalInfo *definition = NULL;
    switch (event) {
    case UI_EVENT_ANIMATION_FINISHED: definition = &ui_animation_finished_info; break;
    case UI_EVENT_PRESSED: definition = &ui_pressed_info; break;
    case UI_EVENT_FOCUSED: definition = &ui_focused_info; break;
    case UI_EVENT_BLURRED: definition = &ui_blurred_info; break;
    case UI_EVENT_ACTIVATED: definition = &ui_item_activate_info; break;
    case UI_EVENT_EXPANSION_CHANGED: definition = &ui_expansion_info; break;
    case UI_EVENT_DRAG_STARTED: definition = &ui_drag_started_info; break;
    case UI_EVENT_DRAG_ENTERED: definition = &ui_drag_entered_info; break;
    case UI_EVENT_DRAG_EXITED: definition = &ui_drag_exited_info; break;
    case UI_EVENT_DRAG_ENDED: definition = &ui_drag_ended_info; break;
    case UI_EVENT_SUBMITTED: definition = &ui_submit_info; break;
    case UI_EVENT_CHANGED:
        switch (kind) {
        case UI_CHECKBOX: case UI_TOGGLESWITCH: case UI_BUTTON: case UI_TEXTUREBUTTON:
        case UI_FOLDPANEL: case UI_POPUP: case UI_DIALOG: case UI_WINDOW: case UI_POPUPMENU: case UI_FILEDIALOG:
            definition = &ui_toggle_info;
            break;
        case UI_SLIDER: case UI_HSLIDER: case UI_VSLIDER: case UI_PROGRESSBAR:
        case UI_SCROLLBAR: case UI_HSCROLLBAR: case UI_VSCROLLBAR: case UI_SPINBOX: definition = &ui_range_info; break;
        case UI_COLORPICKER: case UI_COLORPICKERBUTTON: definition = &ui_color_info; break;
        case UI_LISTVIEW: case UI_GRIDVIEW: case UI_TREEVIEW:
        case UI_OPTIONBUTTON: case UI_MENUBUTTON: case UI_TABPANEL: definition = &ui_option_info; break;
        case UI_TEXTBOX: case UI_TEXTAREA: definition = &ui_edit_info; break;
        default: break;
        }
        break;
    default: break;
    }
    return definition;
}
