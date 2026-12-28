#include "preload.h"

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>
#include <monocypher.h>

#include <stdlib.h>
#include <string.h>

#define PRELOAD_DECODED_LIMIT ((size_t)256 * 1024 * 1024)

typedef struct {
    PreloadSource source;
    PreloadedAsset asset;
    const char *error;
    int io_error;
    PreloadState state;
} PreloadItem;

struct PreloadBatch {
    SDL_Mutex *lock;
    SDL_AtomicInt references;
    SDL_AtomicInt canceled;
    PreloadProgress progress;
    size_t retained_bytes;
    PreloadItem items[];
};

struct PreloadService {
    SDL_Mutex *lock;
    SDL_Condition *ready;
    SDL_Thread *thread;
    PreloadBatch *pending;
    PreloadBatch *running;
    bool stopping;
};

const char *preload_create(PreloadSource *sources, size_t count, PreloadBatch **result)
{
    if (count > PRELOAD_REQUEST_LIMIT) {
        return "preload batch exceeds the request limit";
    }
    PreloadBatch *batch = calloc(1, sizeof *batch + count * sizeof *batch->items);
    if (!batch) {
        return "out of memory allocating preload batch";
    }
    batch->lock = SDL_CreateMutex();
    if (!batch->lock) {
        free(batch);
        return "cannot create preload batch lock";
    }
    SDL_SetAtomicInt(&batch->references, 1);
    batch->progress.total = count;
    for (size_t i = 0; i < count; ++i) {
        batch->items[i].source = sources[i];
        sources[i] = (PreloadSource){0};
    }
    *result = batch;
    return NULL;
}

static void destroy_asset(PreloadedAsset asset)
{
    if (asset.kind == PRELOAD_SOUND) {
        audio_sound_destroy(asset.sound);
    } else {
        image_destroy(asset.image);
    }
}

static void release_batch(PreloadBatch *batch)
{
    if (!SDL_AtomicDecRef(&batch->references)) {
        return;
    }
    for (size_t i = 0; i < batch->progress.total; ++i) {
        vfs_release_source(&batch->items[i].source.file);
        free(batch->items[i].source.label);
        destroy_asset(batch->items[i].asset);
    }
    SDL_DestroyMutex(batch->lock);
    free(batch);
}

void preload_cancel(PreloadBatch *batch)
{
    SDL_SetAtomicInt(&batch->canceled, 1);
    release_batch(batch);
}

static int read_source(const PreloadSource *source, FileBytes *bytes)
{
    if (source->error) {
        return source->error;
    }
    FileStream stream;
    int failure = vfs_open_source(&source->file, &stream);
    if (failure) {
        return failure;
    }
    size_t limit = source->kind == PRELOAD_SOUND ? AUDIO_INPUT_LIMIT : IMAGE_FILE_LIMIT;
    failure = file_read(&stream, limit, true, bytes);
    int closed = file_close(&stream);
    return failure ? failure : closed;
}

static const char *decode_asset(PreloadedAsset *asset, FileBytes bytes)
{
    const char *error;
    if (asset->kind == PRELOAD_SOUND) {
        error = audio_sound_decode(NULL, bytes, &asset->sound);
        if (!error) {
            asset->bytes = audio_sound_decoded_bytes(asset->sound);
        }
    } else {
        error = image_load(NULL, bytes, &asset->image);
        if (!error) {
            crypto_blake2b(asset->hash, sizeof asset->hash, bytes.data, bytes.count);
            ImageView view = image_view(asset->image);
            asset->bytes = (size_t)view.width * (size_t)view.height * 4;
        }
    }
    return error;
}

static bool prepare_item(PreloadBatch *batch, size_t index)
{
    PreloadItem *item = &batch->items[index];
    PreloadedAsset asset = {.kind = item->source.kind};
    FileBytes encoded = {0};
    int io_error = read_source(&item->source, &encoded);
    vfs_release_source(&item->source.file);
    if (SDL_GetAtomicInt(&batch->canceled)) {
        free(encoded.data);
        return false;
    }
    const char *error = io_error ? NULL : decode_asset(&asset, encoded);
    free(encoded.data);
    SDL_LockMutex(batch->lock);
    if (asset.bytes > PRELOAD_DECODED_LIMIT - batch->retained_bytes) {
        error = "preload batch exceeds its decoded data budget";
    }
    if (io_error || error) {
        item->state = PRELOAD_FAILED;
        item->error = error;
        item->io_error = io_error;
        ++batch->progress.failed;
    } else {
        item->asset = asset;
        item->state = PRELOAD_READY;
        batch->retained_bytes += asset.bytes;
    }
    ++batch->progress.completed;
    SDL_UnlockMutex(batch->lock);
    if (io_error || error) {
        destroy_asset(asset);
    }
    return true;
}

static void prepare_batch(PreloadBatch *batch)
{
    for (size_t i = 0; i < batch->progress.total && !SDL_GetAtomicInt(&batch->canceled); ++i) {
        if (!prepare_item(batch, i)) {
            break;
        }
    }
}

#ifdef __EMSCRIPTEN__
void preload_browser_step(PreloadService *service)
{
    PreloadBatch *batch = service ? service->pending : NULL;
    if (!batch) {
        return;
    }
    if (SDL_GetAtomicInt(&batch->canceled) ||
        !prepare_item(batch, batch->progress.completed) ||
        batch->progress.completed == batch->progress.total) {
        service->pending = NULL;
        release_batch(batch);
    }
}
#else
static int preload_worker(void *context)
{
    PreloadService *service = context;
    for (;;) {
        SDL_LockMutex(service->lock);
        while (!service->pending && !service->stopping) {
            SDL_WaitCondition(service->ready, service->lock);
        }
        PreloadBatch *batch = service->pending;
        service->pending = NULL;
        service->running = batch;
        SDL_UnlockMutex(service->lock);
        if (!batch) {
            return 0;
        }
        prepare_batch(batch);
        SDL_LockMutex(service->lock);
        service->running = NULL;
        SDL_UnlockMutex(service->lock);
        release_batch(batch);
    }
}
#endif

void preload_service_destroy(PreloadService *service)
{
    if (!service) {
        return;
    }
#ifdef __EMSCRIPTEN__
    if (service->pending) {
        release_batch(service->pending);
    }
#else
    if (service->thread) {
        SDL_LockMutex(service->lock);
        service->stopping = true;
        if (service->pending) {
            SDL_SetAtomicInt(&service->pending->canceled, 1);
        }
        if (service->running) {
            SDL_SetAtomicInt(&service->running->canceled, 1);
        }
        SDL_SignalCondition(service->ready);
        SDL_UnlockMutex(service->lock);
        SDL_WaitThread(service->thread, NULL);
    }
    SDL_DestroyCondition(service->ready);
    SDL_DestroyMutex(service->lock);
#endif
    free(service);
}

const char *preload_start(PreloadService **slot, PreloadBatch *batch, bool synchronous)
{
    if (synchronous || !batch->progress.total) {
        prepare_batch(batch);
        return NULL;
    }
    PreloadService *service = *slot;
    if (!service) {
        service = calloc(1, sizeof *service);
        if (!service) {
            return "out of memory creating preload worker";
        }
#ifndef __EMSCRIPTEN__
        service->lock = SDL_CreateMutex();
        service->ready = SDL_CreateCondition();
        if (service->lock && service->ready) {
            service->thread = SDL_CreateThread(preload_worker, "Blit Asset Preload", service);
        }
        if (!service->thread) {
            preload_service_destroy(service);
            return "cannot start preload worker";
        }
#endif
        *slot = service;
    }
#ifdef __EMSCRIPTEN__
    if (service->pending && SDL_GetAtomicInt(&service->pending->canceled)) {
        preload_browser_step(service);
    }
    if (service->pending) {
        return "another asset preload batch is still running";
    }
    SDL_AtomicIncRef(&batch->references);
    service->pending = batch;
    return NULL;
#else
    SDL_LockMutex(service->lock);
    // The worker owns a claimed batch until its current read finishes.
    // An unclaimed canceled request still belongs to the pending slot.
    PreloadBatch *previous = service->pending ? service->pending : service->running;
    if (previous && !SDL_GetAtomicInt(&previous->canceled)) {
        PreloadProgress progress = preload_progress(previous);
        if (progress.completed != progress.total) {
            SDL_UnlockMutex(service->lock);
            return "another asset preload batch is still running";
        }
    }
    PreloadBatch *discarded = service->pending;
    SDL_AtomicIncRef(&batch->references);
    service->pending = batch;
    SDL_SignalCondition(service->ready);
    SDL_UnlockMutex(service->lock);
    if (discarded) {
        release_batch(discarded);
    }
    return NULL;
#endif
}

PreloadProgress preload_progress(PreloadBatch *batch)
{
    SDL_LockMutex(batch->lock);
    PreloadProgress progress = batch->progress;
    SDL_UnlockMutex(batch->lock);
    return progress;
}

size_t preload_storage_size(PreloadBatch *batch)
{
    SDL_LockMutex(batch->lock);
    size_t bytes = batch->retained_bytes + sizeof *batch + batch->progress.total * sizeof *batch->items;
    SDL_UnlockMutex(batch->lock);
    return bytes;
}

const char *preload_result(PreloadBatch *batch, size_t index, PreloadState *state, PreloadedAsset *asset)
{
    if (index >= batch->progress.total) {
        return "preload request index is out of bounds";
    }
    SDL_LockMutex(batch->lock);
    const PreloadItem *item = &batch->items[index];
    *state = item->state;
    *asset = item->asset;
    const char *error = item->io_error ? strerror(item->io_error) : item->error;
    if (!error && item->state == PRELOAD_FAILED) {
        error = "asset preload failed";
    }
    SDL_UnlockMutex(batch->lock);
    return error;
}

const char *preload_request_path(const PreloadBatch *batch, size_t index, PreloadKind *kind)
{
    if (index >= batch->progress.total) {
        return NULL;
    }
    *kind = batch->items[index].source.kind;
    return batch->items[index].source.label;
}

void preload_consume(PreloadBatch *batch, size_t index)
{
    SDL_LockMutex(batch->lock);
    PreloadItem *item = &batch->items[index];
    batch->retained_bytes -= item->asset.bytes;
    item->asset = (PreloadedAsset){0};
    item->state = PRELOAD_TAKEN;
    SDL_UnlockMutex(batch->lock);
}
