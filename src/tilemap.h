#ifndef BLIT_TILEMAP_H
#define BLIT_TILEMAP_H

#include "camera.h"
#include "graphics.h"
#include "image.h"

typedef struct Tilemap Tilemap;
typedef enum { TILEMAP_ORTHOGONAL, TILEMAP_ISOMETRIC } TilemapProjection;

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
    uint32_t order;
    uint16_t offset_x;
    uint16_t offset_y;
    uint8_t alpha;
} TilePlacement;

bool tilemap_projection(Text name, TilemapProjection *projection);
const char *tilemap_create(int64_t width, int64_t height, int64_t tile_width, int64_t tile_height,
                           TilemapProjection projection, bool automatic, bool unscaled, Tilemap **result);
void tilemap_destroy(Tilemap *map);
Vec2 tilemap_size(const Tilemap *map);
Vec2 tilemap_tile_size(const Tilemap *map);
bool tilemap_in_bounds(const Tilemap *map, int64_t x, int64_t y);
size_t tilemap_layer_count(const Tilemap *map);
size_t tilemap_tile_count(const Tilemap *map);
void tilemap_set_origin(Tilemap *map, Vec2 origin);
void tilemap_set_orthogonal_order(Tilemap *map, bool leftward, bool upward);
const char *tilemap_add_layer(Tilemap *map, TileLayerInfo info, int64_t *layer);
const char *tilemap_get_layer(const Tilemap *map, int64_t layer, TileLayerInfo *info);
const char *tilemap_set_layer(Tilemap *map, int64_t layer, TileLayerInfo info);
void tilemap_set_layer_tint(Tilemap *map, int64_t layer, uint32_t tint);
const char *tilemap_set_layer_image(Tilemap *map, int64_t layer, const Image *image, bool repeat_x, bool repeat_y);
const char *tilemap_add_tileset(Tilemap *map, const Image *sheet, TilesetLayout layout, int64_t *first);
const char *tilemap_add_tileset_count(Tilemap *map, const Image *sheet, TilesetLayout layout,
                                      size_t requested, int64_t *first);
const char *tilemap_add_tile(Tilemap *map, const Image *image, Vec2 offset, bool solid, int64_t *id);
const char *tilemap_set_cell(Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t cell);
const char *tilemap_insert_visual_cell(Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t cell,
                                       TilePlacement placement);
const char *tilemap_get_cell(const Tilemap *map, int64_t layer, int64_t x, int64_t y, uint32_t *cell);
bool tilemap_pack_cell(int64_t tile, bool flip_x, bool flip_y, int64_t rotation, uint32_t *cell);
Vec2 tilemap_to_world(const Tilemap *map, Vec2 tile, bool center);
Vec2 tilemap_from_world(const Tilemap *map, Vec2 world);
const char *tilemap_set_collision(Tilemap *map, int64_t tile, const Rect *bounds);
const char *tilemap_set_collision_polygon(Tilemap *map, int64_t tile, const Vec2 *points, size_t count);
const char *tilemap_add_collision_polygon(Tilemap *map, int64_t tile, const Vec2 *points, size_t count);
const char *tilemap_solid(const Tilemap *map, int64_t layer, int64_t x, int64_t y, bool *result);
const char *tilemap_hit(const Tilemap *map, int64_t layer, Vec2 world, bool *result);
const char *tilemap_properties(const Tilemap *map, int64_t layer, int64_t tile, Text *json);
const char *tilemap_set_properties(Tilemap *map, int64_t layer, int64_t tile, Text json);
const char *tilemap_layer_data(const Tilemap *map, int64_t layer, Text *json);
const char *tilemap_set_layer_data(Tilemap *map, int64_t layer, Text json);
const char *tilemap_animate(Tilemap *map, int64_t tile, const TileFrame *frames, size_t count);
const char *tilemap_advance(Tilemap *map, double seconds);
const char *tilemap_draw(Tilemap *map, Graphics *graphics, const CameraTransform *camera, Vec2 position, int64_t layer,
                         long double scaled, long double unscaled);
size_t tilemap_drawn(const Tilemap *map);

#endif
