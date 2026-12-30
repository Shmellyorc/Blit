#include "tilemap.h"
#include "draw_geometry.h"
#include "game_clock.h"
#include "grid.h"
#include "polygon.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
    CHUNK_SIDE = TILEMAP_CHUNK_SIDE, CHUNK_AREA = CHUNK_SIDE * CHUNK_SIDE, TILEMAP_CHUNK_LIMIT = 16384,
    TILEMAP_LAYER_LIMIT = 256, TILEMAP_TILE_LIMIT = 65535,
    TILEMAP_DRAW_LIMIT = 1048576, TILEMAP_COLLISION_LIMIT = 64,
};

typedef struct {
    uint32_t cell;
    TilePlacement placement;
    uint16_t offset;
} TileOverlay;

typedef struct {
    int left, top, right, bottom;
} CellRect;

typedef struct {
    int x;
    int y;
    uint32_t cells[CHUNK_AREA];
    uint16_t occupied[CHUNK_AREA];
    TilePlacement *placements;
    TileOverlay *overlays;
    size_t overlay_count;
    size_t overlay_capacity;
    uint16_t count;
    bool dirty;
} TileChunk;

typedef struct {
    TileLayerInfo info;
    TileLayerSource source;
    CellRect dirty;
    TileChunk **chunks;
    size_t count;
    size_t capacity;
    Text properties;
    Text data;
    Image *image;
    uint64_t id;
    uint32_t tint;
    bool repeat_x;
    bool repeat_y;
    bool ordered;
    bool sourced;
} TileLayer;

typedef struct {
    Vec2 *points;
    size_t count;
} TilePolygon;

typedef struct {
    uint32_t tile;
    long double end;
} TileAnimationFrame;

typedef struct {
    long double sampled_at;
    uint32_t sampled_tile;
    size_t count;
    TileAnimationFrame frames[];
} TileAnimation;

typedef struct {
    Image *art;
    Image *normals;
    uint32_t first_tile;
} TileSheet;

typedef struct {
    Image *image;
    Vec2 offset;
    TileAnimation *animation;
    TilePolygon *collisions;
    size_t collision_count;
    size_t collision_capacity;
    Text properties;
    // A sheet contributes at least one of at most 65535 tiles. Image
    // coordinates are bounded by the maximum image dimension of 16384.
    uint16_t sheet, source_x, source_y;
} TileDefinition;

typedef struct {
    int x;
    int y;
    int depth;
    int column;
    uint32_t cell;
    TilePlacement placement;
} TileDraw;

struct Tilemap {
    TileLayer *layers;
    size_t layer_count;
    size_t layer_capacity;
    TileDefinition *tiles;
    size_t tile_count;
    size_t tile_capacity;
    size_t chunk_count;
    uint64_t last_layer_id;
    TileDraw *visible;
    size_t visible_count;
    size_t visible_capacity;
    size_t drawn;
    Text properties;
    Arena metadata;
    TileLevelInfo level;
    struct {
        TileNeighbor *data;
        size_t count, capacity;
    } neighbors;
    struct {
        TileTilesetInfo *data;
        size_t count, capacity;
    } tilesets;
    // Also track runtime sheets and the individual images of a collection.
    struct {
        TileSheet *data;
        size_t count, capacity;
    } sheets;
    long double draw_time;
    int64_t draw_tick;
    size_t normal_sheets;
    bool animation_pinned;
    Vec2 overhang;
    Vec2 origin;
    long double elapsed;
    int width;
    int height;
    int tile_width;
    int tile_height;
    TilemapProjection projection;
    bool automatic;
    bool unscaled;
    bool leftward;
    bool upward;
};

static bool copy_text(Text source, Text *result)
{
    if (!source.length) {
        *result = (Text){0};
        return true;
    }
    char *copy = malloc(source.length);
    if (!copy) {
        return false;
    }
    memcpy(copy, source.data, source.length);
    *result = (Text){copy, source.length};
    return true;
}

const char *tilemap_create(int64_t width, int64_t height, int64_t tile_width, int64_t tile_height,
                           TilemapProjection projection, bool automatic, bool unscaled, Tilemap **result)
{
    if (width < 0 || height < 0 || width > TILEMAP_COORDINATE_LIMIT || height > TILEMAP_COORDINATE_LIMIT ||
        (!width != !height) || tile_width < 1 || tile_height < 1 || tile_width > 16384 || tile_height > 16384) {
        return "map needs positive dimensions or two zeros for an infinite map, and tile sizes in 1..16384";
    }
    Tilemap *map = calloc(1, sizeof *map);
    if (!map) {
        return "out of memory creating tilemap";
    }
    map->width = (int)width;
    map->height = (int)height;
    map->tile_width = (int)tile_width;
    map->tile_height = (int)tile_height;
    map->projection = projection;
    map->level.uid = -1;
    map->draw_tick = -1;
    map->automatic = automatic;
    map->unscaled = unscaled;
    map->overhang = (Vec2){(double)tile_width, (double)tile_height};
    *result = map;
    return NULL;
}

static void clear_collision(TileDefinition *tile)
{
    for (size_t i = 0; i < tile->collision_count; ++i) {
        free(tile->collisions[i].points);
    }
    free(tile->collisions);
    tile->collisions = NULL;
    tile->collision_count = 0;
    tile->collision_capacity = 0;
}

static void destroy_chunk(TileChunk *chunk)
{
    free(chunk->placements);
    free(chunk->overlays);
    free(chunk);
}

static void destroy_layer(TileLayer *layer)
{
    for (size_t i = 0; i < layer->count; ++i) {
        destroy_chunk(layer->chunks[i]);
    }
    free(layer->chunks);
    free((char *)layer->info.name.data);
    free((char *)layer->properties.data);
    free((char *)layer->data.data);
    image_destroy(layer->image);
}

void tilemap_destroy(Tilemap *map)
{
    if (!map) {
        return;
    }
    for (size_t i = 0; i < map->layer_count; ++i) {
        destroy_layer(map->layers + i);
    }
    for (size_t i = 0; i < map->tile_count; ++i) {
        TileDefinition *tile = map->tiles + i;
        image_destroy(tile->image);
        clear_collision(tile);
        free(tile->animation);
        free((char *)tile->properties.data);
    }
    free((char *)map->properties.data);
    image_destroy(map->level.background_image);
    arena_destroy(&map->metadata);
    free(map->neighbors.data);
    free(map->tilesets.data);
    for (size_t i = 0; i < map->sheets.count; ++i) {
        image_destroy(map->sheets.data[i].art);
        image_destroy(map->sheets.data[i].normals);
    }
    free(map->sheets.data);
    free(map->layers);
    free(map->tiles);
    free(map->visible);
    free(map);
}

Vec2 tilemap_size(const Tilemap *map)
{
    return (Vec2){map->width, map->height};
}

Vec2 tilemap_tile_size(const Tilemap *map)
{
    return (Vec2){map->tile_width, map->tile_height};
}

Vec2 tilemap_pixel_size(const Tilemap *map)
{
    if (map->level.pixel_size.x > 0 && map->level.pixel_size.y > 0) {
        return map->level.pixel_size;
    }
    return tilemap_extent_pixels(map->width, map->height, map->tile_width, map->tile_height, map->projection);
}

Vec2 tilemap_extent_pixels(int64_t width, int64_t height, int64_t tile_width, int64_t tile_height,
                           TilemapProjection projection)
{
    if (projection == TILEMAP_ISOMETRIC) {
        double span = ((double)width + (double)height) * 0.5;
        return (Vec2){span * (double)tile_width, span * (double)tile_height};
    }
    return (Vec2){(double)width * (double)tile_width, (double)height * (double)tile_height};
}

void tilemap_place_level(Tilemap *map, Vec2 position, int64_t depth)
{
    map->level.world_position = position;
    map->level.world_depth = depth;
}

TilemapProjection tilemap_projection(const Tilemap *map)
{
    return map->projection;
}

static bool retain_metadata_text(Tilemap *map, Text *text)
{
    if (!text->length) {
        *text = (Text){0};
        return true;
    }
    char *data = arena_alloc(&map->metadata, text->length);
    if (!data) {
        return false;
    }
    memcpy(data, text->data, text->length);
    text->data = data;
    return true;
}

const TileLevelInfo *tilemap_level_info(const Tilemap *map)
{
    return &map->level;
}

const char *tilemap_set_level_info(Tilemap *map, TileLevelInfo info)
{
    if (!retain_metadata_text(map, &info.identifier) || !retain_metadata_text(map, &info.iid) ||
        !retain_metadata_text(map, &info.source_path) ||
        !retain_metadata_text(map, &info.name) || !retain_metadata_text(map, &info.external_path) ||
        !retain_metadata_text(map, &info.background_path) || !retain_metadata_text(map, &info.background_mode)) {
        return "out of memory retaining imported level information";
    }
    if (info.background_image != map->level.background_image) {
        image_destroy(map->level.background_image);
    }
    map->level = info;
    return NULL;
}

const TileNeighbor *tilemap_neighbors(const Tilemap *map, size_t *count)
{
    *count = map->neighbors.count;
    return map->neighbors.data;
}

const char *tilemap_add_neighbor(Tilemap *map, TileNeighbor neighbor)
{
    if (!retain_metadata_text(map, &neighbor.iid) || !retain_metadata_text(map, &neighbor.direction) ||
        !VECTOR_PUSH(&map->neighbors, neighbor)) {
        return "out of memory retaining level neighbors";
    }
    return NULL;
}

const TileTilesetInfo *tilemap_tilesets(const Tilemap *map, size_t *count)
{
    *count = map->tilesets.count;
    return map->tilesets.data;
}

const char *tilemap_record_tileset(Tilemap *map, TileTilesetInfo tileset)
{
    if (tileset.entries) {
        size_t bytes = tileset.count * sizeof *tileset.entries;
        TileTilesetEntry *entries = arena_alloc(&map->metadata, bytes);
        if (!entries) {
            return "out of memory retaining tileset tile IDs";
        }
        memcpy(entries, tileset.entries, bytes);
        tileset.entries = entries;
    }
    if (!retain_metadata_text(map, &tileset.name) || !retain_metadata_text(map, &tileset.source_path) ||
        !retain_metadata_text(map, &tileset.image_path) || !VECTOR_PUSH(&map->tilesets, tileset)) {
        return "out of memory retaining tileset information";
    }
    return NULL;
}

const TileTilesetInfo *tilemap_tileset_for_gid(const Tilemap *map, uint32_t gid)
{
    const TileTilesetInfo *found = NULL;
    for (size_t i = 0; i < map->tilesets.count; ++i) {
        const TileTilesetInfo *set = &map->tilesets.data[i];
        if (set->first_gid > 0 && set->first_gid <= (int64_t)gid && (!found || set->first_gid > found->first_gid)) {
            found = set;
        }
    }
    return found;
}

uint32_t tilemap_tile_for_gid(const TileTilesetInfo *set, uint32_t gid)
{
    if (!set || gid < (uint32_t)set->first_gid) {
        return 0;
    }
    uint32_t local = gid - (uint32_t)set->first_gid;
    if (!set->entries) {
        return local < set->count ? (uint32_t)set->first_tile + local : 0;
    }
    size_t first = 0, last = set->count;
    while (first < last) {
        size_t middle = first + (last - first) / 2;
        if (set->entries[middle].local < local) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }
    return first < set->count && set->entries[first].local == local ? set->entries[first].native : 0;
}

static bool supported_cell(int64_t x, int64_t y)
{
    return x >= -TILEMAP_COORDINATE_LIMIT && x < TILEMAP_COORDINATE_LIMIT &&
           y >= -TILEMAP_COORDINATE_LIMIT && y < TILEMAP_COORDINATE_LIMIT;
}

bool tilemap_in_bounds(const Tilemap *map, int64_t x, int64_t y)
{
    return map->width ? x >= 0 && y >= 0 && x < map->width && y < map->height : supported_cell(x, y);
}

size_t tilemap_layer_count(const Tilemap *map)
{
    return map->layer_count;
}

int64_t tilemap_layer_index(const Tilemap *map, Text name)
{
    for (size_t i = 0; i < map->layer_count; ++i) {
        if (text_equal(map->layers[i].info.name, name)) {
            return (int64_t)i;
        }
    }
    return -1;
}

size_t tilemap_tile_count(const Tilemap *map)
{
    return map->tile_count;
}

void tilemap_set_origin(Tilemap *map, Vec2 origin)
{
    map->origin = origin;
}

void tilemap_set_orthogonal_order(Tilemap *map, bool leftward, bool upward)
{
    map->leftward = leftward;
    map->upward = upward;
}

static TileLayer *get_layer(const Tilemap *map, int64_t layer)
{
    return layer >= 0 && (uint64_t)layer < map->layer_count ? map->layers + layer : NULL;
}

uint64_t tilemap_layer_id(const Tilemap *map, int64_t layer)
{
    const TileLayer *item = get_layer(map, layer);
    return item ? item->id : 0;
}

int64_t tilemap_layer_from_id(const Tilemap *map, uint64_t id)
{
    for (size_t i = 0; i < map->layer_count; ++i) {
        if (map->layers[i].id == id) {
            return (int64_t)i;
        }
    }
    return -1;
}

static TileDefinition *get_tile(const Tilemap *map, int64_t tile)
{
    return tile > 0 && (uint64_t)tile <= map->tile_count ? map->tiles + tile - 1 : NULL;
}

static bool layer_style_valid(TileLayerInfo info)
{
    return info.opacity >= 0 && info.opacity <= 1 && fabs(info.offset.x) <= 1e9 && fabs(info.offset.y) <= 1e9;
}

const char *tilemap_add_layer(Tilemap *map, TileLayerInfo info, int64_t *layer)
{
    if (!info.name.length || info.name.length > 128 || memchr(info.name.data, '\0', info.name.length) || !layer_style_valid(info)) {
        return "layer needs a name of up to 128 bytes, finite offset and opacity in 0..1";
    }
    if (map->layer_count == TILEMAP_LAYER_LIMIT || map->last_layer_id == UINT64_MAX ||
        !reserve(&map->layers, &map->layer_capacity, map->layer_count + 1, sizeof *map->layers) ||
        !copy_text(info.name, &info.name)) {
        return "tilemap layer capacity exceeded";
    }
    *layer = (int64_t)map->layer_count;
    map->layers[map->layer_count++] = (TileLayer){.info = info, .id = ++map->last_layer_id, .tint = UINT32_MAX,
        .source = {.definition_uid = -1, .size = tilemap_size(map), .cell_size = tilemap_tile_size(map), .parallax = {1, 1}}};
    return NULL;
}

const char *tilemap_get_layer(const Tilemap *map, int64_t layer, TileLayerInfo *info)
{
    const TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    *info = item->info;
    return NULL;
}

const TileLayerSource *tilemap_layer_source(const Tilemap *map, int64_t layer)
{
    const TileLayer *item = get_layer(map, layer);
    return item ? &item->source : NULL;
}

const char *tilemap_set_layer_source(Tilemap *map, int64_t layer, TileLayerSource source)
{
    TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    if (!retain_metadata_text(map, &source.iid) || !retain_metadata_text(map, &source.image_path)) {
        return "out of memory retaining layer information";
    }
    item->source = source;
    item->sourced = true;
    return NULL;
}

const char *tilemap_set_layer(Tilemap *map, int64_t layer, TileLayerInfo info)
{
    TileLayer *item = get_layer(map, layer);
    if (!item || !layer_style_valid(info)) {
        return item ? "layer opacity must be in 0..1 and offset finite" : "tilemap layer does not exist";
    }
    info.name = item->info.name;
    item->info = info;
    return NULL;
}

const char *tilemap_remove_layer(Tilemap *map, int64_t layer)
{
    TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    map->chunk_count -= item->count;
    destroy_layer(item);
    --map->layer_count;
    memmove(item, item + 1, (map->layer_count - (size_t)layer) * sizeof *item);
    return NULL;
}

const char *tilemap_move_layer(Tilemap *map, int64_t layer, int64_t position)
{
    TileLayer *item = get_layer(map, layer), *target = get_layer(map, position);
    if (!item || !target) {
        return "tilemap layer or destination does not exist";
    }
    TileLayer moving = *item;
    if (layer < position) {
        memmove(item, item + 1, (size_t)(position - layer) * sizeof *item);
    } else if (layer > position) {
        memmove(target + 1, target, (size_t)(layer - position) * sizeof *item);
    }
    *target = moving;
    return NULL;
}
void tilemap_set_layer_tint(Tilemap *map, int64_t layer, uint32_t tint)
{
    TileLayer *item = get_layer(map, layer);
    if (item) {
        item->tint = tint;
    }
}

uint32_t tilemap_layer_tint(const Tilemap *map, int64_t layer)
{
    const TileLayer *item = get_layer(map, layer);
    return item ? item->tint : UINT32_MAX;
}

const char *tilemap_set_layer_image(Tilemap *map, int64_t layer, const Image *image, bool repeat_x, bool repeat_y)
{
    TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    Image *copy;
    const char *failure = image_clone(image, &copy);
    if (failure) {
        return failure;
    }
    image_destroy(item->image);
    item->image = copy;
    item->repeat_x = repeat_x;
    item->repeat_y = repeat_y;
    return NULL;
}

static void include_overhang(Tilemap *map, int width, int height, Vec2 offset)
{
    double extent = hypot(width, height);
    map->overhang.x = fmax(map->overhang.x, extent + fabs(offset.x));
    map->overhang.y = fmax(map->overhang.y, extent + fabs(offset.y));
}

static const char *remember_sheet(Tilemap *map, const Image *image, size_t begin)
{
    TileSheet sheet = {.first_tile = (uint32_t)begin + 1};
    const char *failure = image_clone(image, &sheet.art);
    if (failure) return failure;
    if (!VECTOR_PUSH(&map->sheets, sheet)) {
        image_destroy(sheet.art);
        return "out of memory retaining tileset image";
    }
    return NULL;
}

const char *tilemap_set_normals(Tilemap *map, int64_t first_tile, const Image *sheet)
{
    const TileDefinition *tile = get_tile(map, first_tile);
    TileSheet *set = tile && tile->image ? map->sheets.data + tile->sheet : NULL;
    if (!set || set->first_tile != first_tile) {
        return "expected the first tile ID of a tileset image";
    }
    Image *replacement = NULL;
    if (sheet) {
        ImageView src = image_view(sheet), art = image_view(set->art);
        if (src.width != art.width || src.height != art.height) {
            return "normal sheet dimensions must match the tileset image";
        }
        const char *failure = image_clone_with_alpha(sheet, set->art, &replacement);
        if (failure) return failure;
    }
    if (replacement) ++map->normal_sheets;
    if (set->normals) --map->normal_sheets;
    image_destroy(set->normals);
    set->normals = replacement;
    return NULL;
}

const char *tilemap_add_tileset_count(Tilemap *map, const Image *sheet, TilesetLayout layout,
                                      size_t requested, int64_t *first)
{
    ImageView view = image_view(sheet);
    if (layout.width < 1 || layout.width > view.width || layout.height < 1 || layout.height > view.height ||
        layout.margin < 0 || layout.margin > 16384 || layout.spacing < 0 || layout.spacing > 16384 ||
        fabs(layout.offset.x) > 1e9 || fabs(layout.offset.y) > 1e9 || !isfinite(layout.offset.x) || !isfinite(layout.offset.y)) {
        return "invalid tileset cell size, margin, spacing or offset";
    }
    if (view.width - 2 * layout.margin < layout.width || view.height - 2 * layout.margin < layout.height) {
        return "no complete tiles fit inside the tileset margins";
    }
    int stride_x = layout.width + layout.spacing;
    int stride_y = layout.height + layout.spacing;
    int columns = (view.width - 2 * layout.margin + layout.spacing) / stride_x;
    int rows = (view.height - 2 * layout.margin + layout.spacing) / stride_y;
    size_t count = (size_t)columns * (size_t)rows;
    if (requested) {
        if (requested > count) {
            return "tileset declares more tiles than its image contains";
        }
        count = requested;
    }
    if (count > TILEMAP_TILE_LIMIT - map->tile_count ||
        !reserve(&map->tiles, &map->tile_capacity, map->tile_count + count, sizeof *map->tiles)) {
        return "tilemap tile capacity exceeded";
    }
    size_t begin = map->tile_count;
    for (size_t i = 0; i < count; ++i) {
        int x = layout.margin + (int)(i % (size_t)columns) * stride_x;
        int y = layout.margin + (int)(i / (size_t)columns) * stride_y;
        Image *slice;
        const char *failure = image_slice(sheet, x, y, layout.width, layout.height, &slice);
        if (failure) {
            while (map->tile_count > begin) {
                image_destroy(map->tiles[--map->tile_count].image);
            }
            return failure;
        }
        map->tiles[map->tile_count++] = (TileDefinition){
            .image = slice, .offset = layout.offset, .sheet = (uint16_t)map->sheets.count,
            .source_x = (uint16_t)x, .source_y = (uint16_t)y,
        };
    }
    const char *failure = remember_sheet(map, sheet, begin);
    if (failure) {
        while (map->tile_count > begin) image_destroy(map->tiles[--map->tile_count].image);
        return failure;
    }
    include_overhang(map, layout.width, layout.height, layout.offset);
    *first = (int64_t)begin + 1;
    return NULL;
}

const char *tilemap_add_tileset(Tilemap *map, const Image *sheet, TilesetLayout layout, int64_t *first)
{
    return tilemap_add_tileset_count(map, sheet, layout, 0, first);
}

const char *tilemap_add_tile(Tilemap *map, const Image *image, Vec2 offset, bool solid, int64_t *id)
{
    if (!(fabs(offset.x) <= 1e9 && fabs(offset.y) <= 1e9)) {
        return "invalid tile offset";
    }
    if (map->tile_count == TILEMAP_TILE_LIMIT ||
        !reserve(&map->tiles, &map->tile_capacity, map->tile_count + 1, sizeof *map->tiles)) {
        return "tilemap tile capacity exceeded";
    }
    Image *copy = NULL;
    const char *failure = image ? image_clone(image, &copy) : NULL;
    if (failure) {
        return failure;
    }
    size_t index = map->tile_count++;
    map->tiles[index] = (TileDefinition){.image = copy, .offset = offset, .sheet = (uint16_t)map->sheets.count};
    int64_t tile = (int64_t)index + 1;
    if (solid) {
        const Rect bounds = {0, 0, 1, 1};
        failure = tilemap_set_collision(map, tile, &bounds);
        if (failure) {
            image_destroy(copy);
            --map->tile_count;
            return failure;
        }
    }
    if (image) {
        failure = remember_sheet(map, image, index);
        if (failure) {
            clear_collision(map->tiles + index);
            image_destroy(copy);
            --map->tile_count;
            return failure;
        }
        ImageView size = image_view(image);
        include_overhang(map, size.width, size.height, offset);
    }
    *id = tile;
    return NULL;
}

static int chunk_coordinate(int x)
{
    return x >= 0 ? x / CHUNK_SIDE : (x - CHUNK_SIDE + 1) / CHUNK_SIDE;
}

static bool empty_rect(CellRect rect)
{
    return rect.right <= rect.left || rect.bottom <= rect.top;
}

static CellRect intersect_cell_rect(CellRect a, CellRect b)
{
    return (CellRect){a.left > b.left ? a.left : b.left, a.top > b.top ? a.top : b.top,
                      a.right < b.right ? a.right : b.right, a.bottom < b.bottom ? a.bottom : b.bottom};
}

static CellRect chunk_rect(const TileChunk *chunk)
{
    int left = chunk->x * CHUNK_SIDE, top = chunk->y * CHUNK_SIDE;
    return (CellRect){left, top, left + CHUNK_SIDE, top + CHUNK_SIDE};
}

static void mark_dirty(TileLayer *layer, CellRect rect)
{
    if (empty_rect(rect)) {
        return;
    }
    CellRect *dirty = &layer->dirty;
    if (empty_rect(*dirty)) {
        *dirty = rect;
        return;
    }
    if (rect.left < dirty->left) {
        dirty->left = rect.left;
    }
    if (rect.top < dirty->top) {
        dirty->top = rect.top;
    }
    if (rect.right > dirty->right) {
        dirty->right = rect.right;
    }
    if (rect.bottom > dirty->bottom) {
        dirty->bottom = rect.bottom;
    }
}

static bool cell_rect(const Tilemap *map, Rect area, CellRect *rect)
{
    const double limit = TILEMAP_COORDINATE_LIMIT;
    if (!(area.x >= -limit && area.x < limit && area.y >= -limit && area.y < limit &&
          area.width > 0 && area.width <= 2 * limit && area.height > 0 && area.height <= 2 * limit) ||
        trunc(area.x) != area.x || trunc(area.y) != area.y ||
        trunc(area.width) != area.width || trunc(area.height) != area.height) {
        return false;
    }
    *rect = (CellRect){(int)area.x, (int)area.y, (int)area.x + (int)area.width, (int)area.y + (int)area.height};
    return tilemap_in_bounds(map, rect->left, rect->top) && tilemap_in_bounds(map, rect->right - 1, rect->bottom - 1);
}

const char *tilemap_dirty_region(Tilemap *map, int64_t layer, bool reset, Rect *result)
{
    TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    CellRect dirty = item->dirty;
    *result = (Rect){dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top};
    if (reset) {
        item->dirty = (CellRect){0};
    }
    return NULL;
}

void tilemap_reset_dirty(Tilemap *map)
{
    for (size_t i = 0; i < map->layer_count; ++i) {
        map->layers[i].dirty = (CellRect){0};
    }
}

static size_t find_chunk_from(const TileLayer *layer, size_t begin, int x, int y)
{
    size_t end = layer->count;
    while (begin < end) {
        size_t midway = begin + (end - begin) / 2;
        const TileChunk *chunk = layer->chunks[midway];
        if (chunk->y < y || (chunk->y == y && chunk->x < x)) {
            begin = midway + 1;
        } else {
            end = midway;
        }
    }
    return begin;
}

static size_t find_chunk(const TileLayer *layer, int x, int y)
{
    return find_chunk_from(layer, 0, x, y);
}

static TileChunk *match_chunk(const TileLayer *layer, size_t index, int x, int y)
{
    TileChunk *chunk = index < layer->count ? layer->chunks[index] : NULL;
    return chunk && chunk->x == x && chunk->y == y ? chunk : NULL;
}

static const TileChunk *lookup_chunk(const TileLayer *layer, int cx, int cy)
{
    return match_chunk(layer, find_chunk(layer, cx, cy), cx, cy);
}

size_t tilemap_chunk_count(const Tilemap *map, int64_t layer)
{
    const TileLayer *item = get_layer(map, layer);
    return item ? item->count : 0;
}

TileChunkView tilemap_chunk_at(const Tilemap *map, int64_t layer, size_t index)
{
    const TileLayer *item = get_layer(map, layer);
    const TileChunk *chunk = item && index < item->count ? item->chunks[index] : NULL;
    return chunk ? (TileChunkView){chunk->x * CHUNK_SIDE, chunk->y * CHUNK_SIDE, chunk->cells} : (TileChunkView){0};
}

TileChunkView tilemap_chunk_for_cell(const Tilemap *map, int64_t layer, int x, int y)
{
    int cx = chunk_coordinate(x), cy = chunk_coordinate(y);
    const TileLayer *item = get_layer(map, layer);
    const TileChunk *chunk = item ? lookup_chunk(item, cx, cy) : NULL;
    return (TileChunkView){cx * CHUNK_SIDE, cy * CHUNK_SIDE, chunk ? chunk->cells : NULL};
}

static TileChunk *create_chunk(int x, int y)
{
    TileChunk *chunk = calloc(1, sizeof *chunk);
    if (chunk) {
        chunk->x = x;
        chunk->y = y;
    }
    return chunk;
}

static TileChunk *insert_chunk(Tilemap *map, TileLayer *layer, size_t index, int x, int y)
{
    if (map->chunk_count == TILEMAP_CHUNK_LIMIT ||
        !reserve(&layer->chunks, &layer->capacity, layer->count + 1, sizeof *layer->chunks)) {
        return NULL;
    }
    TileChunk *chunk = create_chunk(x, y);
    if (!chunk) {
        return NULL;
    }
    memmove(layer->chunks + index + 1, layer->chunks + index, (layer->count - index) * sizeof *layer->chunks);
    layer->chunks[index] = chunk;
    ++layer->count;
    ++map->chunk_count;
    return chunk;
}

static size_t cell_offset(const TileChunk *chunk, int x, int y)
{
    return (size_t)(x - chunk->x * CHUNK_SIDE) + (size_t)(y - chunk->y * CHUNK_SIDE) * CHUNK_SIDE;
}

static void erase_chunk(Tilemap *map, TileLayer *layer, size_t index)
{
    destroy_chunk(layer->chunks[index]);
    --layer->count;
    --map->chunk_count;
    memmove(layer->chunks + index, layer->chunks + index + 1, (layer->count - index) * sizeof *layer->chunks);
}

static const char *write_cell(Tilemap *map, int64_t layer_id, int64_t x, int64_t y, uint32_t cell,
                              const TilePlacement *visual)
{
    TileLayer *layer = get_layer(map, layer_id);
    if (!layer) {
        return "tilemap layer does not exist";
    }
    if (!(visual ? supported_cell(x, y) : tilemap_in_bounds(map, x, y))) {
        return "cell coordinates are outside the tilemap";
    }
    uint32_t id = cell & TILEMAP_CELL_ID;
    if (id > map->tile_count || cell & UINT32_C(0x10000000) ||
        (visual && (!id || !visual->order || visual->order > INT32_MAX / 2))) {
        return "invalid tile identifier or cell flags";
    }
    int cx = chunk_coordinate((int)x), cy = chunk_coordinate((int)y);
    size_t index = find_chunk(layer, cx, cy);
    TileChunk *chunk = match_chunk(layer, index, cx, cy);
    if (!chunk && id) {
        chunk = insert_chunk(map, layer, index, cx, cy);
        if (!chunk) {
            return "tilemap chunk capacity exceeded";
        }
    }
    if (chunk) {
        size_t offset = cell_offset(chunk, (int)x, (int)y);
        bool changed = visual || (chunk->placements && chunk->placements[offset].order);
        if (id && visual && !chunk->placements) {
            chunk->placements = calloc(CHUNK_AREA, sizeof *chunk->placements);
            if (!chunk->placements) {
                if (!chunk->count) {
                    erase_chunk(map, layer, index);
                }
                return "out of memory storing imported tile positions";
            }
        }
        if (visual && chunk->cells[offset]) {
            if (!reserve(&chunk->overlays, &chunk->overlay_capacity, chunk->overlay_count + 1, sizeof *chunk->overlays)) {
                return "out of memory storing overlapping tiles";
            }
            chunk->overlays[chunk->overlay_count++] =
                (TileOverlay){chunk->cells[offset], chunk->placements[offset], (uint16_t)offset};
        } else if (!visual && chunk->overlay_count) {
            size_t kept = 0;
            for (size_t i = 0; i < chunk->overlay_count; ++i) {
                TileOverlay overlay = chunk->overlays[i];
                if (overlay.offset != offset) {
                    chunk->overlays[kept++] = overlay;
                }
            }
            changed |= kept != chunk->overlay_count;
            chunk->overlay_count = kept;
        }
        if (chunk->placements) {
            chunk->placements[offset] = visual ? *visual : (TilePlacement){0};
        }
        uint32_t *entry = &chunk->cells[offset];
        uint32_t previous = *entry;
        if (!previous && id) {
            ++chunk->count;
        } else if (previous && !id) {
            --chunk->count;
        }
        *entry = id ? cell : 0;
        chunk->dirty |= previous != *entry;
        if (changed || previous != *entry) {
            mark_dirty(layer, (CellRect){(int)x, (int)y, (int)x + 1, (int)y + 1});
        }
        if (!chunk->count) {
            erase_chunk(map, layer, index);
        }
    }
    if (visual) {
        layer->ordered = true;
    }
    return NULL;
}

const char *tilemap_set_cell(Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t cell)
{
    return write_cell(map, layer, x, y, cell, NULL);
}

const char *tilemap_insert_visual_cell(Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t cell,
                                       TilePlacement placement)
{
    return write_cell(map, layer, x, y, cell, &placement);
}

static bool set_chunk_rect(TileChunk *chunk, CellRect area, uint32_t cell)
{
    if (empty_rect(area)) {
        return false;
    }
    unsigned count = chunk->count;
    bool changed = false;
    for (int y = area.top; y < area.bottom; ++y) {
        size_t offset = cell_offset(chunk, area.left, y);
        size_t end = offset + (size_t)(area.right - area.left);
        for (; offset < end; ++offset) {
            uint32_t previous = chunk->cells[offset];
            if (previous != cell) {
                count = count - (previous != 0) + (cell != 0);
                chunk->cells[offset] = cell;
                changed = true;
            }
            if (chunk->placements && chunk->placements[offset].order) {
                chunk->placements[offset] = (TilePlacement){0};
                changed = true;
            }
        }
    }
    CellRect bounds = chunk_rect(chunk);
    size_t kept = 0;
    for (size_t i = 0; i < chunk->overlay_count; ++i) {
        TileOverlay item = chunk->overlays[i];
        int x = bounds.left + item.offset % CHUNK_SIDE, y = bounds.top + item.offset / CHUNK_SIDE;
        if (x < area.left || x >= area.right || y < area.top || y >= area.bottom) {
            chunk->overlays[kept++] = item;
        }
    }
    changed |= kept != chunk->overlay_count;
    chunk->overlay_count = kept;
    chunk->count = (uint16_t)count;
    chunk->dirty |= changed;
    return changed;
}

static void edit_layer_rect(Tilemap *map, TileLayer *layer, CellRect area, uint32_t cell)
{
    int left = chunk_coordinate(area.left), right = chunk_coordinate(area.right - 1);
    size_t first = find_chunk(layer, left, chunk_coordinate(area.top));
    size_t kept = first, i = first;
    int last = chunk_coordinate(area.bottom - 1);
    while (i < layer->count && layer->chunks[i]->y <= last) {
        TileChunk *chunk = layer->chunks[i];
        if (chunk->x < left || chunk->x > right) {
            size_t next = find_chunk_from(layer, i, left, chunk->y + (chunk->x > right));
            if (i != kept) {
                memmove(layer->chunks + kept, layer->chunks + i, (next - i) * sizeof *layer->chunks);
            }
            kept += next - i;
            i = next;
            continue;
        }
        ++i;
        CellRect bounds = chunk_rect(chunk);
        CellRect edit = intersect_cell_rect(bounds, area);
        CellRect dirty = map->width ? intersect_cell_rect(edit, (CellRect){0, 0, map->width, map->height}) : edit;
        if (!cell && edit.right - edit.left == CHUNK_SIDE && edit.bottom - edit.top == CHUNK_SIDE) {
            chunk->count = 0;
            mark_dirty(layer, dirty);
        } else if (set_chunk_rect(chunk, edit, cell)) {
            mark_dirty(layer, dirty);
        }
        if (chunk->count) {
            layer->chunks[kept++] = chunk;
        } else {
            destroy_chunk(chunk);
        }
    }
    size_t removed = i - kept;
    if (removed) {
        memmove(layer->chunks + kept, layer->chunks + i, (layer->count - i) * sizeof *layer->chunks);
        layer->count -= removed;
        map->chunk_count -= removed;
    }
}

static const char *reserve_fill_chunks(Tilemap *map, TileLayer *layer, CellRect area)
{
    int left = chunk_coordinate(area.left), right = chunk_coordinate(area.right - 1);
    int top = chunk_coordinate(area.top), bottom = chunk_coordinate(area.bottom - 1);
    if ((uint64_t)(right - left + 1) * (uint64_t)(bottom - top + 1) > TILEMAP_CHUNK_LIMIT) {
        return "tilemap chunk capacity exceeded";
    }
    struct {
        TileChunk **data;
        size_t count, capacity;
    } pending = {0};
    bool ready = true;
    for (int y = top; ready && y <= bottom; ++y) {
        size_t index = find_chunk(layer, left, y);
        for (int x = left; x <= right; ++x) {
            if (match_chunk(layer, index, x, y)) {
                ++index;
                continue;
            }
            if (map->chunk_count + pending.count == TILEMAP_CHUNK_LIMIT ||
                !reserve(&pending.data, &pending.capacity, pending.count + 1, sizeof *pending.data)) {
                ready = false;
                break;
            }
            TileChunk *chunk = create_chunk(x, y);
            if (!chunk) {
                ready = false;
                break;
            }
            pending.data[pending.count++] = chunk;
        }
    }
    if (ready && pending.count) {
        ready = reserve(&layer->chunks, &layer->capacity, layer->count + pending.count, sizeof *layer->chunks);
    }
    if (!ready) {
        for (size_t i = 0; i < pending.count; ++i) {
            destroy_chunk(pending.data[i]);
        }
        free(pending.data);
        return "tilemap chunk capacity exceeded";
    }

    // Merge the two sorted lists before changing any cells.
    size_t old = layer->count, fresh = pending.count;
    layer->count += fresh;
    map->chunk_count += fresh;
    size_t write = layer->count;
    while (fresh) {
        TileChunk *a = old ? layer->chunks[old - 1] : NULL;
        TileChunk *b = pending.data[fresh - 1];
        if (a && (a->y > b->y || (a->y == b->y && a->x > b->x))) {
            layer->chunks[--write] = layer->chunks[--old];
        } else {
            layer->chunks[--write] = pending.data[--fresh];
        }
    }
    free(pending.data);
    return NULL;
}

const char *tilemap_fill(Tilemap *map, int64_t layer, Rect area, uint32_t cell)
{
    TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    CellRect bounds;
    if (!cell_rect(map, area, &bounds)) {
        return "tilemap edit needs a positive integral rectangle inside the map";
    }
    uint32_t id = cell & TILEMAP_CELL_ID;
    if (id > map->tile_count || cell & UINT32_C(0x10000000)) {
        return "invalid tile identifier or cell flags";
    }
    const char *failure = id ? reserve_fill_chunks(map, item, bounds) : NULL;
    if (!failure) {
        edit_layer_rect(map, item, bounds, id ? cell : 0);
    }
    return failure;
}

const char *tilemap_clear(Tilemap *map, int64_t layer, const Rect *area)
{
    if (layer != -1 && !get_layer(map, layer)) {
        return "tilemap layer does not exist";
    }
    const int limit = TILEMAP_COORDINATE_LIMIT;
    CellRect bounds = {-limit, -limit, limit, limit};
    if (area && !cell_rect(map, *area, &bounds)) {
        return "tilemap edit needs a positive integral rectangle inside the map";
    }
    size_t begin = layer < 0 ? 0 : (size_t)layer;
    size_t end = layer < 0 ? map->layer_count : begin + 1;
    for (size_t i = begin; i < end; ++i) {
        edit_layer_rect(map, map->layers + i, bounds, 0);
    }
    return NULL;
}

static void clip_layer(Tilemap *map, TileLayer *layer, CellRect bounds)
{
    size_t kept = 0;
    for (size_t i = 0; i < layer->count; ++i) {
        TileChunk *chunk = layer->chunks[i];
        CellRect source = chunk_rect(chunk);
        CellRect retain = intersect_cell_rect(source, bounds);
        if (empty_rect(retain)) {
            chunk->count = 0;
            mark_dirty(layer, source);
        } else {
            const CellRect outside[] = {
                {source.left, source.top, source.right, retain.top},
                {source.left, retain.bottom, source.right, source.bottom},
                {source.left, retain.top, retain.left, retain.bottom},
                {retain.right, retain.top, source.right, retain.bottom},
            };
            for (size_t j = 0; j < sizeof outside / sizeof *outside; ++j) {
                if (set_chunk_rect(chunk, outside[j], 0)) {
                    mark_dirty(layer, outside[j]);
                }
            }
        }
        if (chunk->count) {
            layer->chunks[kept++] = chunk;
        } else {
            destroy_chunk(chunk);
        }
    }
    map->chunk_count -= layer->count - kept;
    layer->count = kept;
}

const char *tilemap_resize(Tilemap *map, int64_t width, int64_t height)
{
    if (!map->width || width <= 0 || height <= 0 ||
        width > TILEMAP_COORDINATE_LIMIT || height > TILEMAP_COORDINATE_LIMIT) {
        return "tilemap resize requires a finite map and positive supported dimensions";
    }
    if (map->width == width && map->height == height) {
        return NULL;
    }
    CellRect retained = intersect_cell_rect((CellRect){0, 0, map->width, map->height},
                                           (CellRect){0, 0, (int)width, (int)height});
    map->width = (int)width;
    map->height = (int)height;
    map->level.pixel_size = tilemap_extent_pixels(width, height, map->tile_width, map->tile_height, map->projection);
    for (size_t i = 0; i < map->layer_count; ++i) {
        TileLayer *layer = map->layers + i;
        clip_layer(map, layer, retained);
        if (!layer->sourced) {
            layer->source.size = tilemap_size(map);
        }
    }
    return NULL;
}

static uint32_t layer_cell(const TileLayer *layer, int x, int y)
{
    int cx = chunk_coordinate(x), cy = chunk_coordinate(y);
    const TileChunk *chunk = lookup_chunk(layer, cx, cy);
    return chunk ? chunk->cells[cell_offset(chunk, x, y)] : 0;
}

const char *tilemap_get_cell(const Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t *cell)
{
    const TileLayer *item = get_layer(map, layer);
    if (!item || !tilemap_in_bounds(map, x, y)) {
        return item ? "cell coordinates are outside the tilemap" : "tilemap layer does not exist";
    }
    *cell = layer_cell(item, (int)x, (int)y);
    return NULL;
}

bool tilemap_pack_cell(int64_t tile, bool flip_x, bool flip_y, int64_t rotation, uint32_t *cell)
{
    if (tile < 0 || tile > TILEMAP_CELL_ID || rotation % 90 != 0) {
        return false;
    }
    int turns = (int)(rotation % 360 / 90 + 4) % 4;
    if (turns & 1) {
        bool previous_x = flip_x;
        flip_x = turns == 1 ? !flip_y : flip_y;
        flip_y = turns == 1 ? previous_x : !previous_x;
    } else if (turns == 2) {
        flip_x = !flip_x;
        flip_y = !flip_y;
    }
    *cell = (uint32_t)tile | (flip_x ? TILEMAP_CELL_FLIP_X : 0) | (flip_y ? TILEMAP_CELL_FLIP_Y : 0) |
            ((turns & 1) ? TILEMAP_CELL_DIAGONAL : 0);
    return true;
}

Vec2 tilemap_to_world(const Tilemap *map, Vec2 tile, bool center)
{
    if (map->projection == TILEMAP_ISOMETRIC) {
        return (Vec2){map->origin.x + (tile.x - tile.y) * map->tile_width * 0.5,
                      map->origin.y + (tile.x + tile.y + (center ? 1 : 0)) * map->tile_height * 0.5};
    }
    double offset = center ? 0.5 : 0;
    return (Vec2){map->origin.x + (tile.x + offset) * map->tile_width,
                  map->origin.y + (tile.y + offset) * map->tile_height};
}

Vec2 tilemap_transform_cell_point(uint32_t cell, Vec2 point)
{
    if (cell & TILEMAP_CELL_DIAGONAL) {
        point = (Vec2){point.y, point.x};
    }
    if (cell & TILEMAP_CELL_FLIP_X) {
        point.x = 1 - point.x;
    }
    if (cell & TILEMAP_CELL_FLIP_Y) {
        point.y = 1 - point.y;
    }
    return point;
}

static Vec2 fractional_cell(const Tilemap *map, Vec2 world)
{
    double x = (world.x - map->origin.x) / map->tile_width;
    double y = (world.y - map->origin.y) / map->tile_height;
    return map->projection == TILEMAP_ISOMETRIC ? (Vec2){y + x, y - x} : (Vec2){x, y};
}

Vec2 tilemap_from_world(const Tilemap *map, Vec2 point, Vec2 origin, const CameraTransform *camera)
{
    Vec2 world = camera ? camera_screen_to_world(camera, point) : point;
    Vec2 local = {world.x - origin.x, world.y - origin.y};
    Vec2 tile = fractional_cell(map, local);
    Vec2 cell = {floor(tile.x), floor(tile.y)};
    if ((!camera && origin.x == 0 && origin.y == 0) ||
        fabs(tile.x) > TILEMAP_COORDINATE_LIMIT + 1 || fabs(tile.y) > TILEMAP_COORDINATE_LIMIT + 1) {
        return cell;
    }

    /* Inverting a translation can round an exact edge into the previous cell.
       Measure from the nearest projected vertex or edge midpoint in the input
       space. Only the sign matters, so no tolerance swallows nearby points. */
    double x = tile.x - cell.x, y = tile.y - cell.y;
    bool edge_x = x < 0.25 || x > 0.75;
    bool edge_y = y < 0.25 || y > 0.75;
    if (!edge_x && !edge_y) return cell;
    Vec2 anchor = {cell.x + (edge_x ? (x > 0.5 ? 1 : 0) : 0.5),
                   cell.y + (edge_y ? (y > 0.5 ? 1 : 0) : 0.5)};
    Vec2 base = tilemap_to_world(map, anchor, false);
    base.x += origin.x;
    base.y += origin.y;
    if (camera) base = camera_world_to_screen(camera, base);
    double dx = point.x - base.x, dy = point.y - base.y;
    if (camera) {
        double screen_x = dx;
        dx = camera->cosine * screen_x - camera->sine * dy;
        dy = camera->cosine * dy + camera->sine * screen_x;
    }
    if (map->projection == TILEMAP_ISOMETRIC) {
        double horizontal = dx * map->tile_height, vertical = dy * map->tile_width;
        dx = vertical + horizontal;
        dy = vertical - horizontal;
    }
    if (edge_x) cell.x = anchor.x - (dx < 0 ? 1 : 0);
    if (edge_y) cell.y = anchor.y - (dy < 0 ? 1 : 0);
    return cell;
}

static Vec2 layer_origin(const Tilemap *map, const TileLayer *item, Vec2 position, const Vec2 *center)
{
    Vec2 origin = {position.x + item->info.offset.x, position.y + item->info.offset.y};
    if (center) {
        Vec2 factor = item->source.parallax;
        Vec2 pivot = map->level.parallax_origin;
        if (factor.x != 1) origin.x += (center->x - position.x - pivot.x) * (1 - factor.x);
        if (factor.y != 1) origin.y += (center->y - position.y - pivot.y) * (1 - factor.y);
    }
    return origin;
}

const char *tilemap_layer_origin(const Tilemap *map, int64_t layer, Vec2 position, const Vec2 *center, Vec2 *origin)
{
    const TileLayer *item = get_layer(map, layer);
    if (!item) return "tilemap layer does not exist";
    *origin = layer_origin(map, item, position, center);
    return NULL;
}

static const char *copy_polygon(const Vec2 *points, size_t count, TilePolygon *result)
{
    if (count < 3 || count > TILEMAP_COLLISION_POINTS) {
        return "tile collision polygon needs 3..128 points";
    }
    for (size_t i = 0; i < count; ++i) {
        if (!(points[i].x >= 0 && points[i].x <= 1 && points[i].y >= 0 && points[i].y <= 1)) {
            return "tile collision points must be inside the unit cell";
        }
    }
    double area = 0;
    for (size_t i = 0; i < count; ++i) {
        Vec2 next = points[(i + 1) % count];
        area += points[i].x * next.y - points[i].y * next.x;
    }
    if (fabs(area) <= 1e-12) {
        return "tile collision polygon must have a nonzero area";
    }
    Vec2 *copy = malloc(count * sizeof *copy);
    if (!copy) {
        return "out of memory copying tile collision";
    }
    memcpy(copy, points, count * sizeof *copy);
    *result = (TilePolygon){copy, count};
    return NULL;
}

const char *tilemap_add_collision_polygon(Tilemap *map, int64_t tile, const Vec2 *points, size_t count)
{
    TileDefinition *definition = get_tile(map, tile);
    if (!definition) {
        return "tile does not exist";
    }
    if (definition->collision_count == TILEMAP_COLLISION_LIMIT || !reserve(&definition->collisions,
        &definition->collision_capacity, definition->collision_count + 1, sizeof *definition->collisions)) {
        return "tile collision capacity exceeded";
    }
    const char *failure = copy_polygon(points, count, definition->collisions + definition->collision_count);
    if (!failure) {
        ++definition->collision_count;
    }
    return failure;
}

size_t tilemap_collision_polygon(const Tilemap *map, uint32_t cell, size_t index, const Vec2 **points)
{
    const TileDefinition *tile = get_tile(map, cell & TILEMAP_CELL_ID);
    if (!tile || index >= tile->collision_count) {
        return 0;
    }
    *points = tile->collisions[index].points;
    return tile->collisions[index].count;
}

const char *tilemap_set_collision_polygon(Tilemap *map, int64_t tile, const Vec2 *points, size_t count)
{
    TileDefinition *definition = get_tile(map, tile);
    if (!definition) {
        return "tile does not exist";
    }
    TileDefinition replacement = {0};
    const char *failure = NULL;
    if (count) {
        replacement.collisions = malloc(sizeof *replacement.collisions);
        if (!replacement.collisions) {
            return "out of memory setting tile collision";
        }
        failure = copy_polygon(points, count, replacement.collisions);
        if (failure) {
            free(replacement.collisions);
            return failure;
        }
        replacement.collision_count = replacement.collision_capacity = 1;
    }
    clear_collision(definition);
    definition->collisions = replacement.collisions;
    definition->collision_count = replacement.collision_count;
    definition->collision_capacity = replacement.collision_capacity;
    return NULL;
}

const char *tilemap_set_collision(Tilemap *map, int64_t tile, const Rect *bounds)
{
    if (!bounds) {
        return tilemap_set_collision_polygon(map, tile, NULL, 0);
    }
    if (!(bounds->width > 0 && bounds->height > 0)) {
        return "tile collision rectangle needs positive dimensions";
    }
    Vec2 points[] = {{bounds->x, bounds->y}, {bounds->x + bounds->width, bounds->y},
                     {bounds->x + bounds->width, bounds->y + bounds->height}, {bounds->x, bounds->y + bounds->height}};
    return tilemap_set_collision_polygon(map, tile, points, sizeof points / sizeof *points);
}

static bool layer_selection(const Tilemap *map, int64_t layer, size_t *begin, size_t *end)
{
    if (layer < -1 || (layer >= 0 && (uint64_t)layer >= map->layer_count)) {
        return false;
    }
    *begin = layer == -1 ? 0 : (size_t)layer;
    *end = layer == -1 ? map->layer_count : (size_t)layer + 1;
    return true;
}

typedef struct {
    int x, y;
    const TileChunk *chunk;
} RayChunk;

static uint32_t cached_cell(const TileLayer *layer, RayChunk recent[2], int x, int y)
{
    // A ray on a chunk boundary alternates between two adjacent chunks.
    // Keep both lookups for this traversal, including missing chunks.
    int cx = chunk_coordinate(x), cy = chunk_coordinate(y);
    RayChunk *entry = &recent[(cx ^ cy) & 1];
    if (cx != entry->x || cy != entry->y) {
        *entry = (RayChunk){cx, cy, lookup_chunk(layer, cx, cy)};
    }
    return entry->chunk ? entry->chunk->cells[cell_offset(entry->chunk, x, y)] : 0;
}

typedef struct {
    const Tilemap *map;
    const TileLayer *layer;
    TileRayHit *hit;
    size_t remaining;
    bool exhausted;
    RayChunk recent[2];
} TileRay;

static bool ray_cell(void *context, int64_t x, int64_t y, double fraction)
{
    TileRay *ray = context;
    if (!ray->remaining) {
        ray->exhausted = true;
        return false;
    }
    --ray->remaining;
    if (!tilemap_in_bounds(ray->map, x, y)) {
        return true;
    }
    uint32_t tile = cached_cell(ray->layer, ray->recent, (int)x, (int)y) & TILEMAP_CELL_ID;
    if (!tile) {
        return true;
    }
    *ray->hit = (TileRayHit){{(double)x, (double)y}, tile, fraction};
    return false;
}

const char *tilemap_raycast(const Tilemap *map, int64_t layer, Vec2 start, Vec2 finish, TileRayHit *hit)
{
    if (layer < 0 || (uint64_t)layer >= map->layer_count) {
        return "tilemap layer does not exist";
    }
    const TileLayer *item = &map->layers[layer];
    Vec2 offset = item->info.offset;
    *hit = (TileRayHit){0};
    TileRay ray = {.map = map, .layer = item, .hit = hit, .remaining = 8 * TILEMAP_COORDINATE_LIMIT,
                   .recent = {{.x = TILEMAP_COORDINATE_LIMIT}, {.x = TILEMAP_COORDINATE_LIMIT}}};
    const char *failure = grid_traverse(fractional_cell(map, (Vec2){start.x - offset.x, start.y - offset.y}),
        fractional_cell(map, (Vec2){finish.x - offset.x, finish.y - offset.y}), ray_cell, &ray);
    return ray.exhausted ? "tilemap ray exceeds the number of cells that can be traversed" : failure;
}

const char *tilemap_solid(const Tilemap *map, int64_t layer, int64_t x, int64_t y, bool *result)
{
    size_t begin, end;
    if (!layer_selection(map, layer, &begin, &end)) {
        return "tilemap layer does not exist";
    }
    *result = false;
    for (size_t i = begin; i < end && tilemap_in_bounds(map, x, y); ++i) {
        const TileDefinition *tile = get_tile(map, layer_cell(map->layers + i, (int)x, (int)y) & TILEMAP_CELL_ID);
        if (tile && tile->collision_count) {
            *result = true;
            break;
        }
    }
    return NULL;
}

static bool polygon_contains(const TilePolygon *polygon, Vec2 point)
{
    bool inside = false;
    for (size_t i = 0, previous = polygon->count - 1; i < polygon->count; previous = i++) {
        Vec2 a = polygon->points[previous], b = polygon->points[i];
        double dx = b.x - a.x, dy = b.y - a.y;
        if (fabs((point.x - a.x) * dy - (point.y - a.y) * dx) <= 1e-12 && point.x >= fmin(a.x, b.x) &&
            point.x <= fmax(a.x, b.x) && point.y >= fmin(a.y, b.y) && point.y <= fmax(a.y, b.y)) {
            return true;
        }
        if ((a.y > point.y) != (b.y > point.y) && point.x < a.x + dx * (point.y - a.y) / dy) {
            inside = !inside;
        }
    }
    return inside;
}

const char *tilemap_hit(const Tilemap *map, int64_t layer, Vec2 world, bool *result)
{
    size_t begin, end;
    if (!layer_selection(map, layer, &begin, &end)) {
        return "tilemap layer does not exist";
    }
    if (!isfinite(world.x) || !isfinite(world.y)) {
        return "tilemap collision point must be finite";
    }
    *result = false;
    for (size_t i = begin; i < end; ++i) {
        const TileLayer *item = map->layers + i;
        Vec2 position = fractional_cell(map, (Vec2){world.x - item->info.offset.x, world.y - item->info.offset.y});
        if (fabs(position.x) > TILEMAP_COORDINATE_LIMIT + 1 || fabs(position.y) > TILEMAP_COORDINATE_LIMIT + 1) {
            continue;
        }
        int x = (int)floor(position.x), y = (int)floor(position.y);
        if (!tilemap_in_bounds(map, x, y)) {
            continue;
        }
        uint32_t cell = layer_cell(item, x, y);
        const TileDefinition *tile = get_tile(map, cell & TILEMAP_CELL_ID);
        if (!tile || !tile->collision_count) {
            continue;
        }
        Vec2 local = {position.x - x, position.y - y};
        if (cell & TILEMAP_CELL_FLIP_X) {
            local.x = 1 - local.x;
        }
        if (cell & TILEMAP_CELL_FLIP_Y) {
            local.y = 1 - local.y;
        }
        if (cell & TILEMAP_CELL_DIAGONAL) {
            local = (Vec2){local.y, local.x};
        }
        for (size_t j = 0; j < tile->collision_count; ++j) {
            if (polygon_contains(tile->collisions + j, local)) {
                *result = true;
                return NULL;
            }
        }
    }
    return NULL;
}

static const char *property_target(Tilemap *map, int64_t layer, int64_t tile, Text **target)
{
    if (layer != -1 && tile) {
        return "select either a layer or a tile for properties";
    }
    if (layer != -1) {
        TileLayer *item = get_layer(map, layer);
        if (!item) {
            return "tilemap layer does not exist";
        }
        *target = &item->properties;
    } else if (tile) {
        TileDefinition *item = get_tile(map, tile);
        if (!item) {
            return "tile does not exist";
        }
        *target = &item->properties;
    } else {
        *target = &map->properties;
    }
    return NULL;
}

const char *tilemap_properties(const Tilemap *map, int64_t layer, int64_t tile, Text *json)
{
    Text *target;
    const char *failure = property_target((Tilemap *)map, layer, tile, &target);
    if (!failure) {
        *json = target->length ? *target : text_from_cstr("{}");
    }
    return failure;
}

const char *tilemap_set_properties(Tilemap *map, int64_t layer, int64_t tile, Text json)
{
    Text *target;
    const char *failure = property_target(map, layer, tile, &target);
    if (failure) {
        return failure;
    }
    Text copy;
    if (!copy_text(json, &copy)) {
        return "out of memory copying tilemap properties";
    }
    free((char *)target->data);
    *target = copy;
    return NULL;
}

const char *tilemap_layer_data(const Tilemap *map, int64_t layer, Text *json)
{
    const TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    *json = item->data.length ? item->data : text_from_cstr("[]");
    return NULL;
}

const char *tilemap_set_layer_data(Tilemap *map, int64_t layer, Text json)
{
    TileLayer *item = get_layer(map, layer);
    if (!item) {
        return "tilemap layer does not exist";
    }
    Text copy;
    if (!copy_text(json, &copy)) {
        return "out of memory copying tilemap layer data";
    }
    free((char *)item->data.data);
    item->data = copy;
    return NULL;
}

const char *tilemap_animate(Tilemap *map, int64_t tile, const TileFrame *frames, size_t count)
{
    TileDefinition *definition = get_tile(map, tile);
    if (!definition || !count || count > 4096) {
        return definition ? "animated tile needs 1..4096 frames" : "tile does not exist";
    }
    TileAnimation *animation = malloc(sizeof *animation + count * sizeof *animation->frames);
    if (!animation) {
        return "out of memory allocating tile animation";
    }
    *animation = (TileAnimation){.count = count};
    long double duration = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!get_tile(map, frames[i].tile) || !frames[i].duration) {
            free(animation);
            return "tile animation requires valid tiles and positive durations";
        }
        duration += (long double)frames[i].duration;
        animation->frames[i] = (TileAnimationFrame){frames[i].tile, duration};
    }
    free(definition->animation);
    definition->animation = animation;
    return NULL;
}

const char *tilemap_advance(Tilemap *map, double seconds)
{
    uint64_t nanos;
    if (map->automatic || !game_clock_duration(seconds, &nanos)) {
        return map->automatic ? "manual tile animation updates require automatic = false" : "invalid tile animation duration";
    }
    long double elapsed = map->elapsed + (long double)nanos;
    if (!isfinite(elapsed)) {
        return "tile animation clock exceeds the supported range";
    }
    map->elapsed = elapsed;
    return NULL;
}

static uint32_t animation_frame(TileAnimation *animation, long double elapsed)
{
    if (animation->sampled_tile && animation->sampled_at == elapsed) {
        return animation->sampled_tile;
    }
    size_t begin = 0, end = animation->count;
    long double now = fmodl(elapsed, animation->frames[end - 1].end);
    while (begin < end) {
        size_t halfway = begin + (end - begin) / 2;
        if (now >= animation->frames[halfway].end) {
            begin = halfway + 1;
        } else {
            end = halfway;
        }
    }
    animation->sampled_at = elapsed;
    animation->sampled_tile = animation->frames[begin].tile;
    return animation->sampled_tile;
}

bool tilemap_needs_sample(const Tilemap *map, const GameClock *clock)
{
    return map->automatic && map->draw_tick != clock->ticks;
}

static long double animation_time(const Tilemap *map, const GameClock *clock, bool pin)
{
    if (!map->automatic) {
        return map->elapsed;
    }
    if ((pin || map->animation_pinned) && map->draw_tick == clock->ticks) {
        return map->draw_time;
    }
    return game_clock_elapsed(clock, !map->unscaled);
}

const char *tilemap_frame_tile(Tilemap *map, int64_t tile, const GameClock *clock, uint32_t *result)
{
    const TileDefinition *definition = get_tile(map, tile);
    if (tile && !definition) {
        return "tile does not exist";
    }
    long double elapsed = animation_time(map, clock, true);
    if (map->automatic) {
        // Reuse a preceding draw, or pin this first query for subsequent passes.
        map->draw_tick = clock->ticks;
        map->draw_time = elapsed;
        map->animation_pinned = true;
    }
    *result = definition && definition->animation ? animation_frame(definition->animation, elapsed) : (uint32_t)tile;
    return NULL;
}

static void refresh_chunk(TileChunk *chunk)
{
    if (!chunk->dirty) {
        return;
    }
    size_t count = 0;
    for (size_t i = 0; i < CHUNK_AREA; ++i) {
        if (chunk->cells[i]) {
            chunk->occupied[count++] = (uint16_t)i;
        }
    }
    chunk->dirty = false;
}

static int compare_draw_cells(const void *left, const void *right)
{
    const TileDraw *a = left, *b = right;
    if (a->depth != b->depth) {
        return (a->depth > b->depth) - (a->depth < b->depth);
    }
    return (a->column > b->column) - (a->column < b->column);
}

static void cell_range(const Tilemap *map, Rect world, Vec2 origin, int range[4])
{
    double left = world.x - origin.x - map->overhang.x - map->tile_width;
    double top = world.y - origin.y - map->overhang.y - map->tile_height;
    double right = world.x + world.width - origin.x + map->overhang.x;
    double bottom = world.y + world.height - origin.y + map->overhang.y;
    Vec2 corners[] = {{left, top}, {right, top}, {left, bottom}, {right, bottom}};
    Vec2 minimum = fractional_cell(map, corners[0]);
    Vec2 maximum = minimum;
    for (size_t i = 1; i < sizeof corners / sizeof *corners; ++i) {
        Vec2 position = fractional_cell(map, corners[i]);
        minimum = (Vec2){fmin(minimum.x, position.x), fmin(minimum.y, position.y)};
        maximum = (Vec2){fmax(maximum.x, position.x), fmax(maximum.y, position.y)};
    }
    range[0] = (int)fmin(TILEMAP_COORDINATE_LIMIT, fmax(-TILEMAP_COORDINATE_LIMIT, floor(minimum.x)));
    range[1] = (int)fmin(TILEMAP_COORDINATE_LIMIT, fmax(-TILEMAP_COORDINATE_LIMIT, floor(minimum.y)));
    range[2] = (int)fmin(TILEMAP_COORDINATE_LIMIT, fmax(-TILEMAP_COORDINATE_LIMIT, ceil(maximum.x)));
    range[3] = (int)fmin(TILEMAP_COORDINATE_LIMIT, fmax(-TILEMAP_COORDINATE_LIMIT, ceil(maximum.y)));
}

static bool append_draw(Tilemap *map, const TileLayer *layer, const TileChunk *chunk, const int range[4],
                        int offset, uint32_t cell, TilePlacement placement)
{
    int x = chunk->x * CHUNK_SIDE + offset % CHUNK_SIDE;
    int y = chunk->y * CHUNK_SIDE + offset / CHUNK_SIDE;
    if (x < range[0] || x > range[2] || y < range[1] || y > range[3] || (placement.order && !placement.alpha)) {
        return true;
    }
    if (!placement.order) {
        placement.alpha = UINT8_MAX;
    }
    if (map->visible_count == TILEMAP_DRAW_LIMIT ||
        !reserve(&map->visible, &map->visible_capacity, map->visible_count + 1, sizeof *map->visible)) {
        return false;
    }
    int depth = map->projection == TILEMAP_ISOMETRIC ? x + y : map->upward ? -y : y;
    if (layer->ordered) {
        depth = placement.order ? (int)placement.order : INT32_MAX / 2 + y;
    }
    int column = map->leftward ? -x : x;
    map->visible[map->visible_count++] = (TileDraw){x, y, depth, column, cell, placement};
    return true;
}

// Only use this for right-down layers without explicit placement order.
// Count its visible cells by row, then use the same traversal to fill the
// reserved ranges from left to right, even across sparse chunk boundaries.
static void visit_rows(const TileLayer *layer, const int range[4], size_t first, size_t end,
                       size_t next[CHUNK_SIDE], TileDraw *output)
{
    for (size_t i = first; i < end; ++i) {
        TileChunk *chunk = layer->chunks[i];
        refresh_chunk(chunk);
        for (size_t j = 0; j < chunk->count; ++j) {
            int offset = chunk->occupied[j];
            int row = offset / CHUNK_SIDE;
            int x = chunk->x * CHUNK_SIDE + offset % CHUNK_SIDE;
            int y = chunk->y * CHUNK_SIDE + row;
            if (x < range[0] || x > range[2] || y < range[1] || y > range[3]) {
                continue;
            }
            size_t index = next[row]++;
            if (output) {
                output[index] = (TileDraw){x, y, y, x, chunk->cells[offset], {.alpha = UINT8_MAX}};
            }
        }
    }
}

static bool gather_rows(Tilemap *map, const TileLayer *layer, const int range[4], size_t first, size_t end)
{
    size_t next[CHUNK_SIDE] = {0};
    visit_rows(layer, range, first, end, next, NULL);
    size_t count = map->visible_count;
    for (size_t row = 0; row < CHUNK_SIDE; ++row) {
        size_t length = next[row];
        next[row] = count;
        count += length;
    }
    if (count == map->visible_count) {
        return true;
    }
    if (count > TILEMAP_DRAW_LIMIT || !reserve(&map->visible, &map->visible_capacity, count, sizeof *map->visible)) {
        return false;
    }
    visit_rows(layer, range, first, end, next, map->visible);
    map->visible_count = count;
    return true;
}

static const char *gather_cells(Tilemap *map, const TileLayer *layer, const int range[4], bool visual)
{
    int left = chunk_coordinate(range[0]), top = chunk_coordinate(range[1]);
    int right = chunk_coordinate(range[2]), bottom = chunk_coordinate(range[3]);
    bool rows = visual && map->projection == TILEMAP_ORTHOGONAL && !layer->ordered &&
                !map->leftward && !map->upward;
    map->visible_count = 0;
    for (size_t i = find_chunk(layer, left, top); i < layer->count && layer->chunks[i]->y <= bottom;) {
        TileChunk *chunk = layer->chunks[i];
        if (chunk->x < left || chunk->x > right) {
            i = find_chunk(layer, left, chunk->y + (chunk->x > right));
            continue;
        }
        if (rows) {
            size_t first = i;
            while (i < layer->count && layer->chunks[i]->y == chunk->y && layer->chunks[i]->x <= right) {
                ++i;
            }
            if (!gather_rows(map, layer, range, first, i)) {
                return "visible tile capacity exceeded";
            }
            continue;
        }
        ++i;
        refresh_chunk(chunk);
        for (size_t j = 0; j < chunk->count; ++j) {
            int offset = chunk->occupied[j];
            TilePlacement placement = visual && chunk->placements ? chunk->placements[offset] : (TilePlacement){0};
            if (!append_draw(map, layer, chunk, range, offset, chunk->cells[offset], placement)) {
                return "visible tile capacity exceeded";
            }
        }
        for (size_t j = 0; visual && j < chunk->overlay_count; ++j) {
            const TileOverlay *overlay = chunk->overlays + j;
            if (!append_draw(map, layer, chunk, range, overlay->offset, overlay->cell, overlay->placement)) {
                return "visible overlapping tile capacity exceeded";
            }
        }
    }
    if (visual && !rows && map->visible_count > 1) {
        qsort(map->visible, map->visible_count, sizeof *map->visible, compare_draw_cells);
    }
    return NULL;
}

static const char *draw_tile(const Tilemap *map, const TileDraw *draw, Graphics *graphics, Vec2 origin,
                             uint32_t tint, long double elapsed, Rect visible, bool normals, bool *drawn)
{
    const TileDefinition *tile = get_tile(map, draw->cell & TILEMAP_CELL_ID);
    if (tile->animation) {
        tile = get_tile(map, animation_frame(tile->animation, elapsed));
    }
    if (!tile->image) {
        *drawn = false;
        return NULL;
    }
    ImageView size = image_view(tile->image);
    Vec2 top = tilemap_to_world(map, (Vec2){draw->x, draw->y}, false);
    Vec2 center = {top.x + origin.x + tile->offset.x + draw->placement.offset_x,
                   top.y + origin.y + tile->offset.y + draw->placement.offset_y};
    double half_x = size.width * 0.5, half_y = size.height * 0.5;
    if (map->projection == TILEMAP_ORTHOGONAL) {
        center.x += half_x;
    }
    center.y += map->tile_height - half_y;
    bool diagonal = (draw->cell & TILEMAP_CELL_DIAGONAL) != 0;
    double x = diagonal ? half_y : half_x;
    double y = diagonal ? half_x : half_y;
    if (center.x + x <= visible.x || center.x - x >= visible.x + visible.width ||
        center.y + y <= visible.y || center.y - y >= visible.y + visible.height) {
        *drawn = false;
        return NULL;
    }
    double flip_x = draw->cell & TILEMAP_CELL_FLIP_X ? -1 : 1;
    double flip_y = draw->cell & TILEMAP_CELL_FLIP_Y ? -1 : 1;
    SpriteDraw options = {
        .position = center, .origin = {half_x, half_y}, .scale = diagonal ? (Vec2){flip_y, -flip_x} : (Vec2){flip_x, flip_y},
        .rotation = diagonal ? 90 : 0,
        .tint = (tint & UINT32_C(0xffffff00)) | (((tint & 255u) * draw->placement.alpha + 127u) / 255u),
    };
    Image *image = tile->image;
    if (normals) {
        Image *companion = map->sheets.data[tile->sheet].normals;
        options.normal = true;
        options.flat_normal = !companion;
        if (companion) {
            image = companion;
            options.has_region = true;
            options.region = (Rect){tile->source_x, tile->source_y, size.width, size.height};
        }
    }
    *drawn = true;
    return graphics_blit_image(graphics, image, &options);
}

static bool image_layer_range(double *first, double step, double minimum, double maximum, bool repeat, size_t *count)
{
    if (!repeat) {
        *count = *first < maximum && *first + step > minimum ? 1 : 0;
        return true;
    }
    double start = *first + floor((minimum - *first) / step) * step;
    double length = ceil((maximum - start) / step);
    if (!(length >= 0 && length <= (double)TILEMAP_DRAW_LIMIT)) {
        return false;
    }
    *first = start;
    *count = (size_t)length;
    return true;
}

static const char *draw_image_layer(const TileLayer *layer, Graphics *graphics, Vec2 origin,
                                    uint32_t tint, Rect visible, bool normals, size_t *drawn)
{
    ImageView size = image_view(layer->image);
    size_t columns, rows;
    if (!image_layer_range(&origin.x, size.width, visible.x, visible.x + visible.width, layer->repeat_x, &columns) ||
        !image_layer_range(&origin.y, size.height, visible.y, visible.y + visible.height, layer->repeat_y, &rows) ||
        (columns && rows > TILEMAP_DRAW_LIMIT / columns)) {
        return "visible image layer repetition limit exceeded";
    }
    if (!columns) {
        return NULL;
    }
    for (size_t y = 0; y < rows; ++y) {
        for (size_t x = 0; x < columns; ++x) {
            SpriteDraw options = {.position = {origin.x + (double)x * size.width, origin.y + (double)y * size.height},
                                  .scale = {1, 1}, .tint = tint, .normal = normals, .flat_normal = normals};
            const char *failure = graphics_blit_image(graphics, layer->image, &options);
            if (failure) {
                return failure;
            }
        }
    }
    *drawn += columns * rows;
    return NULL;
}

static Rect intersect_rect(Rect a, Rect b)
{
    double x = fmax(a.x, b.x), y = fmax(a.y, b.y);
    return (Rect){x, y, fmax(0, fmin(a.x + a.width, b.x + b.width) - x),
                        fmax(0, fmin(a.y + a.height, b.y + b.height) - y)};
}

static const char *draw_background_piece(Graphics *graphics, Image *image, Vec2 image_size, Rect crop,
                                         Vec2 scale, Vec2 origin, Rect visible)
{
    Rect display = {origin.x, origin.y, crop.width * scale.x, crop.height * scale.y};
    Rect dst = intersect_rect(display, visible);
    if (!dst.width || !dst.height) {
        return NULL;
    }
    double u0 = (crop.x + (dst.x - display.x) / scale.x) / image_size.x;
    double v0 = (crop.y + (dst.y - display.y) / scale.y) / image_size.y;
    double u1 = u0 + dst.width / (scale.x * image_size.x);
    double v1 = v0 + dst.height / (scale.y * image_size.y);
    TexturePoint a = {{dst.x, dst.y}, {u0, v0}, 1};
    TexturePoint b = {{dst.x + dst.width, dst.y}, {u1, v0}, 1};
    TexturePoint c = {{dst.x + dst.width, dst.y + dst.height}, {u1, v1}, 1};
    TexturePoint d = {{dst.x, dst.y + dst.height}, {u0, v1}, 1};
    TexturePoint quad[] = {a, b, c, a, c, d};
    TextureDraw options = {.mode = TEXTURE_PLAIN, .bounds = dst, .points = quad,
                           .count = sizeof quad / sizeof *quad, .tint = UINT32_MAX};
    return graphics_draw_texture(graphics, (TextureSource){.image = image}, (TextureSource){0}, &options);
}

static const char *draw_repeated_background(Graphics *graphics, const TileLevelInfo *level, Vec2 image_size,
                                            Rect crop, Rect bounds, Rect visible)
{
    Vec2 scale = level->background_scale;
    Vec2 step = {crop.width * scale.x, crop.height * scale.y};
    if (!(step.x > 0 && step.y > 0 && isfinite(step.x) && isfinite(step.y))) {
        return "invalid repeated background dimensions";
    }
    Vec2 start = {bounds.x + (bounds.width - step.x) * level->background_pivot.x,
                  bounds.y + (bounds.height - step.y) * level->background_pivot.y};
    bool full_x = crop.width == image_size.x, full_y = crop.height == image_size.y;
    // A cropped axis that covers the level stays within one period of the original image.
    if ((full_x || step.x >= bounds.width) && (full_y || step.y >= bounds.height)) {
        double offset_x = (visible.x - start.x) / scale.x;
        double offset_y = (visible.y - start.y) / scale.y;
        TextureDraw options = {.mode = TEXTURE_REPEAT, .bounds = visible, .tint = UINT32_MAX,
            .repeat_origin = {offset_x + crop.x, offset_y + crop.y},
            .parameters = {{(float)scale.x, (float)scale.y}}};
        return graphics_draw_texture(graphics, (TextureSource){.image = level->background_image},
                                     (TextureSource){0}, &options);
    }
    size_t columns, rows;
    if (!image_layer_range(&start.x, step.x, visible.x, visible.x + visible.width, true, &columns) ||
        !image_layer_range(&start.y, step.y, visible.y, visible.y + visible.height, true, &rows) ||
        (columns && rows > TILEMAP_DRAW_LIMIT / columns)) {
        return "visible background repetition limit exceeded";
    }
    for (size_t y = 0; y < rows; ++y) {
        for (size_t x = 0; x < columns; ++x) {
            Vec2 origin = {start.x + (double)x * step.x, start.y + (double)y * step.y};
            const char *failure = draw_background_piece(graphics, level->background_image, image_size, crop, scale, origin, visible);
            if (failure) {
                return failure;
            }
        }
    }
    return NULL;
}

static const char *draw_level_background(const Tilemap *map, Graphics *graphics, Vec2 position, Rect visible)
{
    const TileLevelInfo *level = &map->level;
    if (!level->has_background_color && !level->background_image) {
        return NULL;
    }
    Vec2 size = tilemap_pixel_size(map);
    Rect bounds = size.x > 0 && size.y > 0 ? (Rect){position.x, position.y, size.x, size.y} : visible;
    Rect clip = intersect_rect(bounds, visible);
    if (!clip.width || !clip.height) {
        return NULL;
    }
    const char *failure = level->has_background_color ? draw_rect(graphics, clip, true, 0, level->background_color) : NULL;
    if (failure || !level->background_image) {
        return failure;
    }
    ImageView image = image_view(level->background_image);
    Vec2 image_size = {image.width, image.height};
    Rect crop = intersect_rect(level->background_crop, (Rect){0, 0, image_size.x, image_size.y});
    if (!crop.width || !crop.height) {
        return NULL;
    }
    if (text_equal(level->background_mode, text_from_cstr("Repeat"))) {
        return draw_repeated_background(graphics, level, image_size, crop, bounds, clip);
    }
    Vec2 scale = level->background_scale;
    Vec2 origin = {position.x + level->background_position.x + (crop.x - level->background_crop.x) * scale.x,
                   position.y + level->background_position.y + (crop.y - level->background_crop.y) * scale.y};
    return draw_background_piece(graphics, level->background_image, image_size, crop, scale, origin, clip);
}

const char *tilemap_draw_background(const Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "tilemap drawing requires a window or canvas target";
    }
    if (!isfinite(position.x) || !isfinite(position.y)) {
        return "invalid tilemap drawing position";
    }
    return draw_level_background(map, graphics, position, camera_world_bounds(camera, size));
}

const char *tilemap_draw(Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position, int64_t layer,
                         bool background, bool normals, const GameClock *clock)
{
    Vec2 size;
    size_t begin, end;
    if (!graphics_target_size(graphics, &size)) {
        return "tilemap drawing requires a window or canvas target";
    }
    if (!layer_selection(map, layer, &begin, &end) || !isfinite(position.x) || !isfinite(position.y)) {
        return "invalid tilemap layer or drawing position";
    }
    Rect visible = camera_world_bounds(camera, size);
    if (background) {
        const char *failure = draw_level_background(map, graphics, position, visible);
        if (failure) {
            return failure;
        }
    }
    Vec2 center = camera ? camera_screen_to_world(camera, (Vec2){size.x * 0.5, size.y * 0.5}) : (Vec2){0, 0};
    // Queries and paired passes must agree even across a frame deadline.
    bool same_frame = map->draw_tick == clock->ticks;
    long double elapsed = animation_time(map, clock, normals || map->normal_sheets);
    size_t drawn = 0;
    for (size_t i = begin; i < end; ++i) {
        const TileLayer *item = map->layers + i;
        if (!item->info.visible || item->info.opacity <= 0) {
            continue;
        }
        Vec2 origin = layer_origin(map, item, position, camera ? &center : NULL);
        if (!isfinite(origin.x) || !isfinite(origin.y)) {
            return "tilemap layer drawing position is outside the supported range";
        }
        uint32_t alpha = (uint32_t)lround(item->info.opacity * (item->tint & 255u));
        uint32_t tint = ((normals ? UINT32_MAX : item->tint) & UINT32_C(0xffffff00)) | alpha;
        if (!alpha) {
            continue;
        }
        if (item->image) {
            const char *failure = draw_image_layer(item, graphics, origin, tint, visible, normals, &drawn);
            if (failure) {
                return failure;
            }
        }
        int range[4];
        cell_range(map, visible, origin, range);
        const char *failure = gather_cells(map, item, range, true);
        if (failure) {
            return failure;
        }
        for (size_t j = 0; j < map->visible_count; ++j) {
            bool submitted;
            failure = draw_tile(map, map->visible + j, graphics, origin, tint, elapsed, visible, normals, &submitted);
            if (failure) {
                return failure;
            }
            drawn += submitted;
        }
    }
    map->draw_time = elapsed;
    map->draw_tick = clock->ticks;
    map->animation_pinned = normals || (same_frame && map->animation_pinned);
    map->drawn = drawn;
    return NULL;
}

size_t tilemap_drawn(const Tilemap *map)
{
    return map->drawn;
}

const char *tilemap_validate_collision_polygon(const Vec2 *points, size_t count)
{
    PolygonContour contour;
    if (polygon_contour(points, count, DBL_MAX, &contour) != POLYGON_OK) {
        return "tile collision must form a simple polygon with nonzero area in world coordinates";
    }
    return NULL;
}

static const char *visit_cell_collision(const Tilemap *map, uint32_t cell, int x, int y, Vec2 origin,
                                        TilePolygonVisitor visit, void *context)
{
    const Vec2 *polygon;
    size_t count;
    for (size_t k = 0; (count = tilemap_collision_polygon(map, cell, k, &polygon)) != 0; ++k) {
        Vec2 points[TILEMAP_COLLISION_POINTS];
        for (size_t p = 0; p < count; ++p) {
            Vec2 point = tilemap_transform_cell_point(cell, polygon[p]);
            Vec2 world = tilemap_to_world(map, (Vec2){x + point.x, y + point.y}, false);
            points[p] = (Vec2){world.x + origin.x, world.y + origin.y};
        }
        const char *failure = visit(context, points, count);
        if (failure) return failure;
    }
    return NULL;
}

typedef struct {
    const Tilemap *map;
    const TileLayer *layer;
    RayChunk recent[2];
    Vec2 start, finish;
    int64_t previous_x, previous_y;
    size_t remaining;
    bool blocked;
    const char *failure;
} TileSight;

static const char *test_sight(void *context, const Vec2 *points, size_t count)
{
    TileSight *line = context;
    const char *failure = tilemap_validate_collision_polygon(points, count);
    if (failure) return failure;
    if (polygon_intersects_segment(points, count, line->start, line->finish)) line->blocked = true;
    return NULL;
}

// A neighboring cell can be a candidate even when the segment misses
// its bounds. Only report malformed data in cells the segment touches.
static bool sight_touches_cell(const TileSight *line, int x, int y)
{
    Vec2 corners[] = {{x, y}, {x + 1, y}, {x + 1, y + 1}, {x, y + 1}};
    Vec2 offset = line->layer->info.offset;
    for (size_t i = 0; i < 4; ++i) {
        Vec2 world = tilemap_to_world(line->map, corners[i], false);
        corners[i] = (Vec2){world.x + offset.x, world.y + offset.y};
    }
    return polygon_intersects_segment(corners, 4, line->start, line->finish);
}

// Use the same projection and offset as the collision vertices. Transforms
// keep them inside the cell, and equality can still be a blocking touch.
static bool sight_outside_cell(const TileSight *line, int x, int y)
{
    const Tilemap *map = line->map;
    Vec2 offset = line->layer->info.offset;
    Vec2 low = tilemap_to_world(map, (Vec2){x, y}, false);
    Vec2 high = tilemap_to_world(map, (Vec2){x + 1, y + 1}, false);
    if (map->projection == TILEMAP_ISOMETRIC) {
        low.x = tilemap_to_world(map, (Vec2){x, y + 1}, false).x;
        high.x = tilemap_to_world(map, (Vec2){x + 1, y}, false).x;
    }
    low = (Vec2){low.x + offset.x, low.y + offset.y};
    high = (Vec2){high.x + offset.x, high.y + offset.y};
    Vec2 a = line->start, b = line->finish;
    if ((a.y < low.y && b.y < low.y) || (a.y > high.y && b.y > high.y) ||
        (a.x < low.x && b.x < low.x) || (a.x > high.x && b.x > high.x)) return true;
    if (a.x == b.x || a.y == b.y) return false;
    if (a.x >= low.x && a.x <= high.x && a.y >= low.y && a.y <= high.y) return false;
    return polygon_box_outside_line(a, b, low, high);
}

static bool sight_vertex(void *context, int64_t x, int64_t y, double fraction)
{
    (void)fraction;
    TileSight *line = context;
    if (!line->remaining) {
        line->failure = "tilemap ray exceeds the number of cells that can be traversed";
        return false;
    }
    --line->remaining;
    // Search the four cells sharing this vertex. Skip cells already tested
    // at the preceding vertex. Only a world-space intersection can block.
    for (int64_t row = y - 1; row <= y; ++row) {
        for (int64_t col = x - 1; col <= x; ++col) {
            if (col <= line->previous_x && col >= line->previous_x - 1 &&
                row <= line->previous_y && row >= line->previous_y - 1) continue;
            if (!tilemap_in_bounds(line->map, col, row)) continue;
            uint32_t cell = cached_cell(line->layer, line->recent, (int)col, (int)row);
            if (!cell) continue;
            const TileDefinition *tile = get_tile(line->map, cell & TILEMAP_CELL_ID);
            if (!tile || !tile->collision_count || sight_outside_cell(line, (int)col, (int)row)) continue;
            line->failure = visit_cell_collision(line->map, cell, (int)col, (int)row, line->layer->info.offset,
                                                 test_sight, line);
            if (line->failure && !sight_touches_cell(line, (int)col, (int)row)) line->failure = NULL;
            if (line->failure || line->blocked) return false;
        }
    }
    line->previous_x = x;
    line->previous_y = y;
    return true;
}

static Vec2 sight_vertex_grid(const Tilemap *map, Vec2 point, Vec2 offset)
{
    // Rounding the inverse projection can put an exact touch on either
    // side of an edge. Traverse regions centered on vertices instead.
    Vec2 tile = fractional_cell(map, (Vec2){point.x - offset.x, point.y - offset.y});
    return (Vec2){tile.x + 0.5, tile.y + 0.5};
}

const char *tilemap_line_clear(const Tilemap *map, int64_t layer, Vec2 start, Vec2 finish, bool *clear)
{
    size_t begin, end;
    if (!layer_selection(map, layer, &begin, &end)) return "tilemap layer does not exist";
    if (!isfinite(start.x) || !isfinite(start.y) || !isfinite(finish.x) || !isfinite(finish.y)) {
        return "start and finish must be finite";
    }
    for (size_t i = begin; i < end; ++i) {
        const TileLayer *item = &map->layers[i];
        if (!item->count) continue;
        TileSight line = {.map = map, .layer = item, .start = start, .finish = finish,
                          .previous_x = INT64_MAX, .remaining = 8 * TILEMAP_COORDINATE_LIMIT,
                          .recent = {{.x = TILEMAP_COORDINATE_LIMIT}, {.x = TILEMAP_COORDINATE_LIMIT}}};
        Vec2 a = sight_vertex_grid(map, start, item->info.offset);
        Vec2 b = sight_vertex_grid(map, finish, item->info.offset);
        const char *failure = grid_traverse(a, b, sight_vertex, &line);
        if (failure || line.failure) return failure ? failure : line.failure;
        if (line.blocked) {
            *clear = false;
            return NULL;
        }
    }
    *clear = true;
    return NULL;
}

static const char *visit_layer_collision(Tilemap *map, const TileLayer *item, const int range[4], Vec2 origin,
                                         TilePolygonVisitor visit, void *context)
{
    const char *failure = gather_cells(map, item, range, false);
    if (failure) {
        return failure;
    }
    for (size_t j = 0; j < map->visible_count; ++j) {
        const TileDraw *cell = map->visible + j;
        failure = visit_cell_collision(map, cell->cell, cell->x, cell->y, origin, visit, context);
        if (failure) return failure;
    }
    return NULL;
}

const char *tilemap_visit_collision(Tilemap *map, int64_t layer, Rect cells, Vec2 position,
                                    TilePolygonVisitor visit, void *context)
{
    size_t begin, end;
    CellRect area;
    if (!layer_selection(map, layer, &begin, &end)) {
        return "tilemap layer does not exist";
    }
    if (!cell_rect(map, cells, &area)) {
        return "cells must be an in-bounds rectangle of whole cells with positive width and height";
    }
    if (!isfinite(position.x) || !isfinite(position.y)) {
        return "position must be finite";
    }
    int range[] = {area.left, area.top, area.right - 1, area.bottom - 1};
    for (size_t i = begin; i < end; ++i) {
        const TileLayer *item = map->layers + i;
        Vec2 origin = layer_origin(map, item, position, NULL);
        if (!isfinite(origin.x) || !isfinite(origin.y)) {
            return "tilemap layer position is outside the supported range";
        }
        const char *failure = visit_layer_collision(map, item, range, origin, visit, context);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

typedef struct {
    Graphics *graphics;
    uint32_t color;
} CollisionOutline;

static const char *draw_collision_outline(void *context, const Vec2 *points, size_t count)
{
    CollisionOutline *outline = context;
    return draw_outline(outline->graphics, points, count, outline->color);
}

const char *tilemap_draw_collision(Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position,
                                   int64_t layer, uint32_t color)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "collision drawing requires a window or canvas target";
    }
    size_t begin, end;
    if (!layer_selection(map, layer, &begin, &end) || !isfinite(position.x) || !isfinite(position.y)) {
        return "invalid tilemap layer or drawing position";
    }
    Rect visible = camera_world_bounds(camera, size);
    for (size_t i = begin; i < end; ++i) {
        const TileLayer *item = map->layers + i;
        Vec2 origin = {position.x + item->info.offset.x, position.y + item->info.offset.y};
        if (!isfinite(origin.x) || !isfinite(origin.y)) {
            return "tilemap layer drawing position is outside the supported range";
        }
        int range[4];
        cell_range(map, visible, origin, range);
        CollisionOutline outline = {graphics, color};
        const char *failure = visit_layer_collision(map, item, range, origin, draw_collision_outline, &outline);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}
