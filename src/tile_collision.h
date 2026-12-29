#ifndef BLIT_TILE_COLLISION_H
#define BLIT_TILE_COLLISION_H

#include "tile_import.h"

const char *tile_collision_shapes(TileImport *io, Tilemap *map, int64_t layer, Rect cells, Vec2 position, Value *result);
void tile_collision_destroy(TileCollision *collision);
const char *tile_collision_create(TileImport *io, Value map, Value world, uint64_t layer_id,
                                  Vec2 position, Value material, Value values, Value *result);
const char *tile_collision_update(TileImport *io, Value owner, Value cell);

#endif
