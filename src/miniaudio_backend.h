#ifndef BLIT_MINIAUDIO_BACKEND_H
#define BLIT_MINIAUDIO_BACKEND_H

#include <miniaudio.h>

ma_uint64 blit_audio_atomic_get(ma_atomic_uint64 *value);
void blit_audio_atomic_set(ma_atomic_uint64 *value, ma_uint64 frames);

#endif
