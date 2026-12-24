#include "ui_internal.h"
#include "animation.h"
#include "ui_input.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static Vec2 outer_size(const UiNode *node)
{
    UiInsets margin = node->style.margin;
    return (Vec2){node->measured.x + margin.left + margin.right, node->measured.y + margin.top + margin.bottom};
}

bool ui_split_horizontal(const UiNode *node)
{
    if (node->kind != UI_SPLITPANEL) return node->kind == UI_HSPLIT;
    const UiLayoutOptions *layout = ui_layout_override(node);
    return !layout || layout->axis == UI_AXIS_HORIZONTAL;
}

static bool horizontal_flow(const UiNode *node)
{
    if (node->kind == UI_STACKPANEL || node->kind == UI_FLOWPANEL) {
        const UiLayoutOptions *layout = ui_layout_override(node);
        return !layout || layout->axis == UI_AXIS_HORIZONTAL;
    }
    return node->kind == UI_HBOX || node->kind == UI_HFLOW || node->kind == UI_MENUBAR || ui_split_horizontal(node);
}

static bool vertical_flow(const UiNode *node)
{
    if (node->kind == UI_STACKPANEL || node->kind == UI_FLOWPANEL) {
        const UiLayoutOptions *layout = ui_layout_override(node);
        return layout && layout->axis == UI_AXIS_VERTICAL;
    }
    return node->kind == UI_VBOX || node->kind == UI_VFLOW || ui_scroll_viewport(node->kind) ||
           (ui_split_kind(node->kind) && !ui_split_horizontal(node));
}

typedef enum { CHILD_OVERLAY, CHILD_GRID, CHILD_SPLIT, CHILD_HORIZONTAL, CHILD_VERTICAL } ChildLayout;

static ChildLayout child_layout(const UiNode *node)
{
    if (ui_collection(node)) return CHILD_OVERLAY;
    if (node->kind == UI_GRID) return CHILD_GRID;
    if (ui_split_kind(node->kind)) return CHILD_SPLIT;
    if (horizontal_flow(node)) return CHILD_HORIZONTAL;
    if (vertical_flow(node)) return CHILD_VERTICAL;
    return CHILD_OVERLAY;
}

static double axis_size(Vec2 size, bool horizontal)
{
    return horizontal ? size.x : size.y;
}

static double maximum(const UiNode *node, bool horizontal)
{
    const UiLayoutOptions *layout = ui_layout_override(node);
    double limit = layout ? axis_size(layout->maximum, horizontal) : -1;
    return limit < 0 ? INFINITY : fmax(limit, axis_size(node->style.minimum, horizontal));
}

typedef struct {
    size_t past;
    double main;
    double cross;
    size_t count;
} FlowLine;

static FlowLine flow_line(const UiNode *node, size_t start, bool horizontal, double capacity)
{
    FlowLine line = {.past = start};
    for (; line.past < node->child_count; ++line.past) {
        const UiNode *child = node->children[line.past];
        if (!ui_in_flow(child)) continue;
        Vec2 extent = outer_size(child);
        double width = axis_size(extent, horizontal);
        double end = line.main + width + (line.count ? node->style.spacing : 0);
        if (line.count && end > capacity) break;
        line.main = end;
        line.cross = fmax(line.cross, axis_size(extent, !horizontal));
        ++line.count;
    }
    return line;
}

static Vec2 measure_lines(const UiNode *node, bool horizontal, double capacity)
{
    double main = 0, cross = 0;
    for (size_t i = 0; i < node->child_count;) {
        FlowLine line = flow_line(node, i, horizontal, capacity);
        if (line.count) {
            main = fmax(main, line.main);
            cross += line.cross + (i ? node->style.spacing : 0);
        }
        i = line.past;
    }
    return horizontal ? (Vec2){main, cross} : (Vec2){cross, main};
}

static double content_offer(const UiNode *node, bool horizontal, double offered, double padding)
{
    double authored = axis_size(node->style.size, horizontal);
    double used = (!node->parent && offered >= 0) || authored < 0 ? offered : authored;
    double limit = maximum(node, horizontal);
    if (used < 0) return isfinite(limit) ? fmax(0, limit - padding) : -1;
    return fmax(0, fmin(limit, fmax(used, axis_size(node->style.minimum, horizontal))) - padding);
}

static size_t grid_columns(const UiNode *node)
{
    size_t columns = (size_t)node->style.columns;
    return columns < node->visible_children ? columns : node->visible_children;
}

static double sum_tracks(const double *tracks, size_t count, double spacing)
{
    double sum = count ? (double)(count - 1) * spacing : 0;
    for (size_t i = 0; i < count; ++i) {
        sum += tracks[i];
    }
    return sum;
}

static const char *measure_grid(UiNode *node, Vec2 *content)
{
    size_t columns = grid_columns(node);
    if (!columns) {
        return NULL;
    }
    size_t rows = (node->visible_children + columns - 1) / columns;
    if (!reserve(&node->grid_tracks, &node->grid_track_capacity, columns + rows, sizeof *node->grid_tracks)) {
        return "out of memory measuring UI grid";
    }
    double *widths = node->grid_tracks;
    double *heights = widths + columns;
    memset(widths, 0, (columns + rows) * sizeof *widths);
    size_t slot = 0;
    for (size_t i = 0; i < node->child_count; ++i) {
        const UiNode *child = node->children[i];
        if (ui_in_flow(child)) {
            Vec2 size = outer_size(child);
            size_t column = slot % columns, row = slot / columns;
            widths[column] = fmax(widths[column], size.x);
            heights[row] = fmax(heights[row], size.y);
            ++slot;
        }
    }
    content->x = sum_tracks(widths, columns, node->style.spacing);
    content->y = sum_tracks(heights, rows, node->style.spacing);
    return NULL;
}

static const char *measure_headers(UiNode *node, const Font *font, double size)
{
    UiPageLayout *pages = ui_pages(node);
    TextAlign align = ui_text_alignment(node);
    uint64_t revision = font_revision(font);
    if (!pages->headers_dirty && pages->font_revision == revision && pages->font_size == size && pages->align == align) return NULL;
    bool fold = node->kind == UI_FOLDPANEL;
    size_t capacity = fold ? 1 : node->child_count;
    UiHeader *headers = capacity ? calloc(capacity, sizeof *headers) : NULL;
    if (capacity && !headers) return "out of memory measuring UI page headers";
    size_t count = 0;
    double width = 0, height = 0;
    TextLayoutOptions options = ui_resolved_text_style(node);
    options.size = size;
    options.align = align;
    for (size_t i = 0; i < capacity; ++i) {
        if (!fold && (!node->children[i]->style.visible || ui_overlay_kind(node->children[i]->kind))) continue;
        Text text = fold ? node->text : node->children[i]->name;
        UiHeader *header = headers + count;
        const char *failure = font ? text_layout(font, text, &options, &header->caption) : NULL;
        if (failure) {
            for (size_t j = 0; j <= count; ++j) text_layout_destroy(&headers[j].caption);
            free(headers);
            return failure;
        }
        header->child_index = i;
        header->width = fmax(30, header->caption.width + (fold ? 34 : 16));
        width += header->width;
        height = fmax(height, fmax(24, header->caption.height + 8));
        ++count;
    }
    for (size_t i = 0; i < pages->count; ++i) text_layout_destroy(&pages->headers[i].caption);
    free(pages->headers);
    pages->headers = headers;
    pages->count = count;
    pages->width = width;
    pages->height = height;
    pages->font_revision = revision;
    pages->font_size = size;
    pages->align = align;
    pages->headers_dirty = false;
    pages->hovered = SIZE_MAX;
    return NULL;
}

static const char *measure_uncached(UiNode *node, const Font *font, uint64_t revision, bool has_local_font,
                                    double size, Vec2 offered);
static size_t split_slots(const UiNode *node, Rect area, UiNode *panes[2], Rect slots[2], bool horizontal);

static Vec2 measure_child_space(const UiNode *parent, const UiNode *child, Vec2 limits, bool horizontal, bool vertical)
{
    Vec2 space = {horizontal ? -1 : limits.x, vertical ? -1 : limits.y};
    if (ui_split_kind(parent->kind) && axis_size(limits, horizontal) >= 0) {
        UiNode *panes[2];
        Rect slots[2];
        size_t count = split_slots(parent, (Rect){0, 0, limits.x, limits.y}, panes, slots, horizontal);
        for (size_t i = 0; i < count; ++i) {
            if (panes[i] == child) return (Vec2){slots[i].width, slots[i].height};
        }
    }
    return space;
}

static const Font *layout_font(const UiNode *node)
{
#ifdef BLIT_ENABLE_LOCALE
    if (node->locale_font) return node->locale_font;
#endif
    return node->font;
}

static const char *shape_composition(UiNode *node, const Font *font, const TextLayoutOptions *options)
{
    UiComposition *composition = ui_composition(node);
    size_t first = node->caret < node->selection ? node->caret : node->selection;
    size_t after = node->caret > node->selection ? node->caret : node->selection;
    size_t length = node->text.length - (after - first) + composition->text.length;
    char *preview = malloc(length);
    if (!preview) return "out of memory laying out UI text composition";
    if (first) memcpy(preview, node->text.data, first);
    memcpy(preview + first, composition->text.data, composition->text.length);
    if (after < node->text.length) {
        memcpy(preview + first + composition->text.length, node->text.data + after, node->text.length - after);
    }
    Text text = {preview, length};
    TextLayout layout;
    TextCaretMap carets;
    const char *failure = text_edit_layout(font, text, options, &layout, &carets);
    if (failure) {
        free(preview);
        return failure;
    }
    free((char *)composition->preview.data);
    text_layout_destroy(&composition->glyphs);
    text_caret_map_destroy(&composition->carets);
    composition->preview = text;
    composition->glyphs = layout;
    composition->carets = carets;
    composition->first = first;
    composition->replaced = after - first;
    return NULL;
}

static inline const char *measure(UiNode *node, const Font *font, uint64_t revision, double size, Vec2 offered)
{
    const Font *local_font = layout_font(node);
    if (local_font) {
        font = local_font;
        revision = font_revision(font);
    }
    if (node->authored_style.font_size > 0) {
        size = node->authored_style.font_size;
    }
    if (!node->measure_dirty && node->measured_font_revision == revision && node->measured_size == size &&
        (!node->responsive_layout || (node->measured_offer.x == offered.x && node->measured_offer.y == offered.y))) {
        return NULL;
    }
    return measure_uncached(node, font, revision, local_font != NULL, size, offered);
}

static const char *measure_content(UiNode *node, const Font *font, uint64_t revision, bool has_local_font,
                                   double size, Vec2 offered, Vec2 *result)
{
    Vec2 content = {0, 0};
    const UiCollection *collection = ui_collection(node);
    bool horizontal = !collection && node->child_count && horizontal_flow(node);
    bool vertical = !collection && node->child_count && vertical_flow(node);
    bool wrapping = ui_wraps(node->kind);
    UiChildPolicy policy = ui_control_specs[node->kind].children;
    bool sizes_to_children = policy != UI_CHILD_FREE && policy != UI_CHILD_MENU_ENTRY && !collection;
    UiInsets padding = node->style.padding;
    Vec2 limits = {-1, -1};
    UiPageLayout *pages = ui_has_header(node->kind) ? ui_pages(node) : NULL;
    if (pages) {
        const Font *caption_font = !has_local_font && node->themed_font ? node->themed_font : font;
        double caption_size = node->style.font_size > 0 ? node->style.font_size : size;
        const char *failure = measure_headers(node, caption_font, caption_size);
        if (failure) return failure;
    }
    if (node->responsive_layout) {
        limits = (Vec2){content_offer(node, true, offered.x, padding.left + padding.right),
                        content_offer(node, false, offered.y, padding.top + padding.bottom)};
        if (pages && limits.y >= 0) limits.y = fmax(0, limits.y - pages->height);
    }
    size_t first_child = collection ? node->private_children : 0;
    for (size_t i = first_child; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (!ui_in_flow(child)) {
            continue;
        }
        Vec2 child_offer = {-1, -1};
        if (child->responsive_layout) {
            UiInsets margin = child->style.margin;
            Vec2 space = measure_child_space(node, child, limits, horizontal, vertical);
            child_offer = (Vec2){space.x < 0 ? -1 : fmax(0, space.x - margin.left - margin.right),
                                 space.y < 0 ? -1 : fmax(0, space.y - margin.top - margin.bottom)};
        }
        const char *failure = measure(child, font, revision, size, child_offer);
        if (failure) {
            return failure;
        }
        if (!sizes_to_children) continue;
        Vec2 extent = outer_size(child);
        if (horizontal) content.x += extent.x;
        else if (extent.x > content.x) content.x = extent.x;
        if (vertical) content.y += extent.y;
        else if (extent.y > content.y) content.y = extent.y;
        ++node->visible_children;
    }
    if (node->kind == UI_GRID) {
        const char *failure = measure_grid(node, &content);
        if (failure) {
            return failure;
        }
    }
    double gaps = node->visible_children ? (double)(node->visible_children - 1) * node->style.spacing : 0;
    content.x += horizontal ? gaps : 0;
    content.y += vertical ? gaps : 0;
    if (pages) {
        content.x = fmax(content.x, pages->width);
        content.y += pages->height;
    } else if (node->kind == UI_CANVASVIEW && node->node_overrides && node->node_overrides->canvas &&
               node->node_overrides->canvas->canvas) {
        Vec2 canvas = canvas_size(node->node_overrides->canvas->canvas);
        content.x = fmax(content.x, canvas.x);
        content.y = fmax(content.y, canvas.y);
    }
    if (wrapping) {
        double capacity = axis_size(limits, horizontal);
        content = measure_lines(node, horizontal, capacity < 0 ? INFINITY : capacity);
    } else if (node->kind == UI_ASPECTRATIOPANEL) {
        const UiLayoutOptions *layout = ui_layout_override(node);
        double ratio = layout ? layout->ratio : 1;
        if (node->style.size.x >= 0 && node->style.size.y < 0) {
            content.y = fmax(0, node->style.size.x - padding.left - padding.right) / ratio;
        } else if (node->style.size.y >= 0 && node->style.size.x < 0) {
            content.x = fmax(0, node->style.size.y - padding.top - padding.bottom) * ratio;
        } else {
            content.x = fmax(content.x, content.y * ratio);
            content.y = content.x / ratio;
        }
    }
    if (collection) {
        TextLayoutOptions options = ui_resolved_text_style(node);
        options.size = node->style.font_size > 0 ? node->style.font_size : size;
        options.align = ui_text_alignment(node);
        ui_collection_typography(node, !has_local_font && node->themed_font ? node->themed_font : font, options);
        content = collection->item_size;
    }
    if (ui_color_kind(node->kind)) {
        TextLayoutOptions options = ui_resolved_text_style(node);
        options.size = node->style.font_size > 0 ? node->style.font_size : size;
        ui_picker_typography(node, !has_local_font && node->themed_font ? node->themed_font : font, options);
    }
    if (ui_control_has(node->kind, UI_CONTROL_TEXT)) {
        TextLayout replacement;
        TextLayoutOptions options = ui_resolved_text_style(node);
        const Font *text_font = !has_local_font && node->themed_font ? node->themed_font : font;
        options.align = ui_text_alignment(node);
#ifdef BLIT_ENABLE_LOCALE
        if (node->localization) {
            options.direction = node->locale_direction;
        }
#endif
        options.size = node->style.font_size > 0 ? node->style.font_size : size;
        if (node->kind == UI_TEXTAREA && options.wrap == 0 && node->style.size.x > 0) {
            options.wrap = fmax(0, node->style.size.x - node->style.padding.left - node->style.padding.right);
        }
        const char *failure;
        if (ui_editable(node)) {
            UiEditor *editor = ui_create_editor(node);
            if (!editor) return "out of memory creating text editor layout";
            TextCaretMap carets;
            failure = text_edit_layout(text_font, node->text, &options, &replacement, &carets);
            if (!failure) {
                text_caret_map_destroy(&editor->carets);
                editor->carets = carets;
            }
        } else {
            failure = text_layout(text_font, node->text, &options, &replacement);
        }
        if (failure) {
            return failure;
        }
        text_layout_destroy(&node->glyphs);
        node->glyphs = replacement;
        if (ui_has_choice_popup(node)) ui_set_choice_typography(node, text_font, options);
        if (ui_titled_overlay(node->kind)) {
            content.x = fmax(content.x, replacement.width + 32);
            content.y += fmax(26, replacement.line_height + 6);
        } else {
            double indicator = ui_submenu(node) ? 16 : 0;
            content = (Vec2){replacement.width + indicator, replacement.height};
        }
        if (ui_composition(node)) {
            failure = shape_composition(node, text_font, &options);
            if (failure) return failure;
        }
    }
    *result = content;
    return NULL;
}

static const char *measure_uncached(UiNode *node, const Font *font, uint64_t revision, bool has_local_font,
                                    double size, Vec2 offered)
{
    Vec2 content = {0, 0};
    node->visible_children = 0;
    // An empty panel has no intrinsic content. Its skin and authored size still apply.
    if (node->kind != UI_PANEL || node->child_count) {
        const char *failure = measure_content(node, font, revision, has_local_font, size, offered, &content);
        if (failure) return failure;
    }
    if (node->kind == UI_ANIMATEDIMAGE && ui_animator(node)) {
        Vec2 size = animation_intrinsic_size(animation_definition(ui_animator(node)));
        content.x = fmax(content.x, size.x);
        content.y = fmax(content.y, size.y);
    }
    const UiSkin *skin = ui_effective_skin(node);
    if (skin) {
        for (size_t i = 0; i < UI_SKIN_COUNT; ++i) {
            if (skin->images[i]) {
                ImageView image = image_view(skin->images[i]);
                content.x = fmax(content.x, skin->has_patch ? skin->patch.source[2] : image.width);
                content.y = fmax(content.y, skin->has_patch ? skin->patch.source[3] : image.height);
            }
        }
    }
    node->content = content;
    UiInsets padding = node->style.padding;
    Vec2 preferred = {node->style.size.x < 0 ? content.x + padding.left + padding.right : node->style.size.x,
                      node->style.size.y < 0 ? content.y + padding.top + padding.bottom : node->style.size.y};
    Vec2 minimum = node->style.minimum;
    node->measured = (Vec2){preferred.x > minimum.x ? preferred.x : minimum.x,
                           preferred.y > minimum.y ? preferred.y : minimum.y};
    if (ui_layout_override(node)) {
        node->measured.x = fmin(maximum(node, true), node->measured.x);
        node->measured.y = fmin(maximum(node, false), node->measured.y);
    }
    node->measured_font_revision = revision;
    node->measured_size = size;
    if (node->responsive_layout) node->measured_offer = offered;
    node->measure_dirty = false;
    node->arrange_dirty = true;
    return NULL;
}

static Rect inset_rect(Rect rect, UiInsets inset)
{
    double width = rect.width - inset.left - inset.right;
    double height = rect.height - inset.top - inset.bottom;
    return (Rect){rect.x + inset.left, rect.y + inset.top, width > 0 ? width : 0, height > 0 ? height : 0};
}

Rect ui_content_bounds(const UiNode *node)
{
    return inset_rect(node->bounds, node->style.padding);
}

Vec2 ui_scroll_limit(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    if (ui_has_items(node)) return (Vec2){0, ui_collection_scroll_limit(node, area)};
    if (!ui_scroll_viewport(node->kind)) return (Vec2){0};
    double width = node->kind == UI_POPUPMENU ? 0 : fmax(0, node->content.x - area.width);
    return (Vec2){width, fmax(0, node->content.y - area.height)};
}

bool ui_canvas_destination(const UiNode *node, Rect *bounds, Vec2 *scale)
{
    const UiCanvasBinding *binding = node->node_overrides ? node->node_overrides->canvas : NULL;
    Rect content = ui_content_bounds(node);
    if (node->kind != UI_CANVASVIEW || !binding || !binding->canvas || !(content.width > 0 && content.height > 0))
        return false;
    Vec2 source = canvas_size(binding->canvas);
    *scale = (Vec2){content.width / source.x, content.height / source.y};
    if (!binding->stretch) scale->x = scale->y = fmin(scale->x, scale->y);
    scale->x *= binding->zoom;
    scale->y *= binding->zoom;
    Vec2 size = {source.x * scale->x, source.y * scale->y};
    *bounds = (Rect){content.x + (content.width - size.x) * 0.5 + binding->pan.x,
                     content.y + (content.height - size.y) * 0.5 + binding->pan.y,
                     size.x, size.y};
    return true;
}

UiPopupPlacement ui_popup_placement(Rect anchor, Rect viewport, Vec2 size, double minimum_height)
{
    double right = viewport.x + viewport.width, bottom = viewport.y + viewport.height;
    double lower = fmax(viewport.y, anchor.y + anchor.height);
    double upper = fmin(bottom, anchor.y);
    double below = fmax(0, bottom - lower);
    double above = fmax(0, upper - viewport.y);
    bool opens_above = below < size.y && above > below;
    double height = fmin(size.y, opens_above ? above : below);
    double y = opens_above ? upper - height : lower;
    if (height < minimum_height) {
        height = fmin(size.y, viewport.height);
        y = viewport.y;
        opens_above = false;
    }
    double width = fmin(viewport.width, size.x);
    return (UiPopupPlacement){{fmax(viewport.x, fmin(anchor.x, right - width)), y, width, height}, opens_above};
}

UiChoiceGeometry ui_choice_geometry(const UiNode *node, Rect viewport)
{
    double row = fmax(24, node->glyphs.line_height + 8);
    Vec2 size = {fmax(120, node->bounds.width), row * (double)node->choice_count};
    UiPopupPlacement placement = ui_popup_placement(node->bounds, viewport, size, row);
    Rect bounds = placement.bounds;
    if (bounds.height <= 0) return (UiChoiceGeometry){0};
    row = fmin(row, bounds.height);
    size_t count = (size_t)fmin((double)node->choice_count, floor(bounds.height / row));
    double height = row * (double)count;
    if (placement.above) bounds.y += bounds.height - height;
    bounds.height = height;
    return (UiChoiceGeometry){bounds, count, row};
}

size_t ui_choice_row(const UiChoiceGeometry *geometry, Vec2 point)
{
    if (!geometry->count || !ui_contains_point(geometry->bounds, point)) return SIZE_MAX;
    size_t row = (size_t)((point.y - geometry->bounds.y) / geometry->row_height);
    return row < geometry->count ? row : SIZE_MAX;
}

static Rect range_rect(Rect area, bool horizontal, double start, double length, double cross, double thickness)
{
    return horizontal ? (Rect){area.x + start, area.y + cross, length, thickness} :
                        (Rect){area.x + cross, area.y + start, thickness, length};
}

UiRangeGeometry ui_range_box(Rect area, UiRange range, UiRangeStyle style, UiKind kind)
{
    bool horizontal = style.axis == UI_AXIS_HORIZONTAL;
    bool scrollbar = ui_scrollbar_kind(kind);
    bool slider = ui_slider_kind(kind);
    double full_length = horizontal ? area.width : area.height;
    double cross = horizontal ? area.height : area.width;
    double track_size = slider ? fmin(cross, 5) : cross;
    double center = (cross - track_size) * 0.5;
    double extent = range.maximum - range.minimum;
    double amount = (range.value - range.minimum) / extent;
    bool reverse = style.reversed != (!horizontal && !scrollbar);
    double button = scrollbar && style.arrows ? fmin(cross, full_length * 0.25) : 0;
    double length = full_length - button * 2;
    UiRangeGeometry geometry = {
        .track = range_rect(area, horizontal, button, length, center, track_size),
        .fill = range_rect(area, horizontal, button + (reverse ? length * (1 - amount) : 0),
                           length * amount, center, track_size),
        .button_length = button,
        .horizontal = horizontal, .reverse = reverse,
    };
    if (slider || scrollbar) {
        double thumb = slider ? fmin(10, fmin(cross, length)) : fmin(length, fmax(10, length * style.page / (extent + style.page)));
        double thickness = slider ? thumb : cross;
        geometry.travel = length - thumb;
        geometry.thumb = range_rect(area, horizontal, button + geometry.travel * (reverse ? 1 - amount : amount),
                                    thumb, (cross - thickness) * 0.5, thickness);
    }
    return geometry;
}

UiRangeGeometry ui_range_geometry(const UiNode *node)
{
    return ui_range_box(ui_content_bounds(node), node->range, ui_range_style(node), node->kind);
}

Rect ui_scrollbar_button(const UiRangeGeometry *geometry, bool increment)
{
    Rect track = geometry->track;
    double length = geometry->button_length;
    bool trailing = increment != geometry->reverse;
    if (geometry->horizontal)
        return (Rect){track.x + (trailing ? track.width : -length), track.y, length, track.height};
    return (Rect){track.x, track.y + (trailing ? track.height : -length), track.width, length};
}

UiPart ui_range_part_at(const UiRangeGeometry *geometry, Vec2 point)
{
    if (geometry->button_length > 0) {
        if (ui_contains_point(ui_scrollbar_button(geometry, false), point)) return UI_PART_DECREMENT;
        if (ui_contains_point(ui_scrollbar_button(geometry, true), point)) return UI_PART_INCREMENT;
    }
    return ui_contains_point(geometry->thumb, point) ? UI_PART_THUMB : UI_PART_TRACK;
}

Rect ui_picker_popup_bounds(const UiNode *node, Rect viewport)
{
    bool modes = ui_picker_has_modes(node);
    Vec2 size = {fmax(node->bounds.width, modes ? 360 : 184), modes ? 220 : 144};
    return ui_popup_placement(node->bounds, viewport, size, size.y).bounds;
}

UiPickerGeometry ui_picker_geometry(const UiNode *node, Rect bounds)
{
    Rect content = inset_rect(bounds, node->kind == UI_COLORPICKER ? node->style.padding : (UiInsets){6, 6, 6, 6});
    UiPickerGeometry geometry = {0};
    bool modes = ui_picker_has_modes(node);
    double height = content.height / (modes ? UI_COLOR_CHANNELS + 3 : UI_COLOR_CHANNELS + 1);
    if (modes) {
        double width = content.width / UI_PICKER_MODE_COUNT;
        for (unsigned i = 0; i < UI_PICKER_MODE_COUNT; ++i)
            geometry.modes[i] = (Rect){content.x + i * width, content.y, width, height};
        geometry.swatch = (Rect){content.x, content.y + height, content.width, height * 0.85};
        double field_width = fmin(content.width * 0.40, 88);
        double caption_width = fmin(content.width * 0.12, 20);
        for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) {
            Rect row = {content.x, content.y + (i + 2) * height, content.width, height};
            geometry.rows[i] = row;
            geometry.captions[i] = (Rect){row.x, row.y, caption_width, height};
            geometry.tracks[i] = (Rect){row.x + caption_width, row.y, fmax(0, row.width - caption_width - field_width), height};
            geometry.fields[i] = (Rect){row.x + row.width - field_width, row.y, field_width, height};
        }
        geometry.fields[UI_COLOR_CHANNELS] = (Rect){content.x, content.y + 6 * height, content.width, height};
        return geometry;
    }
    double hex_width = fmin(content.width * 0.62, 110);
    geometry.fields[UI_COLOR_CHANNELS] = (Rect){content.x + content.width - hex_width, content.y, hex_width, height};
    geometry.swatch = (Rect){content.x, content.y, fmax(0, content.width - hex_width - 4), height * 0.75};
    double prefix = fmin(content.width * 0.45, 58);
    for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) {
        Rect row = {content.x, content.y + (i + 1) * height, content.width, height};
        geometry.rows[i] = row;
        geometry.fields[i] = (Rect){row.x, row.y, prefix, height};
        geometry.tracks[i] = (Rect){row.x + prefix, row.y, row.width - prefix, height};
    }
    return geometry;
}

Rect ui_spin_button(const UiNode *node, bool increment)
{
    Rect box = node->bounds;
    double width = fmin(box.width, node->style.padding.right);
    return (Rect){box.x + box.width - width, box.y + (increment ? 0 : box.height * 0.5), width, box.height * 0.5};
}

Rect ui_page_body(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    UiPageLayout *pages = ui_pages(node);
    if (pages) {
        double height = fmin(area.height, pages->height);
        area.y += height;
        area.height = node->kind == UI_FOLDPANEL && !pages->expanded ? 0 : area.height - height;
    }
    return area;
}

Rect ui_header_bounds(const UiNode *node, size_t index, double offset)
{
    Rect area = ui_content_bounds(node);
    const UiPageLayout *pages = ui_pages(node);
    area.height = fmin(area.height, pages->height);
    if (node->kind == UI_TABPANEL && pages->width > 0) {
        double scale = fmin(1, area.width / pages->width);
        area.x += offset * scale;
        area.width = pages->headers[index].width * scale;
    }
    return area;
}

size_t ui_header_at(const UiNode *node, Vec2 point)
{
    const UiPageLayout *pages = ui_pages(node);
    double offset = 0;
    for (size_t i = 0; i < pages->count; ++i) {
        if (ui_contains_point(ui_header_bounds(node, i, offset), point)) return i;
        offset += pages->headers[i].width;
    }
    return SIZE_MAX;
}

Rect ui_menu_caption(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    if (ui_submenu(node)) area.width = fmax(0, area.width - 16);
    return area;
}

Rect ui_submenu_indicator(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    double size = fmin(8, fmin(area.width, area.height));
    return (Rect){area.x + area.width - size, area.y + (area.height - size) * 0.5, size, size};
}

Vec2 ui_text_origin(const UiNode *node)
{
    Rect area = node->kind == UI_MENUITEM ? ui_menu_caption(node) : ui_content_bounds(node);
    double x = area.x, y = area.y;
    const TextLayout *layout = ui_display_glyphs(node);
    double space = fmax(0, area.width - layout->width);
    TextAlign alignment = ui_text_alignment(node);
    if (alignment == TEXT_ALIGN_RIGHT) {
        x += space;
    } else if (alignment == TEXT_ALIGN_CENTER ||
               (node->kind == UI_BUTTON && !((node->text_layout_fields | node->themed_text_fields) & UI_TEXT_ALIGN))) {
        x += space / 2;
    }
    UiAlign vertical = node->style.text_valign;
    bool explicit_vertical = vertical != UI_ALIGN_UNSET;
    if (!explicit_vertical) vertical = node->kind == UI_LABEL || node->kind == UI_TEXTAREA ? UI_START : UI_MIDDLE;
    double height = layout->height > 0 ? layout->height : layout->size;
    double spare_height = fmax(0, area.height - height);
    if (vertical == UI_MIDDLE) y += spare_height * 0.5;
    else if (vertical == UI_END) y += spare_height;
    // Keep the existing caption origin for unset alignment and pixel-align explicit centered/bottom text.
    if ((explicit_vertical && vertical != UI_START) ||
        (node->kind != UI_TEXTAREA && (node->kind != UI_LABEL || node->style.vertical == UI_MIDDLE))) y = round(y);
    return (Vec2){x - node->text_scroll.x, y - node->text_scroll.y};
}

Rect ui_intersection(Rect first, Rect second)
{
    double x = fmax(first.x, second.x), y = fmax(first.y, second.y);
    double right = fmin(first.x + first.width, second.x + second.width);
    double bottom = fmin(first.y + first.height, second.y + second.height);
    return (Rect){x, y, fmax(0, right - x), fmax(0, bottom - y)};
}

bool ui_contains_point(Rect area, Vec2 point)
{
    return point.x >= area.x && point.y >= area.y && point.x < area.x + area.width && point.y < area.y + area.height;
}

static double alignment(UiAlign align)
{
    return align == UI_MIDDLE ? 0.5 : align == UI_END ? 1 : 0;
}

static Vec2 aligned_anchor(UiAlign horizontal, UiAlign vertical)
{
    return (Vec2){alignment(horizontal), alignment(vertical)};
}

static UiAlign flow_default_alignment(const UiNode *parent, bool horizontal)
{
    UiAlign value = horizontal ? parent->style.child_horizontal : parent->style.child_vertical;
    UiPropertyId property = horizontal ? UI_PROP_CHILD_HORIZONTAL : UI_PROP_CHILD_VERTICAL;
    return value != UI_ALIGN_UNSET && ui_property_applies(parent->kind, property) ? value : UI_ALIGN_UNSET;
}

static UiAlign flow_child_alignment(const UiNode *child, bool horizontal, UiAlign inherited)
{
    unsigned explicit_field = horizontal ? UI_STYLE_HORIZONTAL : UI_STYLE_VERTICAL;
    if (inherited != UI_ALIGN_UNSET && !(child->style_overrides & explicit_field)) return inherited;
    return horizontal ? child->style.horizontal : child->style.vertical;
}

static Vec2 flow_anchor(bool horizontal, UiAlign x, UiAlign y)
{
    return (Vec2){horizontal ? 0 : alignment(x), horizontal ? alignment(y) : 0};
}

static Vec2 overlay_anchor(const UiNode *parent, UiAlign horizontal, UiAlign vertical)
{
    if (parent->kind == UI_CENTER) return (Vec2){0.5, 0.5};
    if (parent->kind == UI_ANCHOR) return parent->style.anchor;
    return aligned_anchor(horizontal, vertical);
}

static void arrange_uncached(UiNode *node, Rect box);

static inline void arrange(UiNode *node, Rect box)
{
    Rect last = node->bounds;
    if (node->arrange_dirty || last.x != box.x || last.y != box.y || last.width != box.width || last.height != box.height) {
        arrange_uncached(node, box);
    }
}

static void place_limited(UiNode *child, Rect slot, UiAlign horizontal, UiAlign vertical, Vec2 anchor,
                          bool limit_width, bool limit_height)
{
    Rect area = inset_rect(slot, child->style.margin);
    double width = horizontal == UI_STRETCH && child->style.size.x < 0 ?
        fmin(maximum(child, true), fmax(area.width, child->style.minimum.x)) : child->measured.x;
    double height = vertical == UI_STRETCH && child->style.size.y < 0 ?
        fmin(maximum(child, false), fmax(area.height, child->style.minimum.y)) : child->measured.y;
    if (limit_width) width = fmin(width, area.width);
    if (limit_height) height = fmin(height, area.height);
    arrange(child, (Rect){
        area.x + (area.width - width) * anchor.x + child->style.offset.x,
        area.y + (area.height - height) * anchor.y + child->style.offset.y, width, height,
    });
}

static void place(UiNode *child, Rect slot, UiAlign horizontal, UiAlign vertical, Vec2 anchor)
{
    place_limited(child, slot, horizontal, vertical, anchor, false, false);
}

static double stretch_weight(const UiNode *child, bool horizontal, UiAlign inherited)
{
    if (axis_size(child->style.size, horizontal) >= 0 ||
        flow_child_alignment(child, horizontal, inherited) != UI_STRETCH || !ui_in_flow(child)) return 0;
    const UiLayoutOptions *layout = ui_layout_override(child);
    return layout ? axis_size(layout->weight, horizontal) : 1;
}

static double stretch_room(const UiNode *child, bool horizontal)
{
    return maximum(child, horizontal) - axis_size(child->measured, horizontal);
}

static double stretch_share(const UiNode *node, size_t first, size_t past, bool horizontal, UiAlign inherited, double spare)
{
    if (spare <= 0) return 0;
    double weight = 0, least = INFINITY, room = 0, first_cap = INFINITY;
    for (size_t i = first; i < past; ++i) {
        const UiNode *child = node->children[i];
        double amount = stretch_weight(child, horizontal, inherited);
        if (amount > 0) {
            if (!ui_layout_override(child)) {
                weight += 1;
                least = fmin(least, 1);
                room = INFINITY;
                continue;
            }
            double available = stretch_room(child, horizontal);
            if (available <= 0) continue;
            weight += amount;
            least = fmin(least, amount);
            room += available;
            first_cap = fmin(first_cap, available / amount);
        }
    }
    if (!weight) return 0;
    double equal = spare / weight;
    if (equal <= first_cap) return equal;
    if (room <= spare) return INFINITY;
    // Find a common per-weight share after removing space capped by child maxima.
    double lo = equal, hi = spare / least;
    for (unsigned pass = 0; pass < 48; ++pass) {
        double middle = (lo + hi) * 0.5;
        double assigned = 0;
        for (size_t i = first; i < past; ++i) {
            const UiNode *child = node->children[i];
            double amount = stretch_weight(child, horizontal, inherited);
            if (amount > 0) assigned += fmin(stretch_room(child, horizontal), amount * middle);
        }
        if (assigned > spare) hi = middle;
        else lo = middle;
    }
    double remaining = spare, open_weight = 0;
    for (size_t i = first; i < past; ++i) {
        const UiNode *child = node->children[i];
        double amount = stretch_weight(child, horizontal, inherited);
        if (amount > 0) {
            double available = stretch_room(child, horizontal);
            if (available <= amount * lo) remaining -= available;
            else open_weight += amount;
        }
    }
    return open_weight ? remaining / open_weight : lo;
}

static double allocated_stretch(const UiNode *child, bool horizontal, UiAlign inherited, double extra)
{
    double weight = extra > 0 ? stretch_weight(child, horizontal, inherited) : 0;
    double share = weight > 0 ? weight * extra : 0;
    if (share > 0 && ui_layout_override(child)) share = fmin(stretch_room(child, horizontal), share);
    return share;
}

static void arrange_line(UiNode *node, Rect area, bool horizontal, size_t first, size_t past, double length)
{
    UiAlign group = flow_default_alignment(node, horizontal);
    UiAlign inherited = group == UI_STRETCH ? UI_STRETCH : UI_ALIGN_UNSET;
    UiAlign cross_default = flow_default_alignment(node, !horizontal);
    double spare = (horizontal ? area.width : area.height) - length;
    double extra = stretch_share(node, first, past, horizontal, inherited, spare);
    // Align the entire line using only space left after child stretch allocation.
    if (spare > 0 && (group == UI_MIDDLE || group == UI_END)) {
        double remaining = spare;
        if (extra > 0) {
            for (size_t i = first; i < past; ++i) {
                remaining -= allocated_stretch(node->children[i], horizontal, inherited, extra);
            }
        }
        double shift = alignment(group) * fmax(0, remaining);
        if (horizontal) area.x += shift;
        else area.y += shift;
    }
    for (size_t i = first; i < past; ++i) {
        UiNode *child = node->children[i];
        if (!ui_in_flow(child)) {
            continue;
        }
        Vec2 outer = outer_size(child);
        Rect slot = area;
        double share = allocated_stretch(child, horizontal, inherited, extra);
        UiAlign main = flow_child_alignment(child, horizontal, inherited);
        UiAlign cross = flow_child_alignment(child, !horizontal, cross_default);
        UiAlign x = horizontal ? main : cross;
        UiAlign y = horizontal ? cross : main;
        if (node->kind == UI_POPUPMENU) x = UI_STRETCH;
        if (horizontal) {
            slot.width = outer.x + share;
            area.x += slot.width + node->style.spacing;
        } else {
            slot.height = outer.y + share;
            area.y += slot.height + node->style.spacing;
        }
        place(child, slot, x, y, flow_anchor(horizontal, x, y));
    }
}

static void arrange_flow(UiNode *node, Rect area, bool horizontal)
{
    if (!ui_wraps(node->kind)) {
        arrange_line(node, area, horizontal, 0, node->child_count, axis_size(node->content, horizontal));
        return;
    }
    for (size_t i = 0; i < node->child_count;) {
        FlowLine line = flow_line(node, i, horizontal, horizontal ? area.width : area.height);
        if (line.count) {
            Rect slot = area;
            if (horizontal) {
                slot.height = line.cross;
                area.y += line.cross + node->style.spacing;
            } else {
                slot.width = line.cross;
                area.x += line.cross + node->style.spacing;
            }
            arrange_line(node, slot, horizontal, i, line.past, line.main);
        }
        i = line.past;
    }
}

static size_t split_panes(const UiNode *node, UiNode *panes[2])
{
    size_t count = 0;
    for (size_t i = 0; i < node->child_count && count < 2; ++i) {
        if (ui_in_flow(node->children[i])) panes[count++] = node->children[i];
    }
    return count;
}

static double split_minimum(const UiNode *child, bool horizontal)
{
    UiInsets margin = child->style.margin;
    return horizontal ? child->style.minimum.x + margin.left + margin.right :
                        child->style.minimum.y + margin.top + margin.bottom;
}

static Rect split_gap(const UiNode *node, Rect area, UiNode *first, UiNode *second, bool horizontal)
{
    double main = horizontal ? area.width : area.height;
    double gap = fmin(main, node->style.spacing);
    double travel = main - gap;
    double low = split_minimum(first, horizontal), high = split_minimum(second, horizontal);
    const UiLayoutOptions *layout = ui_layout_override(node);
    double fraction = layout ? layout->split : 0.5;
    double position = low + high > travel ? travel * low / (low + high) :
        fmax(low, fmin(travel - high, fraction * travel));
    return horizontal ? (Rect){area.x + position, area.y, gap, area.height} :
                        (Rect){area.x, area.y + position, area.width, gap};
}

Rect ui_split_divider(const UiNode *node)
{
    UiNode *panes[2];
    if (split_panes(node, panes) != 2) return (Rect){0};
    return split_gap(node, ui_content_bounds(node), panes[0], panes[1], ui_split_horizontal(node));
}

static size_t split_slots(const UiNode *node, Rect area, UiNode *panes[2], Rect slots[2], bool horizontal)
{
    size_t count = split_panes(node, panes);
    slots[0] = slots[1] = area;
    if (count == 2) {
        Rect gap = split_gap(node, area, panes[0], panes[1], horizontal);
        if (horizontal) {
            slots[0].width = gap.x - area.x;
            slots[1].x = gap.x + gap.width;
            slots[1].width = fmax(0, area.width - slots[0].width - gap.width);
        } else {
            slots[0].height = gap.y - area.y;
            slots[1].y = gap.y + gap.height;
            slots[1].height = fmax(0, area.height - slots[0].height - gap.height);
        }
    }
    return count;
}

static void arrange_split(UiNode *node, Rect area)
{
    UiNode *panes[2];
    Rect slots[2];
    bool horizontal = ui_split_horizontal(node);
    size_t count = split_slots(node, area, panes, slots, horizontal);
    for (size_t i = 0; i < count; ++i) {
        UiAlign x = horizontal ? UI_STRETCH : panes[i]->style.horizontal;
        UiAlign y = horizontal ? panes[i]->style.vertical : UI_STRETCH;
        place_limited(panes[i], slots[i], x, y, aligned_anchor(x, y), horizontal, !horizontal);
    }
}

static void arrange_grid(UiNode *node, Rect area)
{
    size_t columns = grid_columns(node);
    if (!columns) {
        return;
    }
    size_t rows = (node->visible_children + columns - 1) / columns;
    const double *widths = node->grid_tracks;
    const double *heights = widths + columns;
    double extra_x = fmax(0, area.width - node->content.x) / (double)columns;
    double extra_y = fmax(0, area.height - node->content.y) / (double)rows;
    size_t slot = 0;
    double x = area.x, y = area.y;
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (!ui_in_flow(child)) {
            continue;
        }
        size_t column = slot % columns, row = slot / columns;
        Rect cell = {x, y, widths[column] + extra_x, heights[row] + extra_y};
        UiAlign horizontal = child->style.horizontal, vertical = child->style.vertical;
        place(child, cell, horizontal, vertical, aligned_anchor(horizontal, vertical));
        if (++slot % columns) {
            x += cell.width + node->style.spacing;
        } else {
            x = area.x;
            y += cell.height + node->style.spacing;
        }
    }
}

static void arrange_overlay(UiNode *node, Rect area)
{
    size_t first = ui_collection(node) ? node->private_children : 0;
    for (size_t i = first; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (ui_in_flow(child)) {
            UiAlign horizontal = child->style.horizontal, vertical = child->style.vertical;
            place(child, area, horizontal, vertical, overlay_anchor(node, horizontal, vertical));
        }
    }
}

static void arrange_uncached(UiNode *node, Rect box)
{
    node->bounds = box;
    node->arrange_dirty = false;
    if (ui_collection(node)) {
        Rect area = ui_content_bounds(node);
        ui_collection_arrange(node, area);
        arrange_overlay(node, area);
        return;
    }
    if (!node->child_count && !ui_scroll_viewport(node->kind)) return;
    Rect area = inset_rect(box, node->style.padding);
    if (ui_scroll_viewport(node->kind)) {
        Vec2 limit = ui_scroll_limit(node);
        node->scroll = (Vec2){fmin(node->scroll.x, limit.x), fmin(node->scroll.y, limit.y)};
        area.y -= node->scroll.y;
        area.height = fmax(area.height, node->content.y);
        if (node->kind != UI_POPUPMENU) {
            area.x -= node->scroll.x;
            area.width = fmax(area.width, node->content.x);
        }
    }
    ChildLayout placement = child_layout(node);
    if (placement == CHILD_GRID) {
        arrange_grid(node, area);
    } else if (placement == CHILD_SPLIT) {
        arrange_split(node, area);
    } else if (placement == CHILD_HORIZONTAL || placement == CHILD_VERTICAL) {
        arrange_flow(node, area, placement == CHILD_HORIZONTAL);
    } else {
        if (node->kind == UI_ASPECTRATIOPANEL) {
            const UiLayoutOptions *layout = ui_layout_override(node);
            double ratio = layout ? layout->ratio : 1;
            double width = fmin(area.width, area.height * ratio);
            double height = width / ratio;
            area.x += (area.width - width) * node->style.anchor.x;
            area.y += (area.height - height) * node->style.anchor.y;
            area.width = width;
            area.height = height;
        }
        Rect body = ui_has_header(node->kind) ? ui_page_body(node) : ui_titled_overlay(node->kind) ? ui_overlay_body(node) : area;
        arrange_overlay(node, body);
    }
}

Rect ui_overlay_title(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    area.height = fmin(area.height, fmax(26, node->glyphs.line_height + 6));
    return area;
}

Rect ui_overlay_body(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    double title = ui_overlay_title(node).height;
    area.y += title;
    area.height -= title;
    return area;
}

Rect ui_overlay_close(const UiNode *node)
{
    Rect title = ui_overlay_title(node);
    double side = fmin(22, fmin(title.height, title.width));
    return (Rect){title.x + title.width - side, title.y + (title.height - side) * 0.5, side, side};
}

Rect ui_window_grip(const UiNode *node)
{
    if (node->kind != UI_WINDOW || !node->node_overrides->window_resizable) return (Rect){0};
    Rect bounds = node->bounds;
    double side = fmin(14, fmin(bounds.width, bounds.height));
    return (Rect){bounds.x + bounds.width - side, bounds.y + bounds.height - side, side, side};
}

static Vec2 overlay_origin(const UiNode *node, Rect viewport, Vec2 size)
{
    if (node->kind == UI_DIALOG || node->kind == UI_FILEDIALOG) {
        return (Vec2){viewport.x + (viewport.width - size.x) * 0.5, viewport.y + (viewport.height - size.y) * 0.5};
    }
    Rect parent = node->parent ? ui_content_bounds(node->parent) : viewport;
    return (Vec2){parent.x, parent.y};
}

static Vec2 constrain_overlay(Vec2 position, Rect viewport, Vec2 size)
{
    return (Vec2){fmax(viewport.x, fmin(viewport.x + viewport.width - size.x, position.x)),
                  fmax(viewport.y, fmin(viewport.y + viewport.height - size.y, position.y))};
}

static Rect menu_placement(const UiNode *item, Rect viewport, Vec2 size)
{
    Rect anchor = item->bounds;
    if (!item->parent || item->parent->kind != UI_POPUPMENU) {
        size.x = fmax(anchor.width, size.x);
        return ui_popup_placement(anchor, viewport, size, 28).bounds;
    }
    Rect parent = item->parent->bounds;
    Rect vertical_anchor = {anchor.y, parent.x, anchor.height, parent.width};
    Rect vertical_viewport = {viewport.y, viewport.x, viewport.height, viewport.width};
    Rect placed = ui_popup_placement(vertical_anchor, vertical_viewport, (Vec2){size.y, size.x}, size.x).bounds;
    double left = parent.x - viewport.x, right = viewport.x + viewport.width - parent.x - parent.width;
    if (left < size.x && right < size.x && right >= left) placed.y = viewport.x + viewport.width - size.x;
    return (Rect){placed.y, placed.x, placed.height, placed.width};
}

const char *ui_move_window(UiNode *node, Vec2 position, Rect viewport)
{
    Vec2 size = {node->bounds.width, node->bounds.height};
    Vec2 origin = overlay_origin(node, viewport, size);
    position = constrain_overlay(position, viewport, size);
    UiStyle style = node->authored_style;
    style.offset = (Vec2){fmax(-1e6, fmin(1e6, position.x - origin.x)), fmax(-1e6, fmin(1e6, position.y - origin.y))};
    return ui_set_style(node, style, 0);
}

const char *ui_resize_window(UiNode *node, Vec2 size, Rect viewport)
{
    Vec2 available = {viewport.x + viewport.width - node->bounds.x, viewport.y + viewport.height - node->bounds.y};
    Vec2 limit = {fmin(maximum(node, true), available.x), fmin(maximum(node, false), available.y)};
    Vec2 minimum = node->style.minimum;
    UiStyle style = node->authored_style;
    style.size = (Vec2){fmax(minimum.x, fmin(limit.x, size.x)), fmax(minimum.y, fmin(limit.y, size.y))};
    return ui_set_style(node, style, UI_STYLE_SIZE);
}

static const char *layout_overlay(UiNode *node, const Font *font, Rect viewport, const Vec2 *pointer)
{
    const Font *inherited_font = NULL;
    double inherited_size = 0;
    for (const UiNode *parent = node->parent; parent && (!inherited_font || inherited_size == 0); parent = parent->parent) {
        if (!inherited_font) inherited_font = layout_font(parent);
        if (inherited_size == 0) inherited_size = parent->authored_style.font_size;
    }
    if (inherited_font) font = inherited_font;
    const char *failure = measure(node, font, font_revision(font), inherited_size,
                                  (Vec2){viewport.width, viewport.height});
    if (failure) return failure;
    Vec2 size = {fmin(viewport.width, node->measured.x), fmin(viewport.height, node->measured.y)};
    if (pointer) {
        Vec2 offset = node->style.offset;
        Rect anchor = {pointer->x + offset.x, pointer->y + fmin(0, offset.y), 0, fabs(offset.y)};
        arrange(node, ui_popup_placement(anchor, viewport, size, fmin(24, size.y)).bounds);
        return NULL;
    }
    Vec2 position;
    if (node->kind == UI_POPUPMENU && node->parent && node->parent->kind == UI_MENUITEM) {
        Rect box = menu_placement(node->parent, viewport, size);
        position = (Vec2){box.x, box.y};
        size = (Vec2){box.width, box.height};
    } else {
        position = overlay_origin(node, viewport, size);
    }
    position = constrain_overlay((Vec2){position.x + node->style.offset.x, position.y + node->style.offset.y}, viewport, size);
    arrange(node, (Rect){position.x, position.y, size.x, size.y});
    return NULL;
}

const char *ui_layout_overlay(UiNode *node, const Font *font, Rect viewport)
{
    return layout_overlay(node, font, viewport, NULL);
}

const char *ui_layout_tooltip(UiNode *node, const Font *font, Rect viewport, Vec2 pointer)
{
    return layout_overlay(node, font, viewport, &pointer);
}

Rect ui_child_viewport(const UiNode *node, Rect clip)
{
    if (!ui_participates(node)) return (Rect){0};
    if (node->style.clip || ui_has_items(node))
        return ui_intersection(clip, ui_has_header(node->kind) ? ui_page_body(node) :
                               ui_titled_overlay(node->kind) ? ui_overlay_body(node) : ui_content_bounds(node));
    return clip;
}

Rect ui_clip_child(const UiNode *child, Rect clip)
{
    const UiNode *parent = child->parent;
    clip = ui_child_viewport(parent, clip);
    return ui_has_items(parent) && child->private_child ? ui_intersection(clip, child->bounds) : clip;
}

Rect ui_visible_bounds(const UiNode *node, const UiNode *preview_overlay)
{
    if (!ui_participates(node)) return (Rect){0};
    Rect visible = node->bounds;
    const UiNode *child = NULL;
    for (const UiNode *ancestor = node; ancestor; child = ancestor, ancestor = ancestor->parent) {
        if (child) visible = ui_clip_child(child, visible);
        if (ui_overlay_kind(ancestor->kind)) {
            // Floating layers paint in the viewport and bypass their host's scissor.
            const UiNode *root = ui_root(ancestor);
            bool shown = preview_overlay && ui_inside_tree(preview_overlay, ancestor) ?
                         ui_overlay_previewable(preview_overlay) : ui_overlay_visible(ancestor, root);
            if (shown && ancestor->kind == UI_TOOLTIP) {
                Rect anchor = ui_tooltip_anchor(ancestor->parent, NULL);
                shown = anchor.width > 0 && anchor.height > 0;
            }
            return shown ? visible : (Rect){0};
        }
        if (ancestor != node && !ancestor->parent) return ui_intersection(ancestor->bounds, visible);
    }
    return visible;
}

typedef struct {
    double start, end;
} AlignmentSpan;

static bool matching_edge(double value, double start, double length, double tolerance)
{
    double distance = fmin(fabs(value - start), fmin(fabs(value - (start + length * 0.5)), fabs(value - (start + length))));
    return distance == 0 || distance < tolerance;
}

static void gather_alignment(Rect box, Rect other, Vec2 tolerance, AlignmentSpan vertical[3], AlignmentSpan horizontal[3])
{
    for (size_t i = 0; i < 3; ++i) {
        double factor = (double)i * 0.5;
        if (matching_edge(box.x + box.width * factor, other.x, other.width, tolerance.x)) {
            vertical[i].start = fmin(vertical[i].start, other.y);
            vertical[i].end = fmax(vertical[i].end, other.y + other.height);
        }
        if (matching_edge(box.y + box.height * factor, other.y, other.height, tolerance.y)) {
            horizontal[i].start = fmin(horizontal[i].start, other.x);
            horizontal[i].end = fmax(horizontal[i].end, other.x + other.width);
        }
    }
}

size_t ui_alignment_guides(const UiNode *node, Vec2 tolerance, const UiNode *preview_overlay,
                           Rect guides[UI_ALIGNMENT_GUIDE_LIMIT])
{
    const UiNode *parent = node->parent;
    Rect visible = ui_visible_bounds(node, preview_overlay);
    if (!parent || visible.width <= 0 || visible.height <= 0) return 0;
    Rect box = node->bounds;
    AlignmentSpan empty = {INFINITY, -INFINITY};
    AlignmentSpan vertical[] = {empty, empty, empty};
    AlignmentSpan horizontal[] = {empty, empty, empty};
    gather_alignment(box, ui_content_bounds(parent), tolerance, vertical, horizontal);
    size_t children = ui_public_child_count(parent);
    for (size_t i = 0; i < children; ++i) {
        const UiNode *sibling = ui_public_child(parent, i);
        if (sibling == node) continue;
        Rect clipped = ui_visible_bounds(sibling, preview_overlay);
        if (clipped.width > 0 && clipped.height > 0)
            gather_alignment(box, sibling->bounds, tolerance, vertical, horizontal);
    }
    size_t count = 0;
    for (size_t i = 0; i < 3; ++i) {
        double factor = (double)i * 0.5;
        if (vertical[i].start <= vertical[i].end) {
            double start = fmin(box.y, vertical[i].start);
            double end = fmax(box.y + box.height, vertical[i].end);
            guides[count++] = (Rect){box.x + box.width * factor, start, 0, end - start};
        }
        if (horizontal[i].start <= horizontal[i].end) {
            double start = fmin(box.x, horizontal[i].start);
            double end = fmax(box.x + box.width, horizontal[i].end);
            guides[count++] = (Rect){start, box.y + box.height * factor, end - start, 0};
        }
    }
    return count;
}

UiLayoutDetails ui_layout_details(const UiNode *node, const UiNode *preview_overlay)
{
    Rect bounds = node->bounds;
    UiInsets margin = node->style.margin;
    UiLayoutDetails details = {
        .bounds = bounds, .content = ui_content_bounds(node), .size = node->style.size,
        .minimum = node->style.minimum, .maximum = ui_layout_options(node).maximum, .offset = node->style.offset,
        .visible_bounds = ui_visible_bounds(node, preview_overlay),
        .margin_bounds = {bounds.x - margin.left, bounds.y - margin.top,
                          bounds.width + margin.left + margin.right, bounds.height + margin.top + margin.bottom},
    };
    const UiNode *parent = node->parent;
    if (parent) {
        UiAlign x = node->style.horizontal, y = node->style.vertical;
        ChildLayout layout = child_layout(parent);
        if (layout == CHILD_SPLIT) details.alignment = flow_anchor(ui_split_horizontal(parent), x, y);
        else if (layout == CHILD_HORIZONTAL || layout == CHILD_VERTICAL) {
            bool horizontal = layout == CHILD_HORIZONTAL;
            UiAlign cross = flow_child_alignment(node, !horizontal, flow_default_alignment(parent, !horizontal));
            details.alignment = flow_anchor(horizontal, horizontal ? x : cross, horizontal ? cross : y);
        }
        else details.alignment = overlay_anchor(parent, x, y);
        details.independent_position = layout == CHILD_OVERLAY && !node->private_child &&
                                       node != preview_overlay && ui_in_flow(node);
    }
    if (node->kind == UI_ANCHOR || node->kind == UI_ASPECTRATIOPANEL || node->kind == UI_CENTER) {
        Vec2 point = node->kind == UI_CENTER ? (Vec2){0.5, 0.5} : node->style.anchor;
        Rect area = details.content;
        details.anchor = (Vec2){area.x + area.width * point.x, area.y + area.height * point.y};
        details.has_anchor = true;
    } else if (parent && (parent->kind == UI_ANCHOR || parent->kind == UI_CENTER)) {
        Rect area = inset_rect(ui_content_bounds(parent), margin);
        details.anchor = (Vec2){area.x + area.width * details.alignment.x, area.y + area.height * details.alignment.y};
        details.has_anchor = true;
    }
    return details;
}

const char *ui_layout_item_rows(UiNode *view)
{
    UiItemTemplate *template = view->node_overrides->item_template;
    if (!template) return NULL;
    const UiCollection *collection = view->node_overrides->collection;
    if (collection->retained_rows) {
        // A reorder can move a retained row to another position between layouts.
        for (size_t i = 0; i < template->active_row_count; ++i) {
            UiNode *row = template->active_rows[i];
            row->suppressed = true;
            row->active_item_row = 0;
        }
        template->active_row_count = 0;
    } else {
        for (size_t i = 0; i < view->private_children; ++i) view->children[i]->suppressed = true;
    }
    for (size_t i = ui_next_item_row(view, SIZE_MAX); i != SIZE_MAX; i = ui_next_item_row(view, i)) {
        UiNode *row = ui_item_row_node(view, i);
        if (collection->retained_rows) {
            size_t count = template->active_row_count;
            if (count == template->active_row_capacity &&
                !reserve(&template->active_rows, &template->active_row_capacity, count + 1, sizeof *template->active_rows))
                return "out of memory tracking visible retained UI collection rows";
            template->active_rows[count] = row;
            row->active_item_row = (uint32_t)++template->active_row_count;
        }
        row->suppressed = false;
        if (template->caption.length) {
            UiNode *caption = template->blueprint ?
                              (row->node_overrides ? row->node_overrides->binding_caption : NULL) :
                              ui_find(row, template->caption);
            if (!caption || caption->kind != UI_LABEL) return "row factory must contain the named caption label";
            size_t index = ui_collection_index(collection, i);
            Text text = collection->items[index].text;
            if (!text_equal(ui_text(caption), text)) {
                const char *failure = ui_set_text(caption, text);
                if (failure) return failure;
            }
        }
        Rect cell = ui_collection_item_area(view, i);
        const char *failure = measure(row, collection->font, collection->font_revision, collection->typography.size,
                                      (Vec2){cell.width, cell.height});
        if (failure) return failure;
        arrange(row, cell);
    }
    return NULL;
}

const char *ui_layout(UiNode *root, const Font *font, Vec2 position, Vec2 size)
{
    if (!(fabs(position.x) <= 1e9 && fabs(position.y) <= 1e9) ||
        !((size.x == -1 || (size.x >= 0 && size.x <= 1e6)) && (size.y == -1 || (size.y >= 0 && size.y <= 1e6)))) {
        return "invalid UI layout position or size";
    }
    if (root->parent) {
        return "UI layout requires a root node";
    }
    // Keep an unspecified size until the selected font resolves its own default.
    const char *failure = measure(root, font, font_revision(font), 0, size);
    if (!failure) {
        Vec2 minimum = root->style.minimum;
        double width = size.x < 0 ? root->measured.x : size.x > minimum.x ? size.x : minimum.x;
        double height = size.y < 0 ? root->measured.y : size.y > minimum.y ? size.y : minimum.y;
        if (ui_layout_override(root)) {
            width = fmin(maximum(root, true), width);
            height = fmin(maximum(root, false), height);
        }
        Vec2 offset = root->style.offset;
        arrange(root, (Rect){position.x + offset.x, position.y + offset.y, width, height});
    }
    return failure;
}
