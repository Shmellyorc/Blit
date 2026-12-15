#include "spatial.h"
#include "geometry.h"
#include "random_state.h"

#include <box2d/collision.h>
#include <box2d/constants.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { SPATIAL_INITIAL_CAPACITY = 16, SPATIAL_LIMIT = 1024 * 1024 };

typedef struct {
    Rect bounds;
    int64_t id;
    int proxy;
    bool occupied;
} SpatialEntry;

struct SpatialIndex {
    b2DynamicTree *tree;
    SpatialEntry *entries;
    size_t capacity;
    size_t count;
};

static size_t entry_slot(const SpatialEntry *entries, size_t capacity, int64_t id)
{
    size_t mask = capacity - 1;
    size_t slot = (size_t)random_mix((uint64_t)id) & mask;
    while (entries[slot].occupied && entries[slot].id != id) {
        slot = (slot + 1) & mask;
    }
    return slot;
}

static bool grow_entries(SpatialIndex *index)
{
    size_t capacity = index->capacity ? index->capacity * 2 : SPATIAL_INITIAL_CAPACITY;
    SpatialEntry *entries = calloc(capacity, sizeof *entries);
    if (!entries) {
        return false;
    }
    for (size_t i = 0; i < index->capacity; ++i) {
        SpatialEntry entry = index->entries[i];
        if (entry.occupied) {
            entries[entry_slot(entries, capacity, entry.id)] = entry;
        }
    }
    free(index->entries);
    index->entries = entries;
    index->capacity = capacity;
    return true;
}

static const char *spatial_box(Rect bounds, bool proxy, b2AABB *result)
{
    double right = bounds.x + bounds.width, bottom = bounds.y + bounds.height;
    double limit = B2_HUGE;
    if (!(fabs(bounds.x) <= limit && fabs(bounds.y) <= limit && fabs(right) <= limit && fabs(bottom) <= limit &&
          bounds.width >= 0 && bounds.height >= 0)) {
        return "spatial bounds must have finite endpoints within the Box2D coordinate range";
    }
    // Expand by one float step even when an endpoint already lies on the float grid.
    // The double-precision predicate decides contact using coordinate differences.
    *result = (b2AABB){
        {nextafterf((float)bounds.x, -INFINITY), nextafterf((float)bounds.y, -INFINITY)},
        {nextafterf((float)right, INFINITY), nextafterf((float)bottom, INFINITY)},
    };
    if (proxy && (result->upperBound.x - result->lowerBound.x >= B2_HUGE ||
                  result->upperBound.y - result->lowerBound.y >= B2_HUGE)) {
        return "spatial entry is too large for the Box2D tree";
    }
    return NULL;
}

const char *spatial_create(SpatialIndex **result)
{
    SpatialIndex *index = calloc(1, sizeof *index);
    if (!index || !grow_entries(index)) {
        spatial_destroy(index);
        return "out of memory creating spatial index";
    }
    index->tree = b2CreateDynamicTree(SPATIAL_INITIAL_CAPACITY);
    *result = index;
    return NULL;
}

void spatial_destroy(SpatialIndex *index)
{
    if (index) {
        b2DestroyDynamicTree(index->tree);
        free(index->entries);
        free(index);
    }
}

size_t spatial_count(const SpatialIndex *index)
{
    return index->count;
}

size_t spatial_storage_size(const SpatialIndex *index)
{
    return sizeof *index + index->capacity * sizeof *index->entries + b2DynamicTree_GetByteCount(index->tree);
}

const char *spatial_insert(SpatialIndex *index, int64_t id, Rect bounds, bool *inserted)
{
    *inserted = false;
    size_t slot = entry_slot(index->entries, index->capacity, id);
    if (index->entries[slot].occupied) {
        return NULL;
    }
    b2AABB box;
    const char *error = spatial_box(bounds, true, &box);
    if (error) {
        return error;
    }
    if (index->count == SPATIAL_LIMIT) {
        return "spatial index entry limit exceeded";
    }
    if (index->count >= index->capacity / 2) {
        if (!grow_entries(index)) {
            return "out of memory growing spatial index";
        }
        slot = entry_slot(index->entries, index->capacity, id);
    }
    uint64_t key;
    memcpy(&key, &id, sizeof key);
    int proxy = b2CreateTreeProxy(index->tree, box, UINT64_MAX, key);
    index->entries[slot] = (SpatialEntry){bounds, id, proxy, true};
    ++index->count;
    *inserted = true;
    return NULL;
}

const char *spatial_update(SpatialIndex *index, int64_t id, Rect bounds, bool *updated)
{
    *updated = false;
    SpatialEntry *entry = &index->entries[entry_slot(index->entries, index->capacity, id)];
    if (!entry->occupied) {
        return NULL;
    }
    b2AABB box;
    const char *error = spatial_box(bounds, true, &box);
    if (!error) {
        b2AABB previous = b2DynamicTree_GetProxyBounds(index->tree, entry->proxy);
        if (previous.lowerBound.x != box.lowerBound.x || previous.lowerBound.y != box.lowerBound.y ||
            previous.upperBound.x != box.upperBound.x || previous.upperBound.y != box.upperBound.y) {
            b2DynamicTree_MoveProxy(index->tree, entry->proxy, box);
        }
        entry->bounds = bounds;
        *updated = true;
    }
    return error;
}

bool spatial_remove(SpatialIndex *index, int64_t id)
{
    SpatialEntry *entries = index->entries;
    size_t slot = entry_slot(entries, index->capacity, id);
    if (!entries[slot].occupied) {
        return false;
    }
    b2DestroyTreeProxy(index->tree, entries[slot].proxy);
    entries[slot].occupied = false;
    --index->count;
    size_t mask = index->capacity - 1;
    // Reinsert the following cluster so lookups can terminate at an empty slot.
    for (size_t i = (slot + 1) & mask; entries[i].occupied; i = (i + 1) & mask) {
        SpatialEntry moved = entries[i];
        entries[i].occupied = false;
        entries[entry_slot(entries, index->capacity, moved.id)] = moved;
    }
    return true;
}

typedef struct {
    const SpatialIndex *index;
    Rect bounds;
    SpatialMatches matches;
    bool failed;
} Query;

static bool collect_match(int proxy, uint64_t key, void *context)
{
    (void)proxy;
    Query *query = context;
    const SpatialIndex *index = query->index;
    int64_t id;
    memcpy(&id, &key, sizeof id);
    size_t slot = entry_slot(index->entries, index->capacity, id);
    if (geometry_rects_intersect(index->entries[slot].bounds, query->bounds) && !VECTOR_PUSH(&query->matches, id)) {
        query->failed = true;
        return false;
    }
    return true;
}

static int compare_ids(const void *left, const void *right)
{
    int64_t a = *(const int64_t *)left, b = *(const int64_t *)right;
    return (a > b) - (a < b);
}

const char *spatial_query(const SpatialIndex *index, Rect bounds, SpatialMatches *result)
{
    b2AABB box;
    const char *error = spatial_box(bounds, false, &box);
    if (error) {
        return error;
    }
    Query query = {.index = index, .bounds = bounds};
    b2DynamicTree_OverlapAABBAll(index->tree, box, collect_match, &query);
    if (query.failed) {
        free(query.matches.data);
        return "out of memory collecting spatial query results";
    }
    if (query.matches.count > 1) {
        qsort(query.matches.data, query.matches.count, sizeof *query.matches.data, compare_ids);
    }
    *result = query.matches;
    return NULL;
}
