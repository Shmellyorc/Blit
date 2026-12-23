#ifndef BLIT_UI_REGISTRY_H
#define BLIT_UI_REGISTRY_H

#include "bytecode.h"
#include "ui.h"

typedef enum {
    UI_CHILD_NONE, UI_CHILD_NODES, UI_CHILD_INLINE, UI_CHILD_SPLIT, UI_CHILD_LIST,
    UI_CHILD_MENU_BAR, UI_CHILD_MENU_ENTRY, UI_CHILD_MENU_ROWS, UI_CHILD_PRIVATE, UI_CHILD_FREE,
} UiChildPolicy;

enum {
    UI_CONTROL_CLIP = 1u << 0,
    UI_CONTROL_FOCUS = 1u << 1,
    UI_CONTROL_TEXT = 1u << 2,
    UI_CONTROL_FLOATING = 1u << 3,
    UI_CONTROL_TITLED = 1u << 4,
    UI_CONTROL_COLLECTION = 1u << 5,
};

typedef struct {
    NativeId constructor;
    UiChildPolicy children;
    unsigned traits;
    uint32_t parts;
} UiControlSpec;

extern const UiControlSpec ui_control_specs[UI_CONTROL_COUNT];
extern const Text ui_control_names[UI_CONTROL_COUNT];
extern const Text ui_part_names[UI_PART_COUNT];
extern const Text ui_part_state_names[UI_PART_STATE_COUNT];

static inline bool ui_control_has(UiKind kind, unsigned trait)
{
    return (unsigned)kind < UI_CONTROL_COUNT && (ui_control_specs[kind].traits & trait) != 0;
}

enum { UI_NODE_BUILTIN_FIELDS = UI_EVENT_COUNT + 2 };
NativeMember ui_node_member_at(UiKind kind, size_t index, NativeId *operation);
NativeMember ui_node_member(UiKind kind, Text name, NativeId *operation);

UiKind ui_control_from_constructor(NativeId constructor);
Text ui_child_policy_name(UiChildPolicy policy);
static inline size_t ui_child_policy_limit(UiChildPolicy policy)
{
    switch (policy) {
    case UI_CHILD_NONE: return 0;
    case UI_CHILD_SPLIT: return 2;
    default: return UI_CHILD_LIMIT;
    }
}

bool ui_controls_accept_child(UiKind parent, UiKind child, bool authoring);
unsigned ui_control_part_states(UiKind kind, UiPart part);
bool ui_control_part_accepts(UiKind kind, UiPart part, UiPartState state);
UiLayoutOptions ui_default_layout_options(void);
UiRangeStyle ui_default_range_style(UiKind kind);
UiRange ui_default_range(UiKind kind, double minimum, double maximum);
const char *ui_validate_range(UiRange range);
Text ui_default_title(UiKind kind, Text name, bool directories);

enum { UI_CHOICE_LIMIT = 256, UI_CHOICE_CAPTION_BYTES = 4096, UI_TEXT_RUN_LIMIT = 4096 };
const SignalInfo *ui_event_definition(UiKind kind, UiEvent event);
const char *ui_validate_choices(UiKind kind, size_t count, int64_t selected);

/* Property IDs are persisted by blueprint assets. Add new entries at the end. */
typedef enum {
#define STYLE(id, name, field, type, parameter, group, kinds, domain, lo, hi, special, flag, storage) UI_PROP_##id,
#include "ui_style_properties.def"
#undef STYLE
    UI_PROP_STYLE_LAST = UI_PROP_SHADOW_OFFSET,
    UI_PROP_LAYOUT_AXIS = 32, UI_PROP_RATIO, UI_PROP_SPLIT,
    UI_PROP_NAME, UI_PROP_TEXT, UI_PROP_TITLE, UI_PROP_FONT, UI_PROP_TEXT_ALIGN, UI_PROP_TEXT_WRAP,
    UI_PROP_LETTER_SPACING, UI_PROP_LINE_SPACING, UI_PROP_DIRECTION, UI_PROP_TINT, UI_PROP_BACKGROUND,
    UI_PROP_THEME, UI_PROP_VARIATION, UI_PROP_IMAGE, UI_PROP_HOVER_IMAGE, UI_PROP_PRESSED_IMAGE,
    UI_PROP_DISABLED_IMAGE, UI_PROP_FOCUSED_IMAGE, UI_PROP_IMAGE_MODE, UI_PROP_PATCH, UI_PROP_CANVAS, UI_PROP_STRETCH,
    UI_PROP_RANGE_MINIMUM, UI_PROP_RANGE_MAXIMUM, UI_PROP_RANGE_VALUE, UI_PROP_RANGE_STEP, UI_PROP_RANGE_AXIS,
    UI_PROP_RANGE_REVERSED, UI_PROP_PAGE_SIZE, UI_PROP_CHECKED, UI_PROP_TOGGLE, UI_PROP_TOGGLE_GROUP, UI_PROP_CHOICES,
    UI_PROP_SELECTED, UI_PROP_DROPDOWN, UI_PROP_COLOR, UI_PROP_EXPANDED, UI_PROP_ACTIVE_TAB, UI_PROP_MODAL,
    UI_PROP_DISMISS_OUTSIDE, UI_PROP_RESIZABLE, UI_PROP_LOCATION, UI_PROP_DIRECTORIES, UI_PROP_EXTENSION,
    UI_PROP_ITEMS, UI_PROP_ITEM_SIZE, UI_PROP_MULTIPLE, UI_PROP_TOOLTIP_DELAY, UI_PROP_SCROLLBAR_ARROWS,
    UI_PROP_TEXT_RUNS, UI_PROP_VIRTUALIZED, UI_PROP_ANIMATIONS, UI_PROP_ANIMATION, UI_PROP_AUTOPLAY,
    UI_PROP_ANIMATION_SPEED, UI_PROPERTY_COUNT,
} UiPropertyId;

typedef enum { UI_GROUP_LAYOUT, UI_GROUP_CONTENT, UI_GROUP_STYLE, UI_GROUP_VALUE, UI_GROUP_BEHAVIOR, UI_GROUP_TEXT_SHADOW, UI_GROUP_ANIMATION } UiPropertyGroup;

typedef enum { UI_DOMAIN_NONE, UI_DOMAIN_NUMBER, UI_DOMAIN_SENTINEL, UI_DOMAIN_BYTES, UI_DOMAIN_COUNT } UiPropertyDomain;

typedef struct {
    Text name;
    Type type;
    uint64_t controls;
    UiPropertyGroup group;
    UiPropertyDomain domain;
    double minimum, maximum, sentinel;
    bool runtime_only;
} UiPropertySpec;

extern const UiPropertySpec ui_property_specs[UI_PROPERTY_COUNT];
bool ui_property_applies(UiKind kind, UiPropertyId property);
bool ui_property_link_override(UiPropertyId property);
bool ui_property_number_valid(UiPropertyId property, double value);
size_t ui_property_enum_count(UiPropertyId property);
UiPropertyId ui_property_lookup(Text name);
Text ui_property_group_name(UiPropertyGroup group);
Value ui_property_default(UiKind kind, UiPropertyId property);
Text ui_property_default_rule(UiKind kind, UiPropertyId property);
Vec2 ui_property_component_minimum(UiKind kind, UiPropertyId property);
bool ui_valid_layout_options(UiLayoutOptions options);
bool ui_read_insets(Value value, UiInsets *insets);
const char *ui_style_property(UiKind kind, UiPropertyId property, Value value, UiStyle *style,
                              UiLayoutOptions *options, unsigned *fields);

#endif
