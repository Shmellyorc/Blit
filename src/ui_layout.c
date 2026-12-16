#include "ui_internal.h"

#include <math.h>
#include <string.h>

static Vec2 outer_size(const UiNode *node)
{
    UiInsets margin = node->style.margin;
    return (Vec2){node->measured.x + margin.left + margin.right, node->measured.y + margin.top + margin.bottom};
}

static bool vertical_flow(UiKind kind)
{
    return kind == UI_VBOX || kind == UI_SCROLL || kind == UI_LISTVIEW;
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
    if (!reserve(&node->columns, &node->columns_capacity, columns, sizeof *node->columns) ||
        !reserve(&node->rows, &node->rows_capacity, rows, sizeof *node->rows)) {
        return "out of memory measuring UI grid";
    }
    memset(node->columns, 0, columns * sizeof *node->columns);
    memset(node->rows, 0, rows * sizeof *node->rows);
    size_t slot = 0;
    for (size_t i = 0; i < node->child_count; ++i) {
        const UiNode *child = node->children[i];
        if (child->style.visible) {
            Vec2 size = outer_size(child);
            size_t column = slot % columns, row = slot / columns;
            node->columns[column] = fmax(node->columns[column], size.x);
            node->rows[row] = fmax(node->rows[row], size.y);
            ++slot;
        }
    }
    content->x = sum_tracks(node->columns, columns, node->style.spacing);
    content->y = sum_tracks(node->rows, rows, node->style.spacing);
    return NULL;
}

static const char *measure(UiNode *node, const Font *font, double size)
{
    const Font *local_font = node->font;
#ifdef BLIT_ENABLE_LOCALE
    if (node->locale_font) {
        local_font = node->locale_font;
    }
#endif
    if (local_font) {
        font = local_font;
    }
    if (node->authored_style.font_size > 0) {
        size = node->authored_style.font_size;
    }
    if (!node->measure_dirty && node->measured_font == font && node->measured_size == size) {
        return NULL;
    }
    Vec2 content = {0, 0};
    node->visible_children = 0;
    bool horizontal = node->kind == UI_HBOX, vertical = vertical_flow(node->kind);
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (!child->style.visible) {
            continue;
        }
        const char *failure = measure(child, font, size);
        if (failure) {
            return failure;
        }
        Vec2 extent = outer_size(child);
        content.x = horizontal ? content.x + extent.x : fmax(content.x, extent.x);
        content.y = vertical ? content.y + extent.y : fmax(content.y, extent.y);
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
    if (ui_is_text_control(node)) {
        TextLayout replacement;
        TextLayoutOptions options = node->text_style;
        const Font *text_font = !local_font && node->themed_font ? node->themed_font : font;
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
        const char *failure = text_layout(text_font, node->text, &options, &replacement);
        if (failure) {
            return failure;
        }
        text_layout_destroy(&node->glyphs);
        node->glyphs = replacement;
        content = (Vec2){replacement.width, replacement.height};
        if (node->composition.length) {
            options.wrap = 0;
            options.align = TEXT_ALIGN_LEFT;
            failure = text_layout(text_font, node->composition, &options, &replacement);
            if (failure) {
                return failure;
            }
        } else {
            replacement = (TextLayout){0};
        }
        text_layout_destroy(&node->composition_glyphs);
        node->composition_glyphs = replacement;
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
    UiInsets padding = node->style.padding;
    node->content = content;
    Vec2 preferred = {node->style.size.x < 0 ? content.x + padding.left + padding.right : node->style.size.x,
                      node->style.size.y < 0 ? content.y + padding.top + padding.bottom : node->style.size.y};
    node->measured = (Vec2){fmax(preferred.x, node->style.minimum.x), fmax(preferred.y, node->style.minimum.y)};
    node->measured_font = font;
    node->measured_size = size;
    node->measure_dirty = false;
    node->arrange_dirty = true;
    return NULL;
}

static Rect inset_rect(Rect rect, UiInsets inset)
{
    return (Rect){rect.x + inset.left, rect.y + inset.top, fmax(0, rect.width - inset.left - inset.right),
                  fmax(0, rect.height - inset.top - inset.bottom)};
}

Rect ui_content_bounds(const UiNode *node)
{
    return inset_rect(node->bounds, node->style.padding);
}

Vec2 ui_text_origin(const UiNode *node)
{
    Rect area = ui_content_bounds(node);
    double x = area.x, y = area.y;
    double space = fmax(0, area.width - node->glyphs.width);
    TextAlign alignment = ui_text_alignment(node);
    if (alignment == TEXT_ALIGN_RIGHT) {
        x += space;
    } else if (alignment == TEXT_ALIGN_CENTER ||
               (node->kind == UI_BUTTON && !node->has_text_alignment && !node->has_themed_alignment)) {
        x += space / 2;
    }
    if (node->kind != UI_LABEL && node->kind != UI_TEXTAREA) {
        double height = node->glyphs.height > 0 ? node->glyphs.height : node->glyphs.size;
        y += fmax(0, area.height - height) * 0.5;
    }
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

static void arrange(UiNode *node, Rect box);

static void place(UiNode *child, Rect slot, UiAlign horizontal, UiAlign vertical, Vec2 anchor)
{
    Rect area = inset_rect(slot, child->style.margin);
    double width = horizontal == UI_STRETCH && child->style.size.x < 0 ?
        fmax(area.width, child->style.minimum.x) : child->measured.x;
    double height = vertical == UI_STRETCH && child->style.size.y < 0 ?
        fmax(area.height, child->style.minimum.y) : child->measured.y;
    arrange(child, (Rect){
        area.x + (area.width - width) * anchor.x + child->style.offset.x,
        area.y + (area.height - height) * anchor.y + child->style.offset.y, width, height,
    });
}

static bool stretches(const UiNode *child, bool horizontal)
{
    return horizontal ? child->style.horizontal == UI_STRETCH && child->style.size.x < 0 :
                        child->style.vertical == UI_STRETCH && child->style.size.y < 0;
}

static void arrange_flow(UiNode *node, Rect area, bool horizontal)
{
    double spare = horizontal ? area.width - node->content.x : area.height - node->content.y;
    size_t flexible = 0;
    if (spare > 0) {
        for (size_t i = 0; i < node->child_count; ++i) {
            const UiNode *child = node->children[i];
            flexible += child->style.visible && stretches(child, horizontal);
        }
    }
    double extra = flexible ? spare / (double)flexible : 0;
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (!child->style.visible) {
            continue;
        }
        Vec2 outer = outer_size(child);
        Rect slot = area;
        double share = extra > 0 && stretches(child, horizontal) ? extra : 0;
        UiAlign x = child->style.horizontal, y = child->style.vertical;
        if (horizontal) {
            slot.width = outer.x + share;
            area.x += slot.width + node->style.spacing;
        } else {
            slot.height = outer.y + share;
            area.y += slot.height + node->style.spacing;
        }
        Vec2 anchor = {horizontal ? 0 : alignment(x), horizontal ? alignment(y) : 0};
        place(child, slot, x, y, anchor);
    }
}

static void arrange_grid(UiNode *node, Rect area)
{
    size_t columns = grid_columns(node);
    if (!columns) {
        return;
    }
    size_t rows = (node->visible_children + columns - 1) / columns;
    double extra_x = fmax(0, area.width - node->content.x) / (double)columns;
    double extra_y = fmax(0, area.height - node->content.y) / (double)rows;
    size_t slot = 0;
    double x = area.x, y = area.y;
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (!child->style.visible) {
            continue;
        }
        size_t column = slot % columns, row = slot / columns;
        Rect cell = {x, y, node->columns[column] + extra_x, node->rows[row] + extra_y};
        UiAlign horizontal = child->style.horizontal, vertical = child->style.vertical;
        place(child, cell, horizontal, vertical, (Vec2){alignment(horizontal), alignment(vertical)});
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
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (child->style.visible) {
            UiAlign horizontal = child->style.horizontal, vertical = child->style.vertical;
            Vec2 anchor = {alignment(horizontal), alignment(vertical)};
            if (node->kind == UI_CENTER) {
                anchor = (Vec2){0.5, 0.5};
            } else if (node->kind == UI_ANCHOR) {
                anchor = node->style.anchor;
            }
            place(child, area, horizontal, vertical, anchor);
        }
    }
}

static void arrange(UiNode *node, Rect box)
{
    Rect last = node->bounds;
    if (!node->arrange_dirty && last.x == box.x && last.y == box.y && last.width == box.width && last.height == box.height) {
        return;
    }
    node->bounds = box;
    node->arrange_dirty = false;
    Rect area = inset_rect(box, node->style.padding);
    if (node->kind == UI_SCROLL || node->kind == UI_LISTVIEW) {
        node->scroll = (Vec2){fmin(node->scroll.x, fmax(0, node->content.x - area.width)),
                              fmin(node->scroll.y, fmax(0, node->content.y - area.height))};
        area.x -= node->scroll.x;
        area.y -= node->scroll.y;
        area.width = fmax(area.width, node->content.x);
        area.height = fmax(area.height, node->content.y);
    }
    if (node->kind == UI_GRID) {
        arrange_grid(node, area);
    } else if (node->kind == UI_HBOX || vertical_flow(node->kind)) {
        arrange_flow(node, area, node->kind == UI_HBOX);
    } else {
        arrange_overlay(node, area);
    }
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
    const char *failure = measure(root, font, 16);
    if (!failure) {
        double width = size.x >= 0 ? fmax(size.x, root->style.minimum.x) : root->measured.x;
        double height = size.y >= 0 ? fmax(size.y, root->style.minimum.y) : root->measured.y;
        Vec2 offset = root->style.offset;
        arrange(root, (Rect){position.x + offset.x, position.y + offset.y, width, height});
    }
    return failure;
}
