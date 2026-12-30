#include <math.h>
#include <stdint.h>

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

struct ma_sound;
void blit_audio_prepare(struct ma_sound *sound);
static void blit_audio_advance(struct ma_sound *sound, unsigned int frames);
static unsigned int blit_audio_drain(struct ma_sound *sound, float *output, unsigned int capacity, unsigned int channels);

#define BLIT_MIX_RATE_MILLIHZ 48000000
static double blit_audio_rate(unsigned int rate, float pitch, float doppler);

static inline float blit_audio_finite(float sample)
{
    return isfinite(sample) ? sample : 0.0f;
}

static void blit_audio_sanitize(float *samples, uint64_t count)
{
    for (uint64_t i = 0; i < count; ++i) {
        samples[i] = blit_audio_finite(samples[i]);
    }
}

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio_backend.h"

static double blit_audio_rate(unsigned int rate, float pitch, float doppler)
{
    // Preserve exact decimal factors such as 1.2 when they round-trip to
    // the same float. Other factors retain the mixer's finer pitch resolution.
    double units = (double)pitch * 1000;
    double nearest = floor(units + 0.5);
    if ((float)(nearest / 1000) == pitch) units = nearest;
    return floor(rate * units * doppler + 0.5);
}

ma_uint64 blit_audio_length_hint(ma_decoder *decoder)
{
    // Only query backends with a constant-time frame count. Asking an MP3
    // decoder for its length can scan the entire file before the first read.
    if (decoder->pBackendVTable != &g_ma_decoding_backend_vtable_flac &&
        decoder->pBackendVTable != &g_ma_decoding_backend_vtable_wav) {
        return 0;
    }
    ma_uint64 frames = 0;
    return ma_decoder_get_length_in_pcm_frames(decoder, &frames) == MA_SUCCESS ? frames : 0;
}

ma_uint64 blit_audio_atomic_get(ma_atomic_uint64 *value)
{
    return ma_atomic_uint64_get(value);
}

void blit_audio_atomic_set(ma_atomic_uint64 *value, ma_uint64 frames)
{
    ma_atomic_uint64_set(value, frames);
}

ma_bool32 blit_audio_looping(ma_sound *sound)
{
    return ma_atomic_uint32_get(&sound->blitLooping);
}

void blit_audio_set_loop(ma_sound *sound, ma_bool32 loop)
{
    ma_atomic_uint32_set(&sound->blitLooping, loop);
}

ma_uint64 blit_audio_cursor(ma_sound *sound)
{
    ma_uint64 target = ma_atomic_load_64(&sound->seekTarget);
    return target != MA_SEEK_TARGET_NONE ? target : ma_atomic_uint64_get(&sound->blitCursor);
}

// Only the mixer touches the cache, resampler and data source. In offline
// mode the same thread can also prime a stream before draining decoder jobs.
void blit_audio_prepare(ma_sound *sound)
{
    ma_uint64 target = ma_atomic_load_64(&sound->seekTarget);
    ma_bool32 looping = blit_audio_looping(sound);
    ma_bool32 changed = looping != ma_sound_is_looping(sound);
    if (!changed && target == MA_SEEK_TARGET_NONE) {
        return;
    }
    if (changed) {
        ma_sound_set_looping(sound, looping);
    }
    ma_uint64 frame = target == MA_SEEK_TARGET_NONE ? ma_atomic_uint64_get(&sound->blitCursor) : target;
    ma_bool32 wrap = looping && frame >= sound->blitLoopEnd;
    if (wrap) {
        frame = sound->blitLoopBegin;
    }
    if (ma_data_source_seek_to_pcm_frame(sound->pDataSource, frame) == MA_SUCCESS) {
        sound->processingCacheFramesRemaining = 0;
        sound->blitTailConsumed = MA_FALSE;
        if (target != MA_SEEK_TARGET_NONE || wrap) {
            ma_resampler_reset(&sound->engineNode.resampler);
            ma_node_set_time(sound, frame);
        }
        ma_atomic_uint64_set(&sound->blitCursor, frame);
    }
    // Leave a newer seek queued by the game thread for the next pass.
    if (target != MA_SEEK_TARGET_NONE) {
        ma_atomic_compare_exchange_strong_64(&sound->seekTarget, &target, MA_SEEK_TARGET_NONE);
    }
}

static void blit_audio_advance(ma_sound *sound, unsigned int frames)
{
    ma_uint64 frame = ma_atomic_uint64_get(&sound->blitCursor) + frames;
    if (frame >= sound->blitLoopEnd && ma_sound_is_looping(sound)) {
        frame = sound->blitLoopBegin + (frame - sound->blitLoopEnd) % (sound->blitLoopEnd - sound->blitLoopBegin);
    }
    ma_atomic_uint64_set(&sound->blitCursor, frame);
}

// The linear resampler retains one source frame. At EOF, interpolate to
// silence through the normal mixer without advancing the source cursor.
// A slow voice can use several callbacks to exhaust that single interval.
static unsigned int blit_audio_drain(ma_sound *sound, float *output, unsigned int capacity, unsigned int channels)
{
    const float *input = sound->pProcessingCache;
    ma_uint32 available = sound->blitTailConsumed ? 0 : 1;
    ma_uint32 produced = capacity;
    ma_silence_pcm_frames(sound->pProcessingCache, 1, ma_format_f32, channels);
    ma_engine_node_process_pcm_frames__general(&sound->engineNode, &input, &available, &output, &produced);
    if (available) sound->blitTailConsumed = MA_TRUE;

    ma_uint64 needed = 0;
    if (produced < capacity ||
        ma_resampler_get_required_input_frame_count(&sound->engineNode.resampler, 1, &needed) != MA_SUCCESS ||
        (sound->blitTailConsumed && needed)) {
        ma_sound_set_at_end(sound, MA_TRUE);
    }
    return produced;
}

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#include "ma_reverb_node.h"
#define VERBLIB_IMPLEMENTATION
#include "blit_verblib.h"
#undef VERBLIB_IMPLEMENTATION
#include "ma_reverb_node.c"
