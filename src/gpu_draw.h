#ifndef BLIT_GPU_DRAW_H
#define BLIT_GPU_DRAW_H

#include <SDL3/SDL_gpu.h>

#include "value.h"
#include "image.h"

typedef struct {
    float x, y;
    float u, v;
    uint8_t color[4];
    uint32_t source;
    float bounds[4];
    float distance_smoothing;
    float weight;
} GpuVertex;

enum { GPU_DRAW_SOURCES = 4, GPU_EFFECT_VECTORS = 7 };

typedef struct {
    SDL_GPUDevice *device;
    SDL_GPUTexture *handle;
    size_t references;
} GpuTexture;

typedef struct {
    GpuTexture *texture;
    bool linear;
} GpuDrawSource;

/* Values at BLEND_REPLACE and above are also used by the fragment shader. */
typedef enum {
    BLEND_ALPHA = 0, BLEND_SCREEN = 1, BLEND_ERASE = 2, BLEND_REPLACE = 3,
    BLEND_MULTIPLY = 4, BLEND_ADD = 5, BLEND_SUBTRACT = 6, BLEND_DARKEN = 7,
    BLEND_LIGHTEN = 8, BLEND_DIFFERENCE = 9, BLEND_OVERLAY = 10,
} GpuBlend;

typedef struct {
    GpuTexture *clip;
    GpuTexture *backdrop;
    int width;
    int height;
    GpuBlend blend;
    const float *effect;
    const SDL_Rect *scissor;
} GpuComposition;

typedef struct {
    SDL_GPUTextureFormat format;
    SDL_GPUGraphicsPipeline *pipeline;
} GpuDrawPipeline;

typedef struct AtlasEntry AtlasEntry;

typedef struct {
    GpuTexture *texture;
    AtlasEntry *placements;
    bool dirty;
    bool dynamic;
} GpuImage;

typedef struct {
    int x, y;
    int padding;
    bool rotated;
    bool cycle;
} GpuUploadRegion;

typedef struct {
    SDL_GPUDevice *device;
    SDL_GPUShader *vertex_shader;
    SDL_GPUShader *fragment_shader;
    SDL_GPUTexture *white;
    SDL_GPUSampler *sampler[2];
    SDL_GPUBuffer *vertices;
    SDL_GPUTransferBuffer *upload;
    SDL_GPUTransferBuffer *image_upload;
    Uint32 buffer_capacity;
    Uint32 image_capacity;
    GpuDrawPipeline targets[BLEND_REPLACE + 1];
    GpuDrawPipeline presentation;
    uint64_t draw_calls;
} GpuDraw;

bool gpu_draw_init(GpuDraw *draw, SDL_GPUDevice *device);
void gpu_draw_destroy(GpuDraw *draw);
GpuVertex gpu_vertex(Vec2 position, float u, float v, double width, double height, uint32_t color);
bool gpu_draw_triangles(GpuDraw *draw, SDL_GPUCommandBuffer *commands, SDL_GPUColorTargetInfo target,
                        SDL_GPUTextureFormat format, const GpuDrawSource *sources, size_t source_count,
                        bool presenting, const GpuComposition *composition, const GpuVertex *vertices, Uint32 count);
bool gpu_image_prepare(GpuDraw *draw, GpuImage *image, ImageView view);
void gpu_image_destroy(GpuImage *image);
GpuTexture *gpu_texture_create(SDL_GPUDevice *device, const SDL_GPUTextureCreateInfo *info);
void gpu_texture_retain(GpuTexture *texture);
void gpu_texture_release(GpuTexture *texture);
void gpu_copy_pixels(uint8_t *destination, size_t pitch, ImageView image, int padding, bool rotated, bool premultiply);
bool gpu_texture_upload(GpuDraw *draw, GpuTexture *texture, ImageView image, GpuUploadRegion region);

#endif
