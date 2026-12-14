#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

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

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#include "ma_reverb_node.c"
