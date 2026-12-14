#ifndef BLIT_TILE_IMPORT_H
#define BLIT_TILE_IMPORT_H

#include "heap.h"
#include "tilemap.h"
#include "vfs.h"

typedef enum { TILE_IMPORT_AUTO, TILE_IMPORT_LDTK, TILE_IMPORT_TILED, TILE_IMPORT_FORMAT_COUNT } TileImportFormat;

typedef struct {
    Heap *heap;
    const Vfs *vfs;
    ImageCache *images;
    uint64_t frame;
    AllocationSite site;
    char error[512];
} TileImport;

const char *tile_import_load(TileImport *importer, Text source, TileImportFormat format, Text level,
                              bool automatic, bool unscaled, Tilemap **result);

#endif
