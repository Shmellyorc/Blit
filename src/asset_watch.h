#ifndef BLIT_ASSET_WATCH_H
#define BLIT_ASSET_WATCH_H

#include "heap.h"
#include "preload.h"

typedef struct AssetWatch AssetWatch;

typedef struct {
    AssetWatch *items;
    size_t count, capacity, next_item;
    uint64_t next_scan, last_ticket;
    size_t pending_count;
    PreloadBatch *pending;
} AssetWatches;

typedef struct {
    const char *path;
    const char *error;
    bool pending;
    uint64_t reloads;
} AssetWatchInfo;

// Takes ownership of path on success.
const char *asset_watch_add(AssetWatches *watches, const Vfs *vfs, Heap *heap, Value value, char *path,
                            bool *file_error);
bool asset_watch_remove(AssetWatches *watches, Value value);
bool asset_watch_info(const AssetWatches *watches, Value value, AssetWatchInfo *info);
void asset_watch_defer(AssetWatches *watches);
void asset_watch_poll(AssetWatches *watches, const Vfs *vfs, Heap *heap, ImageCache *images, SoundCache *sounds,
                      PreloadService **worker, uint64_t now, bool synchronous);
void asset_watches_destroy(AssetWatches *watches);

#endif
