#ifndef BLIT_ATLAS_H
#define BLIT_ATLAS_H

#include "gpu_draw.h"
#include "maxrects.h"

typedef struct AtlasPage AtlasPage;

typedef struct {
    GpuDraw *draw;
    AtlasPage *pages;
    size_t page_count;
    uint64_t last_order;
    uint64_t repacks;
} Atlas;

typedef struct {
    GpuTexture *texture;
    PixelRect rectangle;
    int page_size;
    bool rotated;
} AtlasLocation;

bool atlas_place(Atlas *atlas, GpuImage *image, ImageView backing, PixelRect rectangle, bool linear,
                 AtlasLocation *location);
void atlas_forget(GpuImage *image);
void atlas_maintain(Atlas *atlas);
void atlas_destroy(Atlas *atlas);
AtlasUsage atlas_usage(const Atlas *atlas);

#endif
