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
        for (size_t i = 0; i < collection->count; ++i) free((char *)collection->items[i].text.data);
    }
    if (collection->tree) {
        free(collection->tree->links);
        free(collection->tree->visible);
        free(collection->tree);
    }
    free(collection->items);
    free(collection->by_id);
    free(collection);
}

bool ui_is_collection_kind(UiKind kind)
{
    return kind == UI_LISTVIEW || kind == UI_GRIDVIEW || kind == UI_TREEVIEW;
}

bool ui_has_items(const UiNode *node)
{
    return node && ui_is_collection_kind(node->kind) && node->node_overrides && node->node_overrides->collection;
}

static size_t next_tree_item(const UiTree *tree, size_t index, bool descend)
{
    if (descend && tree->links[index].child != SIZE_MAX) return tree->links[index].child;
    while (index != SIZE_MAX && tree->links[index].next == SIZE_MAX) index = tree->links[index].parent;
    return index != SIZE_MAX ? tree->links[index].next : SIZE_MAX;
}

size_t ui_next_item(const UiNode *node, size_t index)
{
    if (!ui_has_items(node)) return SIZE_MAX;
    const UiCollection *collection = node->node_overrides->collection;
    if (collection->tree)
        return index == SIZE_MAX ? collection->tree->first : next_tree_item(collection->tree, index, true);
    if (index == SIZE_MAX) return collection->count ? 0 : SIZE_MAX;
    return index + 1 < collection->count ? index + 1 : SIZE_MAX;
}

size_t ui_collection_visible_count(const UiCollection *collection)
{
    return collection->tree ? collection->tree->visible_count : collection->count;
}

size_t ui_collection_index(const UiCollection *collection, size_t row)
{
    if (row >= ui_collection_visible_count(collection)) return SIZE_MAX;
    return collection->tree ? collection->tree->visible[row] : row;
}

size_t ui_collection_row(const UiCollection *collection, size_t index)
{
    if (index >= collection->count) return SIZE_MAX;
    if (!collection->tree) return index;
    size_t row = collection->tree->links[index].row;
    return row < collection->tree->visible_count && collection->tree->visible[row] == index ? row : SIZE_MAX;
}

static void project_tree(UiCollection *collection)
{
    UiTree *tree = collection->tree;
    tree->visible_count = 0;
    for (size_t i = tree->first; i != SIZE_MAX; i = next_tree_item(tree, i, tree->links[i].expanded)) {
        UiTreeLink *link = tree->links + i;
        link->row = tree->visible_count;
        link->depth = link->parent == SIZE_MAX ? 0 : tree->links[link->parent].depth + 1;
        tree->visible[tree->visible_count++] = i;
    }
    while (collection->active != SIZE_MAX &&
           (ui_collection_row(collection, collection->active) == SIZE_MAX || collection->items[collection->active].disabled))
        collection->active = tree->links[collection->active].parent;
    collection->hovered = SIZE_MAX;
}

static const char *build_tree(UiCollection *collection, const UiItemSpec *items, const UiCollection *old)
{
    UiTree *tree = calloc(1, sizeof *tree);
    if (!tree) return "out of memory creating UI tree";
    collection->tree = tree;
    tree->first = SIZE_MAX;
    size_t count = collection->count;
    if (count) {
        tree->links = malloc(count * sizeof *tree->links);
        tree->visible = malloc(count * sizeof *tree->visible);
        if (!tree->links || !tree->visible) return "out of memory allocating tree items";
    }
    for (size_t i = 0; i < count; ++i)
        tree->links[i] = (UiTreeLink){.parent = SIZE_MAX, .child = SIZE_MAX, .next = SIZE_MAX, .previous = SIZE_MAX, .row = SIZE_MAX};
    for (size_t i = count; i-- > 0;) {
        const UiItemSpec *spec = items + i;
        UiTreeLink *link = tree->links + i;
        size_t *first = &tree->first;
        if (spec->has_parent) {
            link->parent = find_id(collection, spec->parent);
            if (link->parent == SIZE_MAX) return "tree item parent ID does not exist";
            first = &tree->links[link->parent].child;
        }
        link->next = *first;
        if (*first != SIZE_MAX) tree->links[*first].previous = i;
        *first = i;
        size_t previous = find_id(old, spec->id);
        link->expanded = spec->has_expanded ? spec->expanded :
                         previous != SIZE_MAX && old->tree && old->tree->links[previous].expanded;
    }
    size_t connected = 0;
    for (size_t i = tree->first; i != SIZE_MAX; i = next_tree_item(tree, i, true)) ++connected;
    if (connected != count) return "tree item hierarchy contains a parent cycle";
    project_tree(collection);
    return NULL;
}

const char *ui_set_items(UiNode *node, const UiItemSpec *items, size_t count, Vec2 size, bool multiple)
{
    if (!ui_is_collection_kind(node->kind) || (node->child_count && !ui_has_items(node)))
        return "collection items require a listview, gridview or treeview without ordinary children";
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
        next->items[i] = (UiItem){.id = items[i].id, .text = {copy, caption.length}, .disabled = items[i].disabled};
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
    if (!failure && node->kind == UI_TREEVIEW) failure = build_tree(next, items, old);
    if (!failure && !ui_make_node_overrides(node)) failure = "out of memory configuring UI collection";
    if (failure) {
        ui_free_collection(next);
        return failure;
    }
    ui_free_collection(node->node_overrides->collection);
    node->node_overrides->collection = next;
    if (node->node_overrides->item_template) {
        UiItemTemplate *template = node->node_overrides->item_template;
        template->end = 0;
        if (!++template->generation) {
            template->generation = 1;
            for (size_t i = 0; i < node->child_count; ++i) {
                UiNodeOverrides *data = node->children[i]->node_overrides;
                if (data) data->binding_generation = 0;
            }
        }
    }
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
    if (caption && !text_equal(*caption, item->text)) {
        if (caption->length > 4096) return "collection captions are limited to 4096 bytes";
        char *copy = caption->length ? malloc(caption->length) : NULL;
        if (caption->length && !copy) return "out of memory updating UI item caption";
        if (copy) memcpy(copy, caption->data, caption->length);
        free((char *)item->text.data);
        item->text = (Text){copy, caption->length};
        if (!++item->label_revision) clear_slots(collection);
    }
    if (disabled) {
        item->disabled = *disabled;
        if (*disabled && item->selected) {
            *changed = true;
            item->selected = false;
            if (collection->single == index) collection->single = SIZE_MAX;
        }
    }
    return NULL;
}

const char *ui_item_expanded(const UiNode *node, int64_t id, bool *expanded)
{
    const UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    if (index == SIZE_MAX || !collection->tree) return "expected a tree item ID";
    const UiTreeLink *link = collection->tree->links + index;
    *expanded = link->child != SIZE_MAX && link->expanded;
    return NULL;
}

const char *ui_set_item_expanded(UiNode *node, int64_t id, bool expanded, bool *changed)
{
    *changed = false;
    UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    if (index == SIZE_MAX || !collection->tree) return "expected a tree item ID";
    UiTreeLink *link = collection->tree->links + index;
    if (link->child == SIZE_MAX || link->expanded == expanded) return NULL;
    bool visible = ui_collection_row(collection, index) != SIZE_MAX;
    link->expanded = expanded;
    *changed = true;
    if (visible) {
        size_t active = collection->active;
        project_tree(collection);
        if (collection->active != active) collection->pending_reveal = collection->active;
        ui_dirty(node, false);
    }
    return NULL;
}

static size_t *first_tree_child(UiTree *tree, size_t parent)
{
    return parent == SIZE_MAX ? &tree->first : &tree->links[parent].child;
}

const char *ui_move_tree_item(UiNode *node, int64_t id, int64_t target, UiTreePlacement placement)
{
    UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t moving = find_id(collection, id), destination = find_id(collection, target);
    if (moving == SIZE_MAX || destination == SIZE_MAX || !collection->tree)
        return "tree move needs two existing item IDs";
    if (moving == destination || (unsigned)placement > UI_TREE_INSIDE) return "invalid tree move destination";
    UiTree *tree = collection->tree;
    UiTreeLink *item = tree->links + moving, *anchor = tree->links + destination;
    size_t parent = placement == UI_TREE_INSIDE ? destination : anchor->parent;
    for (size_t i = parent; i != SIZE_MAX; i = tree->links[i].parent)
        if (i == moving) return "tree move would create a parent cycle";

    if (item->previous == SIZE_MAX) *first_tree_child(tree, item->parent) = item->next;
    else tree->links[item->previous].next = item->next;
    if (item->next != SIZE_MAX) tree->links[item->next].previous = item->previous;

    item->parent = parent;
    item->previous = placement == UI_TREE_AFTER ? destination : placement == UI_TREE_BEFORE ? anchor->previous : SIZE_MAX;
    item->next = placement == UI_TREE_AFTER ? anchor->next : placement == UI_TREE_BEFORE ? destination :
                 *first_tree_child(tree, parent);
    if (item->previous == SIZE_MAX) *first_tree_child(tree, parent) = moving;
    else tree->links[item->previous].next = moving;
    if (item->next != SIZE_MAX) tree->links[item->next].previous = moving;

    size_t active = collection->active;
    project_tree(collection);
    if (active != collection->active) collection->pending_reveal = collection->active;
    ui_dirty(node, false);
    return NULL;
}

Rect ui_tree_marker(Rect row, unsigned depth)
{
    double offset = fmin(16.0 * depth, fmax(0, row.width - 18));
    return (Rect){row.x + offset, row.y, fmin(18, row.width), row.height};
}

bool ui_tree_hit_marker(const UiNode *node, size_t index, Vec2 point)
{
    const UiCollection *collection = node->node_overrides->collection;
    if (!collection->tree || index >= collection->count || collection->tree->links[index].child == SIZE_MAX) return false;
    size_t row = ui_collection_row(collection, index);
    return row != SIZE_MAX &&
           ui_contains_point(ui_tree_marker(ui_collection_rect(node, row), collection->tree->links[index].depth), point);
}

size_t ui_item_count(const UiNode *node)
{
    return ui_has_items(node) ? node->node_overrides->collection->count : 0;
}

int64_t ui_item_id(const UiNode *node, size_t index)
{
    return index < ui_item_count(node) ? node->node_overrides->collection->items[index].id : -1;
}

bool ui_item_enabled(const UiNode *node, int64_t id)
{
    const UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    return index != SIZE_MAX && !collection->items[index].disabled;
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
    if (index == SIZE_MAX || collection->items[index].disabled)
        return "selection requires an enabled collection item ID";
    UiItem *item = &collection->items[index];
    if (selected && ui_collection_row(collection, index) != SIZE_MAX) {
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
    size_t count = ui_collection_visible_count(collection);
    if (rows > count / collection->columns) return count;
    return rows * collection->columns;
}

size_t ui_prepare_item_rows(UiNode *view, Rect clip)
{
    UiItemTemplate *template = view->node_overrides->item_template;
    const UiCollection *collection = view->node_overrides->collection;
    Rect area = ui_content_bounds(view);
    Rect visible = ui_intersection(area, clip);
    size_t first, end;
    ui_collection_range(view, visible, &first, &end);
    template->first = template->end = template->columns = 0;
    if (first == end) return 0;
    size_t stride = collection->columns;
    double left = (visible.x - area.x) / collection->pitch_x;
    double right = (visible.x + visible.width - area.x) / collection->pitch_x;
    size_t start_column = (size_t)fmin((double)stride, floor(left));
    size_t end_column = (size_t)fmin((double)stride, ceil(right));
    template->first = first + start_column;
    template->end = end;
    template->columns = end_column - start_column;
    size_t rows = (size_t)ceil(visible.height / collection->pitch_y) + 2;
    size_t count = ui_collection_visible_count(collection);
    if (!template->columns || template->first >= end) return 0;
    if (rows > count / template->columns) return count;
    return rows * template->columns;
}

Value ui_item_factory(const UiNode *view)
{
    const UiItemTemplate *template = view->node_overrides ? view->node_overrides->item_template : NULL;
    return template ? template->factory : (Value){.kind = VALUE_NIL};
}

Value ui_item_binder(const UiNode *view)
{
    const UiItemTemplate *template = view->node_overrides ? view->node_overrides->item_template : NULL;
    return template ? template->binder : (Value){.kind = VALUE_NIL};
}

const char *ui_set_item_template(UiNode *view, Value factory, Value binder, Text caption)
{
    if (!ui_has_items(view)) return "a row template requires a configured collection";
    if (caption.length > 128) return "row caption node names are limited to 128 bytes";
    UiItemTemplate *template = NULL;
    if (factory.kind != VALUE_NIL) {
        template = calloc(1, sizeof *template);
        char *name = caption.length ? malloc(caption.length) : NULL;
        if (!template || (caption.length && !name)) {
            free(template);
            free(name);
            return "out of memory configuring collection row template";
        }
        if (name) memcpy(name, caption.data, caption.length);
        template->caption = (Text){name, caption.length};
        template->factory = factory;
        template->binder = binder;
        template->generation = 1;
        value_retain(factory);
        value_retain(binder);
    }
    UiItemTemplate *old = view->node_overrides->item_template;
    if (old) {
        value_release(old->factory);
        value_release(old->binder);
        free((char *)old->caption.data);
        free(old);
    }
    view->node_overrides->item_template = template;
    ui_refresh_item_templates(view);
    return NULL;
}

size_t ui_next_item_row(const UiNode *view, size_t position)
{
    const UiItemTemplate *template = view->node_overrides->item_template;
    if (!template || !template->columns || !view->child_count) return SIZE_MAX;
    if (position == SIZE_MAX) position = template->first;
    else {
        size_t stride = view->node_overrides->collection->columns;
        size_t column = (position - template->first) % stride;
        position += column + 1 == template->columns ? stride - column : 1;
    }
    return position < template->end ? position : SIZE_MAX;
}

static unsigned binding_flags(const UiItem *item)
{
    return (item->selected ? 1u : 0u) | (item->disabled ? 2u : 0u);
}

bool ui_needs_item_binding(const UiNode *view, size_t position, int64_t *id)
{
    const UiCollection *collection = view->node_overrides->collection;
    const UiItem *item = &collection->items[ui_collection_index(collection, position)];
    const UiNodeOverrides *row = ui_item_row_node(view, position)->node_overrides;
    *id = item->id;
    return !row || row->binding_generation != view->node_overrides->item_template->generation ||
           row->binding_revision != item->label_revision || row->binding_id != item->id ||
           row->binding_flags != binding_flags(item);
}

const char *ui_record_item_binding(UiNode *view, size_t position)
{
    const UiCollection *collection = view->node_overrides->collection;
    const UiItem *item = &collection->items[ui_collection_index(collection, position)];
    UiNode *row = ui_item_row_node(view, position);
    if (!ui_make_node_overrides(row)) return "out of memory storing collection row binding";
    UiNodeOverrides *binding = row->node_overrides;
    binding->binding_generation = view->node_overrides->item_template->generation;
    binding->binding_revision = item->label_revision;
    binding->binding_id = item->id;
    binding->binding_flags = binding_flags(item);
    return NULL;
}

const char *ui_invalidate_item(UiNode *view, int64_t id)
{
    UiCollection *collection = ui_has_items(view) ? view->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    if (index == SIZE_MAX) return "unknown collection item ID";
    ++collection->items[index].label_revision;
    return NULL;
}

UiNode *ui_item_row_node(const UiNode *view, size_t position)
{
    const UiItemTemplate *template = view->node_overrides->item_template;
    if (!template || position < template->first || position >= template->end || !view->child_count) return NULL;
    size_t stride = view->node_overrides->collection->columns;
    size_t column = (position - template->first) % stride;
    if (column >= template->columns) return NULL;
    size_t slot = (position / stride * template->columns + column) % view->child_count;
    return view->children[slot];
}

Rect ui_collection_item_area(const UiNode *view, size_t position)
{
    Rect row = ui_collection_rect(view, position);
    const UiCollection *collection = view->node_overrides->collection;
    if (collection->tree) {
        size_t index = ui_collection_index(collection, position);
        Rect marker = ui_tree_marker(row, collection->tree->links[index].depth);
        double inset = marker.x - row.x + marker.width;
        row.x += inset;
        row.width -= inset;
    }
    return row;
}

static double reveal_offset(const UiNode *node, size_t index)
{
    size_t position = ui_collection_row(node->node_overrides->collection, index);
    if (position == SIZE_MAX) return node->scroll.y;
    Rect area = ui_content_bounds(node), row = ui_collection_rect(node, position);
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
    size_t rows = (ui_collection_visible_count(collection) + collection->columns - 1) / collection->columns;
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
    size_t count = ui_collection_visible_count(collection);
    double rows = (double)((count + collection->columns - 1) / collection->columns);
    size_t from = (size_t)fmin(rows, floor(offset / collection->pitch_y)) * collection->columns;
    size_t to = (size_t)fmin(rows, ceil((offset + visible.height) / collection->pitch_y)) * collection->columns;
    *first = from < count ? from : count;
    *end = to < count ? to : count;
}

size_t ui_collection_at(const UiNode *node, Vec2 point)
{
    const UiCollection *collection = node->node_overrides->collection;
    Rect area = ui_content_bounds(node);
    if (!ui_contains_point(area, point) || collection->pitch_y <= 0) return SIZE_MAX;
    size_t col = (size_t)((point.x - area.x) / collection->pitch_x);
    double row = floor((point.y - area.y + node->scroll.y) / collection->pitch_y);
    size_t count = ui_collection_visible_count(collection);
    if (row >= (double)((count + collection->columns - 1) / collection->columns)) return SIZE_MAX;
    size_t position = (size_t)row * collection->columns + col;
    return col < collection->columns && position < count &&
           ui_contains_point(ui_collection_rect(node, position), point) ? ui_collection_index(collection, position) : SIZE_MAX;
}

bool ui_tree_drop_target(const UiNode *node, Vec2 point, int64_t *id, UiTreePlacement *placement)
{
    if (!ui_has_items(node) || node->kind != UI_TREEVIEW) return false;
    for (const UiNode *item = node; item; item = item->parent) {
        if (!ui_participates(item) || !item->style.enabled) return false;
        if (item->style.clip &&
            !ui_contains_point(ui_has_header(item->kind) ? ui_page_body(item) : ui_content_bounds(item), point)) return false;
    }
    size_t index = ui_collection_at(node, point);
    if (index == SIZE_MAX) return false;
    const UiCollection *collection = node->node_overrides->collection;
    Rect row = ui_collection_rect(node, ui_collection_row(collection, index));
    double relative = (point.y - row.y) / row.height;
    *id = collection->items[index].id;
    *placement = relative < 0.25 ? UI_TREE_BEFORE : relative >= 0.75 ? UI_TREE_AFTER : UI_TREE_INSIDE;
    return true;
}

const char *ui_collection_label(UiNode *node, size_t row, const TextLayout **label)
{
    *label = NULL;
    UiCollection *collection = node->node_overrides->collection;
    size_t index = ui_collection_index(collection, row);
    const UiItem *item = collection->items + index;
    Text caption = item->text;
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
    UiItemSlot *slot = &collection->slots[row % capacity];
    if (!slot->label.size || slot->index != index || slot->revision != item->label_revision) {
        text_layout_destroy(&slot->label);
        const char *failure = text_layout(collection->font, caption, &collection->typography, &slot->label);
        if (failure) {
            text_layout_destroy(&slot->label);
            return failure;
        }
        slot->index = index;
        slot->revision = item->label_revision;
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
