#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

struct ma_sound;
void blit_audio_prepare(struct ma_sound *sound);
static void blit_audio_advance(struct ma_sound *sound, unsigned int frames);

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio_backend.h"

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

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#include "ma_reverb_node.c"
