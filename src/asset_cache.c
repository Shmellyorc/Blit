#include "asset_cache.h"
#include "runtime_clock.h"

#include <SDL3/SDL_mutex.h>

SDL_Mutex *asset_cache_lock(const AssetCacheLock *slot)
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

bool asset_cache_reusable(const AssetCache *cache, const AssetIdle *idle)
{
    if (!cache || idle->cache != cache || cache->closed || cache->now >= idle->deadline) {
        return false;
    }
    // The game thread may not have collected since the deadline passed.
    uint64_t now;
    return cache->virtual_time || (runtime_clock_now(&now) && now < idle->deadline);
}

static void unlink_idle(AssetCache *cache, AssetIdle *idle)
{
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

void asset_cache_reactivate(AssetIdle *idle)
{
    // The caller has claimed the first reference, so the entry cannot
    // be claimed again. Its neighbours may still change under the lock.
    AssetCache *cache = idle->cache;
    if (cache) {
        SDL_Mutex *lock = asset_cache_lock(&cache->lock);
        unlink_idle(cache, idle);
        asset_cache_unlock(lock);
    }
}

static void evict_oldest(AssetCache *cache)
{
    AssetIdle *idle = cache->oldest;
    void (*destroy)(void *) = idle->destroy;
    void *backing = idle->backing;
    unlink_idle(cache, idle);
    destroy(backing);
}

static void collect_expired(AssetCache *cache, uint64_t now)
{
    if (now > cache->now) {
        cache->now = now;
    }
    while (cache->oldest && cache->oldest->deadline <= cache->now) {
        evict_oldest(cache);
    }
}

void asset_cache_collect(AssetCache *cache, uint64_t now)
{
    SDL_Mutex *lock = asset_cache_lock(&cache->lock);
    collect_expired(cache, now);
    asset_cache_unlock(lock);
}

void asset_cache_collect_now(AssetCache *cache)
{
    if (!cache || cache->virtual_time) {
        return;
    }
    SDL_Mutex *lock = asset_cache_lock(&cache->lock);
    uint64_t now;
    if (cache->oldest && runtime_clock_now(&now)) {
        collect_expired(cache, now);
    }
    asset_cache_unlock(lock);
}

uint64_t asset_cache_deadline(const AssetCache *cache)
{
    SDL_Mutex *lock = asset_cache_lock(&cache->lock);
    uint64_t deadline = cache->oldest ? cache->oldest->deadline : UINT64_MAX;
    asset_cache_unlock(lock);
    return deadline;
}

bool asset_cache_keep(AssetCache *cache, AssetIdle *idle, size_t bytes,
                      void *backing, void (*destroy)(void *))
{
    if (!cache || cache->closed || bytes > IDLE_BYTE_LIMIT) {
        return false;
    }
    SDL_Mutex *lock = asset_cache_lock(&cache->lock);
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
    asset_cache_unlock(lock);
    return true;
}

void asset_cache_close(AssetCache *cache)
{
    SDL_Mutex *lock = asset_cache_lock(&cache->lock);
    cache->closed = true;
    while (cache->oldest) {
        evict_oldest(cache);
    }
    asset_cache_unlock(lock);
}
