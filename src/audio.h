#ifndef BLIT_AUDIO_H
#define BLIT_AUDIO_H

#include "asset_cache.h"
#include "value.h"
#include "vfs.h"
#include <stdatomic.h>

struct SDL_AtomicInt;
typedef struct Audio Audio;
typedef struct Sound Sound;
typedef struct SoundBacking SoundBacking;

typedef struct {
    _Atomic uint64_t frames;
    _Atomic uint64_t callbacks;
} AudioMetrics;

typedef struct {
    SoundBacking *head;
    AssetCacheLock lock;
    AssetCache *idle;
} SoundCache;

enum { AUDIO_RATE = 48000, AUDIO_CHANNELS = 2, AUDIO_INPUT_LIMIT = 128 * 1024 * 1024 };

typedef struct {
    Text bus;
    double volume;
    double pitch;
    double pan;
    double loop_start;
    double loop_end;
    bool loop;
    bool custom_loop;
} AudioPlay;

typedef enum {
    AUDIO_VOLUME, AUDIO_PITCH, AUDIO_PAN, AUDIO_SEEK,
} AudioProperty;

typedef enum {
    AUDIO_BUS_VOLUME, AUDIO_BUS_MUTE, AUDIO_BUS_SOLO,
} AudioBusProperty;

typedef enum {
    AUDIO_EFFECT_LOWPASS, AUDIO_EFFECT_HIGHPASS, AUDIO_EFFECT_BANDPASS,
    AUDIO_EFFECT_DELAY, AUDIO_EFFECT_REVERB, AUDIO_EFFECT_EQ, AUDIO_EFFECT_COMPRESSOR, AUDIO_EFFECT_LIMITER,
} AudioEffectKind;

enum { AUDIO_FILTER_COUNT = AUDIO_EFFECT_BANDPASS + 1 };

typedef struct {
    AudioEffectKind kind;
    union {
        struct { double seconds, wet, dry, feedback; } delay;
        struct { double room, damping, width, wet, dry; } reverb;
        struct { double hertz, gain_db, q; int64_t order; } filter;
        struct { double threshold_db, ratio, attack, release, makeup_db; } dynamics;
    };
} AudioEffectOptions;

typedef enum {
    AUDIO_FINISH_FINISHED, AUDIO_FINISH_STOPPED, AUDIO_FINISH_ERROR, AUDIO_FINISH_NONE,
} AudioFinishReason;

typedef struct {
    Value signal;
    AudioFinishReason reason;
} AudioCompletion;

bool audio_open(Audio **result, bool offline, AudioMetrics *metrics, char *error, size_t capacity);
void audio_destroy(Audio *audio);
const char *audio_backend(const Audio *audio);
#ifdef __EMSCRIPTEN__
const char *audio_browser_step(Audio *audio);
#endif
bool audio_is_offline(const Audio *audio);
const char *audio_render(Audio *audio, size_t frames, float **output);

const char *audio_sound_decode(SoundCache *cache, FileBytes encoded, Sound **result);
// The loader verifies the input once and holds the batch lock while
// retaining live samples. Cold decoding runs outside that lock.
const char *audio_preload_live(SoundCache *cache, const uint8_t digest[32], size_t available,
                               size_t *bytes, Sound **result);
const char *audio_decode_prehashed(FileBytes encoded, const uint8_t digest[32],
                                   struct SDL_AtomicInt *canceled, Sound **result);
void audio_publish_preloaded(SoundCache *cache, Sound *sound);
size_t audio_sound_decoded_bytes(const Sound *sound);
size_t audio_sound_backing_references(const Sound *sound);
const char *audio_sound_stream(SoundCache *cache, const Vfs *vfs, const char *path, Sound **result);
const char *audio_sound_copy(Sound *source, Sound **result);
void audio_sound_destroy(Sound *sound);
void audio_sound_swap_backing(Sound *sound, Sound *replacement);
double audio_sound_length(const Sound *sound);
bool audio_sound_streaming(const Sound *sound);
const char *audio_play(Audio *audio, Sound *sound, const AudioPlay *options, ObjectHandle *handle);
bool audio_take_completion(Audio *audio, size_t *index, AudioCompletion *completion);
bool audio_has_finish_deadline(Audio *audio, bool allow_device);
bool audio_voice_finished(const Audio *audio, ObjectHandle voice, Value *signal);
void audio_voice_bind_finished(Audio *audio, ObjectHandle voice, Value signal);
bool audio_voice_alive(const Audio *audio, ObjectHandle handle);
size_t audio_voice_count(const Audio *audio);
bool audio_voice_playing(const Audio *audio, ObjectHandle handle);
const char *audio_voice_pause(Audio *audio, ObjectHandle handle, bool pause);
const char *audio_voice_stop(Audio *audio, ObjectHandle handle);
const char *audio_voice_set(Audio *audio, ObjectHandle handle, AudioProperty property, double value);
const char *audio_voice_cursor(Audio *audio, ObjectHandle handle, double *seconds);
const char *audio_voice_repeat(Audio *audio, ObjectHandle handle, bool repeat);
const char *audio_voice_fade(Audio *audio, ObjectHandle handle, double volume, double seconds);
const char *audio_crossfade(Audio *audio, ObjectHandle from, ObjectHandle to, double seconds);
const char *audio_bus_create(Audio *audio, Text name, Text parent);
const char *audio_bus_remove(Audio *audio, Text name);
const char *audio_bus_rename(Audio *audio, Text name, Text new_name);
const char *audio_bus_route(Audio *audio, Text name, Text parent);
const char *audio_bus_parent(Audio *audio, Text name, Text *parent);
const char *audio_bus_set(Audio *audio, Text name, AudioBusProperty property, double value);
const char *audio_voice_route(Audio *audio, ObjectHandle voice, Text name);
const char *audio_voice_bus(Audio *audio, ObjectHandle voice, Text *name);
const char *audio_effect_add(Audio *audio, Text bus, const AudioEffectOptions *options, int64_t *id);
const char *audio_effect_remove(Audio *audio, Text bus, int64_t id);
const char *audio_effect_move(Audio *audio, Text bus, int64_t id, int64_t position);
const char *audio_effect_clear(Audio *audio, Text bus);
const char *audio_voice_spatial(Audio *audio, ObjectHandle handle, Vec2 position, double minimum, double maximum);
const char *audio_listener(Audio *audio, Vec2 position);

#endif
