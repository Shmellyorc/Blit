#include "ui_internal.h"
#include "animation.h"
#include "game_value.h"
#include "ui_blueprint_runtime.h"
#include "ui_input.h"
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
            if (!ui_overlay_kind(child->kind) && child->style.visible && child->style.enabled) {
                pages->active = child;
                break;
            }
        }
    }
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        child->suppressed = node->kind == UI_TABPANEL ? !ui_overlay_kind(child->kind) && child != pages->active : !pages->expanded;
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
    if (ui_overlay_kind(child->kind) || !child->style.visible || !child->style.enabled) return "tab is hidden or disabled";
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

static UiCanvasBinding *make_canvas_binding(UiNode *node)
{
    if (!ui_make_node_overrides(node)) return NULL;
    UiCanvasBinding *binding = node->node_overrides->canvas;
    if (binding) return binding;
    binding = calloc(1, sizeof *binding);
    if (!binding) return NULL;
    binding->observer.resized = canvas_view_resized;
    binding->node = node;
    binding->zoom = 1;
    node->node_overrides->canvas = binding;
    return binding;
}

bool ui_canvas_stretch_default(const UiNode *node)
{
    return node->node_overrides && node->node_overrides->authored_canvas_stretch;
}

const char *ui_set_canvas(UiNode *node, Canvas *canvas, bool stretch)
{
    if (node->kind != UI_CANVASVIEW) return "canvas source requires a canvas view";
    UiCanvasBinding *binding = node->node_overrides ? node->node_overrides->canvas : NULL;
    if (!binding) {
        if (!canvas) return NULL;
        binding = make_canvas_binding(node);
        if (!binding) return "out of memory binding canvas view";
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

const char *ui_set_canvas_transform(UiNode *node, double zoom, Vec2 pan)
{
    if (node->kind != UI_CANVASVIEW) return "canvas transform requires a canvas view";
    if (!(zoom >= 0.01 && zoom <= 64 && fabs(pan.x) <= 1e7 && fabs(pan.y) <= 1e7))
        return "canvas view zoom or pan is out of range";
    UiCanvasBinding *binding = make_canvas_binding(node);
    if (!binding) return "out of memory configuring canvas view";
    binding->zoom = zoom;
    binding->pan = pan;
    return NULL;
}

const char *ui_set_image_mode(UiNode *node, UiImageMode mode)
{
    if (!ui_property_applies(node->kind, UI_PROP_IMAGE_MODE) || (unsigned)mode >= UI_IMAGE_MODE_COUNT)
        return "invalid image display mode";
    if (!node->node_overrides && mode == UI_IMAGE_STRETCH) return NULL;
    if (!ui_make_node_overrides(node)) return "out of memory configuring UI image";
    node->node_overrides->image_mode = mode;
    return NULL;
}

static bool finite_vector(Vec2 value, double limit)
{
    return fabs(value.x) <= limit && fabs(value.y) <= limit;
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

const char *ui_create(UiKind kind, Text name, Text text, UiStyle style, unsigned fields, UiNode **result)
{
    if ((unsigned)kind >= UI_CONTROL_COUNT || kind == UI_ALL) return "invalid UI node kind";
    if (!ui_valid_style(style) || name.length > (size_t)ui_property_specs[UI_PROP_NAME].maximum ||
        text.length > (size_t)ui_property_specs[UI_PROP_TEXT].maximum) {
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
    }
    if (!(fields & UI_STYLE_CHILD_HORIZONTAL)) style.child_horizontal = UI_ALIGN_UNSET;
    if (!(fields & UI_STYLE_CHILD_VERTICAL)) style.child_vertical = UI_ALIGN_UNSET;
    if (!(fields & UI_STYLE_TEXT_VALIGN)) style.text_valign = UI_ALIGN_UNSET;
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
        node->children[i]->private_child = false;
        node->children[i]->active_item_row = 0;
        node->children[i]->suppressed = false;
        ui_refresh_theme_tree(node->children[i]);
    }
    ui_unlink_theme(node);
    ui_theme_release(node->theme_resource);
    text_layout_destroy(&node->glyphs);
    ui_clear_composition(node);
    if (node->editor) {
        text_caret_map_destroy(&node->editor->carets);
        free(node->editor);
    }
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
            for (unsigned i = 0; i < UI_PICKER_HEX; ++i) text_layout_destroy(&picker->labels[i]);
            for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) text_layout_destroy(&picker->captions[i]);
            for (unsigned i = 0; i < UI_PICKER_MODE_COUNT; ++i) text_layout_destroy(&picker->mode_labels[i]);
            ui_picker_invalidate_entry(picker);
            free(picker);
        }
    }
    clear_choice_labels(node);
    if (node->node_overrides) ui_free_collection(node->node_overrides->collection);
    if (node->node_overrides) ui_free_file_dialog(node->node_overrides->file_dialog);
    if (node->node_overrides) ui_blueprint_free_refs(node->node_overrides->blueprint_refs);
    if (node->node_overrides) ui_component_destroy(node->node_overrides->component_instance);
    if (node->node_overrides) ui_destroy_item_template(node->node_overrides->item_template);
    ui_destroy_node_overrides(node->node_overrides);
    for (size_t i = 0; i < node->choice_count; ++i) {
        free((char *)node->choices[i].data);
    }
    free((char *)node->name.data);
    free((char *)node->text.data);
    free(node->text_colors);
    free(node->children);
    free(node->choices);
    free(node->paint);
    free(node->grid_tracks);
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
    return node->child_count - node->private_children;
}

UiNode *ui_public_child(const UiNode *node, size_t index)
{
    return index < ui_public_child_count(node) ? node->children[node->private_children + index] : NULL;
}

size_t ui_private_child_count(const UiNode *node)
{
    return node->private_children;
}

bool ui_is_private_child(const UiNode *node)
{
    return node->private_child;
}

bool ui_item_content(const UiNode *node)
{
    for (; node && node->parent; node = node->parent)
        if (node->private_child && ui_has_items(node->parent)) return true;
    return false;
}

Animator *ui_animator(const UiNode *node)
{
    return node->node_overrides ? node->node_overrides->animator : NULL;
}

ObjectHandle ui_animator_handle(const UiNode *node)
{
    return node->node_overrides ? node->node_overrides->animator_handle : (ObjectHandle){0};
}

static void animation_size_changed(void *context)
{
    ui_dirty(context, true);
}

const char *ui_bind_animator(UiNode *node, Animator *player, ObjectHandle handle)
{
    if (node->kind != UI_ANIMATEDIMAGE || ui_animator(node)) return "expected a new AnimatedImage";
    if (!ui_make_node_overrides(node)) return "out of memory binding AnimatedImage";
    node->node_overrides->animator = player;
    node->node_overrides->animator_handle = handle;
    animation_observe_definition(player, animation_size_changed, node);
    ui_dirty(node, true);
    return NULL;
}

bool ui_is_container(const UiNode *node)
{
    return ui_control_specs[node->kind].children != UI_CHILD_FREE && !ui_collection(node);
}

bool ui_is_split(const UiNode *node)
{
    return ui_split_kind(node->kind);
}

bool ui_is_text_control(const UiNode *node)
{
    return ui_control_has(node->kind, UI_CONTROL_TEXT);
}

static bool kind_can_focus(UiKind kind)
{
    return ui_control_has(kind, UI_CONTROL_FOCUS);
}

bool ui_can_focus(const UiNode *node)
{
    return ui_has_items(node) || kind_can_focus(node->kind) ||
           (ui_split_kind(node->kind) && node->child_count == 2 &&
            ui_in_flow(node->children[0]) && ui_in_flow(node->children[1]));
}

bool ui_event_supported(UiKind kind, UiEvent event)
{
    switch (event) {
    case UI_EVENT_ANIMATION_FINISHED: return kind == UI_ANIMATEDIMAGE;
    case UI_EVENT_PRESSED: return kind == UI_BUTTON || kind == UI_TEXTUREBUTTON || kind == UI_CUSTOM || kind == UI_MENUITEM;
    case UI_EVENT_FOCUSED: case UI_EVENT_BLURRED:
        return kind_can_focus(kind) || ui_is_collection_kind(kind) || ui_split_kind(kind);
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
        "activated", "expansion_changed", "drag_started", "drag_entered", "drag_exited", "drag_ended", "animation_finished"};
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
    if (event == UI_EVENT_ANIMATION_FINISHED) {
        Animator *player = ui_animator(node);
        if (player) animation_set_signal(player, ANIMATION_FINISHED, handle);
    } else if (event >= UI_EVENT_DRAG_STARTED) {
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
    if (event == UI_EVENT_ANIMATION_FINISHED) return ui_animator(node) != NULL;
    if (event >= UI_EVENT_DRAG_STARTED) return prepare_drag_binding(node) != NULL;
    return event < UI_EVENT_ACTIVATED || ui_make_node_overrides(node);
}

ObjectHandle ui_signal(const UiNode *node, UiEvent event)
{
    if (event == UI_EVENT_ANIMATION_FINISHED) return animation_signal(ui_animator(node), ANIMATION_FINISHED);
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

static bool subtree_fits(const UiNode *node, unsigned remaining)
{
    const UiNode *tooltip = ui_tooltip(node);
    if (remaining == 1) return !tooltip && !node->child_count;
    if (tooltip && !subtree_fits(tooltip, remaining - 1)) return false;
    for (size_t i = 0; i < node->child_count; ++i) {
        if (!subtree_fits(node->children[i], remaining - 1)) return false;
    }
    return true;
}

static bool fits_child(const UiNode *parent, const UiNode *child)
{
    unsigned remaining = UI_DEPTH_LIMIT;
    for (const UiNode *ancestor = parent; ancestor; ancestor = ancestor->parent) {
        if (ancestor == child || --remaining == 0) {
            return false;
        }
    }
    return subtree_fits(child, remaining);
}

bool ui_accepts_child(const UiNode *parent, const UiNode *child)
{
    return ui_public_child_count(parent) < ui_child_limit(parent) &&
           ui_controls_accept_child(parent->kind, child->kind, false) &&
           fits_child(parent, child);
}

bool ui_accepts_item_content(const UiNode *view, const UiNode *child)
{
    return ui_has_items(view) && ui_item_template(view) &&
           view->private_children < UI_ITEM_LIMIT && fits_child(view, child);
}

size_t ui_child_limit(const UiNode *node)
{
    return ui_child_policy_limit(ui_control_specs[node->kind].children);
}

bool ui_reserve_children(UiNode *parent, size_t count)
{
    size_t private_limit = parent->kind == UI_FILEDIALOG ? 1 : ui_collection(parent) ? UI_ITEM_LIMIT : 0;
    return count <= ui_child_limit(parent) + private_limit &&
           (count <= parent->child_capacity ||
            reserve(&parent->children, &parent->child_capacity, count, sizeof *parent->children));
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

bool ui_has_item_template_children(const UiNode *node)
{
    return node->item_template_children != 0;
}

void ui_refresh_item_templates(UiNode *node)
{
    for (; node; node = node->parent) {
        bool present = node->item_template_children || ui_item_template(node);
        if (present == node->has_item_templates) break;
        node->has_item_templates = present;
        UiNode *parent = node->parent;
        // Tooltips are synchronized separately when they are shown.
        if (!parent || ui_tooltip(parent) == node) break;
        if (present) ++parent->item_template_children;
        else --parent->item_template_children;
    }
}

static void unlink_child(UiNode *parent, UiNode *child)
{
    if (ui_tooltip(parent) == child) {
        parent->node_overrides->tooltip = NULL;
        child->parent = NULL;
        return;
    }
    bool was_private = child->private_child;
    bool affects_layout = ui_participates(child) || (parent->kind == UI_TABPANEL && child->style.visible);
    size_t index = parent->child_count - 1;
    while (parent->children[index] != child) {
        --index;
    }
    --parent->child_count;
    if (child->private_child) {
        --parent->private_children;
        child->private_child = false;
    }
    if (index < parent->child_count) {
        memmove(parent->children + index, parent->children + index + 1,
                (parent->child_count - index) * sizeof *parent->children);
    }
    if (child->active_item_row) {
        UiItemTemplate *template = parent->node_overrides->item_template;
        UiNode *last = template->active_rows[--template->active_row_count];
        template->active_rows[child->active_item_row - 1] = last;
        last->active_item_row = child->active_item_row;
        child->active_item_row = 0;
    }
    child->parent = NULL;
    child->suppressed = false;
    if (child->has_item_templates) {
        --parent->item_template_children;
        ui_refresh_item_templates(parent);
    }
    if (child->responsive_layout && (!ui_has_items(parent) || !was_private)) responsive_child(parent, false);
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
}

void ui_detach(UiNode *child)
{
    if (!child->parent) return;
    unlink_child(child->parent, child);
    if (child->has_theme_ancestor) {
        ui_refresh_theme_tree(child);
    } else {
        ui_dirty(child, true);
    }
}

static void attach_child(UiNode *parent, UiNode *child, bool internal)
{
    UiNode *old_parent = child->parent;
    if (old_parent == parent) return;
    if (old_parent) {
        unlink_child(old_parent, child);
        ui_dirty(child, true);
    }
    child->parent = parent;
    size_t index = internal ? parent->private_children++ : parent->child_count;
    if (index < parent->child_count) {
        memmove(parent->children + index + 1, parent->children + index,
                (parent->child_count - index) * sizeof *parent->children);
    }
    parent->children[index] = child;
    ++parent->child_count;
    child->private_child = internal;
    if (child->has_item_templates) {
        ++parent->item_template_children;
        ui_refresh_item_templates(parent);
    }
    if (child->node_overrides && child->node_overrides->toggle_group.length && ui_checked(child)) {
        ui_set_checked(child, true);
    }
    const UiCollection *collection = ui_collection(parent);
    if (child->responsive_layout && (!collection || !internal)) responsive_child(parent, true);
    parent->paint_dirty = true;
    if (parent->kind == UI_TABPANEL) {
        UiPageLayout *pages = ui_pages(parent);
        if (!pages->active && !ui_overlay_kind(child->kind) && child->style.visible && child->style.enabled) pages->active = child;
        pages->headers_dirty = true;
        child->suppressed = !ui_overlay_kind(child->kind) && child != pages->active;
    } else if (parent->kind == UI_FOLDPANEL) {
        child->suppressed = !ui_expanded(parent);
    } else if (internal && collection && collection->retained_rows) {
        child->suppressed = true;
    }
    if ((!parent->measure_dirty || !parent->arrange_dirty) &&
        (ui_participates(child) || (parent->kind == UI_TABPANEL && child->style.visible))) {
        ui_dirty(parent, true);
    }
    bool inherits_theme = parent->theme_resource || parent->has_theme_ancestor;
    if (inherits_theme != child->has_theme_ancestor ||
        (inherits_theme && !ui_same_ancestor_themes(old_parent, parent))) {
        ui_refresh_theme_tree(child);
    }
}

void ui_attach(UiNode *parent, UiNode *child)
{
    attach_child(parent, child, false);
}

void ui_attach_private(UiNode *parent, UiNode *child)
{
    attach_child(parent, child, true);
}

UiNode *ui_find(UiNode *node, Text name)
{
    if (name.length && text_equal(node->name, name)) {
        return node;
    }
    size_t count = ui_public_child_count(node);
    for (size_t i = 0; i < count; ++i) {
        UiNode *match = ui_find(ui_public_child(node, i), name);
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
    if (text.length > (size_t)ui_property_specs[UI_PROP_TEXT].maximum) {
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
        ui_reset_caret_affinity(node);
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
    if (text.length > (size_t)ui_property_specs[UI_PROP_TEXT].maximum) {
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
        ui_reset_caret_affinity(node);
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
    return layout ? *layout : ui_default_layout_options();
}

const char *ui_configure_layout(UiNode *node, UiStyle style, unsigned fields, UiLayoutOptions options)
{
    if (!ui_valid_style(style)) return "UI style received a value outside the supported range";
    if (!ui_valid_layout_options(options)) {
        return "invalid UI maximum size, stretch weight, direction or aspect ratio";
    }
    UiLayoutOptions old = ui_layout_options(node);
    bool measure = !same_size(old.maximum, options.maximum) || old.axis != options.axis || old.ratio != options.ratio ||
                   (node->responsive_layout && ui_split_kind(node->kind) && old.split != options.split);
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
    bool alignment_override = (fields & ~node->style_overrides & (UI_STYLE_HORIZONTAL | UI_STYLE_VERTICAL)) != 0;
    node->style_overrides |= fields;
    if (!(node->style_overrides & UI_STYLE_CHILD_HORIZONTAL)) style.child_horizontal = UI_ALIGN_UNSET;
    if (!(node->style_overrides & UI_STYLE_CHILD_VERTICAL)) style.child_vertical = UI_ALIGN_UNSET;
    if (!(node->style_overrides & UI_STYLE_TEXT_VALIGN)) style.text_valign = UI_ALIGN_UNSET;
    node->authored_style = style;
    ui_refresh_appearance(node);
    style = node->style;
    bool visibility_changed = previous.visible != style.visible;
    bool measure = inherited_size_changed ||
                   !same_size(previous.size, style.size) || !same_size(previous.minimum, style.minimum) ||
                   !same_insets(previous.padding, style.padding) || !same_insets(previous.margin, style.margin) ||
                   previous.spacing != style.spacing || previous.columns != style.columns ||
                   visibility_changed || previous.font_size != style.font_size;
    bool arrange = !same_size(previous.offset, style.offset) || !same_size(previous.anchor, style.anchor) ||
                   previous.horizontal != style.horizontal || previous.vertical != style.vertical ||
                   previous.child_horizontal != style.child_horizontal || previous.child_vertical != style.child_vertical ||
                   previous.text_valign != style.text_valign || alignment_override;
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
        ui_invalidate_item_rows(node);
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
    size_t count = ui_paint_child_count(node);
    size_t first = ui_collection(node) ? node->private_children : 0;
    if (!reserve(&node->paint, &node->paint_capacity, count, sizeof *node->paint)) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        node->paint[i] = (UiPaintChild){node->children[first + i], i};
    }
    if (count > 1) {
        qsort(node->paint, count, sizeof *node->paint, compare_layers);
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

void ui_set_text_layout(UiNode *node, TextLayoutOptions options, unsigned fields)
{
    node->text_style = options;
    node->text_layout_fields |= (uint8_t)fields;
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
    const char *failure = ui_validate_range(range);
    if (failure) return failure;
    range.value = fmax(range.minimum, fmin(range.maximum, range.value));
    if (range.step > 0 && range.value != range.maximum) {
        range.value = fmin(range.maximum, range.minimum + round((range.value - range.minimum) / range.step) * range.step);
    }
    if (node->kind == UI_SPINBOX) {
        char buffer[VALUE_FORMAT_CAPACITY];
        Text text = value_format((Value){VALUE_FLOAT, {.decimal = range.value}}, buffer);
        failure = ui_set_text(node, text);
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
    return ui_default_range_style(node->kind);
}

const char *ui_set_range_style(UiNode *node, UiRangeStyle style)
{
    if ((!ui_range_kind(node->kind) && !ui_separator_kind(node->kind)) || node->kind == UI_SPINBOX ||
        (unsigned)style.axis >= UI_AXIS_COUNT || !ui_property_number_valid(UI_PROP_PAGE_SIZE, style.page) ||
        (!ui_scrollbar_kind(node->kind) && style.page != 0)) {
        return "invalid UI range orientation or scrollbar page size";
    }
    if (style.arrows && !ui_scrollbar_kind(node->kind)) return "scrollbar arrows require a scrollbar";
    UiRangeStyle old = ui_range_style(node);
    if (old.axis == style.axis && old.reversed == style.reversed && old.page == style.page && old.arrows == style.arrows)
        return NULL;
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
    return ui_control_has(kind, UI_CONTROL_FLOATING);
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

bool ui_picker_has_modes(const UiNode *node)
{
    return node->node_overrides && node->node_overrides->color_picker &&
           node->node_overrides->color_picker->shared_mode;
}

UiPickerMode ui_picker_mode(const UiNode *node)
{
    return ui_picker_has_modes(node) ? *node->node_overrides->color_picker->shared_mode : UI_PICKER_RGBA255;
}

void ui_picker_sync_mode(UiNode *node)
{
    UiColorPicker *picker = node->node_overrides->color_picker;
    UiPickerMode mode = ui_picker_mode(node);
    if (picker->label_mode == mode) return;
    picker->label_mode = mode;
    for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) {
        text_layout_destroy(&picker->labels[i]);
        text_layout_destroy(&picker->captions[i]);
    }
    ui_picker_clear_entry(node);
}

void ui_picker_select_mode(UiNode *node, UiPickerMode mode)
{
    if (!ui_picker_has_modes(node) || mode >= UI_PICKER_MODE_COUNT) return;
    *node->node_overrides->color_picker->shared_mode = mode;
    ui_picker_sync_mode(node);
}

const char *ui_enable_color_picker_modes(UiNode *node, UiPickerMode *mode)
{
    if (!ui_color_kind(node->kind)) return "editing modes require a color picker";
    UiColorPicker *picker = node->node_overrides->color_picker;
    if (!picker->shared_mode) {
        double brightness;
        picker->hue = color_hue_saturation(picker->color, &brightness).x;
        for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) text_layout_destroy(&picker->labels[i]);
    }
    picker->shared_mode = mode;
    ui_picker_sync_mode(node);
    return NULL;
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
    uint32_t changed = color ^ picker->color;
    bool rgb_changed = (changed >> 8) != 0;
    if (picker->shared_mode && rgb_changed) {
        double brightness;
        Vec2 hsv = color_hue_saturation(color, &brightness);
        if (hsv.y > 0) picker->hue = hsv.x;
    }
    for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) {
        if ((picker->shared_mode && rgb_changed && i < 3) || ui_picker_channel(changed, i))
            text_layout_destroy(&picker->labels[i]);
    }
    if (picker->color != color) {
        text_layout_destroy(&picker->labels[UI_COLOR_CHANNELS]);
        ui_picker_clear_entry(node);
    }
    picker->color = color;
    return NULL;
}

uint32_t ui_color(const UiNode *node)
{
    const UiColorPicker *picker = node->node_overrides ? node->node_overrides->color_picker : NULL;
    return picker ? picker->color : UINT32_MAX;
}

double ui_picker_maximum(const UiNode *node, unsigned channel)
{
    UiPickerMode mode = ui_picker_mode(node);
    if (mode == UI_PICKER_RGBA255) return 255;
    if (mode == UI_PICKER_RGBA1) return 1;
    return channel == 0 ? 360 : 100;
}

static void picker_hsv(const UiColorPicker *picker, double *saturation, double *brightness)
{
    *saturation = color_hue_saturation(picker->color, brightness).y;
}

double ui_picker_component(const UiNode *node, unsigned channel)
{
    const UiColorPicker *picker = node->node_overrides->color_picker;
    UiPickerMode mode = ui_picker_mode(node);
    if (mode <= UI_PICKER_RGBA1 || channel == 3)
        return ui_picker_channel(picker->color, channel) * ui_picker_maximum(node, channel) / 255;
    if (channel == 0) return picker->hue;
    double saturation, brightness;
    picker_hsv(picker, &saturation, &brightness);
    if (mode == UI_PICKER_HSL) {
        double lightness = brightness * (1 - saturation * 0.5);
        saturation = lightness > 0 && lightness < 1 ? (brightness - lightness) / fmin(lightness, 1 - lightness) : 0;
        brightness = lightness;
    }
    return 100 * (channel == 1 ? saturation : brightness);
}

const char *ui_picker_set_component(UiNode *node, unsigned channel, double value)
{
    UiColorPicker *picker = node->node_overrides->color_picker;
    UiPickerMode mode = ui_picker_mode(node);
    double maximum = ui_picker_maximum(node, channel);
    value = fmax(0, fmin(maximum, value));
    uint32_t color = picker->color;
    if (mode <= UI_PICKER_RGBA1 || channel == 3) {
        unsigned shift = 8 * (UI_COLOR_CHANNELS - 1 - channel);
        uint32_t byte = (uint32_t)lround(value * 255 / maximum);
        return ui_set_color(node, (color & ~(UINT32_C(255) << shift)) | (byte << shift));
    }
    double hue = picker->hue;
    double saturation = ui_picker_component(node, 1) / 100;
    double third = ui_picker_component(node, 2) / 100;
    if (channel == 0) hue = value;
    else if (channel == 1) saturation = value / 100;
    else third = value / 100;
    if (mode == UI_PICKER_HSL) {
        double brightness = third + saturation * fmin(third, 1 - third);
        saturation = brightness > 0 ? 2 * (1 - third / brightness) : 0;
        third = brightness;
    }
    const char *failure = ui_set_color(node, color_from_hsv(hue, saturation, third, (uint8_t)color));
    if (!failure && channel == 0) {
        // Hue remains editable even when a gray color has no intrinsic hue.
        picker->hue = hue;
        text_layout_destroy(&picker->labels[0]);
    }
    return failure;
}

int ui_picker_format(const UiNode *node, unsigned channel, char *buffer, size_t size)
{
    double value = ui_picker_component(node, channel);
    switch (ui_picker_mode(node)) {
    case UI_PICKER_RGBA255: return snprintf(buffer, size, "%.0f", value);
    case UI_PICKER_RGBA1: return snprintf(buffer, size, "%.3f", value);
    default: return snprintf(buffer, size, "%.2f", value);
    }
}

void ui_picker_typography(UiNode *node, const Font *font, TextLayoutOptions options)
{
    if (!node->node_overrides || !node->node_overrides->color_picker) return;
    UiColorPicker *picker = node->node_overrides->color_picker;
    uint64_t revision = font_revision(font);
    if (picker->font_revision == revision && picker->typography.size == options.size &&
        picker->typography.spacing == options.spacing) return;
    for (unsigned i = 0; i < UI_PICKER_HEX; ++i) text_layout_destroy(&picker->labels[i]);
    for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) text_layout_destroy(&picker->captions[i]);
    for (unsigned i = 0; i < UI_PICKER_MODE_COUNT; ++i) text_layout_destroy(&picker->mode_labels[i]);
    ui_picker_invalidate_entry(picker);
    picker->font = font;
    picker->font_revision = revision;
    picker->typography = (TextLayoutOptions){.size = options.size, .spacing = options.spacing, .direction = TEXT_DIRECTION_LTR};
}

const char *ui_picker_label(const UiNode *node, unsigned channel, const TextLayout **result)
{
    *result = NULL;
    UiColorPicker *picker = node->node_overrides ? node->node_overrides->color_picker : NULL;
    if (!picker || !picker->font) return NULL;
    TextLayout *label = &picker->labels[channel];
    if (!label->size) {
        char caption[16];
        int length;
        if (channel == UI_COLOR_CHANNELS) length = snprintf(caption, sizeof caption, "#%08X", picker->color);
        else if (picker->shared_mode) length = ui_picker_format(node, channel, caption, sizeof caption);
        else length = snprintf(caption, sizeof caption, "%c %u", "RGBA"[channel], ui_picker_channel(picker->color, channel));
        const char *failure = text_layout(picker->font, (Text){caption, (size_t)length}, &picker->typography, label);
        if (failure) {
            text_layout_destroy(label);
            return failure;
        }
    }
    *result = label;
    return NULL;
}

static const char *picker_cached_caption(UiColorPicker *picker, Text caption, TextLayout *layout, const TextLayout **result)
{
    *result = NULL;
    if (!picker->font) return NULL;
    const char *failure = layout->size ? NULL : text_layout(picker->font, caption, &picker->typography, layout);
    if (failure) text_layout_destroy(layout);
    else *result = layout;
    return failure;
}

const char *ui_picker_caption(const UiNode *node, unsigned channel, const TextLayout **result)
{
    UiColorPicker *picker = node->node_overrides->color_picker;
    const char *names = ui_picker_mode(node) == UI_PICKER_HSV ? "HSVA" : ui_picker_mode(node) == UI_PICKER_HSL ? "HSLA" : "RGBA";
    return picker_cached_caption(picker, (Text){names + channel, 1}, &picker->captions[channel], result);
}

const char *ui_picker_mode_label(const UiNode *node, UiPickerMode mode, const TextLayout **result)
{
    static const char *const names[] = {"RGBA 255", "RGBA 1.0", "HSV", "HSL"};
    UiColorPicker *picker = node->node_overrides->color_picker;
    return picker_cached_caption(picker, text_from_cstr(names[mode]), &picker->mode_labels[mode], result);
}

void ui_picker_invalidate_entry(UiColorPicker *picker)
{
    text_layout_destroy(&picker->entry_layout);
    text_caret_map_destroy(&picker->entry_carets);
}

void ui_picker_clear_entry(UiNode *node)
{
    if (!node || !ui_color_kind(node->kind) || !node->node_overrides || !node->node_overrides->color_picker) return;
    UiColorPicker *picker = node->node_overrides->color_picker;
    picker->entry_field = 0;
    picker->entry_invalid = false;
    ui_picker_invalidate_entry(picker);
}

const char *ui_picker_entry_layout(UiColorPicker *picker)
{
    if (!picker->font || picker->entry_layout.size) return NULL;
    const char *failure = text_edit_layout(picker->font, (Text){picker->entry, picker->entry_length}, &picker->typography,
                                           &picker->entry_layout, &picker->entry_carets);
    if (failure) ui_picker_invalidate_entry(picker);
    return failure;
}

double ui_picker_entry_position(const UiColorPicker *picker, size_t offset)
{
    for (size_t i = 0; i < picker->entry_carets.count; ++i) {
        if (picker->entry_carets.stops[i].offset == offset) return picker->entry_carets.stops[i].position.x;
    }
    return 0;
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
    const char *failure = ui_validate_choices(node->kind, count, selected);
    if (failure) return failure;
    Text *replacement = calloc(count, sizeof *replacement);
    if (!replacement) {
        return "out of memory allocating UI choices";
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        if (options[i].length > UI_CHOICE_CAPTION_BYTES) {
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
    uint64_t revision = font_revision(font);
    if (overrides->choice_font_revision == revision && previous.size == options.size && previous.align == options.align &&
        previous.spacing == options.spacing && previous.line_spacing == options.line_spacing &&
        previous.direction == options.direction) return;
    clear_choice_labels(node);
    overrides->choice_font = font;
    overrides->choice_font_revision = revision;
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
