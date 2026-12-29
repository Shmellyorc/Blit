#include "asset_watch.h"
#include "paths.h"

#include <SDL3/SDL_filesystem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ASSET_WATCH_LIMIT = 64 };
#define WATCH_INTERVAL UINT64_C(250000000)

typedef union {
    Image *image;
    Sound *sound;
} WatchedAsset;

struct AssetWatch {
    Value target;
    uint64_t ticket, reloads;
    char *path;
    SDL_PathInfo seen;
    char error[192];
    bool available, retry;
};

static bool watch_target(Heap *heap, Value target, WatchedAsset *asset)
{
    if (target.kind == VALUE_IMAGE) {
        return heap_get_image(heap, target, &asset->image) == HEAP_OK;
    }
    return target.kind == VALUE_SOUND && heap_get_sound(heap, target, &asset->sound) == HEAP_OK &&
           !audio_sound_streaming(asset->sound);
}

static const char unavailable[] = "watched asset file is unavailable";

static const char *watch_file(const Vfs *vfs, const char *path, SDL_PathInfo *stamp, VfsSource *source)
{
    char *canonical = path_real(path, false);
    if (!canonical) {
        return unavailable;
    }
    const char *error = NULL;
    if (!path_contains(vfs->root, canonical) || !vfs_writable(vfs, path) || !vfs_writable(vfs, canonical)) {
        error = "watch requires a loose project file";
    } else if (!SDL_GetPathInfo(canonical, stamp) || stamp->type != SDL_PATHTYPE_FILE) {
        error = "watched asset is not a regular file";
    }
    if (error || !source) {
        free(canonical);
    } else {
        *source = (VfsSource){.name = canonical};
    }
    return error;
}

static bool same_stamp(SDL_PathInfo a, SDL_PathInfo b)
{
    return a.size == b.size && a.create_time == b.create_time && a.modify_time == b.modify_time;
}

static size_t find_watch(const AssetWatches *watches, Value value)
{
    if (value.kind != VALUE_IMAGE && value.kind != VALUE_SOUND) {
        return watches->count;
    }
    for (size_t i = 0; i < watches->count; ++i) {
        Value target = watches->items[i].target;
        if (target.kind == value.kind && object_handle_equal(target.as.object.handle, value.as.object.handle)) {
            return i;
        }
    }
    return watches->count;
}

static void discard_batch(AssetWatches *watches)
{
    if (watches->pending) {
        preload_cancel(watches->pending);
        watches->pending = NULL;
        watches->pending_ticket = 0;
    }
}

static void remove_watch(AssetWatches *watches, size_t index)
{
    AssetWatch *watch = watches->items + index;
    if (watch->ticket == watches->pending_ticket) {
        discard_batch(watches);
    }
    free(watch->path);
    // Keep the same next live ticket when the array shifts. If we
    // remove that ticket, its successor moves into the vacated slot.
    --watches->count;
    if (index < watches->next_item) {
        --watches->next_item;
    }
    if (watches->next_item == watches->count) {
        watches->next_item = 0;
    }
    memmove(watch, watch + 1, (watches->count - index) * sizeof *watch);
    watches->next_scan = 0;
}

bool asset_watch_remove(AssetWatches *watches, Value value)
{
    size_t index = find_watch(watches, value);
    if (index == watches->count) {
        return false;
    }
    remove_watch(watches, index);
    return true;
}

bool asset_watch_info(const AssetWatches *watches, Value value, AssetWatchInfo *info)
{
    size_t index = find_watch(watches, value);
    if (index == watches->count) {
        return false;
    }
    const AssetWatch *watch = watches->items + index;
    *info = (AssetWatchInfo){watch->path, watch->error, watch->retry || watch->ticket == watches->pending_ticket,
                            watch->reloads};
    return true;
}

const char *asset_watch_add(AssetWatches *watches, const Vfs *vfs, Heap *heap, Value value, char *path,
                            bool *file_error)
{
    *file_error = false;
    WatchedAsset asset;
    if (!watch_target(heap, value, &asset)) {
        return "watch requires a live image or decoded sound";
    }
    SDL_PathInfo stamp;
    const char *error = watch_file(vfs, path, &stamp, NULL);
    if (error) {
        *file_error = error == unavailable;
        return error;
    }
    size_t index = find_watch(watches, value);
    if (watches->last_ticket == UINT64_MAX) {
        return "asset watch ticket limit exceeded";
    }
    // A level may free and replace its assets before the next watch poll.
    // Reuse a dead ticket through the same path as a live watch retarget.
    if (index == ASSET_WATCH_LIMIT) {
        for (size_t i = 0; i < watches->count; ++i) {
            if (!watch_target(heap, watches->items[i].target, &asset)) {
                index = i;
                break;
            }
        }
    }
    if (index == watches->count) {
        if (index == ASSET_WATCH_LIMIT || !reserve(&watches->items, &watches->capacity, index + 1, sizeof *watches->items)) {
            return "cannot add another asset watch";
        }
        ++watches->count;
    } else {
        AssetWatch *previous = watches->items + index;
        if (previous->ticket == watches->pending_ticket) {
            discard_batch(watches);
        }
        free(previous->path);
    }
    watches->items[index] = (AssetWatch){.target = heap_borrow(value), .ticket = ++watches->last_ticket,
                                        .path = path, .seen = stamp, .available = true};
    watches->next_scan = 0;
    return NULL;
}

static void update_error(AssetWatch *watch, const char *error)
{
    snprintf(watch->error, sizeof watch->error, "%s", error ? error : "");
}

static bool finish_watch_job(AssetWatches *watches, const Vfs *vfs, Heap *heap, ImageCache *images, SoundCache *sounds)
{
    PreloadState state;
    PreloadedAsset replacement;
    const char *error = preload_result(watches->pending, 0, &state, &replacement);
    if (state == PRELOAD_PENDING) {
        return false;
    }
    for (size_t i = 0; i < watches->count; ++i) {
        AssetWatch *watch = watches->items + i;
        if (watch->ticket != watches->pending_ticket) {
            continue;
        }
        WatchedAsset asset;
        if (!watch_target(heap, watch->target, &asset)) {
            remove_watch(watches, i);
            return true;
        }
        if (heap_mutation_blocked(heap, watch->target)) {
            return false;
        }
        SDL_PathInfo current;
        const char *check = watch_file(vfs, watch->path, &current, NULL);
        if (check || !same_stamp(watch->seen, current)) {
            update_error(watch, check);
            watch->available = false;
        } else if (state == PRELOAD_READY) {
            preload_consume(watches->pending, 0);
            if (replacement.kind == PRELOAD_IMAGE) {
                image_publish_preloaded(images, replacement.image, replacement.hash);
                image_swap_backing(asset.image, replacement.image);
                image_destroy(replacement.image);
            } else {
                audio_publish_preloaded(sounds, replacement.sound);
                audio_sound_swap_backing(asset.sound, replacement.sound);
                audio_sound_destroy(replacement.sound);
            }
            ++watch->reloads;
            update_error(watch, NULL);
        } else {
            update_error(watch, error);
        }
        break;
    }
    discard_batch(watches);
    return true;
}

void asset_watch_defer(AssetWatches *watches)
{
    // A finished result can wait for the usual timestamp check. Cancel
    // unfinished work without joining the worker or holding its read open.
    if (preload_progress(watches->pending).completed) {
        return;
    }
    for (size_t i = 0; i < watches->count; ++i) {
        AssetWatch *watch = watches->items + i;
        if (watch->ticket == watches->pending_ticket) {
            watch->retry = true;
            break;
        }
    }
    discard_batch(watches);
    watches->next_scan = 0;
}

void asset_watch_poll(AssetWatches *watches, const Vfs *vfs, Heap *heap, ImageCache *images, SoundCache *sounds,
                      PreloadService **worker, uint64_t now, bool synchronous)
{
    // Only the game thread submits batches. Leave edits on disk until
    // the shared loader is free, then check the latest stamps.
    if ((!watches->pending && now < watches->next_scan) || preload_busy(*worker)) {
        return;
    }
    if (watches->pending && !finish_watch_job(watches, vfs, heap, images, sounds)) {
        return;
    }
    if (now < watches->next_scan) {
        return;
    }
    watches->next_scan = now > UINT64_MAX - WATCH_INTERVAL ? UINT64_MAX : now + WATCH_INTERVAL;
    // Removing an expired entry must not shorten the rest of this scan.
    for (size_t left = watches->count; left; --left) {
        size_t index = watches->next_item;
        watches->next_item = index + 1 == watches->count ? 0 : index + 1;
        AssetWatch *watch = watches->items + index;
        WatchedAsset asset;
        if (!watch_target(heap, watch->target, &asset)) {
            remove_watch(watches, index);
            continue;
        }
        SDL_PathInfo current;
        VfsSource file = {0};
        const char *error = watch_file(vfs, watch->path, &current, &file);
        bool retry = watch->retry;
        watch->retry = false;
        if (error) {
            watch->available = false;
            update_error(watch, error);
            continue;
        }
        if (!retry && watch->available && same_stamp(current, watch->seen)) {
            vfs_release_source(&file);
            continue;
        }
        PreloadSource source = {.file = file, .kind = watch->target.kind == VALUE_IMAGE ? PRELOAD_IMAGE : PRELOAD_SOUND};
        PreloadBatch *batch = NULL;
        error = preload_create(&source, 1, &batch);
        vfs_release_source(&source.file);
        if (!error) {
            error = preload_start(worker, batch, synchronous);
        }
        if (error) {
            if (batch) {
                preload_cancel(batch);
            }
            update_error(watch, error);
            return;
        }
        watch->seen = current;
        watch->available = true;
        watches->pending = batch;
        watches->pending_ticket = watch->ticket;
        watches->next_scan = now;
        return;
    }
}

void asset_watches_destroy(AssetWatches *watches)
{
    discard_batch(watches);
    for (size_t i = 0; i < watches->count; ++i) {
        free(watches->items[i].path);
    }
    free(watches->items);
    *watches = (AssetWatches){0};
}
