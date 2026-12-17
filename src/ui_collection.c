#include "ui_internal.h"
#include "ui_blueprint_runtime.h"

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
    if (collection->preview_caption) {
        text_layout_destroy(&collection->preview_caption->label);
        free(collection->preview_caption);
        collection->preview_caption = NULL;
    }
}

void ui_release_item_captions(UiItemCaptions *captions)
{
    if (captions && !--captions->references) free(captions);
}

void ui_free_collection(UiCollection *collection)
{
    if (!collection) return;
    clear_slots(collection);
    if (collection->items) {
        for (size_t i = 0; i < collection->count; ++i) {
            if (collection->items[i].owns_caption) free((char *)collection->items[i].text.data);
        }
    }
    if (collection->tree) {
        free(collection->tree->links);
        free(collection->tree->visible);
        free(collection->tree);
    }
    free(collection->items);
    free(collection->by_id);
    ui_release_item_captions(collection->captions);
    free(collection);
}

bool ui_is_collection_kind(UiKind kind)
{
    return ui_control_has(kind, UI_CONTROL_COLLECTION);
}

bool ui_has_items(const UiNode *node)
{
    return ui_collection(node) != NULL;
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

static const char *allocate_tree(UiCollection *collection)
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
    return NULL;
}

static void initialize_tree_links(UiTree *tree, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        tree->links[i] = (UiTreeLink){.parent = SIZE_MAX, .child = SIZE_MAX, .next = SIZE_MAX, .previous = SIZE_MAX, .row = SIZE_MAX};
}

static void link_tree_item(UiTree *tree, size_t index, size_t parent, bool expanded)
{
    UiTreeLink *link = &tree->links[index];
    size_t *first = parent == SIZE_MAX ? &tree->first : &tree->links[parent].child;
    link->parent = parent;
    link->expanded = expanded;
    link->next = *first;
    if (*first != SIZE_MAX) tree->links[*first].previous = index;
    *first = index;
}

static const char *build_tree(UiCollection *collection, const UiItemSpec *items, const UiCollection *old)
{
    const char *failure = allocate_tree(collection);
    if (failure) return failure;
    UiTree *tree = collection->tree;
    size_t count = collection->count;
    initialize_tree_links(tree, count);
    for (size_t i = count; i-- > 0;) {
        const UiItemSpec *spec = items + i;
        size_t parent = spec->has_parent ? find_id(collection, spec->parent) : SIZE_MAX;
        if (spec->has_parent && parent == SIZE_MAX) return "tree item parent ID does not exist";
        size_t previous = find_id(old, spec->id);
        bool expanded = spec->has_expanded ? spec->expanded :
                         previous != SIZE_MAX && old->tree && old->tree->links[previous].expanded;
        link_tree_item(tree, i, parent, expanded);
    }
    size_t connected = 0;
    for (size_t i = tree->first; i != SIZE_MAX; i = next_tree_item(tree, i, true)) ++connected;
    if (connected != count) return "tree item hierarchy contains a parent cycle";
    project_tree(collection);
    return NULL;
}

static bool copy_item_caption(UiItem *item, Text caption)
{
    char *copy = caption.length ? malloc(caption.length) : NULL;
    if (caption.length && !copy) return false;
    if (copy) memcpy(copy, caption.data, caption.length);
    if (item->owns_caption) free((char *)item->text.data);
    item->text = (Text){copy, caption.length};
    item->owns_caption = copy != NULL;
    return true;
}

static const char *allocate_items(size_t count, Vec2 size, bool multiple, UiCollection **result)
{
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
    if (count && (!next->items || !next->by_id)) {
        ui_free_collection(next);
        return "out of memory allocating UI items";
    }
    *result = next;
    return NULL;
}

static bool valid_item_dimensions(UiKind kind, Vec2 size)
{
    Vec2 lower = ui_property_component_minimum(kind, UI_PROP_ITEM_SIZE);
    double upper = ui_property_specs[UI_PROP_ITEM_SIZE].maximum;
    return size.y >= lower.y && size.y <= upper && size.x >= lower.x && size.x <= upper;
}

static void sort_item_indices(UiItemIndex *indices, size_t count)
{
    UiItemIndex *scratch = count >= 2048 ? malloc(count * sizeof *scratch) : NULL;
    if (!scratch) {
        qsort(indices, count, sizeof *indices, compare_ids);
        return;
    }
    uint64_t first = (uint64_t)indices[0].id, varying = 0;
    for (size_t i = 1; i < count; ++i) varying |= first ^ (uint64_t)indices[i].id;
    UiItemIndex *input = indices, *output = scratch;
    // Stable byte passes only visit the parts of the nonnegative IDs that differ.
    for (unsigned shift = 0; shift < 64; shift += 8) {
        if (!((varying >> shift) & 255u)) continue;
        size_t positions[256] = {0};
        for (size_t i = 0; i < count; ++i) ++positions[((uint64_t)input[i].id >> shift) & 255u];
        size_t start = 0;
        for (size_t bucket = 0; bucket < 256; ++bucket) {
            size_t length = positions[bucket];
            positions[bucket] = start;
            start += length;
        }
        for (size_t i = 0; i < count; ++i) {
            unsigned bucket = (unsigned)(((uint64_t)input[i].id >> shift) & 255u);
            output[positions[bucket]++] = input[i];
        }
        UiItemIndex *previous = input;
        input = output;
        output = previous;
    }
    if (input != indices) memcpy(indices, input, count * sizeof *indices);
    free(scratch);
}

static const char *index_items(UiCollection *collection)
{
    size_t count = collection->count;
    UiItemIndex *indices = collection->by_id;
    for (size_t i = 1; i < count; ++i) {
        if (indices[i - 1].id > indices[i].id) {
            sort_item_indices(indices, count);
            break;
        }
    }
    for (size_t i = 1; i < count; ++i) {
        if (indices[i - 1].id == indices[i].id) return "collection item IDs must be unique";
    }
    return NULL;
}

static const char *build_items(UiKind kind, const UiCollection *old, const UiItemSpec *items, size_t count,
                               Vec2 size, bool multiple, UiCollection **result)
{
    if ((count && !items) || count > UI_ITEM_LIMIT || !valid_item_dimensions(kind, size))
        return "invalid collection count or dimensions";
    UiCollection *next;
    const char *failure = allocate_items(count, size, multiple, &next);
    if (failure) return failure;
    for (size_t i = 0; i < count && !failure; ++i) {
        if (items[i].id < 0 || items[i].text.length > UI_ITEM_CAPTION_BYTES) {
            failure = "collection items need nonnegative IDs and captions up to 4096 bytes";
            break;
        }
        Text caption = items[i].text;
        UiItem *item = &next->items[i];
        item->id = items[i].id;
        item->retained_slot = (uint32_t)i;
        item->disabled = items[i].disabled;
        if (!copy_item_caption(item, caption)) {
            failure = "out of memory copying UI item caption";
            break;
        }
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
    if (!failure) failure = index_items(next);
    if (!failure && kind == UI_TREEVIEW) failure = build_tree(next, items, old);
    if (failure) {
        ui_free_collection(next);
        return failure;
    }
    *result = next;
    return NULL;
}

const char *ui_prepare_items(UiKind kind, const UiBlueprintItem *items, size_t count,
                             const Text *labels, UiItemCaptions *captions, Vec2 size, bool multiple, bool virtualized,
                             UiCollection **result)
{
    if (!valid_item_dimensions(kind, size)) return "invalid collection count or dimensions";
    UiCollection *next;
    const char *failure = allocate_items(count, size, multiple, &next);
    if (failure) return failure;
    for (size_t i = 0; i < count; ++i) {
        const UiBlueprintItem *item = &items[i];
        next->items[i] = (UiItem){.id = item->id, .text = labels[item->text],
                                 .retained_slot = (uint32_t)i, .disabled = item->disabled};
        next->by_id[i] = (UiItemIndex){item->id, i};
    }
    failure = index_items(next);
    if (!failure && kind == UI_TREEVIEW) {
        failure = allocate_tree(next);
        if (!failure) {
            initialize_tree_links(next->tree, count);
            // The codec has checked these parent indices and their acyclic relationships.
            for (size_t i = count; i-- > 0;) {
                size_t parent = items[i].parent == UI_BLUEPRINT_NONE ? SIZE_MAX : items[i].parent;
                link_tree_item(next->tree, i, parent, items[i].expanded);
            }
            project_tree(next);
        }
    }
    if (failure) {
        ui_free_collection(next);
        return failure;
    }
    next->captions = captions;
    next->retained_rows = !virtualized;
    ++captions->references;
    *result = next;
    return NULL;
}

static void install_items(UiNode *node, UiCollection *next)
{
    UiCollection *old = ui_collection(node);
    bool reset_rows = next->retained_rows || (old && old->retained_rows);
    ui_free_collection(old);
    node->node_overrides->collection = next;
    if (node->node_overrides->item_template) {
        UiItemTemplate *template = node->node_overrides->item_template;
        template->end = 0;
        template->reset_rows |= reset_rows;
        if (!++template->generation) {
            template->generation = 1;
            for (size_t i = 0; i < node->child_count; ++i) {
                UiNodeOverrides *data = node->children[i]->node_overrides;
                if (data) data->binding_generation = 0;
            }
        }
    }
    ui_dirty(node, true);
}

static const char *configure_items(UiNode *node, UiCollection *next)
{
    if (!ui_make_node_overrides(node)) {
        ui_free_collection(next);
        return "out of memory configuring UI collection";
    }
    install_items(node, next);
    return NULL;
}

const char *ui_set_items(UiNode *node, const UiItemSpec *items, size_t count, Vec2 size, bool multiple)
{
    return ui_set_items_mode(node, items, count, size, multiple, ui_items_virtualized(node));
}

bool ui_items_virtualized(const UiNode *node)
{
    const UiCollection *collection = ui_collection(node);
    return !collection || !collection->retained_rows;
}

const char *ui_set_items_mode(UiNode *node, const UiItemSpec *items, size_t count, Vec2 size, bool multiple, bool virtualized)
{
    const UiCollection *old = ui_collection(node);
    if (!ui_is_collection_kind(node->kind) || (node->child_count && !old))
        return "collection items require a listview, gridview or treeview without ordinary children";
    UiCollection *next;
    const char *failure = build_items(node->kind, old, items, count, size, multiple, &next);
    if (failure) return failure;
    next->retained_rows = !virtualized;
    return configure_items(node, next);
}

const char *ui_set_prepared_items(UiNode *node, const UiCollection *prepared)
{
    size_t count = prepared->count;
    UiCollection *next;
    const char *failure = allocate_items(count, prepared->item_size, prepared->multiple, &next);
    if (failure) return failure;
    if (prepared->tree) {
        failure = allocate_tree(next);
        if (failure) {
            ui_free_collection(next);
            return failure;
        }
        const UiTree *tree = prepared->tree;
        next->tree->first = tree->first;
        next->tree->visible_count = tree->visible_count;
        memcpy(next->tree->links, tree->links, count * sizeof *tree->links);
        memcpy(next->tree->visible, tree->visible, tree->visible_count * sizeof *tree->visible);
    }
    memcpy(next->items, prepared->items, count * sizeof *next->items);
    memcpy(next->by_id, prepared->by_id, count * sizeof *next->by_id);
    next->captions = prepared->captions;
    next->retained_rows = prepared->retained_rows;
    ++next->captions->references;
    return configure_items(node, next);
}

const char *ui_set_item(UiNode *node, int64_t id, const Text *caption, const bool *disabled, bool *changed)
{
    *changed = false;
    UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t index = find_id(collection, id);
    if (index == SIZE_MAX) return "unknown collection item ID";
    UiItem *item = &collection->items[index];
    if (caption && !text_equal(*caption, item->text)) {
        if (caption->length > UI_ITEM_CAPTION_BYTES) return "collection captions are limited to 4096 bytes";
        if (!copy_item_caption(item, *caption)) return "out of memory updating UI item caption";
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
        ui_invalidate_item_rows(node);
        ui_dirty(node, false);
    }
    return NULL;
}

static size_t *first_tree_child(UiTree *tree, size_t parent)
{
    return parent == SIZE_MAX ? &tree->first : &tree->links[parent].child;
}

static void move_tree_item(UiNode *node, size_t moving, size_t destination, UiTreePlacement placement, size_t parent)
{
    UiCollection *collection = node->node_overrides->collection;
    UiTree *tree = collection->tree;
    UiTreeLink *item = tree->links + moving;

    if (item->previous == SIZE_MAX) *first_tree_child(tree, item->parent) = item->next;
    else tree->links[item->previous].next = item->next;
    if (item->next != SIZE_MAX) tree->links[item->next].previous = item->previous;

    item->parent = parent;
    if (destination == SIZE_MAX) {
        item->previous = SIZE_MAX;
        for (size_t root = tree->first; root != SIZE_MAX; root = tree->links[root].next) item->previous = root;
        item->next = SIZE_MAX;
    } else {
        const UiTreeLink *anchor = tree->links + destination;
        item->previous = placement == UI_TREE_AFTER ? destination : placement == UI_TREE_BEFORE ? anchor->previous : SIZE_MAX;
        item->next = placement == UI_TREE_AFTER ? anchor->next : placement == UI_TREE_BEFORE ? destination :
                     *first_tree_child(tree, parent);
    }
    if (item->previous == SIZE_MAX) *first_tree_child(tree, parent) = moving;
    else tree->links[item->previous].next = moving;
    if (item->next != SIZE_MAX) tree->links[item->next].previous = moving;

    size_t active = collection->active;
    project_tree(collection);
    if (active != collection->active) collection->pending_reveal = collection->active;
    ui_invalidate_item_rows(node);
    ui_dirty(node, false);
}

const char *ui_move_tree_item(UiNode *node, int64_t id, int64_t target, UiTreePlacement placement)
{
    const UiCollection *collection = ui_has_items(node) ? node->node_overrides->collection : NULL;
    size_t moving = find_id(collection, id), destination = find_id(collection, target);
    if (moving == SIZE_MAX || destination == SIZE_MAX || !collection->tree)
        return "tree move needs two existing item IDs";
    if (moving == destination || (unsigned)placement > UI_TREE_INSIDE) return "invalid tree move destination";
    const UiTree *tree = collection->tree;
    size_t parent = placement == UI_TREE_INSIDE ? destination : tree->links[destination].parent;
    for (size_t i = parent; i != SIZE_MAX; i = tree->links[i].parent)
        if (i == moving) return "tree move would create a parent cycle";
    move_tree_item(node, moving, destination, placement, parent);
    return NULL;
}

typedef struct {
    size_t moving;
    size_t anchor;
    size_t parent;
    size_t outside;
    size_t count;
} UiItemMove;

static const char *plan_item_move(const UiNode *source, int64_t id, const UiNode *destination, UiDropLocation location,
                                 UiItemMove *move)
{
    if (!ui_has_items(source) || !ui_has_items(destination)) return "move requires two configured UI collections";
    const UiCollection *from = source->node_overrides->collection, *to = destination->node_overrides->collection;
    *move = (UiItemMove){.moving = find_id(from, id), .anchor = location.has_item ? find_id(to, location.id) : SIZE_MAX,
                         .parent = SIZE_MAX, .outside = SIZE_MAX, .count = 1};
    if (move->moving == SIZE_MAX || from->items[move->moving].disabled) return "move requires an enabled source item ID";
    if ((location.has_item && move->anchor == SIZE_MAX) || (source == destination && move->moving == move->anchor) ||
        (unsigned)location.placement > UI_TREE_INSIDE || (!location.has_item && location.placement != UI_TREE_AFTER))
        return "invalid collection insertion location";
    if (location.placement == UI_TREE_INSIDE && (!to->tree || to->items[move->anchor].disabled))
        return "inside drops require an enabled tree item";
    if (to->tree && move->anchor != SIZE_MAX)
        move->parent = location.placement == UI_TREE_INSIDE ? move->anchor : to->tree->links[move->anchor].parent;
    if (source == destination) {
        for (size_t parent = move->parent; parent != SIZE_MAX; parent = to->tree->links[parent].parent) {
            if (parent == move->moving) return "tree move would create a parent cycle";
        }
        return NULL;
    }
    if (from->tree) {
        if (!to->tree && from->tree->links[move->moving].child != SIZE_MAX)
            return "a tree branch requires a tree destination";
        move->outside = next_tree_item(from->tree, move->moving, false);
    } else if (move->moving + 1 < from->count) {
        move->outside = move->moving + 1;
    }
    move->count = 0;
    for (size_t item = move->moving; item != move->outside; item = ui_next_item(source, item)) {
        if (find_id(to, from->items[item].id) != SIZE_MAX) return "destination already contains a moved item ID";
        if (++move->count > UI_ITEM_LIMIT - to->count) return "move exceeds the destination collection limit";
    }
    return NULL;
}

bool ui_collection_can_move(const UiNode *source, int64_t id, const UiNode *destination, UiDropLocation location)
{
    UiItemMove move;
    return !plan_item_move(source, id, destination, location, &move);
}

static size_t moved_index(size_t index, size_t from, size_t to)
{
    if (index == from) return to;
    if (from < index && index <= to) return index - 1;
    if (to <= index && index < from) return index + 1;
    return index;
}

static void move_flat_item(UiNode *node, const UiItemMove *move, UiTreePlacement placement)
{
    UiCollection *collection = node->node_overrides->collection;
    size_t from = move->moving;
    size_t to = move->anchor == SIZE_MAX ? collection->count : move->anchor + (placement == UI_TREE_AFTER);
    if (to > from) --to;
    if (from == to) return;
    UiItem item = collection->items[from];
    if (from < to) memmove(collection->items + from, collection->items + from + 1, (to - from) * sizeof item);
    else memmove(collection->items + to + 1, collection->items + to, (from - to) * sizeof item);
    collection->items[to] = item;
    for (size_t i = 0; i < collection->count; ++i) {
        UiItemIndex *entry = collection->by_id + i;
        entry->index = moved_index(entry->index, from, to);
    }
    collection->active = moved_index(collection->active, from, to);
    collection->single = moved_index(collection->single, from, to);
    collection->pending_reveal = moved_index(collection->pending_reveal, from, to);
    collection->hovered = SIZE_MAX;
    clear_slots(collection);
    ui_dirty(node, false);
}

static UiItemSpec item_spec(const UiCollection *collection, size_t index)
{
    const UiItem *item = collection->items + index;
    UiItemSpec spec = {.id = item->id, .text = item->text, .disabled = item->disabled};
    if (collection->tree) {
        const UiTreeLink *link = collection->tree->links + index;
        spec.has_parent = link->parent != SIZE_MAX;
        if (spec.has_parent) spec.parent = collection->items[link->parent].id;
        spec.has_expanded = true;
        spec.expanded = link->expanded;
    }
    return spec;
}

static const char *transfer_items(UiNode *source, UiNode *destination, const UiItemMove *move, UiTreePlacement placement)
{
    const UiCollection *from = source->node_overrides->collection, *to = destination->node_overrides->collection;
    size_t remaining = from->count - move->count;
    UiItemSpec *specs = malloc((from->count + to->count) * sizeof *specs);
    if (!specs) return "out of memory preparing UI item transfer";
    size_t at = 0;
    for (size_t item = ui_next_item(source, SIZE_MAX); item != SIZE_MAX; item = ui_next_item(source, item)) {
        if (item == move->moving) item = move->outside;
        if (item == SIZE_MAX) break;
        specs[at++] = item_spec(from, item);
    }
    size_t insertion = move->anchor;
    if (insertion != SIZE_MAX && placement == UI_TREE_AFTER)
        insertion = to->tree ? next_tree_item(to->tree, insertion, false) : ui_next_item(destination, insertion);
    if (placement == UI_TREE_INSIDE) insertion = ui_next_item(destination, insertion);
    for (size_t item = ui_next_item(destination, SIZE_MAX);; item = ui_next_item(destination, item)) {
        if (item == insertion) {
            for (size_t index = move->moving; index != move->outside; index = ui_next_item(source, index)) {
                UiItemSpec spec = item_spec(from, index);
                if (index == move->moving) {
                    spec.has_parent = move->parent != SIZE_MAX;
                    if (spec.has_parent) spec.parent = to->items[move->parent].id;
                }
                specs[at++] = spec;
            }
        }
        if (item == SIZE_MAX) break;
        specs[at++] = item_spec(to, item);
    }
    UiCollection *new_source = NULL, *new_destination = NULL;
    const char *failure = build_items(source->kind, from, specs, remaining, from->item_size, from->multiple, &new_source);
    if (!failure) failure = build_items(destination->kind, to, specs + remaining, to->count + move->count, to->item_size,
                                        to->multiple, &new_destination);
    free(specs);
    if (failure) {
        ui_free_collection(new_source);
        return failure;
    }
    for (size_t item = move->moving; item != move->outside; item = ui_next_item(source, item)) {
        if (!from->items[item].selected || from->items[item].disabled ||
            (!new_destination->multiple && new_destination->single != SIZE_MAX)) continue;
        size_t index = find_id(new_destination, from->items[item].id);
        new_destination->items[index].selected = true;
        if (!new_destination->multiple) new_destination->single = index;
    }
    new_source->retained_rows = from->retained_rows;
    new_destination->retained_rows = to->retained_rows;
    install_items(source, new_source);
    install_items(destination, new_destination);
    return NULL;
}

const char *ui_collection_move(UiNode *source, int64_t id, UiNode *destination, UiDropLocation location)
{
    UiItemMove move;
    const char *failure = plan_item_move(source, id, destination, location, &move);
    if (failure) return failure;
    if (source != destination) return transfer_items(source, destination, &move, location.placement);
    if (source->kind == UI_TREEVIEW) move_tree_item(source, move.moving, move.anchor, location.placement, move.parent);
    else move_flat_item(source, &move, location.placement);
    return NULL;
}

bool ui_collection_can_expand(const UiNode *node, int64_t id)
{
    if (!ui_has_items(node) || node->kind != UI_TREEVIEW) return false;
    const UiCollection *collection = node->node_overrides->collection;
    size_t index = find_id(collection, id);
    return index != SIZE_MAX && !collection->items[index].disabled && !collection->tree->links[index].expanded &&
           collection->tree->links[index].child != SIZE_MAX;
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

size_t ui_collection_item_index(const UiNode *node, int64_t id)
{
    return ui_has_items(node) ? find_id(node->node_overrides->collection, id) : SIZE_MAX;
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
    uint64_t revision = font_revision(font);
    if (collection->font_revision == revision && prior.size == options.size && prior.spacing == options.spacing &&
        prior.direction == options.direction && prior.align == options.align && prior.line_spacing == options.line_spacing) return;
    clear_slots(collection);
    collection->font = font;
    collection->font_revision = revision;
    options.wrap = 0;
    collection->typography = options;
}

static size_t slot_capacity(const UiCollection *collection, Rect content)
{
    if (collection->retained_rows) return collection->count;
    if (content.width <= 0 || content.height <= 0) return 0;
    size_t rows = (size_t)ceil(content.height / collection->pitch_y) + 2;
    size_t count = ui_collection_visible_count(collection);
    if (rows > count / collection->columns) return count;
    return rows * collection->columns;
}

bool ui_item_rows_need_reset(const UiNode *view)
{
    const UiItemTemplate *template = ui_item_template(view);
    return template && template->reset_rows;
}

size_t ui_prepare_item_rows(UiNode *view, Rect clip)
{
    UiItemTemplate *template = view->node_overrides->item_template;
    if (!view->child_count) template->reset_rows = false;
    const UiCollection *collection = view->node_overrides->collection;
    Rect area = ui_content_bounds(view);
    Rect visible = ui_intersection(area, clip);
    size_t first, end;
    ui_collection_range(view, visible, &first, &end);
    template->first = template->end = template->columns = 0;
    size_t retained = collection->retained_rows ? collection->count : 0;
    if (first == end) return retained;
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
    if (!template->columns || template->first >= end || retained) return retained;
    if (rows > count / template->columns) return count;
    return rows * template->columns;
}

Value ui_item_factory(const UiNode *view)
{
    const UiItemTemplate *template = ui_item_template(view);
    return template ? template->factory : (Value){.kind = VALUE_NIL};
}

Value ui_item_binder(const UiNode *view)
{
    const UiItemTemplate *template = ui_item_template(view);
    return template ? template->binder : (Value){.kind = VALUE_NIL};
}

const UiItemTemplate *ui_item_template(const UiNode *view)
{
    return view->node_overrides ? view->node_overrides->item_template : NULL;
}

void ui_destroy_item_template(UiItemTemplate *template)
{
    if (!template) return;
    ui_blueprint_release(template->blueprint);
    value_release(template->factory);
    value_release(template->binder);
    free((char *)template->caption.data);
    free(template->active_rows);
    free(template);
}

const char *ui_install_item_template(UiNode *view, const UiItemTemplate *source)
{
    if (!ui_has_items(view)) return "a row template requires a configured collection";
    UiItemTemplate *template = NULL;
    if (source) {
        Text caption = source->caption;
        if (caption.length > 128) return "row caption node names are limited to 128 bytes";
        template = malloc(sizeof *template);
        char *name = caption.length ? malloc(caption.length) : NULL;
        if (!template || (caption.length && !name)) {
            free(template);
            free(name);
            return "out of memory configuring collection row template";
        }
        if (name) memcpy(name, caption.data, caption.length);
        *template = *source;
        template->caption = (Text){name, caption.length};
        template->generation = 1;
        ui_blueprint_retain(template->blueprint);
        value_retain(template->factory);
        value_retain(template->binder);
    }
    ui_destroy_item_template(view->node_overrides->item_template);
    view->node_overrides->item_template = template;
    ui_refresh_item_templates(view);
    return NULL;
}

const char *ui_set_item_template(UiNode *view, Value factory, Value binder, Text caption)
{
    UiItemTemplate options = {.factory = factory, .binder = binder, .caption = caption};
    return ui_install_item_template(view, factory.kind == VALUE_NIL ? NULL : &options);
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
    const UiCollection *collection = ui_collection(view);
    size_t stride = collection->columns;
    size_t column = (position - template->first) % stride;
    if (column >= template->columns) return NULL;
    if (collection->retained_rows) {
        size_t slot = collection->items[ui_collection_index(collection, position)].retained_slot;
        return slot < view->child_count ? view->children[slot] : NULL;
    }
    size_t slot = (position / stride * template->columns + column) % view->child_count;
    return view->children[slot];
}

void ui_invalidate_item_rows(UiNode *view)
{
    if (view->node_overrides && view->node_overrides->item_template) view->node_overrides->item_template->end = 0;
}

UiNode *ui_visible_item_row(const UiNode *view, const int64_t *id, const Vec2 *point, int64_t *item)
{
    if (!ui_has_items(view) || !ui_item_template(view)) return NULL;
    const UiCollection *collection = ui_collection(view);
    size_t position;
    if (id || point) {
        size_t index = id ? find_id(collection, *id) : ui_collection_at(view, *point);
        if (index == SIZE_MAX) return NULL;
        position = ui_collection_row(collection, index);
    } else {
        position = ui_next_item_row(view, SIZE_MAX);
    }
    if (position == SIZE_MAX) return NULL;
    UiNode *row = ui_item_row_node(view, position);
    if (!row || row->suppressed) return NULL;
    for (const UiNode *ancestor = view; ancestor; ancestor = ancestor->parent)
        if (!ui_participates(ancestor)) return NULL;
    if (item) *item = collection->items[ui_collection_index(collection, position)].id;
    return row;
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

double ui_collection_scroll_limit(const UiNode *node, Rect content)
{
    const UiCollection *collection = node->node_overrides->collection;
    size_t rows = (ui_collection_visible_count(collection) + collection->columns - 1) / collection->columns;
    double height = rows ? (double)rows * collection->pitch_y - node->style.spacing : 0;
    return fmax(0, height - content.height);
}

void ui_collection_arrange(UiNode *node, Rect content)
{
    UiCollection *collection = node->node_overrides->collection;
    ui_invalidate_item_rows(node);
    const bool grid = node->kind == UI_GRIDVIEW;
    double gap = node->style.spacing;
    collection->width = grid ? fmin(content.width, collection->item_size.x) : content.width;
    collection->pitch_x = fmax(1, collection->width + gap);
    collection->pitch_y = collection->item_size.y + gap;
    double columns = floor((content.width + gap) / collection->pitch_x);
    collection->columns = grid ? (size_t)fmax(1, fmin((double)collection->count, columns)) : 1;
    double maximum = ui_collection_scroll_limit(node, content);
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

static UiTreePlacement drop_placement(UiKind kind, Rect box, Vec2 point, bool allow_inside)
{
    double fraction = kind == UI_GRIDVIEW ? (point.x - box.x) / box.width : (point.y - box.y) / box.height;
    if (allow_inside && fraction >= 0.25 && fraction < 0.75) return UI_TREE_INSIDE;
    return fraction < 0.5 ? UI_TREE_BEFORE : UI_TREE_AFTER;
}

static bool collection_drop_target(const UiNode *node, Rect viewport, Vec2 point, UiDropLocation *location, bool require_item)
{
    if (!ui_has_items(node)) return false;
    Rect content = ui_content_bounds(node);
    Rect visible = ui_intersection(content, viewport);
    bool floating = false;
    for (const UiNode *ancestor = node; ancestor; ancestor = ancestor->parent) {
        if (!ui_participates(ancestor) || !ancestor->style.enabled) return false;
        if (ui_overlay_kind(ancestor->kind)) {
            if (!ui_overlay_open(ancestor)) return false;
            floating = true;
        }
        if (!floating && ancestor->parent) visible = ui_clip_child(ancestor, visible);
    }
    if (!ui_contains_point(visible, point)) return false;
    const UiCollection *collection = node->node_overrides->collection;
    if (collection->pitch_y <= 0 || collection->pitch_x <= 0) return false;
    size_t count = ui_collection_visible_count(collection);
    size_t columns = collection->columns;
    double row = floor((point.y - content.y + node->scroll.y) / collection->pitch_y);
    *location = (UiDropLocation){.placement = UI_TREE_AFTER};
    if (row >= (double)((count + columns - 1) / columns)) return !require_item;

    size_t col = (size_t)fmin((double)(columns - 1), floor((point.x - content.x) / collection->pitch_x));
    size_t position = (size_t)row * columns + col;
    if (position >= count) return !require_item;
    size_t item = ui_collection_index(collection, position);
    Rect box = ui_collection_rect(node, position);
    if (require_item && !ui_contains_point(box, point)) return false;
    UiTreePlacement placement = drop_placement(node->kind, box, point, collection->tree && !collection->items[item].disabled);
    *location = (UiDropLocation){.id = ui_item_id(node, item), .placement = placement, .has_item = true};
    return true;
}

bool ui_tree_drop_target(const UiNode *node, Rect viewport, Vec2 point, int64_t *id, UiTreePlacement *placement)
{
    UiDropLocation location;
    if (!node || node->kind != UI_TREEVIEW || !collection_drop_target(node, viewport, point, &location, true)) return false;
    *id = location.id;
    *placement = location.placement;
    return true;
}

bool ui_collection_drop_target(const UiNode *node, Rect viewport, Vec2 point, UiDropLocation *location)
{
    return collection_drop_target(node, viewport, point, location, false);
}

Rect ui_collection_drop_marker(const UiNode *node, UiDropLocation location, double thickness)
{
    const UiCollection *collection = node->node_overrides->collection;
    size_t count = ui_collection_visible_count(collection);
    size_t position = !location.has_item ? (count ? count - 1 : 0) :
        ui_collection_row(collection, find_id(collection, location.id));
    if (position == SIZE_MAX) return (Rect){0};
    if (location.has_item && collection->tree && location.placement == UI_TREE_AFTER) {
        size_t next = next_tree_item(collection->tree, ui_collection_index(collection, position), false);
        position = next == SIZE_MAX ? count - 1 : ui_collection_row(collection, next) - 1;
    }
    Rect box = ui_collection_rect(node, position);
    if (location.placement == UI_TREE_INSIDE) return box;
    bool after = count && location.placement == UI_TREE_AFTER;
    if (node->kind == UI_GRIDVIEW) {
        double width = fmin(box.width, thickness);
        if (after) box.x += box.width - width;
        box.width = width;
    } else {
        double height = fmin(box.height, thickness);
        if (after) box.y += box.height - height;
        box.height = height;
    }
    return box;
}

static const char *layout_collection_caption(UiCollection *collection, UiItemSlot *slot, size_t index, const TextLayout **label)
{
    const UiItem *item = collection->items + index;
    if (!slot->label.size || slot->index != index || slot->revision != item->label_revision) {
        text_layout_destroy(&slot->label);
        const char *failure = text_layout(collection->font, item->text, &collection->typography, &slot->label);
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
    size_t slot = collection->retained_rows ? item->retained_slot : row % capacity;
    return layout_collection_caption(collection, &collection->slots[slot], index, label);
}

const char *ui_collection_preview_label(UiNode *node, size_t index, const TextLayout **label)
{
    *label = NULL;
    UiCollection *collection = node->node_overrides->collection;
    if (!collection->font || !collection->items[index].text.length) return NULL;
    if (!collection->preview_caption) {
        collection->preview_caption = calloc(1, sizeof *collection->preview_caption);
        if (!collection->preview_caption) return "out of memory allocating the drag caption";
    }
    return layout_collection_caption(collection, collection->preview_caption, index, label);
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
