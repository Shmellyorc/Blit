#ifndef BLIT_PRELOAD_H
#define BLIT_PRELOAD_H

#include "audio.h"
#include "image.h"

enum { PRELOAD_REQUEST_LIMIT = 256 };
// Only development watches use grouped requests. Keep their four decoded
// replacements within 1 MiB. Larger inputs are retried as individual jobs.
enum { WATCH_FILE_BYTES = 128 * 1024, WATCH_RGBA_BYTES = 256 * 1024 };

typedef struct PreloadBatch PreloadBatch;
typedef struct PreloadService PreloadService;
typedef enum { PRELOAD_IMAGE, PRELOAD_SOUND, PRELOAD_GROUPED_IMAGE } PreloadKind;
typedef enum { PRELOAD_PENDING, PRELOAD_READY, PRELOAD_FAILED, PRELOAD_TAKEN, PRELOAD_UNGROUP } PreloadState;

typedef struct {
    VfsSource file;
    PreloadKind kind;
    int error;
    char *label;
} PreloadSource;

typedef struct {
    PreloadKind kind;
    union {
        Image *image;
        Sound *sound;
    };
    uint8_t hash[32];
    size_t bytes;
} PreloadedAsset;

typedef struct {
    size_t total;
    size_t completed;
    size_t failed;
} PreloadProgress;

// Only writes the content identity after processing the complete input.
bool preload_hash(PreloadedAsset *asset, FileBytes encoded, struct SDL_AtomicInt *canceled);
// Consumes pinned sources and optional diagnostic labels on success.
const char *preload_create(PreloadSource *sources, size_t count, PreloadBatch **result);
// Set before starting a game batch. Watches never opt into cache lookup.
void preload_reuse_live(PreloadBatch *batch, ImageCache *images, SoundCache *sounds);
const char *preload_start(PreloadService **service, PreloadBatch *batch, bool synchronous);
bool preload_busy(PreloadService *service);
void preload_service_destroy(PreloadService *service);
#ifdef __EMSCRIPTEN__
void preload_browser_step(PreloadService *service);
#endif
// Stop new publications. Completed results remain owned by the batch
// until consumed or canceled on the game thread.
size_t preload_interrupt(PreloadBatch *batch);
void preload_cancel(PreloadBatch *batch);
PreloadProgress preload_progress(PreloadBatch *batch);
size_t preload_storage_size(PreloadBatch *batch);
// The main thread consumes a ready result only after creating its managed handle.
const char *preload_result(PreloadBatch *batch, size_t index, PreloadState *state, PreloadedAsset *asset);
const char *preload_request_path(const PreloadBatch *batch, size_t index, PreloadKind *kind);
void preload_consume(PreloadBatch *batch, size_t index);

#endif
