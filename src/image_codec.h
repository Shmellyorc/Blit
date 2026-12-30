#ifndef BLIT_IMAGE_CODEC_H
#define BLIT_IMAGE_CODEC_H

#include "image.h"

bool image_fits_group(FileBytes encoded, size_t limit);
const char *image_decode_rgba(FileBytes encoded, struct SDL_AtomicInt *canceled,
                              int *width, int *height, uint8_t **rgba);
const char *image_encode_rgba(ImageView image, ImageFormat format, int quality, bool lossless, FileBytes *result);

#endif
