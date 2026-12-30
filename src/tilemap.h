#ifndef BLIT_TILEMAP_H
#define BLIT_TILEMAP_H

#include "camera.h"
#include "game_clock.h"
#include "graphics.h"
#include "image.h"

typedef struct Tilemap Tilemap;
enum { TILEMAP_CHUNK_SIDE = 32, TILEMAP_COLLISION_POINTS = 128, TILEMAP_COORDINATE_LIMIT = 1048576 };
typedef enum { TILEMAP_ORTHOGONAL, TILEMAP_ISOMETRIC, TILEMAP_PROJECTION_COUNT } TilemapProjection;
typedef enum { TILE_IMPORT_AUTO, TILE_IMPORT_LDTK, TILE_IMPORT_TILED, TILE_IMPORT_FORMAT_COUNT } TileImportFormat;

#define TILEMAP_CELL_ID UINT32_C(0x0fffffff)
#define TILEMAP_CELL_FLIP_X UINT32_C(0x80000000)
#define TILEMAP_CELL_FLIP_Y UINT32_C(0x40000000)
#define TILEMAP_CELL_DIAGONAL UINT32_C(0x20000000)

typedef struct {
    Text name;
    Vec2 offset;
    double opacity;
    bool visible;
} TileLayerInfo;

typedef enum {
    TILE_LAYER_TILES, TILE_LAYER_AUTO_TILES, TILE_LAYER_INT_GRID, TILE_LAYER_ENTITIES, TILE_LAYER_IMAGE,
    TILE_LAYER_GROUP, TILE_LAYER_KIND_COUNT,
} TileLayerKind;

typedef enum {
    TILE_ENTITY_ENTITY, TILE_ENTITY_RECTANGLE, TILE_ENTITY_ELLIPSE, TILE_ENTITY_POINT,
    TILE_ENTITY_POLYGON, TILE_ENTITY_POLYLINE, TILE_ENTITY_TILE, TILE_ENTITY_TEXT, TILE_ENTITY_KIND_COUNT,
} TileEntityKind;

typedef struct {
    Text iid;
    Text image_path;
    int64_t id;
    int64_t definition_uid;
    Vec2 size;
    Vec2 cell_size;
    Vec2 parallax;
    TileLayerKind kind;
} TileLayerSource;

typedef struct {
    Text identifier;
    Text iid;
    Text name;
    Text external_path;
    Text source_path;
    Text background_path;
    Text background_mode;
    Vec2 pixel_size;
    Vec2 world_position;
    Vec2 parallax_origin;
    Vec2 background_position;
    Vec2 background_scale;
    Vec2 background_pivot;
    Rect background_crop;
    Image *background_image;
    TileImportFormat format;
    int64_t uid;
    int64_t world_depth;
    uint32_t background_color;
    bool has_background_color;
} TileLevelInfo;

typedef struct {
    Text iid;
    Text direction;
    int64_t uid;
} TileNeighbor;

typedef struct {
    uint32_t tile;
    uint64_t duration;
} TileFrame;

typedef struct {
    int width;
    int height;
    int margin;
    int spacing;
    Vec2 offset;
} TilesetLayout;

typedef struct {
    uint32_t local, native;
} TileTilesetEntry;

typedef struct {
    Text name;
    Text source_path;
    Text image_path;
    Vec2 image_size;
    Vec2 object_pivot;
    TilesetLayout layout;
    int64_t uid, first_gid, first_tile;
    size_t count;
    const TileTilesetEntry *entries;
} TileTilesetInfo;

typedef struct {
    uint32_t order;
    uint16_t offset_x;
    uint16_t offset_y;
    uint8_t alpha;
} TilePlacement;

typedef struct {
    int x, y;
    const uint32_t *cells;
} TileChunkView;

const char *tilemap_create(int64_t width, int64_t height, int64_t tile_width, int64_t tile_height,
                           TilemapProjection projection, bool automatic, bool unscaled, Tilemap **result);
void tilemap_destroy(Tilemap *map);
Vec2 tilemap_size(const Tilemap *map);
Vec2 tilemap_tile_size(const Tilemap *map);
Vec2 tilemap_pixel_size(const Tilemap *map);
Vec2 tilemap_extent_pixels(int64_t width, int64_t height, int64_t tile_width, int64_t tile_height,
                           TilemapProjection projection);
TilemapProjection tilemap_projection(const Tilemap *map);
const TileLevelInfo *tilemap_level_info(const Tilemap *map);
/* The map takes ownership of the background image on success. */
const char *tilemap_set_level_info(Tilemap *map, TileLevelInfo info);
void tilemap_place_level(Tilemap *map, Vec2 position, int64_t depth);
const TileNeighbor *tilemap_neighbors(const Tilemap *map, size_t *count);
const char *tilemap_add_neighbor(Tilemap *map, TileNeighbor neighbor);
const TileTilesetInfo *tilemap_tilesets(const Tilemap *map, size_t *count);
const char *tilemap_record_tileset(Tilemap *map, TileTilesetInfo tileset);
const TileTilesetInfo *tilemap_tileset_for_gid(const Tilemap *map, uint32_t gid);
uint32_t tilemap_tile_for_gid(const TileTilesetInfo *set, uint32_t gid);
bool tilemap_in_bounds(const Tilemap *map, int64_t x, int64_t y);
size_t tilemap_layer_count(const Tilemap *map);
int64_t tilemap_layer_index(const Tilemap *map, Text name);
uint64_t tilemap_layer_id(const Tilemap *map, int64_t layer);
int64_t tilemap_layer_from_id(const Tilemap *map, uint64_t id);
size_t tilemap_tile_count(const Tilemap *map);
void tilemap_set_origin(Tilemap *map, Vec2 origin);
void tilemap_set_orthogonal_order(Tilemap *map, bool leftward, bool upward);
const char *tilemap_add_layer(Tilemap *map, TileLayerInfo info, int64_t *layer);
const char *tilemap_get_layer(const Tilemap *map, int64_t layer, TileLayerInfo *info);
const TileLayerSource *tilemap_layer_source(const Tilemap *map, int64_t layer);
const char *tilemap_set_layer_source(Tilemap *map, int64_t layer, TileLayerSource source);
const char *tilemap_set_layer(Tilemap *map, int64_t layer, TileLayerInfo info);
const char *tilemap_remove_layer(Tilemap *map, int64_t layer);
const char *tilemap_move_layer(Tilemap *map, int64_t layer, int64_t position);
void tilemap_set_layer_tint(Tilemap *map, int64_t layer, uint32_t tint);
uint32_t tilemap_layer_tint(const Tilemap *map, int64_t layer);
const char *tilemap_set_layer_image(Tilemap *map, int64_t layer, const Image *image, bool repeat_x, bool repeat_y);
const char *tilemap_add_tileset(Tilemap *map, const Image *sheet, TilesetLayout layout, int64_t *first);
const char *tilemap_add_tileset_count(Tilemap *map, const Image *sheet, TilesetLayout layout,
                                      size_t requested, int64_t *first);
const char *tilemap_set_normals(Tilemap *map, int64_t first_tile, const Image *sheet);
const char *tilemap_add_tile(Tilemap *map, const Image *image, Vec2 offset, bool solid, int64_t *id);
const char *tilemap_set_cell(Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t cell);
const char *tilemap_fill(Tilemap *map, int64_t layer, Rect area, uint32_t cell);
const char *tilemap_clear(Tilemap *map, int64_t layer, const Rect *area);
const char *tilemap_resize(Tilemap *map, int64_t width, int64_t height);
const char *tilemap_dirty_region(Tilemap *map, int64_t layer, bool reset, Rect *result);
void tilemap_reset_dirty(Tilemap *map);
const char *tilemap_insert_visual_cell(Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t cell,
                                       TilePlacement placement);
const char *tilemap_get_cell(const Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t *cell);
bool tilemap_pack_cell(int64_t tile, bool flip_x, bool flip_y, int64_t rotation, uint32_t *cell);
typedef struct {
    Vec2 cell;
    uint32_t tile;
    double fraction;
} TileRayHit;

const char *tilemap_validate_collision_polygon(const Vec2 *points, size_t count);
const char *tilemap_line_clear(const Tilemap *map, int64_t layer, Vec2 start, Vec2 finish, bool *clear);
const char *tilemap_raycast(const Tilemap *map, int64_t layer, Vec2 start, Vec2 finish, TileRayHit *hit);
Vec2 tilemap_transform_cell_point(uint32_t cell, Vec2 point);
Vec2 tilemap_to_world(const Tilemap *map, Vec2 tile, bool center);
Vec2 tilemap_from_world(const Tilemap *map, Vec2 point, Vec2 origin, const CameraTransform *camera);
const char *tilemap_layer_origin(const Tilemap *map, int64_t layer, Vec2 position, const Vec2 *center, Vec2 *origin);
const char *tilemap_set_collision(Tilemap *map, int64_t tile, const Rect *bounds);
const char *tilemap_set_collision_polygon(Tilemap *map, int64_t tile, const Vec2 *points, size_t count);
const char *tilemap_add_collision_polygon(Tilemap *map, int64_t tile, const Vec2 *points, size_t count);
size_t tilemap_chunk_count(const Tilemap *map, int64_t layer);
TileChunkView tilemap_chunk_at(const Tilemap *map, int64_t layer, size_t index);
TileChunkView tilemap_chunk_for_cell(const Tilemap *map, int64_t layer, int x, int y);
size_t tilemap_collision_polygon(const Tilemap *map, uint32_t cell, size_t index, const Vec2 **points);
const char *tilemap_solid(const Tilemap *map, int64_t layer, int64_t x, int64_t y, bool *result);
const char *tilemap_hit(const Tilemap *map, int64_t layer, Vec2 world, bool *result);
const char *tilemap_properties(const Tilemap *map, int64_t layer, int64_t tile, Text *json);
const char *tilemap_set_properties(Tilemap *map, int64_t layer, int64_t tile, Text json);
const char *tilemap_layer_data(const Tilemap *map, int64_t layer, Text *json);
const char *tilemap_set_layer_data(Tilemap *map, int64_t layer, Text json);
const char *tilemap_animate(Tilemap *map, int64_t tile, const TileFrame *frames, size_t count);
const char *tilemap_advance(Tilemap *map, double seconds);
bool tilemap_needs_sample(const Tilemap *map, const GameClock *clock);
const char *tilemap_frame_tile(Tilemap *map, int64_t tile, const GameClock *clock, uint32_t *result);
const char *tilemap_draw(Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position, int64_t layer,
                         bool background, bool normals, const GameClock *clock);
const char *tilemap_draw_background(const Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position);
typedef const char *(*TilePolygonVisitor)(void *context, const Vec2 *points, size_t count);
const char *tilemap_visit_collision(Tilemap *map, int64_t layer, Rect cells, Vec2 position,
                                    TilePolygonVisitor visit, void *context);
const char *tilemap_draw_collision(Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position,
                                   int64_t layer, uint32_t color);
size_t tilemap_drawn(const Tilemap *map);

#endif
