#ifndef BLIT_IMAGE_GPU_H
#define BLIT_IMAGE_GPU_H

#include "gpu_draw.h"
#include "image.h"

GpuImage *image_gpu_view(Image *image, ImageView *backing, int *x, int *y);

#endif
