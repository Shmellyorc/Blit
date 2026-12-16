#include "ui_internal.h"
#ifdef BLIT_ENABLE_LOCALE
#include "localization.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void destroy_headers(UiPageLayout *pages)
{
    for (size_t i = 0; i < pages->count; ++i) text_layout_destroy(&pages->headers[i].caption);
    free(pages->headers);
    free(pages);
}

static void clear_choice_labels(UiNode *node)
{
    if (node->node_overrides && node->node_overrides->choice_labels) {
        TextLayout *labels = node->node_overrides->choice_labels;
        for (size_t i = 0; i < node->choice_count; ++i) text_layout_destroy(&labels[i]);
        free(labels);
        node->node_overrides->choice_labels = NULL;
    }
}

bool ui_make_node_overrides(UiNode *node)
{
    if (!node->node_overrides) node->node_overrides = calloc(1, sizeof *node->node_overrides);
    return node->node_overrides != NULL;
}

static void refresh_pages(UiNode *node)
{
    if (!node || !ui_has_header(node->kind)) return;
    UiPageLayout *pages = ui_pages(node);
    if (node->kind == UI_TABPANEL &&
        (!pages->active || !pages->active->style.visible || !pages->active->style.enabled)) {
        pages->active = NULL;
        for (size_t i = 0; i < node->child_count; ++i) {
            UiNode *child = node->children[i];
            if (child->style.visible && child->style.enabled) {
                pages->active = child;
                break;
            }
        }
    }
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        child->suppressed = node->kind == UI_TABPANEL ? child != pages->active : !pages->expanded;
    }
    ui_dirty(node, true);
}

int64_t ui_tab_index(const UiNode *node)
{
    const UiPageLayout *pages = ui_pages(node);
    if (node->kind == UI_TABPANEL && pages->active) {
        for (size_t i = 0; i < node->child_count; ++i) {
            if (node->children[i] == pages->active) return (int64_t)i;
        }
    }
    return -1;
}

const char *ui_select_tab(UiNode *node, int64_t index)
{
    if (node->kind != UI_TABPANEL || index < 0 || (uint64_t)index >= node->child_count) {
        return "tab selection requires a tab panel and a valid child index";
    }
    UiNode *child = node->children[index];
    if (!child->style.visible || !child->style.enabled) return "tab is hidden or disabled";
    UiPageLayout *pages = ui_pages(node);
    if (pages->active != child) {
        if (pages->active) pages->active->suppressed = true;
        pages->active = child;
        child->suppressed = false;
        ui_dirty(node, true);
    }
    return NULL;
}

bool ui_expanded(const UiNode *node)
{
    return node->kind == UI_FOLDPANEL && ui_pages(node)->expanded;
}

void ui_set_expanded(UiNode *node, bool expanded)
{
    if (node->kind == UI_FOLDPANEL && ui_pages(node)->expanded != expanded) {
        ui_pages(node)->expanded = expanded;
        refresh_pages(node);
    }
}

static void canvas_view_resized(CanvasObserver *observer)
{
    UiCanvasBinding *binding = (UiCanvasBinding *)observer;
    ui_dirty(binding->node, true);
}

const char *ui_set_canvas(UiNode *node, Canvas *canvas, bool stretch)
{
    if (node->kind != UI_CANVASVIEW) return "canvas source requires a canvas view";
    UiCanvasBinding *binding = node->node_overrides ? node->node_overrides->canvas : NULL;
    if (!binding) {
        if (!canvas) return NULL;
        if (!ui_make_node_overrides(node)) return "out of memory configuring canvas view";
        binding = calloc(1, sizeof *binding);
        if (!binding) return "out of memory binding canvas view";
        binding->observer.resized = canvas_view_resized;
        binding->node = node;
        node->node_overrides->canvas = binding;
    }
    binding->stretch = stretch;
    if (binding->canvas != canvas) {
        if (binding->canvas) canvas_unobserve(binding->canvas, &binding->observer);
        binding->canvas = canvas;
        if (canvas) canvas_observe(canvas, &binding->observer);
        ui_dirty(node, true);
    }
    return NULL;
}

const char *ui_set_image_mode(UiNode *node, UiImageMode mode)
{
    if (node->kind != UI_IMAGE || (unsigned)mode >= UI_IMAGE_MODE_COUNT) return "invalid image display mode";
    if (!node->node_overrides && mode == UI_IMAGE_STRETCH) return NULL;
    if (!ui_make_node_overrides(node)) return "out of memory configuring UI image";
    node->node_overrides->image_mode = mode;
    return NULL;
}

static bool finite_vector(Vec2 value, double limit)
{
    return fabs(value.x) <= limit && fabs(value.y) <= limit;
}

bool ui_valid_insets(UiInsets insets)
{
    return insets.left >= 0 && insets.left <= 1e6 && insets.top >= 0 && insets.top <= 1e6 &&
           insets.right >= 0 && insets.right <= 1e6 && insets.bottom >= 0 && insets.bottom <= 1e6;
}

bool ui_valid_style(UiStyle style)
{
    return (style.size.x == -1 || (style.size.x >= 0 && style.size.x <= 1e6)) &&
           (style.size.y == -1 || (style.size.y >= 0 && style.size.y <= 1e6)) &&
           style.minimum.x >= 0 && style.minimum.y >= 0 && finite_vector(style.minimum, 1e6) &&
           finite_vector(style.offset, 1e6) && style.anchor.x >= 0 && style.anchor.x <= 1 &&
           style.anchor.y >= 0 && style.anchor.y <= 1 && ui_valid_insets(style.padding) && ui_valid_insets(style.margin) &&
           style.spacing >= 0 && style.spacing <= 1e6 &&
           (style.font_size == 0 || (style.font_size >= 1 && style.font_size <= 512)) &&
           style.columns > 0 && style.columns <= 256;
}

static bool copy_text(Text before, Text *result)
{
    if (!before.length) {
        *result = (Text){0};
        return true;
    }
    char *copy = malloc(before.length);
    if (!copy) {
        return false;
    }
    memcpy(copy, before.data, before.length);
    *result = (Text){copy, before.length};
    return true;
}

UiStyle ui_default_style(UiKind kind)
{
    UiStyle style = {.size = {-1, -1}, .anchor = {0.5, 0.5}, .columns = 1, .visible = true, .enabled = true,
                     .clip = kind == UI_SCROLL || ui_is_collection_kind(kind) || ui_overlay_kind(kind)};
    switch (kind) {
    case UI_TABPANEL: case UI_FOLDPANEL: case UI_CANVASVIEW:
        style.clip = true;
        break;
    case UI_SPLITPANEL: case UI_HSPLIT: case UI_VSPLIT:
        style.spacing = 6;
        style.clip = true;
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
        style.clip = true;
        break;
    case UI_MENUITEM:
        style.minimum = (Vec2){36, 24};
        style.padding = (UiInsets){8, 4, 8, 4};
        style.clip = true;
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
        style.clip = true;
        break;
    case UI_SPINBOX:
        style.minimum = (Vec2){96, 26};
        style.padding = (UiInsets){6, 4, 22, 4};
        style.clip = true;
        break;
    case UI_OPTIONBUTTON: case UI_MENUBUTTON:
        style.minimum = (Vec2){76, 24};
        style.padding = (UiInsets){8, 4, 22, 4};
        break;
    default: break;
    }
    return style;
}

const char *ui_create(UiKind kind, Text name, Text text, UiStyle style, unsigned fields, UiNode **result)
{
    if ((unsigned)kind >= UI_CONTROL_COUNT || kind == UI_ALL) return "invalid UI node kind";
    if (!ui_valid_style(style) || name.length > 128 || text.length > 65536) {
        return "invalid UI style, name or text length";
    }
    UiNode *node = calloc(1, sizeof *node);
    if (!node) {
        return "out of memory creating UI node";
    }
    if (!copy_text(name, &node->name) || !copy_text(text, &node->text)) {
        ui_destroy(node);
        return "out of memory copying UI node text";
    }
    node->kind = kind;
    node->responsive_layout = ui_wraps(kind);
    if (ui_has_header(kind)) {
        if (!ui_make_node_overrides(node) || !(node->node_overrides->pages = calloc(1, sizeof(UiPageLayout)))) {
            ui_destroy(node);
            return "out of memory creating UI page layout";
        }
        ui_pages(node)->expanded = true;
        ui_pages(node)->headers_dirty = true;
        ui_pages(node)->hovered = SIZE_MAX;
        ui_pages(node)->pressed = SIZE_MAX;
    }
    node->authored_style = node->style = style;
    node->style_overrides = fields;
    node->range.maximum = 1;
    node->tint = UINT32_MAX;
    node->caret = text.length;
    node->selection = text.length;
    node->paint_dirty = true;
    ui_dirty(node, true);
    if (ui_overlay_kind(kind)) {
        const char *failure = ui_configure_overlay(node, kind == UI_DIALOG || kind == UI_FILEDIALOG,
                                                    kind == UI_POPUP || kind == UI_POPUPMENU);
        if (failure) {
            ui_destroy(node);
            return failure;
        }
        if (kind == UI_WINDOW) ui_set_window_resizable(node, true);
    }
    if (ui_color_kind(kind)) {
        const char *failure = ui_set_color(node, UINT32_MAX);
        if (failure) {
            ui_destroy(node);
            return failure;
        }
    }
    *result = node;
    return NULL;
}

void ui_destroy(UiNode *node)
{
    if (!node) {
        return;
    }
    ui_detach(node);
    UiNode *tooltip = ui_tooltip(node);
    if (tooltip) ui_detach(tooltip);
    for (size_t i = 0; i < node->child_count; ++i) {
        node->children[i]->parent = NULL;
        node->children[i]->suppressed = false;
        ui_refresh_theme_tree(node->children[i]);
    }
    ui_unlink_theme(node);
    ui_theme_release(node->theme_resource);
    text_layout_destroy(&node->glyphs);
    if (ui_is_text_control(node)) text_layout_destroy(&node->composition_glyphs);
    font_destroy(node->font);
#ifdef BLIT_ENABLE_LOCALE
    font_destroy(node->locale_font);
    localization_destroy_binding(node->localization);
#endif
    ui_destroy_skin(&node->skin);
    if (node->node_overrides) {
        UiCanvasBinding *binding = node->node_overrides->canvas;
        if (binding) {
            if (binding->canvas) canvas_unobserve(binding->canvas, &binding->observer);
            free(binding);
        }
        if (node->node_overrides->pages) destroy_headers(node->node_overrides->pages);
        UiColorPicker *picker = node->node_overrides->color_picker;
        if (picker) {
            for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) text_layout_destroy(&picker->labels[i]);
            free(picker);
        }
    }
    clear_choice_labels(node);
    if (node->node_overrides) ui_free_collection(node->node_overrides->collection);
    if (node->node_overrides) ui_free_file_dialog(node->node_overrides->file_dialog);
    if (node->node_overrides && node->node_overrides->item_template) {
        UiItemTemplate *item_template = node->node_overrides->item_template;
        value_release(item_template->factory);
        value_release(item_template->binder);
        free((char *)item_template->caption.data);
        free(item_template);
    }
    ui_destroy_node_overrides(node->node_overrides);
    for (size_t i = 0; i < node->choice_count; ++i) {
        free((char *)node->choices[i].data);
    }
    free((char *)node->name.data);
    free((char *)node->text.data);
    free(node->text_colors);
    free((char *)node->composition.data);
    free(node->children);
    free(node->choices);
    free(node->paint);
    free(node->columns);
    free(node->rows);
    free(node);
}

void ui_set_handle(UiNode *node, ObjectHandle handle)
{
    node->handle = handle;
}

ObjectHandle ui_handle(const UiNode *node)
{
    return node->handle;
}

UiKind ui_kind(const UiNode *node)
{
    return node->kind;
}

const UiNode *ui_parent(const UiNode *node)
{
    return node->parent;
}

UiNode *ui_child(const UiNode *node, size_t index)
{
    return index < node->child_count ? node->children[index] : NULL;
}

size_t ui_child_count(const UiNode *node)
{
    return node->child_count;
}

size_t ui_public_child_count(const UiNode *node)
{
    return node->kind == UI_FILEDIALOG || ui_has_items(node) ? 0 : node->child_count;
}

bool ui_item_content(const UiNode *node)
{
    for (; node && node->parent; node = node->parent)
        if (ui_has_items(node->parent)) return true;
    return false;
}

bool ui_is_container(const UiNode *node)
{
    if (ui_has_items(node)) return false;
    return node->kind <= UI_LISTVIEW || node->kind == UI_CUSTOM || ui_overlay_kind(node->kind) ||
           node->kind == UI_MENUBAR || node->kind == UI_MENUITEM ||
           (node->kind >= UI_STACKPANEL && node->kind <= UI_CANVASVIEW);
}

bool ui_is_split(const UiNode *node)
{
    return ui_split_kind(node->kind);
}

bool ui_is_text_control(const UiNode *node)
{
    UiKind kind = node->kind;
    return ui_titled_overlay(kind) || kind == UI_LABEL || kind == UI_BUTTON || ui_boolean_kind(kind) || kind == UI_TEXTBOX ||
           kind == UI_TEXTAREA || kind == UI_OPTIONBUTTON || kind == UI_MENUBUTTON ||
           kind == UI_COLORPICKERBUTTON || kind == UI_SPINBOX || kind == UI_MENUITEM;
}

static bool kind_can_focus(UiKind kind)
{
    return kind == UI_BUTTON || kind == UI_TEXTUREBUTTON || ui_boolean_kind(kind) || ui_slider_kind(kind) || ui_scrollbar_kind(kind) ||
           kind == UI_TEXTBOX || kind == UI_TEXTAREA || kind == UI_OPTIONBUTTON || kind == UI_MENUBUTTON || kind == UI_CUSTOM ||
           kind == UI_SPINBOX || kind == UI_MENUITEM || ui_color_kind(kind) || ui_has_header(kind);
}

bool ui_can_focus(const UiNode *node)
{
    return ui_has_items(node) || kind_can_focus(node->kind) || (ui_split_kind(node->kind) && node->visible_children == 2);
}

bool ui_event_supported(UiKind kind, UiEvent event)
{
    switch (event) {
    case UI_EVENT_PRESSED: return kind == UI_BUTTON || kind == UI_TEXTUREBUTTON || kind == UI_CUSTOM || kind == UI_MENUITEM;
    case UI_EVENT_FOCUSED: case UI_EVENT_BLURRED:
        return kind_can_focus(kind) || ui_is_collection_kind(kind);
    case UI_EVENT_ACTIVATED: return ui_is_collection_kind(kind);
    case UI_EVENT_EXPANSION_CHANGED: return kind == UI_TREEVIEW;
    case UI_EVENT_DRAG_STARTED: case UI_EVENT_DRAG_ENTERED: case UI_EVENT_DRAG_EXITED: case UI_EVENT_DRAG_ENDED:
        return kind != UI_TOOLTIP;
    case UI_EVENT_SUBMITTED: return kind == UI_TEXTBOX || kind == UI_TEXTAREA || kind == UI_SPINBOX || kind == UI_FILEDIALOG;
    case UI_EVENT_CHANGED:
        return (ui_overlay_kind(kind) && kind != UI_TOOLTIP) || ui_is_collection_kind(kind) || ui_boolean_kind(kind) || ui_range_kind(kind) ||
               kind == UI_BUTTON || kind == UI_TEXTUREBUTTON ||
               kind == UI_OPTIONBUTTON || kind == UI_MENUBUTTON || ui_color_kind(kind) || kind == UI_TEXTBOX || kind == UI_TEXTAREA || ui_has_header(kind);
    default: return false;
    }
}

Text ui_event_name(size_t index)
{
    static const char *const names[UI_EVENT_COUNT] = {"pressed", "changed", "submitted", "focused", "blurred",
        "activated", "expansion_changed", "drag_started", "drag_entered", "drag_exited", "drag_ended"};
    return index < UI_EVENT_COUNT ? text_from_cstr(names[index]) : (Text){0};
}

bool ui_event(Text name, UiEvent *result)
{
    for (unsigned i = 0; i < UI_EVENT_COUNT; ++i) {
        if (text_equal(name, ui_event_name(i))) {
            *result = (UiEvent)i;
            return true;
        }
    }
    return false;
}

static const UiDragCallbacks no_drag = {.get_data = {.kind = VALUE_NIL}, .can_drop = {.kind = VALUE_NIL},
                                       .on_drop = {.kind = VALUE_NIL}, .preview = {.kind = VALUE_NIL}};

static UiDragBinding *drag_binding(const UiNode *node)
{
    return node && node->node_overrides ? node->node_overrides->drag : NULL;
}

static UiDragBinding *prepare_drag_binding(UiNode *node)
{
    UiDragBinding *binding = drag_binding(node);
    if (binding || !ui_make_node_overrides(node)) return binding;
    binding = calloc(1, sizeof *binding);
    if (binding) {
        binding->callbacks = no_drag;
        node->node_overrides->drag = binding;
    }
    return binding;
}

void ui_set_signal(UiNode *node, UiEvent event, ObjectHandle handle)
{
    if (event >= UI_EVENT_DRAG_STARTED) {
        UiDragBinding *binding = drag_binding(node);
        if (binding) binding->signals[event - UI_EVENT_DRAG_STARTED] = handle;
    } else if (event >= UI_EVENT_ACTIVATED) {
        if (node->node_overrides) node->node_overrides->collection_signals[event - UI_EVENT_ACTIVATED] = handle;
    } else {
        node->signals[event] = handle;
    }
}

bool ui_prepare_signal(UiNode *node, UiEvent event)
{
    if (event >= UI_EVENT_DRAG_STARTED) return prepare_drag_binding(node) != NULL;
    return event < UI_EVENT_ACTIVATED || ui_make_node_overrides(node);
}

ObjectHandle ui_signal(const UiNode *node, UiEvent event)
{
    if (event >= UI_EVENT_DRAG_STARTED) {
        const UiDragBinding *binding = drag_binding(node);
        return binding ? binding->signals[event - UI_EVENT_DRAG_STARTED] : (ObjectHandle){0};
    }
    if (event >= UI_EVENT_ACTIVATED)
        return node->node_overrides ? node->node_overrides->collection_signals[event - UI_EVENT_ACTIVATED] : (ObjectHandle){0};
    return node->signals[event];
}

UiDragCallbacks ui_drag_callbacks(const UiNode *node)
{
    const UiDragBinding *binding = drag_binding(node);
    return binding ? binding->callbacks : no_drag;
}

bool ui_drag_registered(const UiNode *node, bool source)
{
    const UiDragBinding *binding = drag_binding(node);
    return binding && (source ? binding->callbacks.get_data.kind : binding->callbacks.on_drop.kind) != VALUE_NIL;
}

const char *ui_set_drag_callbacks(UiNode *node, UiDragCallbacks callbacks)
{
    UiDragBinding *binding = drag_binding(node);
    if (!binding) {
        if (callbacks.get_data.kind == VALUE_NIL && callbacks.on_drop.kind == VALUE_NIL) return NULL;
        binding = prepare_drag_binding(node);
        if (!binding) return "out of memory storing drag callbacks";
    }
    UiDragCallbacks *stored = &binding->callbacks;
    value_retain(callbacks.get_data);
    value_retain(callbacks.can_drop);
    value_retain(callbacks.on_drop);
    value_retain(callbacks.preview);
    value_release(stored->get_data);
    value_release(stored->can_drop);
    value_release(stored->on_drop);
    value_release(stored->preview);
    *stored = callbacks;
    return NULL;
}

static unsigned subtree_height(const UiNode *node)
{
    const UiNode *tooltip = ui_tooltip(node);
    unsigned height = tooltip ? subtree_height(tooltip) : 0;
    for (size_t i = 0; i < node->child_count; ++i) {
        unsigned child = subtree_height(node->children[i]);
        if (child > height) {
            height = child;
        }
    }
    return height + 1;
}

static bool fits_child(const UiNode *parent, const UiNode *child)
{
    unsigned depth = 0;
    for (const UiNode *ancestor = parent; ancestor; ancestor = ancestor->parent) {
        if (ancestor == child) {
            return false;
        }
        ++depth;
    }
    return depth + subtree_height(child) <= UI_DEPTH_LIMIT;
}

bool ui_accepts_child(const UiNode *parent, const UiNode *child)
{
    if (child->kind == UI_TOOLTIP) return false;
    if (parent->kind == UI_MENUITEM && child->kind != UI_POPUPMENU) return false;
    if (parent->kind == UI_MENUBAR && child->kind != UI_MENUITEM) return false;
    if (parent->kind == UI_POPUPMENU && child->kind != UI_MENUITEM && child->kind != UI_HSEPARATOR) return false;
    return ui_is_container(parent) && parent->child_count < ui_child_limit(parent) &&
           !(ui_overlay_kind(child->kind) && (ui_has_header(parent->kind) || ui_is_split(parent))) &&
           fits_child(parent, child);
}

bool ui_accepts_item_content(const UiNode *view, const UiNode *child)
{
    return ui_has_items(view) && ui_item_factory(view).kind != VALUE_NIL &&
           view->child_count < ui_child_limit(view) && fits_child(view, child);
}

size_t ui_child_limit(const UiNode *node)
{
    if (node->kind == UI_MENUITEM || node->kind == UI_FILEDIALOG) return 1;
    return ui_has_items(node) ? UI_ITEM_LIMIT : ui_is_split(node) ? 2 : UI_CHILD_LIMIT;
}

bool ui_reserve_children(UiNode *parent, size_t count)
{
    return count <= ui_child_limit(parent) && reserve(&parent->children, &parent->child_capacity, count, sizeof *parent->children);
}

void ui_dirty(UiNode *node, bool measure)
{
    while (node) {
        if (node->arrange_dirty && (!measure || node->measure_dirty)) {
            break;
        }
        node->measure_dirty |= measure;
        node->arrange_dirty = true;
        node = ui_in_flow(node) ? node->parent : NULL;
    }
}

static bool inherits_theme(const UiNode *parent)
{
    for (; parent; parent = parent->parent) {
        if (parent->theme_resource) {
            return true;
        }
    }
    return false;
}

static void responsive_child(UiNode *node, bool added)
{
    for (; node; node = node->parent) {
        if (added) ++node->responsive_children;
        else --node->responsive_children;
        bool responsive = node->responsive_children || ui_wraps(node->kind);
        if (responsive == node->responsive_layout) break;
        node->responsive_layout = responsive;
    }
}

bool ui_has_item_templates(const UiNode *node)
{
    return node->has_item_templates;
}

void ui_refresh_item_templates(UiNode *node)
{
    for (; node; node = node->parent) {
        bool present = node->node_overrides && node->node_overrides->item_template;
        for (size_t i = 0; i < node->child_count && !present; ++i)
            present = node->children[i]->has_item_templates;
        if (present == node->has_item_templates) break;
        node->has_item_templates = present;
    }
}

void ui_detach(UiNode *child)
{
    UiNode *parent = child->parent;
    if (!parent) {
        return;
    }
    if (ui_tooltip(parent) == child) {
        parent->node_overrides->tooltip = NULL;
        child->parent = NULL;
        ui_refresh_theme_tree(child);
        return;
    }
    bool affects_layout = ui_participates(child) || (parent->kind == UI_TABPANEL && child->style.visible);
    size_t index = parent->child_count - 1;
    while (parent->children[index] != child) {
        --index;
    }
    --parent->child_count;
    memmove(parent->children + index, parent->children + index + 1, (parent->child_count - index) * sizeof *parent->children);
    child->parent = NULL;
    child->suppressed = false;
    if (child->has_item_templates) ui_refresh_item_templates(parent);
    if (child->responsive_layout && !ui_has_items(parent)) responsive_child(parent, false);
    parent->paint_dirty = true;
    if (parent->kind == UI_TABPANEL) {
        UiPageLayout *pages = ui_pages(parent);
        pages->headers_dirty = true;
        if (pages->active == child) {
            pages->active = NULL;
            refresh_pages(parent);
        }
    }
    if (affects_layout) {
        ui_dirty(parent, true);
    }
    if (inherits_theme(parent)) {
        ui_refresh_theme_tree(child);
    } else {
        ui_dirty(child, true);
    }
}

void ui_attach(UiNode *parent, UiNode *child)
{
    if (child->parent != parent) {
        ui_detach(child);
        child->parent = parent;
        parent->children[parent->child_count++] = child;
        if (child->has_item_templates && !parent->has_item_templates) ui_refresh_item_templates(parent);
        if (child->node_overrides && child->node_overrides->toggle_group.length && ui_checked(child)) {
            ui_set_checked(child, true);
        }
        if (child->responsive_layout && !ui_has_items(parent)) responsive_child(parent, true);
        parent->paint_dirty = true;
        if (parent->kind == UI_TABPANEL) {
            UiPageLayout *pages = ui_pages(parent);
            if (!pages->active && child->style.visible && child->style.enabled) pages->active = child;
            pages->headers_dirty = true;
            child->suppressed = child != pages->active;
        } else if (parent->kind == UI_FOLDPANEL) {
            child->suppressed = !ui_expanded(parent);
        }
        if (ui_participates(child) || (parent->kind == UI_TABPANEL && child->style.visible)) {
            ui_dirty(parent, true);
        }
        if (inherits_theme(parent)) {
            ui_refresh_theme_tree(child);
        }
    }
}

UiNode *ui_find(UiNode *node, Text name)
{
    if (name.length && text_equal(node->name, name)) {
        return node;
    }
    size_t count = ui_public_child_count(node);
    for (size_t i = 0; i < count; ++i) {
        UiNode *match = ui_find(node->children[i], name);
        if (match) {
            return match;
        }
    }
    return NULL;
}

Text ui_name(const UiNode *node)
{
    return node->name;
}

Text ui_text(const UiNode *node)
{
    return node->text;
}

const char *ui_set_styled_text(UiNode *node, Text text, TextColorRun *runs, size_t count)
{
    if (text.length > 65536) {
        return "UI text exceeds 65536 bytes";
    }
    if (!text_equal(node->text, text)) {
        Text replacement;
        if (!copy_text(text, &replacement)) {
            return "out of memory copying UI text";
        }
        free((char *)node->text.data);
        node->text = replacement;
        node->caret = text.length;
        node->selection = text.length;
        if (node->kind == UI_FOLDPANEL) ui_pages(node)->headers_dirty = true;
        ui_dirty(node, true);
    }
    free(node->text_colors);
    node->text_colors = runs;
    node->text_color_count = count;
    return NULL;
}

const char *ui_set_text(UiNode *node, Text text)
{
    return ui_set_styled_text(node, text, NULL, 0);
}

const char *ui_set_font(UiNode *node, const Font *font)
{
    Font *replacement = NULL;
    const char *failure = font ? font_clone(font, &replacement) : NULL;
    if (!failure) {
        font_destroy(node->font);
        node->font = replacement;
        ui_dirty(node, true);
    }
    return failure;
}

#ifdef BLIT_ENABLE_LOCALE
const LocaleBinding *ui_localization(const UiNode *node)
{
    return node->localization;
}

void ui_set_localization(UiNode *node, LocaleBinding *binding)
{
    localization_destroy_binding(node->localization);
    node->localization = binding;
    if (!binding) {
        font_destroy(node->locale_font);
        node->locale_font = NULL;
        node->locale_direction = TEXT_DIRECTION_AUTO;
        ui_dirty(node, true);
    }
}

const char *ui_prepare_locale(const UiNode *node, Text text, const Font *font, TextDirection direction, UiLocaleUpdate *update)
{
    update->direction = direction;
    if (text.length > 65536) {
        return "localized UI text exceeds 65536 bytes";
    }
    if (!text_equal(node->text, text)) {
        if (!copy_text(text, &update->text)) {
            return "out of memory copying localized UI text";
        }
        update->replace_text = true;
    }
    return font ? font_clone(font, &update->font) : NULL;
}

void ui_commit_locale(UiNode *node, UiLocaleUpdate *update)
{
    bool shape = update->replace_text || node->locale_font || update->font || node->locale_direction != update->direction;
    if (update->replace_text) {
        free((char *)node->text.data);
        node->text = update->text;
        node->caret = node->selection = node->text.length;
        node->text_scroll = (Vec2){0};
    }
    font_destroy(node->locale_font);
    node->locale_font = update->font;
    node->locale_direction = update->direction;
    *update = (UiLocaleUpdate){0};
    if (shape) {
        ui_dirty(node, true);
    }
}

void ui_discard_locale(UiLocaleUpdate *update)
{
    free((char *)update->text.data);
    font_destroy(update->font);
    *update = (UiLocaleUpdate){0};
}
#endif

UiStyle ui_style(const UiNode *node)
{
    return node->style;
}

UiStyle ui_authored_style(const UiNode *node)
{
    return node->authored_style;
}

static bool same_size(Vec2 a, Vec2 b)
{
    return a.x == b.x && a.y == b.y;
}

static bool same_insets(UiInsets a, UiInsets b)
{
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

UiLayoutOptions ui_layout_options(const UiNode *node)
{
    const UiLayoutOptions *layout = ui_layout_override(node);
    return layout ? *layout :
        (UiLayoutOptions){.maximum = {-1, -1}, .weight = {1, 1}, .ratio = 1, .split = 0.5};
}

static bool valid_maximum(double size)
{
    return size == -1 || (size >= 0 && size <= 1e6);
}

const char *ui_configure_layout(UiNode *node, UiStyle style, unsigned fields, UiLayoutOptions options)
{
    if (!ui_valid_style(style)) return "UI style received a value outside the supported range";
    if (!valid_maximum(options.maximum.x) || !valid_maximum(options.maximum.y) ||
        !((options.weight.x == 0 || options.weight.x >= 1e-6) &&
          (options.weight.y == 0 || options.weight.y >= 1e-6) && finite_vector(options.weight, 1e6)) ||
        (unsigned)options.axis >= UI_AXIS_COUNT || !(options.ratio >= 1e-6 && options.ratio <= 1e6) ||
        !(options.split >= 0 && options.split <= 1)) {
        return "invalid UI maximum size, stretch weight, direction or aspect ratio";
    }
    UiLayoutOptions old = ui_layout_options(node);
    bool measure = !same_size(old.maximum, options.maximum) || old.axis != options.axis || old.ratio != options.ratio;
    bool arrange = !same_size(old.weight, options.weight) || old.split != options.split;
    if (measure || arrange) {
        if (!ui_make_node_overrides(node)) return "out of memory configuring UI layout";
        node->node_overrides->layout = options;
        node->node_overrides->has_layout = true;
        ui_dirty(node, measure);
    }
    return ui_set_style(node, style, fields);
}

const char *ui_set_split(UiNode *node, double position)
{
    if (!ui_is_split(node) || !(position >= 0 && position <= 1)) {
        return "split position requires a split panel and a fraction in 0..1";
    }
    UiLayoutOptions options = ui_layout_options(node);
    options.split = position;
    return ui_configure_layout(node, node->authored_style, 0, options);
}

const char *ui_set_style(UiNode *node, UiStyle style, unsigned fields)
{
    if (!ui_valid_style(style)) {
        return "UI style received a value outside the supported range";
    }
    UiStyle previous = node->style;
    bool inherited_size_changed = node->authored_style.font_size != style.font_size;
    node->authored_style = style;
    node->style_overrides |= fields;
    ui_refresh_appearance(node);
    style = node->style;
    bool visibility_changed = previous.visible != style.visible;
    bool measure = inherited_size_changed ||
                   !same_size(previous.size, style.size) || !same_size(previous.minimum, style.minimum) ||
                   !same_insets(previous.padding, style.padding) || !same_insets(previous.margin, style.margin) ||
                   previous.spacing != style.spacing || previous.columns != style.columns ||
                   visibility_changed || previous.font_size != style.font_size;
    bool arrange = !same_size(previous.offset, style.offset) || !same_size(previous.anchor, style.anchor) ||
                   previous.horizontal != style.horizontal || previous.vertical != style.vertical;
    if (previous.layer != style.layer && node->parent) {
        node->parent->paint_dirty = true;
    }
    if (measure || arrange) {
        ui_dirty(node, measure);
    }
    bool tab = node->parent && node->parent->kind == UI_TABPANEL;
    if (visibility_changed && (!node->suppressed || tab)) {
        // A hidden child can remain dirty after its parent has laid out.
        ui_dirty(node->parent, true);
    }
    if (visibility_changed && tab) {
        ui_pages(node->parent)->headers_dirty = true;
    }
    if (tab && (visibility_changed || previous.enabled != style.enabled)) {
        const UiPageLayout *pages = ui_pages(node->parent);
        if (visibility_changed || !pages->active || pages->active == node) refresh_pages(node->parent);
    }
    return NULL;
}

Rect ui_bounds(const UiNode *node)
{
    return node->bounds;
}

Vec2 ui_local_position(const UiNode *node)
{
    Rect parent = node->parent ? node->parent->bounds : (Rect){0};
    return (Vec2){node->bounds.x - parent.x, node->bounds.y - parent.y};
}

Vec2 ui_scroll(const UiNode *node)
{
    return node->scroll;
}

const char *ui_set_scroll(UiNode *node, Vec2 scroll)
{
    double limit = ui_has_items(node) ? UI_ITEM_LIMIT * (1e6 + 10000) : 1e9;
    if ((!ui_scroll_viewport(node->kind) && !ui_is_collection_kind(node->kind)) ||
        !(scroll.x >= 0 && scroll.y >= 0 && finite_vector(scroll, limit))) {
        return "scrolling needs a scroll or collection node and a nonnegative pixel offset";
    }
    if (!same_size(node->scroll, scroll)) {
        node->scroll = scroll;
        ui_dirty(node, false);
    }
    return NULL;
}

static int compare_layers(const void *left, const void *right)
{
    const UiPaintChild *a = left, *b = right;
    int first = a->node->style.layer, second = b->node->style.layer;
    return first == second ? (a->index > b->index) - (a->index < b->index) : (first > second) - (first < second);
}

bool ui_paint_order(UiNode *node)
{
    if (!node->paint_dirty) {
        return true;
    }
    if (!reserve(&node->paint, &node->paint_capacity, node->child_count, sizeof *node->paint)) {
        return false;
    }
    for (size_t i = 0; i < node->child_count; ++i) {
        node->paint[i] = (UiPaintChild){node->children[i], i};
    }
    if (node->child_count > 1) {
        qsort(node->paint, node->child_count, sizeof *node->paint, compare_layers);
    }
    node->paint_dirty = false;
    return true;
}

void ui_set_theme(UiNode *node, const UiTheme *theme)
{
    ui_merge_colors(&node->theme, theme, theme->defined);
}

void ui_set_paint(UiNode *node, const uint32_t *tint, const uint32_t *background)
{
    if (tint) {
        node->tint = *tint;
    }
    if (background) {
        node->background = *background;
        if (!node->has_background && !node->skin.defined && node->themed_skin) {
            ui_dirty(node, true);
        }
        node->has_background = true;
    }
}

const char *ui_set_skin(UiNode *node, const UiSkinSpec *skin)
{
    const char *failure = ui_replace_skin(&node->skin, skin);
    if (!failure) {
        ui_dirty(node, true);
    }
    return failure;
}

void ui_set_text_layout(UiNode *node, TextLayoutOptions options, bool align)
{
    node->text_style = options;
    node->has_text_alignment |= align;
    if (ui_has_header(node->kind)) ui_pages(node)->headers_dirty = true;
    ui_dirty(node, true);
}

TextLayoutOptions ui_text_style(const UiNode *node)
{
    return node->text_style;
}

const char *ui_set_range(UiNode *node, UiRange range)
{
    if (!ui_range_kind(node->kind)) {
        return "numeric range requires a range control";
    }
    if (!(fabs(range.minimum) <= 1e9 && fabs(range.maximum) <= 1e9 && range.maximum > range.minimum &&
          (range.step == 0 || (range.step >= 1e-9 && range.step <= range.maximum - range.minimum)) && isfinite(range.value))) {
        return "invalid UI value range, step or value";
    }
    range.value = fmax(range.minimum, fmin(range.maximum, range.value));
    if (range.step > 0 && range.value != range.maximum) {
        range.value = fmin(range.maximum, range.minimum + round((range.value - range.minimum) / range.step) * range.step);
    }
    if (node->kind == UI_SPINBOX) {
        char buffer[VALUE_FORMAT_CAPACITY];
        Text text = value_format((Value){VALUE_FLOAT, {.decimal = range.value}}, buffer);
        const char *failure = ui_set_text(node, text);
        if (failure) return failure;
    }
    node->range = range;
    return NULL;
}

UiRange ui_range(const UiNode *node)
{
    return node->range;
}

UiRangeStyle ui_range_style(const UiNode *node)
{
    if (node->node_overrides && node->node_overrides->has_range_style) return node->node_overrides->range_style;
    return (UiRangeStyle){.axis = node->kind == UI_VSLIDER || node->kind == UI_VSCROLLBAR ||
                                  node->kind == UI_VSEPARATOR ? UI_AXIS_VERTICAL : UI_AXIS_HORIZONTAL};
}

const char *ui_set_range_style(UiNode *node, UiRangeStyle style)
{
    if ((!ui_range_kind(node->kind) && !ui_separator_kind(node->kind)) || node->kind == UI_SPINBOX ||
        (unsigned)style.axis >= UI_AXIS_COUNT || !(style.page >= 0 && style.page <= 1e9) ||
        (!ui_scrollbar_kind(node->kind) && style.page != 0)) {
        return "invalid UI range orientation or scrollbar page size";
    }
    UiRangeStyle old = ui_range_style(node);
    if (old.axis == style.axis && old.reversed == style.reversed && old.page == style.page) return NULL;
    if (!ui_make_node_overrides(node)) return "out of memory configuring UI range appearance";
    node->node_overrides->range_style = style;
    node->node_overrides->has_range_style = true;
    return NULL;
}

bool ui_toggleable(const UiNode *node)
{
    return ui_boolean_kind(node->kind) || ((node->kind == UI_BUTTON || node->kind == UI_TEXTUREBUTTON) &&
                                          node->node_overrides && node->node_overrides->toggle_button);
}

const char *ui_configure_toggle(UiNode *node, bool enabled, Text group)
{
    bool button = node->kind == UI_BUTTON || node->kind == UI_TEXTUREBUTTON;
    if ((!button && (!ui_boolean_kind(node->kind) || !enabled)) || (!enabled && group.length) || group.length > 128) {
        return "toggle configuration requires a button or boolean control and a group name of up to 128 bytes";
    }
    if (!node->node_overrides && !group.length && (!enabled || !button)) return NULL;
    char *name = group.length ? malloc(group.length) : NULL;
    if (group.length && !name) return "out of memory copying UI toggle group";
    if (!ui_make_node_overrides(node)) {
        free(name);
        return "out of memory configuring UI toggle";
    }
    if (name) memcpy(name, group.data, group.length);
    free((char *)node->node_overrides->toggle_group.data);
    node->node_overrides->toggle_group = (Text){name, group.length};
    node->node_overrides->toggle_button = enabled && button;
    if (!enabled) node->range.value = 0;
    return enabled && ui_checked(node) ? ui_set_checked(node, true) : NULL;
}

const char *ui_change_checked(UiNode *node, bool checked, UiNode **cleared)
{
    if (cleared) *cleared = NULL;
    if (!ui_toggleable(node)) {
        return "checked value requires a toggle control";
    }
    if (checked && node->parent && node->node_overrides && node->node_overrides->toggle_group.length) {
        Text group = node->node_overrides->toggle_group;
        UiNode *parent = node->parent;
        for (size_t i = 0; i < parent->child_count; ++i) {
            UiNode *other = parent->children[i];
            if (other != node && other->node_overrides && ui_toggleable(other) && ui_checked(other) &&
                text_equal(other->node_overrides->toggle_group, group)) {
                other->range.value = 0;
                if (cleared) *cleared = other;
                break;
            }
        }
    }
    node->range.value = checked ? 1 : 0;
    return NULL;
}

const char *ui_set_checked(UiNode *node, bool checked)
{
    return ui_change_checked(node, checked, NULL);
}

bool ui_checked(const UiNode *node)
{
    return node->range.value != 0;
}

static void free_choices(Text *choices, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        free((char *)choices[i].data);
    }
    free(choices);
}

bool ui_overlay_kind(UiKind kind)
{
    return kind == UI_POPUP || kind == UI_POPUPMENU || kind == UI_TOOLTIP || ui_titled_overlay(kind);
}

UiNode *ui_tooltip(const UiNode *owner)
{
    return owner && owner->node_overrides ? owner->node_overrides->tooltip : NULL;
}

bool ui_accepts_tooltip(const UiNode *owner, const UiNode *tooltip)
{
    return tooltip->kind == UI_TOOLTIP && fits_child(owner, tooltip);
}

bool ui_prepare_tooltip(UiNode *owner)
{
    return ui_make_node_overrides(owner);
}

void ui_bind_tooltip(UiNode *owner, UiNode *tooltip, uint64_t delay)
{
    if (ui_tooltip(owner) != tooltip) {
        UiNode *old = ui_tooltip(owner);
        if (old) ui_detach(old);
        if (tooltip) {
            ui_detach(tooltip);
            tooltip->parent = owner;
            owner->node_overrides->tooltip = tooltip;
            ui_refresh_theme_tree(tooltip);
        }
    }
    if (tooltip) tooltip->node_overrides->tooltip_delay = delay;
}

bool ui_overlay_open(const UiNode *node)
{
    return node && ui_overlay_kind(node->kind) && node->node_overrides->overlay_open;
}

bool ui_overlay_modal(const UiNode *node)
{
    return node && ui_overlay_kind(node->kind) && node->node_overrides->overlay_modal;
}

bool ui_overlay_dismiss_outside(const UiNode *node)
{
    return node && ui_overlay_kind(node->kind) && node->node_overrides->dismiss_outside;
}

const char *ui_configure_overlay(UiNode *node, bool modal, bool dismiss_outside)
{
    if (!ui_overlay_kind(node->kind)) return "expected a retained UI overlay";
    if (!ui_make_node_overrides(node)) return "out of memory configuring a UI overlay";
    node->node_overrides->overlay_modal = modal;
    node->node_overrides->dismiss_outside = dismiss_outside;
    return NULL;
}

void ui_set_window_resizable(UiNode *node, bool enabled)
{
    node->node_overrides->window_resizable = enabled;
}

bool ui_has_popup(const UiNode *node)
{
    return node && (node->kind == UI_COLORPICKERBUTTON || ui_has_choice_popup(node));
}

unsigned ui_picker_channel(uint32_t color, unsigned channel)
{
    return (color >> (8 * (UI_COLOR_CHANNELS - 1 - channel))) & 255u;
}

const char *ui_set_color(UiNode *node, uint32_t color)
{
    if (!ui_color_kind(node->kind)) return "color value requires a color picker";
    if (!ui_make_node_overrides(node)) return "out of memory allocating color picker";
    UiColorPicker *picker = node->node_overrides->color_picker;
    if (!picker) {
        picker = calloc(1, sizeof *picker);
        if (!picker) return "out of memory allocating color picker";
        node->node_overrides->color_picker = picker;
    }
    for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) {
        if (ui_picker_channel(color ^ picker->color, i)) text_layout_destroy(&picker->labels[i]);
    }
    picker->color = color;
    return NULL;
}

uint32_t ui_color(const UiNode *node)
{
    const UiColorPicker *picker = node->node_overrides ? node->node_overrides->color_picker : NULL;
    return picker ? picker->color : UINT32_MAX;
}

void ui_picker_typography(UiNode *node, const Font *font, TextLayoutOptions options)
{
    if (!node->node_overrides || !node->node_overrides->color_picker) return;
    UiColorPicker *picker = node->node_overrides->color_picker;
    if (picker->font == font && picker->typography.size == options.size &&
        picker->typography.spacing == options.spacing) return;
    for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) text_layout_destroy(&picker->labels[i]);
    picker->font = font;
    picker->typography = (TextLayoutOptions){.size = options.size, .spacing = options.spacing, .direction = TEXT_DIRECTION_LTR};
}

const char *ui_picker_label(const UiNode *node, unsigned channel, const TextLayout **result)
{
    *result = NULL;
    UiColorPicker *picker = node->node_overrides ? node->node_overrides->color_picker : NULL;
    if (!picker || !picker->font) return NULL;
    TextLayout *label = &picker->labels[channel];
    if (!label->size) {
        char caption[6];
        int length = snprintf(caption, sizeof caption, "%c %u", "RGBA"[channel], ui_picker_channel(picker->color, channel));
        const char *failure = text_layout(picker->font, (Text){caption, (size_t)length}, &picker->typography, label);
        if (failure) {
            text_layout_destroy(label);
            return failure;
        }
    }
    *result = label;
    return NULL;
}

bool ui_has_choice_popup(const UiNode *node)
{
    return node && node->choice_count && (node->kind == UI_MENUBUTTON ||
        (node->kind == UI_OPTIONBUTTON && node->node_overrides && node->node_overrides->dropdown));
}

const char *ui_enable_dropdown(UiNode *node)
{
    if (node->kind != UI_OPTIONBUTTON) return "dropdown mode requires an optionbutton";
    if (!ui_make_node_overrides(node)) return "out of memory configuring optionbutton dropdown";
    node->node_overrides->dropdown = true;
    return NULL;
}

const char *ui_set_options(UiNode *node, const Text *options, size_t count, int64_t selected)
{
    bool menu = node->kind == UI_MENUBUTTON;
    if ((!menu && node->kind != UI_OPTIONBUTTON) || !count || count > 256 ||
        (menu ? selected != -1 : selected < 0 || (uint64_t)selected >= count)) {
        return menu ? "menubutton needs 1..256 choices" : "optionbutton needs 1..256 choices and a valid selection";
    }
    Text *replacement = calloc(count, sizeof *replacement);
    if (!replacement) {
        return "out of memory allocating UI choices";
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        if (options[i].length > 4096) {
            failure = "UI choice captions are limited to 4096 bytes";
        } else if (!copy_text(options[i], replacement + i)) {
            failure = "out of memory copying UI choices";
        }
    }
    if (!failure && menu && !ui_make_node_overrides(node))
        failure = "out of memory configuring menu button";
    if (!failure && !menu) {
        failure = ui_set_text(node, replacement[selected]);
    }
    if (failure) {
        free_choices(replacement, count);
    } else {
        clear_choice_labels(node);
        free_choices(node->choices, node->choice_count);
        node->choices = replacement;
        node->choice_count = count;
        node->range.value = (double)selected;
    }
    return failure;
}

void ui_set_choice_typography(UiNode *node, const Font *font, TextLayoutOptions options)
{
    UiNodeOverrides *overrides = node->node_overrides;
    TextLayoutOptions previous = overrides->choice_style;
    if (overrides->choice_font == font && previous.size == options.size && previous.align == options.align &&
        previous.spacing == options.spacing && previous.line_spacing == options.line_spacing &&
        previous.direction == options.direction) return;
    clear_choice_labels(node);
    overrides->choice_font = font;
    options.wrap = 0;
    overrides->choice_style = options;
}

const char *ui_choice_label(UiNode *node, size_t index, const TextLayout **label)
{
    *label = NULL;
    UiNodeOverrides *overrides = node->node_overrides;
    if (!overrides || !overrides->choice_font) return NULL;
    if (!overrides->choice_labels) {
        overrides->choice_labels = calloc(node->choice_count, sizeof *overrides->choice_labels);
        if (!overrides->choice_labels) return "out of memory caching popup captions";
    }
    TextLayout *caption = &overrides->choice_labels[index];
    if (!caption->size) {
        const char *failure = text_layout(overrides->choice_font, node->choices[index], &overrides->choice_style, caption);
        if (failure) {
            text_layout_destroy(caption);
            return failure;
        }
    }
    *label = caption;
    return NULL;
}

const char *ui_select(UiNode *node, int64_t selected)
{
    if ((node->kind != UI_OPTIONBUTTON && node->kind != UI_MENUBUTTON) || selected < 0 || (uint64_t)selected >= node->choice_count) {
        return "selection is outside the optionbutton choices";
    }
    const char *failure = node->kind == UI_OPTIONBUTTON ? ui_set_text(node, node->choices[selected]) : NULL;
    if (!failure) {
        node->range.value = (double)selected;
    }
    return failure;
}

int64_t ui_selected(const UiNode *node)
{
    return (int64_t)node->range.value;
}
