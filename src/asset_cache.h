#ifndef BLIT_ASSET_CACHE_H
#define BLIT_ASSET_CACHE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>

#define ASSET_CACHE_IDLE_NS UINT64_C(15000000000)

struct SDL_Mutex;
typedef _Atomic(struct SDL_Mutex *) AssetCacheLock;

// The game thread owns the batch reference that keeps an acquired
// mutex alive, even if the loader detaches it before unlock.
struct SDL_Mutex *asset_cache_lock(const AssetCacheLock *slot);
void asset_cache_unlock(struct SDL_Mutex *lock);

typedef struct AssetCache AssetCache;
typedef struct AssetIdle AssetIdle;

struct AssetIdle {
    AssetCache *cache;
    AssetIdle *older;
    AssetIdle *newer;
    void *backing;
    void (*destroy)(void *);
    uint64_t deadline;
    size_t bytes;
};

struct AssetCache {
    // Shares the active image batch's recursive mutex across all idle types.
    AssetCacheLock lock;
    AssetIdle *oldest;
    AssetIdle *newest;
    size_t bytes;
    size_t count;
    uint64_t now;
    bool virtual_time;
    bool closed;
};

// Only backings with zero resource references can enter the idle list.
bool asset_cache_keep(AssetCache *cache, AssetIdle *idle, size_t bytes,
                      void *backing, void (*destroy)(void *));
// Requires the sharing lock or single-threaded execution. Does not evict.
bool asset_cache_reusable(const AssetCache *cache, const AssetIdle *idle);
void asset_cache_reactivate(AssetIdle *idle);
void asset_cache_collect(AssetCache *cache, uint64_t now);
void asset_cache_collect_now(AssetCache *cache);
uint64_t asset_cache_deadline(const AssetCache *cache);
void asset_cache_close(AssetCache *cache);

#endif
