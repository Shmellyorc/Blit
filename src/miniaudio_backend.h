#ifndef BLIT_MINIAUDIO_BACKEND_H
#define BLIT_MINIAUDIO_BACKEND_H

#include <miniaudio.h>

ma_uint64 blit_audio_length_hint(ma_decoder *decoder);
ma_uint64 blit_audio_atomic_get(ma_atomic_uint64 *value);
void blit_audio_atomic_set(ma_atomic_uint64 *value, ma_uint64 frames);

void blit_audio_prepare(ma_sound *sound);
ma_uint64 blit_audio_cursor(ma_sound *sound);
ma_bool32 blit_audio_looping(ma_sound *sound);
void blit_audio_set_loop(ma_sound *sound, ma_bool32 loop);

#endif
