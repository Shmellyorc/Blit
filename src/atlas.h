#ifndef BLIT_ATLAS_H
#define BLIT_ATLAS_H

#include "gpu_draw.h"
#include "maxrects.h"

typedef struct AtlasPage AtlasPage;

typedef struct {
    GpuDraw *draw;
    AtlasPage *pages;
    AtlasEntry *retired;
    AtlasEntry *last_retired;
    SDL_GPUFence **submissions;
    size_t submission_count;
    size_t submission_capacity;
    size_t page_count;
    uint64_t submitted;
    uint64_t completed;
    uint64_t reclaims;
    bool recording;
} Atlas;

typedef struct {
    GpuTexture *texture;
    PixelRect rectangle;
    int page_size;
    bool rotated;
} AtlasLocation;

bool atlas_find(Atlas *atlas, GpuImage *image, PixelRect rectangle, bool allow_rotation, AtlasLocation *location);
bool atlas_place(Atlas *atlas, SDL_GPUCommandBuffer *commands, GpuImage *image, ImageView backing,
                 PixelRect rectangle, AtlasLocation *location);
void atlas_forget(GpuImage *image);
/* Takes ownership of the atlas draw fence, including on a tracking failure. */
void atlas_submitted(Atlas *atlas, SDL_GPUFence *fence);
void atlas_maintain(Atlas *atlas);
void atlas_destroy(Atlas *atlas);
AtlasUsage atlas_usage(const Atlas *atlas);

#endif
