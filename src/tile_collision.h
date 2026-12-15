#ifndef BLIT_TILE_COLLISION_H
#define BLIT_TILE_COLLISION_H

#include "tile_import.h"

void tile_collision_destroy(TileCollision *collision);
const char *tile_collision_create(TileImport *io, Value map, Value world, uint64_t layer_id,
                                  Vec2 position, Value material, Value values, Value *result);
const char *tile_collision_update(TileImport *io, Value owner, Value cell);

#endif
