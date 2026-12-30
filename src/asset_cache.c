#include "asset_cache.h"
#include "runtime_clock.h"

#include <SDL3/SDL_mutex.h>

SDL_Mutex *asset_cache_lock(AssetCacheLock *slot)
{
    SDL_Mutex *lock = slot ? atomic_load_explicit(slot, memory_order_acquire) : NULL;
    if (lock) {
        SDL_LockMutex(lock);
    }
    return lock;
}

void asset_cache_unlock(SDL_Mutex *lock)
{
    if (lock) {
        SDL_UnlockMutex(lock);
    }
}

enum {
    IDLE_ASSET_LIMIT = 256,
#ifdef __EMSCRIPTEN__
    IDLE_BYTE_LIMIT = 16 * 1024 * 1024,
#else
    IDLE_BYTE_LIMIT = 48 * 1024 * 1024,
#endif
};

void asset_cache_reactivate(AssetIdle *idle)
{
    AssetCache *cache = idle->cache;
    if (!cache) {
        return;
    }
    if (idle->older) {
        idle->older->newer = idle->newer;
    } else {
        cache->oldest = idle->newer;
    }
    if (idle->newer) {
        idle->newer->older = idle->older;
    } else {
        cache->newest = idle->older;
    }
    cache->bytes -= idle->bytes;
    --cache->count;
    *idle = (AssetIdle){0};
}

static void evict_oldest(AssetCache *cache)
{
    AssetIdle *idle = cache->oldest;
    void (*destroy)(void *) = idle->destroy;
    void *backing = idle->backing;
    asset_cache_reactivate(idle);
    destroy(backing);
}

void asset_cache_collect(AssetCache *cache, uint64_t now)
{
    if (now > cache->now) {
        cache->now = now;
    }
    while (cache->oldest && cache->oldest->deadline <= cache->now) {
        evict_oldest(cache);
    }
}

void asset_cache_collect_now(AssetCache *cache)
{
    uint64_t now;
    if (cache && cache->oldest && !cache->virtual_time && runtime_clock_now(&now)) {
        asset_cache_collect(cache, now);
    }
}

uint64_t asset_cache_deadline(const AssetCache *cache)
{
    return cache->oldest ? cache->oldest->deadline : UINT64_MAX;
}

bool asset_cache_keep(AssetCache *cache, AssetIdle *idle, size_t bytes,
                      void *backing, void (*destroy)(void *))
{
    if (!cache || cache->closed || bytes > IDLE_BYTE_LIMIT) {
        return false;
    }
    uint64_t now;
    if (!cache->virtual_time && runtime_clock_now(&now) && now > cache->now) {
        cache->now = now;
    }
    while (cache->count >= IDLE_ASSET_LIMIT || cache->bytes > IDLE_BYTE_LIMIT - bytes) {
        evict_oldest(cache);
    }
    uint64_t deadline = cache->now > UINT64_MAX - ASSET_CACHE_IDLE_NS ?
        UINT64_MAX : cache->now + ASSET_CACHE_IDLE_NS;
    *idle = (AssetIdle){.cache = cache, .older = cache->newest, .backing = backing,
                        .destroy = destroy, .deadline = deadline, .bytes = bytes};
    if (cache->newest) {
        cache->newest->newer = idle;
    } else {
        cache->oldest = idle;
    }
    cache->newest = idle;
    cache->bytes += bytes;
    ++cache->count;
    return true;
}

void asset_cache_close(AssetCache *cache)
{
    cache->closed = true;
    while (cache->oldest) {
        evict_oldest(cache);
    }
}
