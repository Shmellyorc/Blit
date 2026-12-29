#include "tile_navigation.h"
#include "tile_import_internal.h"
#include "json.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { NAVIGATION_CACHE_SIZE = 128, NAVIGATION_LOCAL_CELLS = TILEMAP_CHUNK_SIDE * TILEMAP_CHUNK_SIDE };

typedef struct {
    int x, y, width, height;
} NavigationRegion;

typedef struct {
    int64_t layer;
    TileNavigationBlock block;
    Text cost_field, blocked_field, walkable_field, value_field;
    Value blocked_values, value_costs;
    bool int_grid_values;
} NavigationRule;

typedef struct {
    uint32_t key;
    PathTerrain terrain;
} NavigationCacheEntry;

_Static_assert((NAVIGATION_CACHE_SIZE & (NAVIGATION_CACHE_SIZE - 1)) == 0, "navigation cache needs a power of two");

typedef struct {
    NavigationCacheEntry *entries;
    uint32_t mask;
    bool can_expand;
} NavigationCache;

static const char *heap_error(HeapStatus status)
{
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static bool region_from_rect(Rect rect, NavigationRegion *result)
{
    double limit = TILEMAP_COORDINATE_LIMIT;
    if (!(rect.x >= -limit && rect.x < limit && rect.y >= -limit && rect.y < limit &&
          rect.width > 0 && rect.width <= 2 * limit && rect.height > 0 && rect.height <= 2 * limit) ||
        trunc(rect.x) != rect.x || trunc(rect.y) != rect.y ||
        trunc(rect.width) != rect.width || trunc(rect.height) != rect.height) {
        return false;
    }
    *result = (NavigationRegion){(int)rect.x, (int)rect.y, (int)rect.width, (int)rect.height};
    return true;
}

static bool region_in_map(NavigationRegion region, const Tilemap *map)
{
    return tilemap_in_bounds(map, region.x, region.y) &&
           tilemap_in_bounds(map, region.x + region.width - 1, region.y + region.height - 1);
}

static bool read_field_name(TileImport *io, Value options, const char *name, Text *out)
{
    Value field = tile_json_get(io, options, name);
    if (field.kind == VALUE_NIL) {
        return true;
    }
    if (value_type(field) != TYPE_STRING || !value_string_text(field).length) {
        return false;
    }
    *out = value_string_text(field);
    return true;
}

static bool read_weight(Value value, double *out)
{
    Value number;
    if (value_coerce(value, TYPE_FLOAT, &number) || !path_weight_valid(number.as.decimal)) {
        return false;
    }
    *out = number.as.decimal;
    return true;
}

static bool scalar_key(Value value)
{
    Type type = value_type(value);
    return type == TYPE_NIL || type == TYPE_BOOL || type == TYPE_STRING || type_is_number(type) ||
           value.kind == VALUE_ENUM;
}

static const char *validate_value_costs(Heap *heap, Value costs)
{
    if (costs.kind == VALUE_NIL) {
        return NULL;
    }
    if (costs.kind != VALUE_DICT) {
        return "navigation value_costs must be a dictionary";
    }
    uint32_t iterator;
    HeapStatus status = heap_iterator_open(heap, costs, false, &iterator);
    if (status != HEAP_OK) {
        return heap_error(status);
    }
    bool available;
    Value key, value;
    double weight;
    while ((status = heap_iterator_next(heap, iterator, &available, &key, &value)) == HEAP_OK && available) {
        if (!read_weight(value, &weight)) {
            heap_iterator_close(heap, iterator);
            return "navigation value_costs must contain weights in 0.000001..1000000";
        }
    }
    heap_iterator_close(heap, iterator);
    return heap_error(status);
}

static const char *read_rule(TileImport *io, const Tilemap *map, Value options, NavigationRule *rule)
{
    if (options.kind != VALUE_DICT) {
        return "navigation rules must be dictionaries";
    }
    Value layer = tile_json_get(io, options, "layer");
    if (value_type(layer) == TYPE_STRING) {
        rule->layer = tilemap_layer_index(map, value_string_text(layer));
    } else if (!value_as_integer(layer, &rule->layer)) {
        return "navigation rule needs a layer name or integral index";
    }
    const TileLayerSource *source = tilemap_layer_source(map, rule->layer);
    if (!source) {
        return "navigation rule layer does not exist";
    }
    Value block = tile_json_get(io, options, "block");
    if (block.kind != VALUE_NIL) {
        if (value_type(block) != TYPE_TILEMAP_NAVIGATION_BLOCK) {
            return "navigation block must be a tilemap.navigation_block value";
        }
        rule->block = (TileNavigationBlock)block.as.enumeration.integer;
    }
    if (!read_field_name(io, options, "cost_field", &rule->cost_field) ||
        !read_field_name(io, options, "blocked_field", &rule->blocked_field) ||
        !read_field_name(io, options, "walkable_field", &rule->walkable_field) ||
        !read_field_name(io, options, "value_field", &rule->value_field)) {
        return "navigation field names must be nonempty strings";
    }
    rule->blocked_values = tile_json_get(io, options, "blocked_values");
    rule->value_costs = tile_json_get(io, options, "value_costs");
    if (rule->blocked_values.kind != VALUE_NIL) {
        size_t count;
        if (rule->blocked_values.kind != VALUE_ARRAY || heap_count(io->heap, rule->blocked_values, &count) != HEAP_OK) {
            return "navigation blocked_values must be an array of scalar values";
        }
        for (size_t i = 0; i < count; ++i) {
            if (!scalar_key(tile_json_at(io, rule->blocked_values, i))) {
                return "navigation blocked_values must contain scalar values";
            }
        }
    }
    rule->int_grid_values = !rule->value_field.length && source->kind == TILE_LAYER_INT_GRID &&
        (rule->blocked_values.kind != VALUE_NIL || rule->value_costs.kind != VALUE_NIL);
    if (rule->int_grid_values) {
        rule->value_field = text_from_cstr("value");
    }
    return validate_value_costs(io->heap, rule->value_costs);
}

static Value property(TileImport *io, Value properties, Text name)
{
    Value value = {.kind = VALUE_NIL};
    if (name.length && properties.kind == VALUE_DICT) {
        heap_dict_get(io->heap, properties, value_string(name), &value);
    }
    return value;
}

static const char *read_terrain_fields(TileImport *io, NavigationRule rule, Value properties,
                                       uint32_t tile, PathTerrain *terrain)
{
    Value weight = property(io, properties, rule.cost_field);
    if (weight.kind != VALUE_NIL && !read_weight(weight, &terrain->weight)) {
        return "navigation cost field must have a weight in 0.000001..1000000";
    }
    Value blocked = property(io, properties, rule.blocked_field);
    Value walkable = property(io, properties, rule.walkable_field);
    if ((blocked.kind != VALUE_NIL && blocked.kind != VALUE_BOOL) ||
        (walkable.kind != VALUE_NIL && walkable.kind != VALUE_BOOL)) {
        return "navigation blocked and walkable fields must be booleans";
    }
    terrain->blocked |= (blocked.kind == VALUE_BOOL && blocked.as.boolean) ||
                        (walkable.kind == VALUE_BOOL && !walkable.as.boolean);
    if (rule.blocked_values.kind == VALUE_NIL && rule.value_costs.kind == VALUE_NIL) {
        return NULL;
    }
    Value key = value_integer(tile);
    if (rule.value_field.length && !(rule.int_grid_values && !tile)) {
        key = property(io, properties, rule.value_field);
        if (key.kind == VALUE_NIL) {
            return NULL;
        }
    }
    if (!scalar_key(key)) {
        return "navigation value field must contain scalar values";
    }
    if (rule.blocked_values.kind != VALUE_NIL) {
        size_t index;
        HeapStatus status = heap_array_find(io->heap, rule.blocked_values, key, false, &index);
        if (status != HEAP_OK) {
            return heap_error(status);
        }
        terrain->blocked |= index != SIZE_MAX;
    }
    if (rule.value_costs.kind != VALUE_NIL) {
        HeapStatus status = heap_dict_get(io->heap, rule.value_costs, key, &weight);
        if (status == HEAP_KEY_TYPE || status == HEAP_FIXED_FIELDS) {
            return NULL;
        }
        if (status != HEAP_OK) {
            return heap_error(status);
        }
        if (weight.kind != VALUE_NIL && !read_weight(weight, &terrain->weight)) {
            return "navigation value_costs must contain weights in 0.000001..1000000";
        }
    }
    return NULL;
}

static const char *tile_terrain(TileImport *io, const Tilemap *map, NavigationRule rule, uint32_t tile, PathTerrain *result)
{
    const Vec2 *points;
    *result = (PathTerrain){.blocked = (rule.block == TILE_NAVIGATION_OCCUPIED && tile) ||
        (rule.block == TILE_NAVIGATION_EMPTY && !tile) ||
        (rule.block == TILE_NAVIGATION_SOLID && tilemap_collision_polygon(map, tile, 0, &points))};
    Value fields = {.kind = VALUE_NIL};
    const char *failure = NULL;
    if (tile && (rule.cost_field.length || rule.blocked_field.length || rule.walkable_field.length ||
                 rule.value_field.length)) {
        Text source;
        failure = tilemap_properties(map, -1, tile, &source);
        if (!failure) {
            size_t offset;
            failure = json_parse(io->heap, source, io->frame, io->site, &fields, &offset);
        }
    }
    if (!failure) {
        failure = read_terrain_fields(io, rule, fields, tile, result);
        if (fields.kind == VALUE_DICT) {
            heap_free(io->heap, fields);
        }
    }
    return failure;
}

static const char *load_terrain(TileImport *io, const Tilemap *map, NavigationRule rule, uint32_t tile,
                                NavigationCache *cache, NavigationCacheEntry **entry)
{
    // IDs a sheet row apart can repeatedly evict one another. Expand only on
    // a conflict, and keep the small cache usable if extra storage is unavailable.
    if ((*entry)->key && cache->can_expand) {
        cache->can_expand = false;
        NavigationCacheEntry *all = calloc(tilemap_tile_count(map) + 1, sizeof *all);
        if (all) {
            for (size_t i = 0; i < NAVIGATION_CACHE_SIZE; ++i) {
                NavigationCacheEntry old = cache->entries[i];
                if (old.key) {
                    all[old.key - 1] = old;
                }
            }
            cache->entries = all;
            cache->mask = UINT32_MAX;
            *entry = &all[tile];
        }
    }
    const char *failure = tile_terrain(io, map, rule, tile, &(*entry)->terrain);
    if (!failure) {
        (*entry)->key = tile + 1;
    }
    return failure;
}

static void merge_terrain(PathTerrain *cell, PathTerrain terrain)
{
    cell->blocked |= terrain.blocked;
    if (terrain.weight != 0) {
        cell->weight = terrain.weight;
    }
}

static const char *apply_tile(TileImport *io, const Tilemap *map, const NavigationRule *rule, uint32_t tile,
                              PathTerrain *cell, NavigationCache *cache)
{
    NavigationCacheEntry *entry = &cache->entries[tile & cache->mask];
    if (entry->key != tile + 1) {
        const char *failure = load_terrain(io, map, *rule, tile, cache, &entry);
        if (failure) {
            return failure;
        }
    }
    merge_terrain(cell, entry->terrain);
    return NULL;
}

static const char *apply_chunk(TileImport *io, const Tilemap *map, NavigationRule rule, NavigationRegion region,
                               TileChunkView chunk, int x, int y, PathTerrain *terrain, NavigationCache *cache)
{
    if (!chunk.cells) {
        NavigationCacheEntry *empty = &cache->entries[0];
        if (empty->key != 1) {
            const char *failure = load_terrain(io, map, rule, 0, cache, &empty);
            if (failure) {
                return failure;
            }
        }
        if (!empty->terrain.blocked && empty->terrain.weight == 0) {
            return NULL;
        }
    }
    int right = chunk.x + TILEMAP_CHUNK_SIDE, bottom = chunk.y + TILEMAP_CHUNK_SIDE;
    if (right > region.x + region.width) {
        right = region.x + region.width;
    }
    if (bottom > region.y + region.height) {
        bottom = region.y + region.height;
    }
    for (int row = y; row < bottom; ++row) {
        PathTerrain *cell = terrain + (size_t)(row - region.y) * (size_t)region.width + (x - region.x);
        if (!chunk.cells) {
            PathTerrain empty = cache->entries[0].terrain;
            for (int column = x; column < right; ++column, ++cell) {
                merge_terrain(cell, empty);
            }
            continue;
        }
        const uint32_t *source = chunk.cells + (row - chunk.y) * TILEMAP_CHUNK_SIDE;
        for (int column = x; column < right; ++column, ++cell) {
            uint32_t tile = source[column - chunk.x] & TILEMAP_CELL_ID;
            const char *failure = apply_tile(io, map, &rule, tile, cell, cache);
            if (failure) {
                return failure;
            }
        }
    }
    return NULL;
}

static const char *apply_rule(TileImport *io, const Tilemap *map, NavigationRule rule, NavigationRegion region,
                              PathTerrain *terrain, size_t cells)
{
    bool uses_metadata = rule.blocked_field.length || rule.walkable_field.length || rule.cost_field.length ||
        rule.blocked_values.kind != VALUE_NIL || rule.value_costs.kind != VALUE_NIL;
    if (rule.block == TILE_NAVIGATION_NEVER && !uses_metadata) {
        return NULL;
    }
    NavigationCacheEntry local[NAVIGATION_CACHE_SIZE] = {0};
    NavigationCache cache = {
        .entries = local, .mask = NAVIGATION_CACHE_SIZE - 1,
        .can_expand = uses_metadata && cells >= NAVIGATION_CACHE_SIZE,
    };
    const char *failure = NULL;
    if (cells != (size_t)region.width * (size_t)region.height) {
        TileChunkView chunk = {.x = TILEMAP_COORDINATE_LIMIT};
        // Matches are in row order. Reuse the row and chunk for nearby cells.
        uint32_t row_start = 0, width = (uint32_t)region.width;
        int y = region.y;
        for (size_t i = 0; i < cells; ++i) {
            uint32_t offset = terrain[i].offset;
            if (offset >= row_start + width) {
                uint32_t row = offset / width;
                row_start = row * width;
                y = region.y + (int)row;
            }
            int x = region.x + (int)(offset - row_start);
            if ((unsigned)(x - chunk.x) >= TILEMAP_CHUNK_SIDE || (unsigned)(y - chunk.y) >= TILEMAP_CHUNK_SIDE) {
                chunk = tilemap_chunk_for_cell(map, rule.layer, x, y);
            }
            uint32_t cell = chunk.cells ? chunk.cells[(y - chunk.y) * TILEMAP_CHUNK_SIDE + x - chunk.x] : 0;
            failure = apply_tile(io, map, &rule, cell & TILEMAP_CELL_ID, &terrain[i], &cache);
            if (failure) {
                break;
            }
        }
        goto done;
    }
    for (int y = region.y; y < region.y + region.height;) {
        int next_row = y;
        for (int x = region.x; x < region.x + region.width;) {
            TileChunkView chunk = tilemap_chunk_for_cell(map, rule.layer, x, y);
            failure = apply_chunk(io, map, rule, region, chunk, x, y, terrain, &cache);
            if (failure) {
                goto done;
            }
            x = chunk.x + TILEMAP_CHUNK_SIDE;
            next_row = chunk.y + TILEMAP_CHUNK_SIDE;
        }
        y = next_row;
    }
done:
    if (cache.entries != local) {
        free(cache.entries);
    }
    return failure;
}

static const char *navigation_rule(TileImport *io, const Tilemap *map, Value rules, size_t i, NavigationRule *rule)
{
    if (rules.kind == VALUE_NIL) {
        *rule = (NavigationRule){.layer = (int64_t)i, .block = TILE_NAVIGATION_SOLID,
            .blocked_values = {.kind = VALUE_NIL}, .value_costs = {.kind = VALUE_NIL}};
        return NULL;
    }
    return read_rule(io, map, tile_json_at(io, rules, i), rule);
}

// Union placements before reading any terrain. A match on a later layer
// must still receive costs and obstacles from earlier rules.
static size_t select_layer(const Tilemap *map, int64_t layer, NavigationRegion region, uint32_t tile, uint8_t *bits)
{
    size_t added = 0;
    int right = region.x + region.width, bottom = region.y + region.height;
    for (int y = region.y; y < bottom;) {
        int next_y = y;
        for (int x = region.x; x < right;) {
            TileChunkView chunk = tilemap_chunk_for_cell(map, layer, x, y);
            int next_x = chunk.x + TILEMAP_CHUNK_SIDE;
            next_y = chunk.y + TILEMAP_CHUNK_SIDE;
            if (chunk.cells) {
                for (int row = y; row < next_y && row < bottom; ++row) {
                    const uint32_t *source = chunk.cells + (row - chunk.y) * TILEMAP_CHUNK_SIDE;
                    for (int col = x; col < next_x && col < right; ++col) {
                        if ((source[col - chunk.x] & TILEMAP_CELL_ID) != tile) {
                            continue;
                        }
                        size_t i = (size_t)(row - region.y) * (size_t)region.width + (size_t)(col - region.x);
                        uint8_t bit = (uint8_t)(1u << (i % 8));
                        if (!(bits[i / 8] & bit)) {
                            bits[i / 8] |= bit;
                            ++added;
                        }
                    }
                }
            }
            x = next_x;
        }
        y = next_y;
    }
    return added;
}

static const char *apply_navigation(TileImport *io, PathGrid *grid, const Tilemap *map, Value rules,
                                    NavigationRegion region, uint32_t tile)
{
    size_t count = tilemap_layer_count(map);
    if (rules.kind != VALUE_NIL && (rules.kind != VALUE_ARRAY || heap_count(io->heap, rules, &count) != HEAP_OK)) {
        return "navigation rules must be an array or nil";
    }
    size_t area = (size_t)region.width * (size_t)region.height, cells = area;
    const char *failure = NULL;
    uint8_t local_bits[NAVIGATION_LOCAL_CELLS / 8] = {0};
    uint8_t *bits = local_bits;
    if (tile) {
        if (area > NAVIGATION_LOCAL_CELLS) {
            bits = calloc((area + 7) / 8, 1);
            if (!bits) {
                return "out of memory selecting navigation cells";
            }
        }
        cells = 0;
        for (size_t i = 0; i < count; ++i) {
            NavigationRule rule = {0};
            failure = navigation_rule(io, map, rules, i, &rule);
            if (failure) {
                goto done;
            }
            if (cells < area) {
                cells += select_layer(map, rule.layer, region, tile, bits);
            }
        }
        if (!cells) {
            goto done;
        }
    }
    PathTerrain local[NAVIGATION_LOCAL_CELLS];
    PathTerrain *terrain = cells <= NAVIGATION_LOCAL_CELLS ? local : calloc(cells, sizeof *terrain);
    if (!terrain) {
        failure = "out of memory generating navigation terrain";
        goto done;
    }
    if (terrain == local) {
        memset(terrain, 0, cells * sizeof *terrain);
    }
    if (cells != area) {
        size_t next = 0;
        for (size_t i = 0; i < area; i += 8) {
            unsigned mask = bits[i / 8];
            for (unsigned j = 0; mask; ++j, mask >>= 1) {
                if (mask & 1) {
                    terrain[next++].offset = (uint32_t)(i + j);
                }
            }
        }
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        NavigationRule rule = {0};
        failure = navigation_rule(io, map, rules, i, &rule);
        if (!failure) {
            failure = apply_rule(io, map, rule, region, terrain, cells);
        }
    }
    if (!failure) {
        Vec2 origin = path_grid_origin(grid);
        failure = path_grid_apply_terrain(grid, (Vec2){region.x - origin.x, region.y - origin.y},
                                          (size_t)region.width, (size_t)region.height, terrain, cells);
    }
    if (terrain != local) {
        free(terrain);
    }
done:
    if (bits != local_bits) {
        free(bits);
    }
    return failure;
}

const char *tile_navigation_build(TileImport *io, const Tilemap *map, Value rules, Value area,
                                  bool diagonals, PathCorners corners, PathGrid **result)
{
    NavigationRegion region;
    if (area.kind == VALUE_NIL) {
        Vec2 size = tilemap_size(map);
        if (size.x == 0) {
            return "an infinite tilemap needs an explicit navigation area";
        }
        region = (NavigationRegion){0, 0, (int)size.x, (int)size.y};
    } else if (area.kind != VALUE_RECT || !region_from_rect(area.as.rect, &region) || !region_in_map(region, map)) {
        return "navigation area must be an integral rectangle inside the tilemap";
    }
    PathGrid *grid;
    const char *failure = path_grid_create(region.width, region.height, diagonals, corners, &grid);
    if (failure) {
        return failure;
    }
    path_grid_set_origin(grid, (Vec2){region.x, region.y});
    failure = apply_navigation(io, grid, map, rules, region, 0);
    if (failure) {
        path_grid_destroy(grid);
    } else {
        *result = grid;
    }
    return failure;
}

const char *tile_navigation_update(TileImport *io, PathGrid *grid, const Tilemap *map, Value rules,
                                   Value area, uint32_t tile)
{
    Vec2 origin = path_grid_origin(grid), size = path_grid_size(grid);
    NavigationRegion region;
    Rect full = {origin.x, origin.y, size.x, size.y};
    if ((area.kind != VALUE_NIL && area.kind != VALUE_RECT) ||
        !region_from_rect(area.kind == VALUE_NIL ? full : area.as.rect, &region) || !region_in_map(region, map) ||
        region.x < origin.x || region.y < origin.y ||
        region.x + region.width > origin.x + size.x || region.y + region.height > origin.y + size.y) {
        return "navigation update region must be an integral rectangle inside the grid and the tilemap";
    }
    return apply_navigation(io, grid, map, rules, region, tile);
}
