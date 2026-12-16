#include "ui_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int compare_ids(const void *left, const void *right)
{
    int64_t a = ((const UiItemIndex *)left)->id, b = ((const UiItemIndex *)right)->id;
    return (a > b) - (a < b);
}

static size_t find_id(const UiCollection *collection, int64_t id)
{
    if (!collection || !collection->count) return SIZE_MAX;
    UiItemIndex key = {.id = id};
    const UiItemIndex *entry = bsearch(&key, collection->by_id, collection->count, sizeof key, compare_ids);
    return entry ? entry->index : SIZE_MAX;
}

static void clear_slots(UiCollection *collection)
{
    for (size_t i = 0; i < collection->slot_count; ++i) text_layout_destroy(&collection->slots[i].label);
    free(collection->slots);
    collection->slots = NULL;
    collection->slot_count = 0;
}

void ui_free_collection(UiCollection *collection)
{
    if (!collection) return;
    clear_slots(collection);
    if (collection->items) {
        for (size_t i = 0; i < collection->count; ++i) free((char *)collection->items[i].spec.text.data);
    }
    free(collection->items);
    free(collection->by_id);
    free(collection);
}

bool ui_has_items(const UiNode *node)
{
    return node && (node->kind == UI_LISTVIEW || node->kind == UI_GRIDVIEW) &&
           node->node_overrides && node->node_overrides->collection;
}

const char *ui_set_items(UiNode *node, const UiItemSpec *items, size_t count, Vec2 size, bool multiple)
{
    if ((node->kind != UI_LISTVIEW && node->kind != UI_GRIDVIEW) || node->child_count)
        return "collection items require a listview or gridview without ordinary children";
    if ((count && !items) || count > UI_ITEM_LIMIT || !(size.y >= 1 && size.y <= 10000 && size.x >= 0 && size.x <= 10000) ||
        (node->kind == UI_GRIDVIEW && size.x < 1))
        return "invalid collection count or dimensions";
    UiCollection *next = calloc(1, sizeof *next);
    if (!next) return "out of memory creating UI collection";
    next->active = next->hovered = next->single = next->pending_reveal = SIZE_MAX;
    next->count = count;
    next->multiple = multiple;
    next->item_size = size;
    next->columns = 1;
    if (count) {
        next->items = calloc(count, sizeof *next->items);
        next->by_id = malloc(count * sizeof *next->by_id);
    }
    const char *failure = count && (!next->items || !next->by_id) ? "out of memory allocating UI items" : NULL;
    const UiCollection *old = ui_has_items(node) ? node->node_overrides->collection : NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        if (items[i].id < 0 || items[i].text.length > 4096) {
            failure = "collection items need nonnegative IDs and captions up to 4096 bytes";
            break;
        }
        Text caption = items[i].text;
        char *copy = caption.length ? malloc(caption.length) : NULL;
        if (caption.length && !copy) {
            failure = "out of memory copying UI item caption";
            break;
        }
        if (copy) memcpy(copy, caption.data, caption.length);
        next->items[i].spec = (UiItemSpec){items[i].id, {copy, caption.length}, items[i].disabled};
        next->by_id[i] = (UiItemIndex){items[i].id, i};
        size_t previous = find_id(old, items[i].id);
        if (previous != SIZE_MAX && !items[i].disabled) {
            if (old->items[previous].selected && (multiple || next->single == SIZE_MAX)) {
                next->items[i].selected = true;
                if (!multiple) next->single = i;
            }
            if (old->active == previous) next->active = i;
            if (old->pending_reveal == previous) next->pending_reveal = i;
        }
    }
    if (!failure && count) {
        qsort(next->by_id, count, sizeof *next->by_id, compare_ids);
        for (size_t i = 1; i < count && !failure; ++i)
            if (next->by_id[i - 1].id == next->by_id[i].id) failure = "collection item IDs must be unique";
    }
    if (!failure && !ui_make_node_overrides(node)) failure = "out of memory configuring UI collection";
    if (failure) {
        ui_free_collection(next);
        return failure;
    }
    ui_free_collection(node->node_overrides->collection);
    node->node_overrides->collection = next;
    ui_dirty(node, true);
    return NULL;
}

const char *ui_set_item(UiNode *node, int64_t id, const Text *caption, const bool *disabled, bool *changed)
{
    *changed = false;
    UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    if (index == SIZE_MAX) return "unknown collection item ID";
    UiItem *item = &collection->items[index];
    if (caption && !text_equal(*caption, item->spec.text)) {
        if (caption->length > 4096) return "collection captions are limited to 4096 bytes";
        char *copy = caption->length ? malloc(caption->length) : NULL;
        if (caption->length && !copy) return "out of memory updating UI item caption";
        if (copy) memcpy(copy, caption->data, caption->length);
        free((char *)item->spec.text.data);
        item->spec.text = (Text){copy, caption->length};
        if (collection->slot_count) {
            UiItemSlot *slot = &collection->slots[index % collection->slot_count];
            if (slot->index == index) text_layout_destroy(&slot->label);
        }
    }
    if (disabled) {
        item->spec.disabled = *disabled;
        if (*disabled && item->selected) {
            *changed = true;
            item->selected = false;
            if (collection->single == index) collection->single = SIZE_MAX;
        }
    }
    return NULL;
}

size_t ui_item_count(const UiNode *node)
{
    return ui_has_items(node) ? node->node_overrides->collection->count : 0;
}

int64_t ui_item_id(const UiNode *node, size_t index)
{
    return index < ui_item_count(node) ? node->node_overrides->collection->items[index].spec.id : -1;
}

bool ui_item_selected(const UiNode *node, size_t index)
{
    return index < ui_item_count(node) && node->node_overrides->collection->items[index].selected;
}

const char *ui_select_item(UiNode *node, int64_t id, bool selected, bool *changed)
{
    *changed = false;
    UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    if (index == SIZE_MAX || collection->items[index].spec.disabled)
        return "selection requires an enabled collection item ID";
    UiItem *item = &collection->items[index];
    if (selected) {
        collection->active = index;
        ui_collection_reveal(node, index);
    }
    if (item->selected == selected) return NULL;
    if (!collection->multiple) {
        if (collection->single != SIZE_MAX) collection->items[collection->single].selected = false;
        collection->single = selected ? index : SIZE_MAX;
    }
    item->selected = selected;
    *changed = true;
    return NULL;
}

void ui_collection_typography(UiNode *node, const Font *font, TextLayoutOptions options)
{
    UiCollection *collection = node->node_overrides->collection;
    TextLayoutOptions prior = collection->typography;
    if (collection->font == font && prior.size == options.size && prior.spacing == options.spacing &&
        prior.direction == options.direction && prior.align == options.align && prior.line_spacing == options.line_spacing) return;
    clear_slots(collection);
    collection->font = font;
    options.wrap = 0;
    collection->typography = options;
}

static size_t slot_capacity(const UiCollection *collection, Rect content)
{
    if (content.width <= 0 || content.height <= 0) return 0;
    size_t rows = (size_t)ceil(content.height / collection->pitch_y) + 2;
    if (rows > collection->count / collection->columns) return collection->count;
    return rows * collection->columns;
}

static double reveal_offset(const UiNode *node, size_t index)
{
    Rect area = ui_content_bounds(node), row = ui_collection_rect(node, index);
    double offset = node->scroll.y;
    if (row.y < area.y) offset += row.y - area.y;
    else if (row.y + row.height > area.y + area.height) offset += row.y + row.height - area.y - area.height;
    return fmax(0, offset);
}

void ui_collection_arrange(UiNode *node, Rect content)
{
    UiCollection *collection = node->node_overrides->collection;
    const bool grid = node->kind == UI_GRIDVIEW;
    double gap = node->style.spacing;
    collection->width = grid ? fmin(content.width, collection->item_size.x) : content.width;
    collection->pitch_x = fmax(1, collection->width + gap);
    collection->pitch_y = collection->item_size.y + gap;
    double columns = floor((content.width + gap) / collection->pitch_x);
    collection->columns = grid ? (size_t)fmax(1, fmin((double)collection->count, columns)) : 1;
    size_t rows = (collection->count + collection->columns - 1) / collection->columns;
    double height = rows ? (double)rows * collection->pitch_y - gap : 0;
    double maximum = fmax(0, height - content.height);
    node->scroll = (Vec2){0, fmin(node->scroll.y, maximum)};
    if (collection->pending_reveal != SIZE_MAX && content.height > 0) {
        node->scroll.y = fmin(maximum, reveal_offset(node, collection->pending_reveal));
        collection->pending_reveal = SIZE_MAX;
    }
    if (slot_capacity(collection, content) < collection->slot_count) clear_slots(collection);
}

Rect ui_collection_rect(const UiNode *node, size_t index)
{
    const UiCollection *collection = node->node_overrides->collection;
    Rect area = ui_content_bounds(node);
    return (Rect){area.x + (double)(index % collection->columns) * collection->pitch_x,
                  area.y - node->scroll.y + (double)(index / collection->columns) * collection->pitch_y,
                  collection->width, collection->item_size.y};
}

void ui_collection_range(const UiNode *node, Rect clip, size_t *first, size_t *end)
{
    const UiCollection *collection = node->node_overrides->collection;
    Rect area = ui_content_bounds(node);
    Rect visible = ui_intersection(area, clip);
    *first = *end = 0;
    if (visible.width <= 0 || visible.height <= 0 || collection->pitch_y <= 0) return;
    double offset = visible.y - area.y + node->scroll.y;
    double rows = (double)((collection->count + collection->columns - 1) / collection->columns);
    size_t from = (size_t)fmin(rows, floor(offset / collection->pitch_y)) * collection->columns;
    size_t to = (size_t)fmin(rows, ceil((offset + visible.height) / collection->pitch_y)) * collection->columns;
    *first = from < collection->count ? from : collection->count;
    *end = to < collection->count ? to : collection->count;
}

size_t ui_collection_at(const UiNode *node, Vec2 point)
{
    const UiCollection *collection = node->node_overrides->collection;
    Rect area = ui_content_bounds(node);
    if (!ui_contains_point(area, point) || collection->pitch_y <= 0) return SIZE_MAX;
    size_t col = (size_t)((point.x - area.x) / collection->pitch_x);
    double row = floor((point.y - area.y + node->scroll.y) / collection->pitch_y);
    if (row >= (double)((collection->count + collection->columns - 1) / collection->columns)) return SIZE_MAX;
    size_t index = (size_t)row * collection->columns + col;
    return col < collection->columns && index < collection->count &&
           ui_contains_point(ui_collection_rect(node, index), point) ? index : SIZE_MAX;
}

const char *ui_collection_label(UiNode *node, size_t index, const TextLayout **label)
{
    *label = NULL;
    UiCollection *collection = node->node_overrides->collection;
    Text caption = collection->items[index].spec.text;
    if (!collection->font || !caption.length) return NULL;
    Rect area = ui_content_bounds(node);
    size_t capacity = slot_capacity(collection, area);
    if (!capacity) return NULL;
    if (capacity != collection->slot_count) {
        UiItemSlot *slots = calloc(capacity, sizeof *slots);
        if (!slots) return "out of memory allocating visible UI collection rows";
        clear_slots(collection);
        collection->slots = slots;
        collection->slot_count = capacity;
    }
    UiItemSlot *slot = &collection->slots[index % capacity];
    if (!slot->label.size || slot->index != index) {
        text_layout_destroy(&slot->label);
        const char *failure = text_layout(collection->font, caption, &collection->typography, &slot->label);
        if (failure) {
            text_layout_destroy(&slot->label);
            return failure;
        }
        slot->index = index;
    }
    *label = &slot->label;
    return NULL;
}

void ui_collection_reveal(UiNode *node, size_t index)
{
    UiCollection *collection = node->node_overrides->collection;
    if (collection->pitch_y <= 0 || ui_content_bounds(node).height <= 0) {
        collection->pending_reveal = index;
        return;
    }
    ui_set_scroll(node, (Vec2){0, reveal_offset(node, index)});
}
