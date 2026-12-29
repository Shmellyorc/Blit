#ifndef BLIT_TILE_NAVIGATION_H
#define BLIT_TILE_NAVIGATION_H

#include "pathfinding.h"
#include "tile_import.h"

typedef enum {
    TILE_NAVIGATION_NEVER, TILE_NAVIGATION_OCCUPIED, TILE_NAVIGATION_EMPTY,
    TILE_NAVIGATION_SOLID, TILE_NAVIGATION_BLOCK_COUNT,
} TileNavigationBlock;

const char *tile_navigation_build(TileImport *io, const Tilemap *map, Value rules, Value area,
                                  bool diagonals, PathCorners corners, PathGrid **result);
const char *tile_navigation_update(TileImport *io, PathGrid *grid, const Tilemap *map, Value rules,
                                   Value region, uint32_t tile);

#endif
