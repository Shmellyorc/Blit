#include "preload.h"
#include "image_codec.h"

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_thread.h>
#include <monocypher.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define PRELOAD_DECODED_LIMIT ((size_t)256 * 1024 * 1024)

typedef struct {
    PreloadSource source;
    PreloadedAsset asset;
    const char *error;
    int io_error;
    PreloadState state;
    size_t first;
    size_t remaining;
} PreloadItem;

struct PreloadBatch {
    SDL_Mutex *lock;
    SDL_AtomicInt references;
    SDL_AtomicInt canceled;
    PreloadProgress progress;
    ImageCache *images;
    SoundCache *sounds;
    size_t label_bytes;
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

static bool same_source(const PreloadSource *left, const PreloadSource *right)
{
    const VfsSource *a = &left->file, *b = &right->file;
    return left->kind == right->kind && a->archive == b->archive &&
           a->info.size == b->info.size && a->info.modified == b->info.modified &&
           a->name && b->name && !strcmp(a->name, b->name);
}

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
    // At most half full. A zero slot means empty, other slots store index + 1.
    enum { SLOT_COUNT = 2 * PRELOAD_REQUEST_LIMIT };
    uint16_t slots[SLOT_COUNT] = {0};
    for (size_t i = 0; i < count; ++i) {
        PreloadItem *item = &batch->items[i];
        item->source = sources[i];
        sources[i] = (PreloadSource){0};
        item->first = i;
        if (item->source.label) {
            batch->label_bytes += strlen(item->source.label) + 1;
        }
        const char *name = item->source.file.name;
        if (name) {
            size_t slot = SDL_murmur3_32(name, strlen(name), item->source.kind) % SLOT_COUNT;
            while (slots[slot] && !same_source(&batch->items[slots[slot] - 1].source, &item->source)) {
                slot = (slot + 1) % SLOT_COUNT;
            }
            if (slots[slot]) {
                item->first = slots[slot] - 1;
                vfs_release_source(&item->source.file);
            } else {
                slots[slot] = (uint16_t)(i + 1);
            }
        }
        ++batch->items[item->first].remaining;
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
    }
    SDL_DestroyMutex(batch->lock);
    free(batch);
}

// Completion and cancellation both hold this batch locked. A completed
// batch can outlive later submissions, so only detach its own lock.
static void stop_sharing(PreloadBatch *batch)
{
    if (batch->images) {
        SDL_Mutex *expected = batch->lock;
        if (batch->images->idle) {
            atomic_compare_exchange_strong(&batch->images->idle->lock, &expected, NULL);
            expected = batch->lock;
        }
        atomic_compare_exchange_strong(&batch->images->lock, &expected, NULL);
    }
    if (batch->sounds) {
        SDL_Mutex *expected = batch->lock;
        atomic_compare_exchange_strong(&batch->sounds->lock, &expected, NULL);
    }
}

size_t preload_interrupt(PreloadBatch *batch)
{
    // A sibling handle may already use the game thread's cache or GPU.
    // Stop publication before dropping the batch's remaining handles here,
    // even if the worker will be the last owner of the batch itself.
    SDL_LockMutex(batch->lock);
    SDL_SetAtomicInt(&batch->canceled, 1);
    stop_sharing(batch);
    size_t completed = batch->progress.completed;
    SDL_UnlockMutex(batch->lock);
    return completed;
}

void preload_cancel(PreloadBatch *batch)
{
    preload_interrupt(batch);
    for (size_t i = 0; i < batch->progress.total; ++i) {
        destroy_asset(batch->items[i].asset);
    }
    release_batch(batch);
}

static int read_source(const PreloadSource *source, SDL_AtomicInt *canceled, FileBytes *bytes)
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
    // A watched file can grow between the game thread's stat and this read.
    if (source->kind == PRELOAD_GROUPED_IMAGE) {
        limit = WATCH_FILE_BYTES;
    }
    failure = file_read_interruptible(&stream, limit, true, canceled, bytes);
    int closed = file_close(&stream);
    return failure ? failure : closed;
}

bool preload_hash(PreloadedAsset *asset, FileBytes encoded, SDL_AtomicInt *canceled)
{
    // Bound work between cancellation checks on the shared loader without
    // changing the content identity used by direct image and sound loads.
    enum { CHUNK = 128 * 1024 };
    if (SDL_GetAtomicInt(canceled)) {
        return false;
    }
    if (encoded.count <= CHUNK) {
        crypto_blake2b(asset->hash, sizeof asset->hash, encoded.data, encoded.count);
        return true;
    }
    crypto_blake2b_ctx context;
    crypto_blake2b_init(&context, sizeof asset->hash);
    size_t offset = 0;
    while (encoded.count - offset > CHUNK) {
        crypto_blake2b_update(&context, encoded.data + offset, CHUNK);
        offset += CHUNK;
        if (SDL_GetAtomicInt(canceled)) {
            crypto_wipe(&context, sizeof context);
            return false;
        }
    }
    crypto_blake2b_update(&context, encoded.data + offset, encoded.count - offset);
    crypto_blake2b_final(&context, asset->hash);
    return true;
}

static const char ungroup[] = "load this watched image individually";

static const char *decode_asset(PreloadedAsset *asset, FileBytes bytes, SDL_AtomicInt *canceled)
{
    const char *error;
    if (asset->kind == PRELOAD_GROUPED_IMAGE) {
        if (!image_fits_group(bytes, WATCH_RGBA_BYTES)) {
            return ungroup;
        }
        asset->kind = PRELOAD_IMAGE;
    }
    if (asset->kind == PRELOAD_SOUND) {
        error = audio_decode_prehashed(bytes, asset->hash, canceled, &asset->sound);
        if (!error) {
            asset->bytes = audio_sound_decoded_bytes(asset->sound);
        }
    } else {
        error = image_decode(bytes, canceled, &asset->image);
        if (!error) {
            ImageView view = image_view(asset->image);
            asset->bytes = (size_t)view.width * (size_t)view.height * 4;
        }
    }
    return error;
}

// Make independent handles before publishing any of them. A cache hit
// already holds a live reference, so copies cannot reactivate an idle backing.
static void prepare_copies(PreloadBatch *batch, size_t index)
{
    PreloadItem *first = &batch->items[index];
    size_t copies = first->remaining - 1;
    for (size_t i = index + 1; copies && i < batch->progress.total; ++i) {
        PreloadItem *item = &batch->items[i];
        if (item->first != index) {
            continue;
        }
        --copies;
        item->io_error = first->io_error;
        item->error = first->error;
        if (!item->io_error && !item->error) {
            PreloadedAsset copy = first->asset;
            item->error = copy.kind == PRELOAD_SOUND ? audio_sound_copy(first->asset.sound, &copy.sound) :
                                                       image_clone(first->asset.image, &copy.image);
            if (item->error) {
                --first->remaining;
            } else {
                item->asset = copy;
            }
        }
    }
}

// Caller holds the batch lock. Budget applies equally to reused and decoded assets.
static bool publish_result(PreloadBatch *batch, size_t index, PreloadedAsset asset, int io_error,
                           const char *error)
{
    PreloadItem *item = &batch->items[index];
    if (asset.bytes > PRELOAD_DECODED_LIMIT - batch->retained_bytes) {
        error = "preload batch exceeds its decoded data budget";
    }
    if (io_error || error) {
        item->error = error;
        item->io_error = io_error;
    } else {
        item->asset = asset;
        batch->retained_bytes += asset.bytes;
    }
    prepare_copies(batch, index);

    // Keep completed requests in submission order. Consecutive copies
    // need no additional worker pass or browser frame.
    do {
        item = &batch->items[index];
        if (item->error == ungroup) {
            item->state = PRELOAD_UNGROUP;
        } else {
            item->state = item->error || item->io_error ? PRELOAD_FAILED : PRELOAD_READY;
        }
        if (item->state == PRELOAD_FAILED) {
            ++batch->progress.failed;
        }
        ++index;
    } while (index < batch->progress.total && batch->items[index].first != index);
    batch->progress.completed = index;
    if (index == batch->progress.total) {
        stop_sharing(batch);
    }
    return !io_error && !error;
}

static bool prepare_next(PreloadBatch *batch)
{
    size_t index = batch->progress.completed;
    PreloadItem *item = &batch->items[index];
    PreloadedAsset asset = {.kind = item->source.kind};
    FileBytes encoded = {0};
    int io_error = read_source(&item->source, &batch->canceled, &encoded);
    vfs_release_source(&item->source.file);
    const char *error = NULL;
    if (!io_error && encoded.count) {
        if (!preload_hash(&asset, encoded, &batch->canceled)) {
            free(encoded.data);
            return false;
        }
        if (asset.kind == PRELOAD_IMAGE ? batch->images != NULL : batch->sounds != NULL) {
            // A retained hit belongs to the game thread. Publish it before
            // cancellation can drop the batch, without releasing it here.
            SDL_LockMutex(batch->lock);
            if (SDL_GetAtomicInt(&batch->canceled)) {
                SDL_UnlockMutex(batch->lock);
                free(encoded.data);
                return false;
            }
            size_t available = PRELOAD_DECODED_LIMIT - batch->retained_bytes;
            if (asset.kind == PRELOAD_SOUND) {
                error = audio_preload_live(batch->sounds, asset.hash, available, &asset.bytes, &asset.sound);
            } else {
                error = image_preload_cached(batch->images, asset.hash, available, &asset.bytes, &asset.image);
            }
            if (asset.bytes) {
                publish_result(batch, index, asset, 0, error);
                SDL_UnlockMutex(batch->lock);
                free(encoded.data);
                return true;
            }
            SDL_UnlockMutex(batch->lock);
        }
    }
    // Watches skip the live-cache lookup and its cancellation check.
    if (SDL_GetAtomicInt(&batch->canceled)) {
        free(encoded.data);
        return false;
    }
    if (io_error == EFBIG && asset.kind == PRELOAD_GROUPED_IMAGE) {
        io_error = 0;
        error = ungroup;
    } else if (!io_error) {
        error = decode_asset(&asset, encoded, &batch->canceled);
    }
    free(encoded.data);
    SDL_LockMutex(batch->lock);
    if (SDL_GetAtomicInt(&batch->canceled)) {
        SDL_UnlockMutex(batch->lock);
        destroy_asset(asset);
        return false;
    }
    bool published = publish_result(batch, index, asset, io_error, error);
    SDL_UnlockMutex(batch->lock);
    if (!published) {
        destroy_asset(asset);
    }
    return true;
}

static void prepare_batch(PreloadBatch *batch)
{
    while (batch->progress.completed < batch->progress.total && !SDL_GetAtomicInt(&batch->canceled)) {
        if (!prepare_next(batch)) {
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
        !prepare_next(batch) ||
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

// Caller holds the service lock on native targets. A canceled read may
// still be finishing, but the next batch can already use the pending slot.
static bool service_busy(const PreloadService *service)
{
    PreloadBatch *batch = service->pending;
#ifndef __EMSCRIPTEN__
    if (!batch) {
        batch = service->running;
    }
#endif
    if (!batch || SDL_GetAtomicInt(&batch->canceled)) {
        return false;
    }
    PreloadProgress progress = preload_progress(batch);
    return progress.completed != progress.total;
}

bool preload_busy(PreloadService *service)
{
    if (!service) {
        return false;
    }
#ifdef __EMSCRIPTEN__
    return service_busy(service);
#else
    SDL_LockMutex(service->lock);
    bool busy = service_busy(service);
    SDL_UnlockMutex(service->lock);
    return busy;
#endif
}

void preload_reuse_live(PreloadBatch *batch, ImageCache *images, SoundCache *sounds)
{
    batch->images = images;
    batch->sounds = sounds;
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
    if (service_busy(service)) {
        SDL_UnlockMutex(service->lock);
        return "another asset preload batch is still running";
    }
    // Only one game batch can publish at a time. Its recursive SDL mutex
    // guards the shared idle list as well as live assets and copies.
    if (batch->images) {
        batch->images->lock = batch->lock;
        if (batch->images->idle) {
            batch->images->idle->lock = batch->lock;
        }
    }
    if (batch->sounds) {
        batch->sounds->lock = batch->lock;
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
    size_t bytes = sizeof *batch + batch->progress.total * sizeof *batch->items +
                   batch->label_bytes + batch->retained_bytes;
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
    if (*state == PRELOAD_PENDING) {
        SDL_UnlockMutex(batch->lock);
        return NULL;
    }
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
    if (!--batch->items[item->first].remaining) {
        batch->retained_bytes -= item->asset.bytes;
    }
    item->asset = (PreloadedAsset){0};
    item->state = PRELOAD_TAKEN;
    SDL_UnlockMutex(batch->lock);
}
