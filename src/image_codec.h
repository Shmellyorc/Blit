#ifndef BLIT_IMAGE_CODEC_H
#define BLIT_IMAGE_CODEC_H

#include "image.h"

const char *image_decode_rgba(FileBytes encoded, int *width, int *height, uint8_t **rgba);
const char *image_encode_rgba(ImageView image, ImageFormat format, int quality, bool lossless, FileBytes *result);

#endif
