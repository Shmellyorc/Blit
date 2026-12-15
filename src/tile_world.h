#ifndef BLIT_TILE_WORLD_H
#define BLIT_TILE_WORLD_H

#include "tile_import.h"

typedef struct TileWorld TileWorld;

typedef struct {
    Text id, identifier, iid, world_identifier, world_iid;
    Text file, external, background_path, properties;
    Vec2 position, size;
    int64_t uid, depth;
    uint32_t background_color;
    bool has_background_color;
    bool infer_neighbors;
    size_t group, ordinal;
    const TileNeighbor *neighbors;
    size_t neighbor_count;
} TileWorldLevel;

typedef struct {
    Text id, iid, direction;
    int64_t uid;
    size_t index;
} TileWorldLink;

void tile_world_destroy(TileWorld *world);
const char *tile_world_open(TileImport *io, Text path, TileWorld **result);
const TileWorldLevel *tile_world_levels(const TileWorld *world, size_t *count);
TileImportFormat tile_world_format(const TileWorld *world);
const char *tile_world_select(const TileWorld *world, Value selector, size_t *index);
const char *tile_world_details(TileImport *io, const TileWorld *world, size_t index, TileWorldLevel *level,
                               Value *storage, Value *properties);
const char *tile_world_neighbors(const TileWorld *world, size_t index, TileWorldLink **links, size_t *count);
const char *tile_world_load_level(TileImport *io, const TileWorld *world, size_t index,
                                 bool automatic, bool unscaled, Tilemap **result);

#endif
