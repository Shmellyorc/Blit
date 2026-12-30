#include "audio.h"
#include "audio_bus.h"
#include "miniaudio_backend.h"

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_mutex.h>
#include <errno.h>
#include <miniaudio.h>
#include <monocypher.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { AUDIO_SOUND_FRAME_LIMIT = 10 * 60 * AUDIO_RATE, AUDIO_VOICE_LIMIT = 4096, AUDIO_READ_BLOCK = 4096,
       AUDIO_STREAM_MIX_BLOCK = 1024, AUDIO_STREAM_VOICE_LIMIT = 128 };

struct SoundBacking {
    SoundCache *cache;
    SoundBacking *previous;
    SoundBacking *next;
    AssetIdle idle;
    float *pcm;
    VfsSource source;
    uint64_t frames;
    size_t pcm_capacity;
    unsigned rate;
    size_t references;
    uint8_t digest[32];
};

struct Sound {
    SoundBacking *data;
};

typedef struct StreamEntry {
    const VfsSource *source;
    struct StreamEntry *next;
    SDL_AtomicInt error;
    char key[64];
} StreamEntry;

typedef struct {
    ma_vfs_callbacks callbacks;
    SDL_Mutex *lock;
    StreamEntry *head;
} StreamVfs;

typedef struct {
    FileStream file;
    uint64_t size;
    SDL_AtomicInt *error;
} StreamFile;

typedef struct {
    ma_data_source_base source;
    ma_resource_manager_data_stream paging;
    ma_atomic_uint64 cursor;
    ma_uint64 length;
    ma_uint64 loop_begin;
    ma_uint64 loop_end;
    SDL_AtomicInt looping;
    StreamEntry entry;
} VoiceStream;

typedef struct {
    ma_sound sound;
    ma_audio_buffer_ref buffer;
    SoundBacking *backing;
    VoiceStream *stream;
    AudioBus *bus;
    Value finished;
    ma_uint64 stop_at;
    Vec2 position;
    bool spatial;
    bool stopped;
} Voice;

typedef struct {
    Voice *voice;
    uint32_t generation;
    uint32_t next_free;
} VoiceSlot;

struct Audio {
    ma_engine engine;
    AudioBuses buses;
    ma_resource_manager resources;
    StreamVfs vfs;
    VoiceSlot *slots;
    size_t count;
    size_t capacity;
    size_t stream_count;
    size_t spatial_count;
    Vec2 listener;
    uint32_t first_free;
    bool offline;
    bool prime_streams;
};

static const char *const dead_voice = "audio voice has expired";

static ma_result stream_open(ma_vfs *native, const char *name, ma_uint32 mode, ma_vfs_file *result)
{
    StreamVfs *vfs = native;
    if (mode != MA_OPEN_MODE_READ) {
        return MA_ACCESS_DENIED;
    }
    StreamFile *opened = calloc(1, sizeof *opened);
    if (!opened) {
        return MA_OUT_OF_MEMORY;
    }
    if (vfs->lock) {
        SDL_LockMutex(vfs->lock);
    }
    StreamEntry *entry = vfs->head;
    while (entry && strcmp(entry->key, name)) {
        entry = entry->next;
    }
    int status = ENOENT;
    if (entry) {
        status = vfs_open_source(entry->source, &opened->file);
        opened->size = (uint64_t)entry->source->info.size;
        opened->error = &entry->error;
    }
    if (vfs->lock) {
        SDL_UnlockMutex(vfs->lock);
    }
    if (status) {
        free(opened);
        return status == ENOENT ? MA_DOES_NOT_EXIST : MA_IO_ERROR;
    }
    *result = opened;
    return MA_SUCCESS;
}

static ma_result stream_close(ma_vfs *vfs, ma_vfs_file file)
{
    (void)vfs;
    StreamFile *opened = file;
    int status = file_close(&opened->file);
    free(opened);
    return status ? MA_IO_ERROR : MA_SUCCESS;
}

static ma_result stream_read(ma_vfs *vfs, ma_vfs_file file, void *buffer, size_t count, size_t *read)
{
    (void)vfs;
    StreamFile *opened = file;
    size_t got;
    int status = file_read_into(&opened->file, buffer, count, &got);
    if (read) {
        *read = got;
    }
    if (status) {
        SDL_SetAtomicInt(opened->error, status);
    }
    return status ? MA_IO_ERROR : !got && count ? MA_AT_END : MA_SUCCESS;
}

static ma_result stream_seek(ma_vfs *vfs, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin)
{
    (void)vfs;
    StreamFile *opened = file;
    int position = origin == ma_seek_origin_start ? SEEK_SET : origin == ma_seek_origin_current ? SEEK_CUR : SEEK_END;
    return file_seek(&opened->file, (int64_t)offset, position) ? MA_BAD_SEEK : MA_SUCCESS;
}

static ma_result stream_tell(ma_vfs *vfs, ma_vfs_file file, ma_int64 *position)
{
    (void)vfs;
    StreamFile *opened = file;
    int64_t offset;
    if (file_tell(&opened->file, &offset)) {
        return MA_IO_ERROR;
    }
    *position = offset;
    return MA_SUCCESS;
}

static ma_result stream_info(ma_vfs *vfs, ma_vfs_file file, ma_file_info *info)
{
    (void)vfs;
    const StreamFile *opened = file;
    info->sizeInBytes = opened->size;
    return MA_SUCCESS;
}

static const ma_vfs_callbacks stream_callbacks = {
    .onOpen = stream_open, .onClose = stream_close, .onRead = stream_read,
    .onSeek = stream_seek, .onTell = stream_tell, .onInfo = stream_info,
};

static void set_stream_entry(StreamEntry *entry, const VfsSource *source)
{
    const char *extension = strrchr(source->name, '.');
    if (!extension || strlen(extension) > 8 || strchr(extension, '/')) {
        extension = "";
    }
    entry->source = source;
    snprintf(entry->key, sizeof entry->key, "stream-%p%s", (void *)entry, extension);
}

static void register_stream(StreamVfs *vfs, StreamEntry *entry)
{
    SDL_LockMutex(vfs->lock);
    entry->next = vfs->head;
    vfs->head = entry;
    SDL_UnlockMutex(vfs->lock);
}

static void unregister_stream(StreamVfs *vfs, StreamEntry *entry)
{
    SDL_LockMutex(vfs->lock);
    StreamEntry **link = &vfs->head;
    while (*link != entry) {
        link = &(*link)->next;
    }
    *link = entry->next;
    SDL_UnlockMutex(vfs->lock);
}

static ma_result voice_stream_read(ma_data_source *source, void *buffer, ma_uint64 count, ma_uint64 *frames)
{
    VoiceStream *stream = source;
    if (SDL_GetAtomicInt(&stream->entry.error)) {
        *frames = 0;
        return MA_AT_END;
    }
    ma_uint64 read = 0;
    ma_result status = ma_resource_manager_data_stream_read_pcm_frames(&stream->paging, buffer, count, &read);
    ma_uint64 cursor = blit_audio_atomic_get(&stream->cursor) + read;
    if (SDL_GetAtomicInt(&stream->looping) && cursor >= stream->loop_end) {
        cursor = stream->loop_begin + (cursor - stream->loop_end) % (stream->loop_end - stream->loop_begin);
    }
    blit_audio_atomic_set(&stream->cursor, cursor);
    *frames = read;
    return status == MA_AT_END && read ? MA_SUCCESS : status;
}

static ma_result voice_stream_seek(ma_data_source *source, ma_uint64 frame)
{
    VoiceStream *stream = source;
    if (SDL_GetAtomicInt(&stream->looping) && frame >= stream->loop_end) {
        frame = stream->loop_begin;
    }
    ma_result status = ma_resource_manager_data_stream_seek_to_pcm_frame(&stream->paging, frame);
    if (status == MA_SUCCESS) {
        blit_audio_atomic_set(&stream->cursor, frame);
    }
    return status;
}

static ma_result voice_stream_format(ma_data_source *source, ma_format *format, ma_uint32 *channels,
                                     ma_uint32 *rate, ma_channel *channel_map, size_t capacity)
{
    VoiceStream *stream = source;
    return ma_resource_manager_data_stream_get_data_format(&stream->paging, format, channels, rate, channel_map, capacity);
}

static ma_result voice_stream_cursor(ma_data_source *source, ma_uint64 *cursor)
{
    VoiceStream *stream = source;
    *cursor = blit_audio_atomic_get(&stream->cursor);
    return MA_SUCCESS;
}

static ma_result voice_stream_length(ma_data_source *source, ma_uint64 *length)
{
    const VoiceStream *stream = source;
    *length = stream->length;
    return MA_SUCCESS;
}

static ma_result voice_stream_loop(ma_data_source *source, ma_bool32 looping)
{
    VoiceStream *stream = source;
    SDL_SetAtomicInt(&stream->looping, looping != MA_FALSE);
    return ma_resource_manager_data_stream_set_looping(&stream->paging, looping);
}

static const ma_data_source_vtable voice_stream_vtable = {
    voice_stream_read, voice_stream_seek, voice_stream_format, voice_stream_cursor, voice_stream_length,
    voice_stream_loop, MA_DATA_SOURCE_SELF_MANAGED_RANGE_AND_LOOP_POINT,
};

static ma_result initialize_voice_stream(Audio *audio, Voice *voice, const AudioPlay *options,
                                         ma_uint64 loop_start, ma_uint64 loop_end)
{
    VoiceStream *stream = calloc(1, sizeof *stream);
    if (!stream) {
        return MA_OUT_OF_MEMORY;
    }
    ma_data_source_config source = ma_data_source_config_init();
    source.vtable = &voice_stream_vtable;
    ma_result status = ma_data_source_init(&source, &stream->source);
    if (status != MA_SUCCESS) {
        free(stream);
        return status;
    }
    stream->length = voice->backing->frames;
    stream->loop_begin = loop_start;
    stream->loop_end = options->custom_loop ? loop_end : stream->length;
    SDL_SetAtomicInt(&stream->looping, options->loop);
    set_stream_entry(&stream->entry, &voice->backing->source);
    register_stream(&audio->vfs, &stream->entry);
    ma_resource_manager_data_source_config config = ma_resource_manager_data_source_config_init();
    config.pFilePath = stream->entry.key;
    config.flags = MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_UNKNOWN_LENGTH;
    config.isLooping = options->loop;
    if (options->custom_loop) {
        config.loopPointBegInPCMFrames = loop_start;
        config.loopPointEndInPCMFrames = loop_end;
    }
    // Only the worker applies the loop range. Clamping it again in the mixer causes asynchronous seeks at every wrap.
    status = ma_resource_manager_data_stream_init_ex(&audio->resources, &config, &stream->paging);
    if (status != MA_SUCCESS) {
        unregister_stream(&audio->vfs, &stream->entry);
        ma_data_source_uninit(&stream->source);
        free(stream);
        return status;
    }
    voice->stream = stream;
    return MA_SUCCESS;
}

// The mixer reads immutable PCM via each voice's own buffer. Only
// control-thread ownership and loader publication use this lock.
static SDL_Mutex *lock_cache(SoundCache *cache)
{
    return cache ? asset_cache_lock(&cache->lock) : NULL;
}

static void destroy_backing(void *context)
{
    SoundBacking *backing = context;
    SDL_Mutex *lock = lock_cache(backing->cache);
    if (backing->previous) {
        backing->previous->next = backing->next;
    } else if (backing->cache) {
        backing->cache->head = backing->next;
    }
    if (backing->next) {
        backing->next->previous = backing->previous;
    }
    asset_cache_unlock(lock);
    free(backing->pcm);
    vfs_release_source(&backing->source);
    free(backing);
}

static bool retain_backing(SoundBacking *backing)
{
    SDL_Mutex *lock = lock_cache(backing->cache);
    size_t previous = backing->references;
    if (previous < SIZE_MAX) {
        ++backing->references;
    }
    asset_cache_unlock(lock);
    if (!previous) {
        asset_cache_reactivate(&backing->idle);
    }
    return previous < SIZE_MAX;
}

static void release_backing(SoundBacking *backing)
{
    SDL_Mutex *lock = lock_cache(backing->cache);
    bool last = !--backing->references;
    asset_cache_unlock(lock);
    if (last &&
        !(backing->cache && backing->pcm &&
          asset_cache_keep(backing->cache->idle, &backing->idle,
                           sizeof *backing + backing->pcm_capacity * AUDIO_CHANNELS * sizeof *backing->pcm,
                           backing, destroy_backing))) {
        destroy_backing(backing);
    }
}

static const char *sound_handle(SoundBacking *backing, Sound **result)
{
    Sound *sound = malloc(sizeof *sound);
    if (!sound) {
        return "out of memory allocating sound handle";
    }
    if (!retain_backing(backing)) {
        free(sound);
        return "sound backing reference limit exceeded";
    }
    sound->data = backing;
    *result = sound;
    return NULL;
}

static void remember_sound(SoundCache *cache, SoundBacking *backing)
{
    SDL_Mutex *lock = lock_cache(cache);
    backing->cache = cache;
    backing->next = cache->head;
    if (cache->head) {
        cache->head->previous = backing;
    }
    cache->head = backing;
    asset_cache_unlock(lock);
}

static const char *publish_sound(SoundCache *cache, SoundBacking *backing, Sound **result)
{
    const char *failure = sound_handle(backing, result);
    if (!failure && cache) {
        remember_sound(cache, backing);
    }
    return failure;
}

const char *audio_sound_copy(Sound *source, Sound **result)
{
    return sound_handle(source->data, result);
}

void audio_sound_destroy(Sound *sound)
{
    if (sound) {
        release_backing(sound->data);
        free(sound);
    }
}

bool audio_sound_streaming(const Sound *sound)
{
    return sound->data->source.name != NULL;
}

double audio_sound_length(const Sound *sound)
{
    return (double)sound->data->frames / sound->data->rate;
}

static const char *decoder_failure(ma_result status)
{
    return status == MA_ERROR ? "cannot decode sound, expected WAV, FLAC, MP3 or Ogg Vorbis" :
                               ma_result_description(status);
}

static const char *decode_pcm(FileBytes encoded, SoundBacking *data, SDL_AtomicInt *canceled)
{
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, AUDIO_CHANNELS, AUDIO_RATE);
    ma_decoder decoder;
    ma_result status = ma_decoder_init_memory(encoded.data, encoded.count, &config, &decoder);
    if (status != MA_SUCCESS) {
        return decoder_failure(status);
    }
    const char *failure = NULL;
    while (status == MA_SUCCESS) {
        // An abandoned batch can have a replacement waiting on this worker.
        // Finish the current decoder call, then discard the partial PCM.
        if (canceled && SDL_GetAtomicInt(canceled)) {
            failure = "sound decoding canceled";
            break;
        }
#ifndef __EMSCRIPTEN__
        // A large realloc on the worker can stall the game thread in free().
        // After the first full block, try a bounded reservation. Do not add
        // a block for EOF: a one-frame resampling error can double capacity.
        if (canceled && data->frames == AUDIO_READ_BLOCK) {
            enum { RESERVE_LIMIT = 64 * 1024 * 1024 / (AUDIO_CHANNELS * sizeof(float)) };
            ma_uint64 hint = blit_audio_length_hint(&decoder);
            if (hint > AUDIO_READ_BLOCK && hint <= AUDIO_SOUND_FRAME_LIMIT) {
                size_t frames = hint < RESERVE_LIMIT ? (size_t)hint : RESERVE_LIMIT;
                (void)reserve(&data->pcm, &data->pcm_capacity, frames, AUDIO_CHANNELS * sizeof *data->pcm);
            }
        }
#endif
        size_t remaining = AUDIO_SOUND_FRAME_LIMIT - (size_t)data->frames;
        if (!remaining) {
            float overflow[AUDIO_CHANNELS];
            ma_uint64 got = 0;
            status = ma_decoder_read_pcm_frames(&decoder, overflow, 1, &got);
            if (got) {
                failure = "decoded sound exceeds ten minutes";
            }
            break;
        }
        size_t block = remaining < AUDIO_READ_BLOCK ? remaining : AUDIO_READ_BLOCK;
        if (!reserve(&data->pcm, &data->pcm_capacity, (size_t)data->frames + block, AUDIO_CHANNELS * sizeof *data->pcm)) {
            failure = "out of memory decoding sound";
            break;
        }
        ma_uint64 got = 0;
        status = ma_decoder_read_pcm_frames(&decoder, data->pcm + data->frames * AUDIO_CHANNELS, block, &got);
        data->frames += (size_t)got;
        if (!got) {
            break;
        }
    }
    ma_decoder_uninit(&decoder);
    if (!failure && status != MA_SUCCESS && status != MA_AT_END) {
        failure = decoder_failure(status);
    }
    if (!failure && canceled && data->frames && data->pcm_capacity / 2 >= data->frames + AUDIO_READ_BLOCK) {
        // Avoid retaining a speculative allocation for a shorter clip.
        float *trimmed = realloc(data->pcm, (size_t)data->frames * AUDIO_CHANNELS * sizeof *data->pcm);
        if (trimmed) {
            data->pcm = trimmed;
            data->pcm_capacity = (size_t)data->frames;
        }
    }
    return failure ? failure : data->frames ? NULL : "audio stream contains no samples";
}

static SoundBacking *find_decoded_sound(SoundCache *cache, const uint8_t digest[32])
{
    for (SoundBacking *sound = cache->head; sound; sound = sound->next) {
        if (sound->pcm && !memcmp(sound->digest, digest, sizeof sound->digest)) {
            return sound;
        }
    }
    return NULL;
}

void audio_publish_preloaded(SoundCache *cache, Sound *sound)
{
    SoundBacking *prepared = sound->data;
    asset_cache_collect_now(cache->idle);
    if (prepared->cache == cache) {
        return;
    }
    SoundBacking *shared = find_decoded_sound(cache, prepared->digest);
    if (shared && retain_backing(shared)) {
        sound->data = shared;
        release_backing(prepared);
    } else {
        remember_sound(cache, prepared);
    }
}

static size_t decoded_bytes(const SoundBacking *backing)
{
    return backing->pcm ? (size_t)backing->frames * AUDIO_CHANNELS * sizeof(float) : 0;
}

size_t audio_sound_decoded_bytes(const Sound *sound)
{
    return decoded_bytes(sound->data);
}

const char *audio_preload_live(SoundCache *cache, const uint8_t digest[32], size_t available,
                               size_t *bytes, Sound **result)
{
    *bytes = 0;
    *result = NULL;
    SoundBacking *backing = find_decoded_sound(cache, digest);
    if (!backing || !backing->references || backing->references == SIZE_MAX) {
        return NULL;
    }
    *bytes = decoded_bytes(backing);
    return *bytes <= available ? sound_handle(backing, result) : NULL;
}

void audio_sound_swap_backing(Sound *sound, Sound *replacement)
{
    SoundBacking *previous = sound->data;
    sound->data = replacement->data;
    replacement->data = previous;
}

size_t audio_sound_backing_references(const Sound *sound)
{
    SDL_Mutex *lock = lock_cache(sound->data->cache);
    size_t references = sound->data->references;
    asset_cache_unlock(lock);
    return references;
}

const char *audio_sound_decode(SoundCache *cache, FileBytes encoded, Sound **result)
{
    if (!encoded.count || encoded.count > AUDIO_INPUT_LIMIT) {
        return "sound input is empty or exceeds 128 MiB";
    }
    uint8_t digest[32];
    crypto_blake2b(digest, sizeof digest, encoded.data, encoded.count);
    if (cache) {
        asset_cache_collect_now(cache->idle);
        SoundBacking *existing = find_decoded_sound(cache, digest);
        if (existing) {
            return sound_handle(existing, result);
        }
    }
    const char *failure = audio_decode_prehashed(encoded, digest, NULL, result);
    if (!failure && cache) {
        remember_sound(cache, (*result)->data);
    }
    return failure;
}

const char *audio_decode_prehashed(FileBytes encoded, const uint8_t digest[32],
                                   struct SDL_AtomicInt *canceled, Sound **result)
{
    if (!encoded.count || encoded.count > AUDIO_INPUT_LIMIT) {
        return "sound input is empty or exceeds 128 MiB";
    }
    SoundBacking *data = calloc(1, sizeof *data);
    if (!data) {
        return "out of memory allocating sound data";
    }
    data->references = 1;
    data->rate = AUDIO_RATE;
    const char *failure = decode_pcm(encoded, data, canceled);
    if (!failure) {
        memcpy(data->digest, digest, sizeof data->digest);
        failure = sound_handle(data, result);
    }
    release_backing(data);
    return failure;
}

static ma_result stream_length(ma_decoder *decoder, ma_uint64 *length)
{
    ma_result status = ma_decoder_get_length_in_pcm_frames(decoder, length);
    if ((status == MA_SUCCESS && *length) || (status != MA_SUCCESS && status != MA_NOT_IMPLEMENTED)) {
        return status;
    }
    // Some callback-based decoders, including Vorbis over VFS, expose no duration metadata.
    float block[AUDIO_READ_BLOCK * AUDIO_CHANNELS];
    *length = 0;
    for (;;) {
        ma_uint64 read = 0;
        status = ma_decoder_read_pcm_frames(decoder, block, AUDIO_READ_BLOCK, &read);
        if (*length > INT64_MAX / 2 - read) {
            return MA_TOO_BIG;
        }
        *length += read;
        if (status == MA_AT_END || (status == MA_SUCCESS && !read)) {
            return MA_SUCCESS;
        }
        if (status != MA_SUCCESS) {
            return status;
        }
    }
}

const char *audio_sound_stream(SoundCache *cache, const Vfs *vfs, const char *path, Sound **result)
{
    VfsSource source;
    int status = vfs_pin_file(vfs, path, &source);
    if (status) {
        return strerror(status);
    }
    for (SoundBacking *data = cache ? cache->head : NULL; data; data = data->next) {
        const VfsSource *current = &data->source;
        if (current->name && current->archive == source.archive && current->info.size == source.info.size &&
            current->info.modified == source.info.modified && !strcmp(current->name, source.name)) {
            vfs_release_source(&source);
            return sound_handle(data, result);
        }
    }
    StreamEntry entry = {0};
    set_stream_entry(&entry, &source);
    StreamVfs probe = {.callbacks = stream_callbacks, .head = &entry};
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, AUDIO_CHANNELS, 0);
    ma_decoder decoder;
    ma_uint64 frames = 0;
    ma_uint32 rate = 0;
    ma_result decoded = ma_decoder_init_vfs(&probe, entry.key, &config, &decoder);
    if (decoded == MA_SUCCESS) {
        decoded = stream_length(&decoder, &frames);
        rate = decoder.outputSampleRate;
        ma_decoder_uninit(&decoder);
    }
    if (decoded != MA_SUCCESS || !frames || frames > INT64_MAX / 2 || rate < 1000 || rate > 192000 ||
        SDL_GetAtomicInt(&entry.error)) {
        vfs_release_source(&source);
        if (SDL_GetAtomicInt(&entry.error)) {
            return "could not read audio stream";
        }
        if (decoded != MA_SUCCESS) {
            return decoder_failure(decoded);
        }
        return rate < 1000 || rate > 192000 ? "stream sample rate must be in 1000..192000 Hz" :
               "audio stream must have a positive, representable duration";
    }
    SoundBacking *data = calloc(1, sizeof *data);
    if (!data) {
        vfs_release_source(&source);
        return "out of memory allocating streaming sound";
    }
    data->references = 1;
    data->source = source;
    data->frames = frames;
    data->rate = rate;
    const char *failure = publish_sound(cache, data, result);
    release_backing(data);
    return failure;
}

static void count_mixed_frames(void *context, float *samples, ma_uint64 frames)
{
    (void)samples;
    AudioMetrics *metrics = context;
    atomic_fetch_add_explicit(&metrics->frames, frames, memory_order_relaxed);
    atomic_fetch_add_explicit(&metrics->callbacks, 1, memory_order_relaxed);
}

bool audio_open(Audio **result, bool offline, AudioMetrics *metrics, char *error, size_t capacity)
{
    if (*result) {
        if ((*result)->offline == offline) {
            return true;
        }
        snprintf(error, capacity, "audio output mode is already selected");
        return false;
    }
    Audio *audio = calloc(1, sizeof *audio);
    if (!audio) {
        snprintf(error, capacity, "out of memory opening audio");
        return false;
    }
    audio->vfs.callbacks = stream_callbacks;
    audio->vfs.lock = SDL_CreateMutex();
    if (!audio->vfs.lock) {
        snprintf(error, capacity, "could not create audio stream lock");
        free(audio);
        return false;
    }
    ma_resource_manager_config resources = ma_resource_manager_config_init();
    resources.pVFS = &audio->vfs;
    resources.decodedFormat = ma_format_f32;
    resources.decodedChannels = AUDIO_CHANNELS;
    bool threadless = offline;
#ifdef __EMSCRIPTEN__
    threadless = true;
#endif
    if (threadless) {
        resources.flags = MA_RESOURCE_MANAGER_FLAG_NO_THREADING;
        resources.jobThreadCount = 0;
    }
    ma_result status = ma_resource_manager_init(&resources, &audio->resources);
    if (status != MA_SUCCESS) {
        snprintf(error, capacity, "%s", ma_result_description(status));
        SDL_DestroyMutex(audio->vfs.lock);
        free(audio);
        return false;
    }
    ma_engine_config config = ma_engine_config_init();
    config.pResourceManager = &audio->resources;
    config.channels = AUDIO_CHANNELS;
    config.sampleRate = AUDIO_RATE;
    config.noDevice = offline;
    config.noAutoStart = MA_TRUE;
    if (metrics) {
        config.onProcess = count_mixed_frames;
        config.pProcessUserData = metrics;
    }
    status = ma_engine_init(&config, &audio->engine);
    if (status != MA_SUCCESS) {
        snprintf(error, capacity, "%s", ma_result_description(status));
        ma_resource_manager_uninit(&audio->resources);
        SDL_DestroyMutex(audio->vfs.lock);
        free(audio);
        return false;
    }
    const char *bus_failure = audio_buses_init(&audio->buses, ma_engine_get_node_graph(&audio->engine));
    if (bus_failure) {
        snprintf(error, capacity, "%s", bus_failure);
        ma_engine_uninit(&audio->engine);
        ma_resource_manager_uninit(&audio->resources);
        SDL_DestroyMutex(audio->vfs.lock);
        free(audio);
        return false;
    }
    if (!offline) {
        status = ma_engine_start(&audio->engine);
        if (status != MA_SUCCESS) {
            snprintf(error, capacity, "%s", ma_result_description(status));
            audio_buses_destroy(&audio->buses);
            ma_engine_uninit(&audio->engine);
            ma_resource_manager_uninit(&audio->resources);
            SDL_DestroyMutex(audio->vfs.lock);
            free(audio);
            return false;
        }
    }
    audio->offline = offline;
    *result = audio;
    return true;
}

const char *audio_backend(const Audio *audio)
{
    return audio && !audio->offline ? ma_get_backend_name(audio->engine.pDevice->pContext->backend) :
           audio ? "offline" : NULL;
}

#ifdef __EMSCRIPTEN__
const char *audio_browser_step(Audio *audio)
{
    if (!audio || audio->offline) {
        return NULL;
    }
    for (unsigned i = 0; i < 8; ++i) {
        ma_result status = ma_resource_manager_process_next_job(&audio->resources);
        if (status != MA_SUCCESS) {
            return status == MA_NO_DATA_AVAILABLE ? NULL : ma_result_description(status);
        }
    }
    return NULL;
}
#endif

bool audio_is_offline(const Audio *audio)
{
    return audio && audio->offline;
}

static void release_voice_source(Audio *audio, Voice *voice)
{
    if (voice->stream) {
        ma_resource_manager_data_stream_uninit(&voice->stream->paging);
        unregister_stream(&audio->vfs, &voice->stream->entry);
        ma_data_source_uninit(&voice->stream->source);
        free(voice->stream);
    } else {
        ma_audio_buffer_ref_uninit(&voice->buffer);
    }
}

static void release_voice(Audio *audio, uint32_t index)
{
    VoiceSlot *slot = &audio->slots[index];
    Voice *voice = slot->voice;
    ma_sound_uninit(&voice->sound);
    release_voice_source(audio, voice);
    if (voice->backing->source.name) {
        --audio->stream_count;
    }
    if (voice->spatial) --audio->spatial_count;
    release_backing(voice->backing);
    free(voice);
    slot->voice = NULL;
    if (slot->generation != UINT32_MAX) {
        ++slot->generation;
        slot->next_free = audio->first_free;
        audio->first_free = index + 1;
    }
}

void audio_destroy(Audio *audio)
{
    if (!audio) {
        return;
    }
    if (!audio->offline) {
        ma_engine_stop(&audio->engine);
    }
    for (size_t i = 0; i < audio->count; ++i) {
        if (audio->slots[i].voice) {
            release_voice(audio, (uint32_t)i);
        }
    }
    free(audio->slots);
    audio_buses_destroy(&audio->buses);
    ma_engine_uninit(&audio->engine);
    ma_resource_manager_uninit(&audio->resources);
    SDL_DestroyMutex(audio->vfs.lock);
    free(audio);
}

static Voice *find_voice_slot(const Audio *audio, ObjectHandle handle)
{
    if (!audio || !handle.generation || handle.index >= audio->count) {
        return NULL;
    }
    const VoiceSlot *slot = &audio->slots[handle.index];
    return slot->generation == handle.generation ? slot->voice : NULL;
}

static AudioFinishReason voice_end(const Audio *audio, const Voice *voice)
{
    if (voice->stopped) {
        return AUDIO_FINISH_STOPPED;
    }
    if (voice->stream && SDL_GetAtomicInt(&voice->stream->entry.error)) {
        return AUDIO_FINISH_ERROR;
    }
    if (ma_sound_at_end(&voice->sound)) {
        return AUDIO_FINISH_FINISHED;
    }
    return voice->stop_at && ma_engine_get_time_in_pcm_frames(&audio->engine) >= voice->stop_at ?
        AUDIO_FINISH_STOPPED : AUDIO_FINISH_NONE;
}

static Voice *find_voice(const Audio *audio, ObjectHandle handle)
{
    Voice *voice = find_voice_slot(audio, handle);
    return voice && voice_end(audio, voice) == AUDIO_FINISH_NONE ? voice : NULL;
}

bool audio_voice_finished(const Audio *audio, ObjectHandle handle, Value *signal)
{
    Voice *voice = find_voice_slot(audio, handle);
    if (!voice) {
        return false;
    }
    *signal = voice->finished;
    return true;
}

void audio_voice_bind_finished(Audio *audio, ObjectHandle handle, Value signal)
{
    find_voice_slot(audio, handle)->finished = signal;
}

bool audio_take_completion(Audio *audio, size_t *index, AudioCompletion *completion)
{
    while (audio && *index < audio->count) {
        size_t slot = (*index)++;
        Voice *voice = audio->slots[slot].voice;
        AudioFinishReason reason = voice ? voice_end(audio, voice) : AUDIO_FINISH_NONE;
        if (reason != AUDIO_FINISH_NONE) {
            Value signal = voice->finished;
            release_voice(audio, (uint32_t)slot);
            if (signal.kind == VALUE_SIGNAL) {
                *completion = (AudioCompletion){signal, reason};
                return true;
            }
        }
    }
    return false;
}

bool audio_has_finish_deadline(Audio *audio, bool allow_device)
{
    for (size_t i = 0; audio && i < audio->count; ++i) {
        Voice *voice = audio->slots[i].voice;
        if (voice && voice->finished.kind == VALUE_SIGNAL && (voice_end(audio, voice) != AUDIO_FINISH_NONE ||
            (allow_device && !audio->offline && (voice->stop_at ||
             (ma_sound_is_playing(&voice->sound) && !blit_audio_looping(&voice->sound)))))) {
            return true;
        }
    }
    return false;
}

static void expire_unobserved_voices(Audio *audio)
{
    if (!audio) {
        return;
    }
    for (size_t i = 0; i < audio->count; ++i) {
        Voice *voice = audio->slots[i].voice;
        if (voice && voice->finished.kind != VALUE_SIGNAL && voice_end(audio, voice) != AUDIO_FINISH_NONE) {
            release_voice(audio, (uint32_t)i);
        }
    }
}

static bool property_value(AudioProperty property, double value)
{
    switch (property) {
    case AUDIO_VOLUME: return value >= 0 && value <= 16;
    case AUDIO_PITCH: return value >= 0.05 && value <= 8;
    case AUDIO_PAN: return value >= -1 && value <= 1;
    case AUDIO_SEEK: return value >= 0 && value <= (double)INT64_MAX / (double)AUDIO_RATE;
    }
    return false;
}

static ma_result start_voice(Audio *audio, Voice *voice, const AudioPlay *options, ma_uint64 loop_start, ma_uint64 loop_end)
{
    SoundBacking *backing = voice->backing;
    ma_sound_config config = ma_sound_config_init_2(&audio->engine);
    config.flags = MA_SOUND_FLAG_NO_SPATIALIZATION;
    config.pInitialAttachment = &voice->bus->direct;
    config.isLooping = options->loop;
    if (backing->source.name) {
        ma_result status = initialize_voice_stream(audio, voice, options, loop_start, loop_end);
        if (status != MA_SUCCESS) {
            return status;
        }
        config.pDataSource = &voice->stream->source;
    } else {
        ma_result status = ma_audio_buffer_ref_init(ma_format_f32, AUDIO_CHANNELS, backing->pcm,
                                                    backing->frames, &voice->buffer);
        if (status != MA_SUCCESS) {
            return status;
        }
        voice->buffer.sampleRate = AUDIO_RATE;
        config.pDataSource = (ma_data_source *)&voice->buffer;
        if (options->custom_loop) {
            config.loopPointBegInPCMFrames = loop_start;
            config.loopPointEndInPCMFrames = loop_end;
        }
    }
    ma_result status = ma_sound_init_ex(&audio->engine, &config, &voice->sound);
    if (status != MA_SUCCESS) {
        release_voice_source(audio, voice);
        return status;
    }
    voice->sound.blitLoopBegin = loop_start;
    voice->sound.blitLoopEnd = options->custom_loop ? loop_end : backing->frames;
    blit_audio_set_loop(&voice->sound, options->loop);
    ma_sound_set_volume(&voice->sound, (float)options->volume);
    ma_sound_set_pitch(&voice->sound, (float)options->pitch);
    ma_sound_set_pan_mode(&voice->sound, ma_pan_mode_balance);
    ma_sound_set_pan(&voice->sound, (float)options->pan);
    status = ma_sound_start(&voice->sound);
    if (status != MA_SUCCESS) {
        ma_sound_uninit(&voice->sound);
        release_voice_source(audio, voice);
    }
    return status;
}

const char *audio_play(Audio *audio, Sound *sound, const AudioPlay *options, ObjectHandle *handle)
{
    if (!property_value(AUDIO_VOLUME, options->volume) || !property_value(AUDIO_PITCH, options->pitch) ||
        !property_value(AUDIO_PAN, options->pan)) {
        return "volumes must be in 0..16, pitch in 0.05..8 and pan in -1..1";
    }
    AudioBus *bus = options->bus.data ? audio_buses_find(&audio->buses, options->bus) : audio->buses.items[0];
    if (!bus) {
        return "audio bus does not exist";
    }
    ma_uint64 loop_start = 0, loop_end = 0;
    if (options->custom_loop) {
        double length = audio_sound_length(sound);
        if (!(options->loop_start >= 0 && options->loop_end > options->loop_start && options->loop_end <= length)) {
            return "loop points must be ordered positions inside the sound";
        }
        loop_start = (ma_uint64)llround(options->loop_start * sound->data->rate);
        loop_end = (ma_uint64)llround(options->loop_end * sound->data->rate);
        if (loop_end <= loop_start) {
            return "loop points must be at least one sample apart";
        }
    }
    expire_unobserved_voices(audio);
    if (sound->data->source.name && audio->stream_count >= AUDIO_STREAM_VOICE_LIMIT) {
        return "streaming voice capacity exceeded";
    }
    if (!audio->first_free && (audio->count >= AUDIO_VOICE_LIMIT ||
        !reserve(&audio->slots, &audio->capacity, audio->count + 1, sizeof *audio->slots))) {
        return "audio voice capacity exceeded";
    }
    Voice *voice = calloc(1, sizeof *voice);
    if (!voice) {
        return "out of memory starting audio voice";
    }
    SoundBacking *backing = sound->data;
    voice->backing = backing;
    voice->bus = bus;
    if (!retain_backing(backing)) {
        free(voice);
        return "sound backing reference limit exceeded";
    }
    ma_result status = start_voice(audio, voice, options, loop_start, loop_end);
    if (status != MA_SUCCESS) {
        release_backing(backing);
        free(voice);
        return ma_result_description(status);
    }
    uint32_t index;
    if (audio->first_free) {
        index = audio->first_free - 1;
        audio->first_free = audio->slots[index].next_free;
    } else {
        index = (uint32_t)audio->count++;
        audio->slots[index] = (VoiceSlot){.generation = 1};
    }
    audio->slots[index].voice = voice;
    if (voice->stream) {
        ++audio->stream_count;
    }
    *handle = (ObjectHandle){index, audio->slots[index].generation};
    return NULL;
}

bool audio_voice_alive(const Audio *audio, ObjectHandle handle)
{
    return find_voice(audio, handle) != NULL;
}

size_t audio_voice_count(const Audio *audio)
{
    size_t count = 0;
    for (size_t i = 0; audio && i < audio->count; ++i) {
        const Voice *voice = audio->slots[i].voice;
        count += voice && voice_end(audio, voice) == AUDIO_FINISH_NONE;
    }
    return count;
}

bool audio_voice_playing(const Audio *audio, ObjectHandle handle)
{
    Voice *voice = find_voice(audio, handle);
    return voice && ma_sound_is_playing(&voice->sound);
}

static void schedule_stream_prime(Audio *audio, Voice *voice)
{
    if (audio->offline && voice->stream) {
        audio->prime_streams = true;
    }
}

static ma_result resume_voice(Audio *audio, Voice *voice)
{
    schedule_stream_prime(audio, voice);
    return ma_sound_start(&voice->sound);
}

const char *audio_voice_pause(Audio *audio, ObjectHandle handle, bool pause)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    ma_result status = pause ? ma_sound_stop(&voice->sound) : resume_voice(audio, voice);
    return status == MA_SUCCESS ? NULL : ma_result_description(status);
}

const char *audio_voice_stop(Audio *audio, ObjectHandle handle)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    ma_result status = ma_sound_stop(&voice->sound);
    if (status != MA_SUCCESS) {
        return ma_result_description(status);
    }
    voice->stopped = true;
    return NULL;
}

const char *audio_voice_set(Audio *audio, ObjectHandle handle, AudioProperty property, double value)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    if (!property_value(property, value)) {
        return "audio property value is outside the supported range";
    }
    switch (property) {
    case AUDIO_VOLUME: ma_sound_set_volume(&voice->sound, (float)value); break;
    case AUDIO_PITCH: ma_sound_set_pitch(&voice->sound, (float)value); break;
    case AUDIO_PAN: ma_sound_set_pan(&voice->sound, (float)value); break;
    case AUDIO_SEEK: {
        unsigned rate = voice->backing->rate;
        if (value >= (double)voice->backing->frames / rate) {
            return "seek position is outside the sound";
        }
        schedule_stream_prime(audio, voice);
        ma_uint64 frame = (ma_uint64)(value * rate);
        // A cursor converted to seconds can multiply back to just below
        // its frame. Preserve exact round trips and floor other positions.
        if ((double)(frame + 1) / rate == value) {
            ++frame;
        }
        ma_result status = ma_sound_seek_to_pcm_frame(&voice->sound, frame);
        return status == MA_SUCCESS ? NULL : ma_result_description(status);
    }
    }
    return NULL;
}

const char *audio_voice_cursor(Audio *audio, ObjectHandle handle, double *seconds)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    *seconds = (double)blit_audio_cursor(&voice->sound) / voice->backing->rate;
    return NULL;
}

const char *audio_voice_repeat(Audio *audio, ObjectHandle handle, bool repeat)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    blit_audio_set_loop(&voice->sound, repeat);
    schedule_stream_prime(audio, voice);
    return NULL;
}

const char *audio_voice_fade(Audio *audio, ObjectHandle handle, double volume, double seconds)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    if (!(volume >= 0 && volume <= 1 && seconds >= 0 && seconds <= 3600)) {
        return "fade gain must be within 0..1 and duration within 0..3600 seconds";
    }
    ma_sound_set_fade_in_pcm_frames(&voice->sound, -1.0f, (float)volume, (ma_uint64)llround(seconds * (double)AUDIO_RATE));
    return NULL;
}

const char *audio_crossfade(Audio *audio, ObjectHandle from, ObjectHandle to, double seconds)
{
    Voice *outgoing = find_voice(audio, from);
    Voice *incoming = find_voice(audio, to);
    if (!outgoing || !incoming) {
        return dead_voice;
    }
    if (outgoing == incoming || !ma_sound_is_playing(&outgoing->sound) || incoming->stop_at) {
        return "crossfade requires a playing source and a distinct destination without a scheduled stop";
    }
    if (!(seconds >= 0 && seconds <= 3600)) {
        return "crossfade duration must be within 0..3600 seconds";
    }
    ma_uint64 frames = (ma_uint64)llround(seconds * (double)AUDIO_RATE);
    ma_uint64 now = ma_engine_get_time_in_pcm_frames(&audio->engine);
    if (frames > UINT64_MAX - now) {
        return "crossfade deadline exceeds the mixer clock range";
    }
    ma_sound_set_fade_start_in_pcm_frames(&incoming->sound, frames ? 0.0f : 1.0f, 1, frames, now);
    ma_result status = resume_voice(audio, incoming);
    if (status != MA_SUCCESS) {
        return ma_result_description(status);
    }
    if (!frames) {
        return audio_voice_stop(audio, from);
    }
    outgoing->stop_at = now + frames;
    ma_sound_set_stop_time_with_fade_in_pcm_frames(&outgoing->sound, outgoing->stop_at, frames);
    return NULL;
}

static AudioBus *find_bus(Audio *audio, Text name)
{
    return audio ? audio_buses_find(&audio->buses, name) : NULL;
}

const char *audio_bus_create(Audio *audio, Text name, Text parent_name)
{
    AudioBus *parent = find_bus(audio, parent_name);
    return parent ? audio_buses_create(&audio->buses, name, parent) : "parent audio bus does not exist";
}

const char *audio_bus_rename(Audio *audio, Text name, Text new_name)
{
    AudioBus *bus = find_bus(audio, name);
    return bus ? audio_buses_rename(&audio->buses, bus, new_name) : "audio bus does not exist";
}

const char *audio_bus_route(Audio *audio, Text name, Text parent_name)
{
    AudioBus *bus = find_bus(audio, name);
    AudioBus *parent = find_bus(audio, parent_name);
    return bus && parent ? audio_buses_route(&audio->buses, bus, parent) : "audio bus or parent does not exist";
}

const char *audio_bus_parent(Audio *audio, Text name, Text *parent)
{
    AudioBus *bus = find_bus(audio, name);
    if (!bus) {
        return "audio bus does not exist";
    }
    *parent = bus->parent ? bus->parent->name : (Text){0};
    return NULL;
}

static const char *route_voice(Voice *voice, AudioBus *bus)
{
    if (voice->bus != bus) {
        ma_result status = ma_node_attach_output_bus(&voice->sound, 0, &bus->direct, 0);
        if (status != MA_SUCCESS) {
            return ma_result_description(status);
        }
        voice->bus = bus;
    }
    return NULL;
}

const char *audio_bus_remove(Audio *audio, Text name)
{
    AudioBus *bus = find_bus(audio, name);
    if (!bus || !bus->parent) {
        return bus ? "Master cannot be removed" : "audio bus does not exist";
    }
    for (size_t i = 0; i < audio->count; ++i) {
        Voice *voice = audio->slots[i].voice;
        if (voice && voice->bus == bus) {
            const char *failure = route_voice(voice, bus->parent);
            if (failure) {
                return failure;
            }
        }
    }
    audio_buses_remove(&audio->buses, bus);
    return NULL;
}

const char *audio_bus_set(Audio *audio, Text name, AudioBusProperty property, double value)
{
    AudioBus *bus = find_bus(audio, name);
    if (!bus) {
        return "audio bus does not exist";
    }
    switch (property) {
    case AUDIO_BUS_VOLUME:
        if (!property_value(AUDIO_VOLUME, value)) {
            return "audio bus volume must be in 0..16";
        }
        bus->volume = (float)value;
        break;
    case AUDIO_BUS_MUTE: bus->muted = value != 0; break;
    case AUDIO_BUS_SOLO: bus->solo = value != 0; break;
    }
    audio_buses_refresh(&audio->buses);
    return NULL;
}

const char *audio_voice_route(Audio *audio, ObjectHandle handle, Text name)
{
    Voice *voice = find_voice(audio, handle);
    AudioBus *bus = find_bus(audio, name);
    return !voice ? dead_voice : !bus ? "audio bus does not exist" : route_voice(voice, bus);
}

const char *audio_voice_bus(Audio *audio, ObjectHandle handle, Text *name)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    *name = voice->bus->name;
    return NULL;
}

const char *audio_effect_add(Audio *audio, Text name, const AudioEffectOptions *options, int64_t *id)
{
    AudioBus *bus = find_bus(audio, name);
    return bus ? audio_bus_add_effect(&audio->buses, bus, options, id) : "audio bus does not exist";
}

const char *audio_effect_remove(Audio *audio, Text name, int64_t id)
{
    AudioBus *bus = find_bus(audio, name);
    return bus ? audio_bus_remove_effect(&audio->buses, bus, id) : "audio bus does not exist";
}

const char *audio_effect_move(Audio *audio, Text name, int64_t id, int64_t position)
{
    AudioBus *bus = find_bus(audio, name);
    return bus ? audio_bus_move_effect(bus, id, position) : "audio bus does not exist";
}

const char *audio_effect_clear(Audio *audio, Text name)
{
    AudioBus *bus = find_bus(audio, name);
    if (!bus) {
        return "audio bus does not exist";
    }
    audio_bus_clear_effects(&audio->buses, bus);
    return NULL;
}

static bool audio_position(Vec2 position)
{
    return fabs(position.x) <= 1e9 && fabs(position.y) <= 1e9;
}

// World coordinates stay on the control thread. The mixer listener stays at
// the origin and receives only the relative vector via miniaudio's atomic setter.
static void place_voice(Voice *voice, Vec2 listener)
{
    ma_sound_set_position(&voice->sound, (float)(voice->position.x - listener.x), 0,
                          (float)(listener.y - voice->position.y));
}

const char *audio_voice_spatial(Audio *audio, ObjectHandle handle, Vec2 position, double minimum, double maximum)
{
    Voice *voice = find_voice(audio, handle);
    if (!voice) {
        return dead_voice;
    }
    if (!audio_position(position) || !(minimum >= 0 && maximum > minimum && maximum <= 1e9)) {
        return "invalid spatial position or attenuation distances";
    }
    ma_sound_set_attenuation_model(&voice->sound, ma_attenuation_model_linear);
    float near_distance = (float)minimum, far_distance = (float)maximum;
    bool collapsed = near_distance == far_distance;
    if (collapsed) {
        // Equal bounds disable attenuation. Keep the closer endpoint
        // and move the other one outward by one mixer step.
        if (near_distance - minimum > maximum - far_distance) {
            near_distance = nextafterf(far_distance, 0.0f);
        } else {
            far_distance = nextafterf(near_distance, INFINITY);
        }
    }
    ma_sound_set_min_distance(&voice->sound, near_distance);
    ma_sound_set_max_distance(&voice->sound, far_distance);
    // The vector is already listener-relative. A second orientation
    // transform can move it by more than the entire corrected interval.
    ma_positioning positioning = collapsed ? ma_positioning_relative : ma_positioning_absolute;
    if (ma_sound_get_positioning(&voice->sound) != positioning) {
        ma_sound_set_positioning(&voice->sound, positioning);
    }
    voice->position = position;
    place_voice(voice, audio->listener);
    if (!voice->spatial) {
        voice->spatial = true;
        ++audio->spatial_count;
        ma_sound_set_spatialization_enabled(&voice->sound, MA_TRUE);
    }
    return NULL;
}

const char *audio_listener(Audio *audio, Vec2 position)
{
    if (!audio_position(position)) {
        return "invalid listener position";
    }
    if (position.x == audio->listener.x && position.y == audio->listener.y) return NULL;
    audio->listener = position;
    size_t remaining = audio->spatial_count;
    for (size_t i = 0; remaining && i < audio->count; ++i) {
        Voice *voice = audio->slots[i].voice;
        if (voice && voice->spatial) {
            place_voice(voice, position);
            --remaining;
        }
    }
    return NULL;
}

const char *audio_render(Audio *audio, size_t frames, float **output)
{
    if (!audio_is_offline(audio)) {
        return "render requires offline audio output";
    }
    if (!frames || frames > 480000) {
        return "offline audio render requires 1..480000 frames";
    }
    float *pcm = malloc(frames * AUDIO_CHANNELS * sizeof *pcm);
    if (!pcm) {
        return "out of memory rendering audio";
    }
    // Queue stream seeks before processing offline jobs so even a one-frame
    // render starts on the new page. Coalesce repeated requests per voice.
    if (audio->prime_streams) {
        for (size_t i = 0; i < audio->count; ++i) {
            Voice *voice = audio->slots[i].voice;
            if (voice && voice->stream && ma_sound_is_playing(&voice->sound)) {
                blit_audio_prepare(&voice->sound);
            }
        }
        audio->prime_streams = false;
    }
    size_t mixed = 0;
    while (mixed < frames) {
        // Refill decoder pages outside the graph, where device mode uses a worker.
        ma_result status;
        do {
            status = ma_resource_manager_process_next_job(&audio->resources);
        } while (status == MA_SUCCESS);
        if (status != MA_NO_DATA_AVAILABLE) {
            free(pcm);
            return ma_result_description(status);
        }
        size_t remaining = frames - mixed;
        size_t block = remaining < AUDIO_STREAM_MIX_BLOCK ? remaining : AUDIO_STREAM_MIX_BLOCK;
        ma_uint64 read = 0;
        status = ma_engine_read_pcm_frames(&audio->engine, pcm + mixed * AUDIO_CHANNELS, block, &read);
        if (status != MA_SUCCESS || read != block) {
            free(pcm);
            return status != MA_SUCCESS ? ma_result_description(status) : "offline audio engine returned incomplete output";
        }
        mixed += (size_t)read;
    }
    *output = pcm;
    return NULL;
}
