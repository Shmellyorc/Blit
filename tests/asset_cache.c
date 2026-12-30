#include "audio.h"
#include "font.h"
#include "image.h"
#include "preload.h"

#include <SDL3/SDL_atomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        return false; \
    } \
} while (0)

typedef struct {
    AssetIdle idle;
    bool evicted;
} Backing;

static void mark_evicted(void *context)
{
    ((Backing *)context)->evicted = true;
}

static bool pressure_and_expiration(void)
{
    AssetCache cache = {.virtual_time = true};
    Backing objects[64] = {0};
    const size_t bytes = 4 * 1024 * 1024;
    CHECK(asset_cache_keep(&cache, &objects[0].idle, bytes, &objects[0], mark_evicted));
    CHECK(asset_cache_keep(&cache, &objects[1].idle, bytes, &objects[1], mark_evicted));
    asset_cache_reactivate(&objects[0].idle);
    CHECK(cache.count == 1 && cache.bytes == bytes);
    CHECK(asset_cache_keep(&cache, &objects[0].idle, bytes, &objects[0], mark_evicted));
    for (size_t i = 2; i < sizeof objects / sizeof *objects && !objects[1].evicted; ++i) {
        CHECK(asset_cache_keep(&cache, &objects[i].idle, bytes, &objects[i], mark_evicted));
    }
    CHECK(objects[1].evicted && !objects[0].evicted && !objects[2].evicted);
    CHECK(cache.count > 0 && cache.bytes == cache.count * bytes);
    CHECK(!asset_cache_keep(&cache, &objects[63].idle, SIZE_MAX, &objects[63], mark_evicted));
    CHECK(asset_cache_deadline(&cache) == ASSET_CACHE_IDLE_NS);
    asset_cache_collect(&cache, ASSET_CACHE_IDLE_NS - 1);
    CHECK(!objects[0].evicted && !objects[2].evicted);
    asset_cache_collect(&cache, ASSET_CACHE_IDLE_NS);
    CHECK(objects[0].evicted && objects[2].evicted && !cache.count && !cache.bytes);
    asset_cache_close(&cache);
    CHECK(!asset_cache_keep(&cache, &objects[0].idle, bytes, &objects[0], mark_evicted));
    return true;
}

static bool images(void)
{
    AssetCache cache = {.virtual_time = true};
    ImageCache images = {.idle = &cache};
    Image *source, *first, *second, *slice;
    FileBytes encoded;
    uint32_t color;
    CHECK(!image_create(8, 8, UINT32_C(0xff9944ff), &source));
    CHECK(!image_encode(source, IMAGE_PNG, 100, true, &encoded));
    image_destroy(source);
    SDL_AtomicInt canceled = {0};
    SDL_SetAtomicInt(&canceled, 1);
    Image *pending = NULL;
    CHECK(image_decode(encoded, &canceled, &pending) && !pending);
    CHECK(!image_load(&images, encoded, &first));
    const uint8_t *pixels = image_view(first).pixels;
    image_destroy(first);
    CHECK(images.head && cache.count == 1 && cache.bytes >= 8 * 8 * 4);
    CHECK(!image_load(&images, encoded, &first) && image_view(first).pixels == pixels);
    image_destroy(first);
    // Check before collection. Publishing a newly decoded image could
    // otherwise hide the extra decode by sharing the old pixels at take.
    PreloadedAsset asset = {.kind = PRELOAD_IMAGE};
    SDL_SetAtomicInt(&canceled, 0);
    CHECK(preload_hash(&asset, encoded, &canceled));
    size_t retained = cache.bytes;
    asset.hash[31] ^= 1;
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &asset.image));
    CHECK(!asset.image && !asset.bytes);
    asset.hash[31] ^= 1;
    CHECK(!image_preload_cached(&images, asset.hash, 255, &asset.bytes, &asset.image));
    CHECK(!asset.image && asset.bytes == 256 && cache.bytes == retained);
    // A real clock can pass the deadline without a scheduler tick.
    cache.virtual_time = false;
    cache.oldest->deadline = 1;
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &pending));
    CHECK(!pending && !asset.bytes && cache.count == 1);
    cache.oldest->deadline = ASSET_CACHE_IDLE_NS;
    cache.virtual_time = true;
    asset_cache_collect(&cache, ASSET_CACHE_IDLE_NS - 1);
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &first));
    CHECK(first && image_view(first).pixels == pixels && !cache.count && !cache.bytes);
    CHECK(asset_cache_deadline(&cache) == UINT64_MAX);
    CHECK(!image_load(&images, encoded, &second) && first != second);
    CHECK(!image_slice(second, 0, 0, 3, 3, &slice));
    CHECK(image_backing_references(second) == 3 && cache.count == 0);
    CHECK(!image_set_pixel(first, 0, 0, UINT32_C(0x997755ff)));
    CHECK(!image_get_pixel(second, 0, 0, &color) && color == UINT32_C(0xff9944ff));
    CHECK(!image_get_pixel(slice, 0, 0, &color) && color == UINT32_C(0xff9944ff));
    image_destroy(first);
    image_destroy(second);
    asset_cache_collect(&cache, 4 * ASSET_CACHE_IDLE_NS);
    CHECK(images.head && !cache.count && image_view(slice).pixels == pixels);
    image_destroy(slice);
    CHECK(cache.count == 1);
    // The deadline can pass between scheduler collections.
    cache.now = 5 * ASSET_CACHE_IDLE_NS;
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &pending));
    CHECK(!pending && !asset.bytes && cache.count == 1 && cache.bytes == retained);
    asset_cache_collect(&cache, cache.now);
    CHECK(!images.head && !cache.bytes);
    CHECK(!image_load(&images, encoded, &first));
    CHECK(!image_set_pixel(first, 0, 0, UINT32_C(0x997755ff)));
    image_destroy(first);
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &pending));
    CHECK(!pending && !asset.bytes);
    CHECK(!images.head && !cache.bytes);
    asset_cache_close(&cache);
    free(encoded.data);
    return true;
}

static bool image_preload(ImageFormat format, bool lossless)
{
    enum { WIDTH = 321, HEIGHT = 229 };
    static uint8_t pixels[WIDTH * HEIGHT * 4];
    unsigned seed = 19;
    for (size_t i = 0; i < sizeof pixels; ++i) {
        seed = seed * 1664525u + 1013904223u;
        pixels[i] = (uint8_t)(seed >> 24);
    }
    Image *source, *reference, *decoded = NULL;
    FileBytes encoded;
    CHECK(!image_from_pixels(WIDTH, HEIGHT, pixels, sizeof pixels, &source));
    CHECK(!image_encode(source, format, 90, lossless, &encoded));
    image_destroy(source);
    CHECK(encoded.count > 2048 && (!lossless || encoded.count > 256 * 1024));
    SDL_AtomicInt canceled = {0};
    SDL_SetAtomicInt(&canceled, 1);
    CHECK(image_decode(encoded, &canceled, &decoded) && !decoded);
    // A canceled check must not supply a cache key. A completed one must
    // find the direct load even when verification took multiple updates.
    PreloadedAsset asset = {.kind = PRELOAD_IMAGE, .hash = {1}};
    CHECK(!preload_hash(&asset, encoded, &canceled));
    CHECK(!memcmp(asset.hash, (uint8_t[32]){1}, sizeof asset.hash));
    SDL_SetAtomicInt(&canceled, 0);
    ImageCache images = {0};
    CHECK(!image_load(&images, encoded, &reference));
    CHECK(preload_hash(&asset, encoded, &canceled));
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &asset.image));
    CHECK(asset.image && image_backing_references(reference) == 2);
    image_destroy(asset.image);
    encoded.data[encoded.count - 1] ^= 1;
    CHECK(preload_hash(&asset, encoded, &canceled));
    encoded.data[encoded.count - 1] ^= 1;
    CHECK(!image_preload_cached(&images, asset.hash, SIZE_MAX, &asset.bytes, &asset.image));
    CHECK(!asset.image && !asset.bytes);
    CHECK(!image_decode(encoded, &canceled, &decoded));
    ImageView a = image_view(reference), b = image_view(decoded);
    CHECK(a.width == WIDTH && a.height == HEIGHT && b.width == WIDTH && b.height == HEIGHT);
    CHECK(!memcmp(a.pixels, b.pixels, sizeof pixels));
    image_destroy(reference);
    image_destroy(decoded);
    if (format == IMAGE_WEBP) {
        decoded = NULL;
        // An incremental decoder can finish the pixels before seeing a missing
        // final byte. A truncated RIFF must still fail the complete-file check.
        --encoded.count;
        CHECK(image_decode(encoded, &canceled, &decoded) && !decoded);
    }
    free(encoded.data);
    return true;
}

static bool read_asset(const char *path, FileBytes *bytes)
{
    FileStream stream;
    CHECK(!file_open(path, FILE_MODE_READ, &stream));
    int status = file_read(&stream, FILE_READ_LIMIT, true, bytes);
    int closed = file_close(&stream);
    CHECK(!status && !closed);
    return true;
}

static bool interruptible_read(const char *path)
{
    FileStream stream;
    CHECK(!file_open(path, FILE_MODE_READ, &stream));
    FileBytes bytes = {0};
    SDL_AtomicInt canceled = {0};
    SDL_SetAtomicInt(&canceled, 1);
    CHECK(file_read_interruptible(&stream, FILE_READ_LIMIT, true, &canceled, &bytes) == ECANCELED);
    CHECK(!bytes.data && !bytes.count && !bytes.capacity);
    int64_t position;
    CHECK(!file_tell(&stream, &position) && position == 0);

    SDL_SetAtomicInt(&canceled, 0);
    CHECK(!file_read_interruptible(&stream, FILE_READ_LIMIT, true, &canceled, &bytes));
    CHECK(!file_close(&stream));
    FileBytes reference;
    CHECK(read_asset(path, &reference));
    CHECK(bytes.count > 65536 && bytes.count == reference.count);
    CHECK(!memcmp(bytes.data, reference.data, bytes.count));
    free(bytes.data);
    free(reference.data);
    return true;
}

static bool svg_preload(void)
{
    // Exercise nested references and a final partial group of conversion rows.
    uint8_t data[] =
        "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='7' height='65'>"
        "<defs><g id='stripe'><rect width='7' height='1' fill='#305080'/></g></defs>"
        "<g><use xlink:href='#stripe'/><g transform='translate(0 64)'><use xlink:href='#stripe'/></g></g></svg>";
    FileBytes file = {.data = data, .count = sizeof data - 1};
    SDL_AtomicInt canceled = {0};
    Image *image = NULL, *direct = NULL;
    SDL_SetAtomicInt(&canceled, 1);
    const char *error = image_decode(file, &canceled, &image);
    CHECK(error && !strcmp(error, "image decoding canceled") && !image);
    CHECK(!image_decode(file, NULL, &direct));
    SDL_SetAtomicInt(&canceled, 0);
    CHECK(!image_decode(file, &canceled, &image));
    ImageView a = image_view(image), b = image_view(direct);
    CHECK(a.width == 7 && a.height == 65 && b.width == a.width && b.height == a.height);
    const uint8_t stripe[] = {0x30, 0x50, 0x80, 255};
    CHECK(!memcmp(a.pixels, stripe, sizeof stripe));
    CHECK(a.pixels[32 * a.stride + 3] == 0);
    CHECK(!memcmp(a.pixels + 64 * a.stride, stripe, sizeof stripe));
    for (int y = 0; y < a.height; ++y) {
        CHECK(!memcmp(a.pixels + (size_t)y * a.stride, b.pixels + (size_t)y * b.stride, 7 * 4));
    }
    image_destroy(image);
    image_destroy(direct);
    return true;
}

static bool bmp_rows(void)
{
    // Three 24-bit pixels per row, then three bytes of padding. Negative
    // height puts the red pixel above the blue one in file order.
    uint8_t data[78] = {
        'B', 'M', 78, [10] = 54, [14] = 40, [18] = 3, [22] = 254, 255, 255, 255,
        [26] = 1, [28] = 24, [34] = 24, [54] = 0, 0, 255, [66] = 255,
    };
    FileBytes file = {.data = data, .count = sizeof data};
    Image *image = NULL;
    SDL_AtomicInt canceled = {0};
    SDL_SetAtomicInt(&canceled, 1);
    const char *error = image_decode(file, &canceled, &image);
    CHECK(error && !strcmp(error, "image decoding canceled") && !image);
    SDL_SetAtomicInt(&canceled, 0);
    CHECK(!image_decode(file, &canceled, &image));
    ImageView view = image_view(image);
    CHECK(view.width == 3 && view.height == 2);
    CHECK(view.pixels[0] == 255 && view.pixels[2] == 0 && view.pixels[3] == 255);
    CHECK(view.pixels[view.stride] == 0 && view.pixels[view.stride + 2] == 255);
    image_destroy(image);
    image = NULL;
    for (size_t n = 0; n < sizeof data; ++n) {
        file.count = n;
        CHECK(image_decode(file, NULL, &image) && !image);
    }
    file.count = sizeof data;
    const struct {
        int offset;
        uint32_t value;
    } invalid[] = {
        {2, 75}, {2, 79}, {34, 23}, {34, 25}, {10, 53}, {10, UINT32_MAX}, {14, 16}, {18, 0}, {18, UINT32_MAX}, {18, 16385},
        {22, 0}, {22, 0x80000000u}, {22, INT32_MAX}, {22, 0xffffbfffu},
        {26, 0}, {28, 2}, {30, 1}, {30, 3}, {30, UINT32_MAX},
    };
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        uint8_t *field = data + invalid[i].offset;
        uint8_t saved[4];
        memcpy(saved, field, sizeof saved);
        for (int j = 0; j < 4; ++j) field[j] = (uint8_t)(invalid[i].value >> (8 * j));
        CHECK(image_decode(file, NULL, &image) && !image);
        memcpy(field, saved, sizeof saved);
    }

    // A V5 profile may follow the raster or sit between the palette and
    // pixels. Its bytes must never complete a short palette or pixel row.
    uint8_t indexed[154] = {
        'B', 'M', 154, [10] = 146, [14] = 124, [18] = 1, [22] = 1, [26] = 1, [28] = 1,
        [70] = 'D', 'E', 'B', 'M', [126] = 136, [130] = 4,
        [142] = 255, 255, 255, 0, [146] = 128,
    };
    file = (FileBytes){.data = indexed, .count = sizeof indexed};
    CHECK(!image_decode(file, NULL, &image));
    CHECK(image_view(image).pixels[0] == 255);
    image_destroy(image);
    image = NULL;
    indexed[126] = 132; // first pixel row
    CHECK(image_decode(file, NULL, &image) && !image);
    indexed[126] = 128; // second palette entry
    CHECK(image_decode(file, NULL, &image) && !image);
    indexed[46] = 2;
    CHECK(image_decode(file, NULL, &image) && !image);
    return true;
}

static bool resampled_capacity(void)
{
    // 24,576 mono frames at 96 kHz. The decoder can estimate 12,289
    // output frames, but the actual samples plus the final read fit 16,384.
    static uint8_t wav[44 + 24576 * 2] =
        "RIFF\x24\xc0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0"
        "\0\x77\x01\0\0\xee\x02\0\x02\0\x10\0data\0\xc0\0\0";
    FileBytes bytes = {.data = wav, .count = sizeof wav};
    AssetCache cache = {.virtual_time = true};
    SoundCache sounds = {.idle = &cache};
    SDL_AtomicInt canceled = {0};
    const uint8_t digest[32] = {0};
    Sound *clip;
    CHECK(!audio_decode_prehashed(bytes, digest, &canceled, &clip));
    CHECK(audio_sound_decoded_bytes(clip) == 12288 * AUDIO_CHANNELS * sizeof(float));
    audio_publish_preloaded(&sounds, clip);
    audio_sound_destroy(clip);
    CHECK(cache.count == 1 && cache.bytes < 2 * 12288 * AUDIO_CHANNELS * sizeof(float));
    asset_cache_close(&cache);
    CHECK(!sounds.head);
    return true;
}

static bool decoded_sounds(const char *path)
{
    AssetCache cache = {.virtual_time = true};
    SoundCache sounds = {.idle = &cache};
    FileBytes encoded;
    Sound *first, *second;
    Audio *audio = NULL;
    char error[128];
    CHECK(read_asset(path, &encoded));

    // A canceled preload must not return a partial handle. The same
    // input can still be decoded and played by a subsequent request.
    SDL_AtomicInt canceled = {0};
    SDL_SetAtomicInt(&canceled, 1);
    Sound *abandoned = NULL;
    const uint8_t digest[32] = {0};
    CHECK(audio_decode_prehashed(encoded, digest, &canceled, &abandoned));
    CHECK(!abandoned && !sounds.head && !cache.count);

    CHECK(!audio_sound_decode(&sounds, encoded, &first));
    audio_sound_destroy(first);
    SoundBacking *backing = sounds.head;
    CHECK(backing && cache.count == 1 && cache.bytes > 0);
    CHECK(!audio_sound_decode(&sounds, encoded, &first) && sounds.head == backing);
    CHECK(!audio_sound_decode(&sounds, encoded, &second) && first != second);
    CHECK(audio_sound_backing_references(first) == 2 && cache.count == 0);
    CHECK(audio_open(&audio, true, NULL, error, sizeof error));
    AudioPlay play = {.volume = 1, .pitch = 1};
    ObjectHandle voice;
    CHECK(!audio_play(audio, first, &play, &voice));
    audio_sound_destroy(first);
    audio_sound_destroy(second);
    asset_cache_collect(&cache, 4 * ASSET_CACHE_IDLE_NS);
    CHECK(sounds.head == backing && cache.count == 0 && audio_voice_playing(audio, voice));

    // Only the voice still owns these samples. Every ready request must
    // pin them before collection, while the batch charges for one copy.
    Vfs vfs = {0};
    PreloadSource sources[3] = {0};
    for (size_t i = 0; i < 3; ++i) {
        sources[i].kind = PRELOAD_SOUND;
        CHECK(!vfs_pin_file(&vfs, path, &sources[i].file));
    }
    PreloadBatch *batch;
    PreloadService *service = NULL;
    CHECK(!preload_create(sources, 3, &batch));
    size_t empty = preload_storage_size(batch);
    preload_reuse_live(batch, NULL, &sounds);
    CHECK(!preload_start(&service, batch, true));
    PreloadState state;
    PreloadedAsset asset;
    CHECK(!preload_result(batch, 2, &state, &asset) && state == PRELOAD_READY);
    CHECK(audio_sound_backing_references(asset.sound) == 4);
    CHECK(preload_storage_size(batch) == empty + audio_sound_decoded_bytes(asset.sound));
    audio_publish_preloaded(&sounds, asset.sound);
    preload_consume(batch, 2);
    preload_cancel(batch);
    CHECK(audio_sound_backing_references(asset.sound) == 2);
    float *pcm;
    CHECK(!audio_render(audio, 128, &pcm));
    free(pcm);
    audio_destroy(audio);
    CHECK(audio_sound_backing_references(asset.sound) == 1);
    audio_sound_destroy(asset.sound);
    CHECK(cache.count == 1);
    asset_cache_close(&cache);
    CHECK(!sounds.head && !cache.bytes);
    free(encoded.data);
    return true;
}

static bool idle_preload(const char *path)
{
    AssetCache cache = {.virtual_time = true};
    ImageCache images = {.idle = &cache};
    Backing left = {0}, right = {0};
    CHECK(asset_cache_keep(&cache, &left.idle, 1, &left, mark_evicted));
    FileBytes encoded;
    CHECK(read_asset(path, &encoded));
    Image *first;
    CHECK(!image_load(&images, encoded, &first));
    free(encoded.data);
    const uint8_t *pixels = image_view(first).pixels;
    image_destroy(first);
    CHECK(asset_cache_keep(&cache, &right.idle, 1, &right, mark_evicted));

    Vfs vfs = {0};
    PreloadService *service = NULL;
    PreloadBatch *batch;
    PreloadSource sources[2] = {0};
    for (size_t i = 0; i < 2; ++i) {
        sources[i].kind = PRELOAD_IMAGE;
        CHECK(!vfs_pin_file(&vfs, path, &sources[i].file));
    }
    CHECK(!preload_create(sources, 2, &batch));
    preload_reuse_live(batch, &images, NULL);
    CHECK(!preload_start(&service, batch, false));
    time_t start = time(NULL);
    while (preload_progress(batch).completed != 2) {
#ifdef __EMSCRIPTEN__
        preload_browser_step(service);
#endif
        CHECK(difftime(time(NULL), start) < 10);
    }
    CHECK(!images.lock && !cache.lock && cache.count == 2 && cache.bytes == 2);
    CHECK(left.idle.newer == &right.idle && right.idle.older == &left.idle);
    asset_cache_collect(&cache, ASSET_CACHE_IDLE_NS);
    CHECK(left.evicted && right.evicted && !cache.count);
    PreloadState state;
    PreloadedAsset asset;
    CHECK(!preload_result(batch, 1, &state, &asset) && state == PRELOAD_READY);
    CHECK(image_view(asset.image).pixels == pixels && image_backing_references(asset.image) == 2);
    preload_consume(batch, 1);
    preload_cancel(batch);
    CHECK(image_backing_references(asset.image) == 1);
    preload_service_destroy(service);
    asset_cache_close(&cache);
    image_destroy(asset.image);
    CHECK(!images.head && !cache.bytes);
    return true;
}

static bool preload_lock_lifetime(const char *path)
{
#ifndef __EMSCRIPTEN__
    Vfs vfs = {0};
    AssetCache idle = {0};
    ImageCache images = {.idle = &idle};
    PreloadService *service = NULL;
    PreloadBatch *previous = NULL;
    for (int i = 0; i < 3; ++i) {
        PreloadSource source = {.kind = PRELOAD_IMAGE};
        // The audio fixture fails image decoding, but still completes.
        CHECK(!vfs_pin_file(&vfs, path, &source.file));
        PreloadBatch *batch;
        CHECK(!preload_create(&source, 1, &batch));
        preload_reuse_live(batch, &images, NULL);
        CHECK(!preload_start(&service, batch, false));
        if (previous) {
            CHECK(preload_progress(previous).completed == 1);
            preload_cancel(previous);
        }
        if (i == 2) {
            preload_cancel(batch);
            CHECK(!images.lock && !idle.lock);
            break;
        }
        time_t start = time(NULL);
        if (i == 0) {
            // A game may keep a completed batch without polling it.
            while (images.lock) {
                CHECK(difftime(time(NULL), start) < 10);
            }
            while (!preload_progress(batch).completed) {
                CHECK(difftime(time(NULL), start) < 10);
            }
        } else {
            PreloadState state;
            PreloadedAsset asset;
            while (!preload_result(batch, 0, &state, &asset)) {
                CHECK(state == PRELOAD_PENDING && difftime(time(NULL), start) < 10);
            }
            CHECK(state == PRELOAD_FAILED);
        }
        CHECK(!images.lock && !idle.lock);
        previous = batch;
    }
    preload_service_destroy(service);
#else
    (void)path;
#endif
    return true;
}

static bool watch_group(const char *tile, const char *large)
{
    Vfs vfs = {0};
    PreloadSource sources[4] = {0};
    for (size_t i = 0; i < 4; ++i) {
        sources[i].kind = PRELOAD_GROUPED_IMAGE;
        CHECK(!vfs_pin_file(&vfs, i == 1 ? large : tile, &sources[i].file));
    }
    PreloadService *service = NULL;
    PreloadBatch *batch;
    CHECK(!preload_create(sources, 4, &batch));
    CHECK(!preload_start(&service, batch, true));
    CHECK(preload_interrupt(batch) == 4);
    CHECK(!preload_progress(batch).failed);
    PreloadState state;
    PreloadedAsset asset;
    CHECK(preload_result(batch, 1, &state, &asset) && state == PRELOAD_UNGROUP);
    CHECK(!preload_result(batch, 2, &state, &asset) && state == PRELOAD_READY);
    CHECK(asset.kind == PRELOAD_IMAGE && image_backing_references(asset.image) == 3);
    preload_consume(batch, 2);
    preload_cancel(batch);
    CHECK(image_backing_references(asset.image) == 1);
    image_destroy(asset.image);
    return true;
}

static bool repeated_preloads(const char *path)
{
    Vfs vfs = {0};
    PreloadSource sources[4] = {0};
    for (size_t i = 0; i < 4; ++i) {
        CHECK(!vfs_pin_file(&vfs, path, &sources[i].file));
        sources[i].kind = i == 1 ? PRELOAD_IMAGE : PRELOAD_SOUND;
    }
    PreloadBatch *batch;
    PreloadService *service = NULL;
    CHECK(!preload_create(sources, 4, &batch));
    size_t empty = preload_storage_size(batch);
    CHECK(!preload_start(&service, batch, true));
    PreloadProgress progress = preload_progress(batch);
    CHECK(progress.completed == 4 && progress.failed == 1);
    PreloadState state;
    PreloadedAsset asset;
    CHECK(preload_result(batch, 1, &state, &asset) && state == PRELOAD_FAILED);

    const size_t order[] = {2, 0, 3};
    Sound *taken[3];
    for (size_t i = 0; i < 3; ++i) {
        CHECK(!preload_result(batch, order[i], &state, &asset));
        CHECK(state == PRELOAD_READY && asset.kind == PRELOAD_SOUND);
        CHECK(audio_sound_backing_references(asset.sound) == 3);
        CHECK(preload_storage_size(batch) == empty + audio_sound_decoded_bytes(asset.sound));
        taken[i] = asset.sound;
        preload_consume(batch, order[i]);
    }
    CHECK(preload_storage_size(batch) == empty);
    CHECK(taken[0] != taken[1] && taken[1] != taken[2] && taken[0] != taken[2]);
    preload_cancel(batch);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(audio_sound_backing_references(taken[i]) == 3 - i);
        audio_sound_destroy(taken[i]);
    }
    return true;
}

static bool fonts(const char *path)
{
    AssetCache cache = {.virtual_time = true};
    FontStore store = {.idle = &cache};
    FileBytes bytes;
    Font *outline, *texture;
    Image *sheet;
    CHECK(read_asset(path, &bytes));
    CHECK(!font_load(&store, bytes, 0, &outline));
    font_destroy(outline);
    FontBacking *backing = store.faces;
    CHECK(backing && cache.count == 1 && cache.bytes >= bytes.count);
    CHECK(read_asset(path, &bytes));
    CHECK(!font_load(&store, bytes, 0, &outline) && store.faces == backing);
    CHECK(!image_create(3, 3, UINT32_C(0xff00ffff), &sheet));
    CHECK(!image_set_pixel(sheet, 1, 1, UINT32_C(0xffffffff)));
    CHECK(!font_texture(&store, sheet, text_from_cstr("X"), (TextureFontOptions){0}, &texture));
    image_destroy(sheet);
    CHECK(!font_add_fallback(texture, outline));
    font_destroy(outline);
    asset_cache_collect(&cache, 2 * ASSET_CACHE_IDLE_NS);
    bool has_glyph = false;
    CHECK(!font_has_glyph(texture, text_from_cstr("A"), &has_glyph) && has_glyph);
    CHECK(!cache.count);
    font_destroy(texture);
    CHECK(cache.count == 2);
    asset_cache_close(&cache);
    CHECK(!store.faces && !cache.bytes);
    font_store_destroy(&store);
    return true;
}

int main(int argc, char **argv)
{
    return argc != 4 || !pressure_and_expiration() || !images() || !bmp_rows() || !svg_preload() ||
           !image_preload(IMAGE_JPEG, false) || !image_preload(IMAGE_WEBP, false) ||
           !image_preload(IMAGE_WEBP, true) || !resampled_capacity() || !decoded_sounds(argv[1]) ||
           !watch_group(argv[3], argv[2]) || !repeated_preloads(argv[1]) || !preload_lock_lifetime(argv[1]) ||
           !interruptible_read(argv[2]) || !fonts(argv[2]) || !idle_preload(argv[3]);
}
