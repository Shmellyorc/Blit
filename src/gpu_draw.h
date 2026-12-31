#ifndef BLIT_GPU_DRAW_H
#define BLIT_GPU_DRAW_H

#include <SDL3/SDL_gpu.h>

#include "value.h"
#include "image.h"
#include "graphics.h"

typedef struct {
    float x, y;
    float u, v;
    uint8_t color[4];
    uint32_t source;
    float bounds[4];
    float distance_smoothing;
    float weight;
} GpuVertex;

enum { VERTEX_BATCH_LIMIT = 32766 };

typedef struct {
    const GpuVertex *vertices;
    Uint32 count;
    const uint16_t *indices;
    Uint32 index_count;
} GpuMesh;

enum { GPU_DRAW_SOURCES = 4, GPU_DRAW_SAMPLERS = GPU_DRAW_SOURCES + 2, GPU_EFFECT_VECTORS = 7 };

typedef struct GpuDraw GpuDraw;
#ifdef __EMSCRIPTEN__
typedef struct WebGlDraw WebGlDraw;
#endif

typedef struct {
    GpuDraw *owner;
    SDL_GPUTexture *handle;
#ifdef __EMSCRIPTEN__
    unsigned gl_texture, gl_framebuffer;
#endif
    size_t references;
    uint64_t identity;
} GpuTexture;

typedef struct {
    GpuTexture *texture;
    bool linear;
} GpuDrawSource;

// Internal mask passes use the ordinary alpha shader with fixed-function
// blend factors. Public blend modes keep their existing backdrop semantics.
typedef enum { COVERAGE_NONE, COVERAGE_SUM = BLEND_REPLACE + 1, COVERAGE_INTERSECT } GpuCoverage;

typedef struct {
    GpuTexture *clip;
    GpuTexture *backdrop;
    int width;
    int height;
    GpuBlend blend;
    GpuCoverage coverage;
    const float *effect;
    const SDL_Rect *scissor;
} GpuComposition;

typedef struct {
    SDL_GPUTextureFormat format;
    SDL_GPUGraphicsPipeline *pipeline;
} GpuDrawPipeline;

typedef struct {
    SDL_GPUShader *shader;
    GpuDrawPipeline targets[COVERAGE_INTERSECT + 1];
} GpuDrawProgram;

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
    GpuTexture *texture;
    SDL_GPUTexture *swapchain;
    SDL_FColor clear_color;
    int width, height;
    bool clear;
} GpuTarget;

struct GpuDraw {
    SDL_GPUDevice *device;
#ifdef __EMSCRIPTEN__
    WebGlDraw *webgl;
#endif
    SDL_GPUShader *vertex_shader;
    GpuDrawProgram fragment;
#ifdef _WIN32
    bool dxil;
    GpuDrawProgram mapping, filters;
#endif
    SDL_GPUTexture *white;
    SDL_GPUSampler *sampler[2];
    SDL_GPUBuffer *vertices;
    SDL_GPUBuffer *indices;
    Uint32 index_capacity;
    SDL_GPUTransferBuffer *upload;
    SDL_GPUTransferBuffer *image_upload;
    Uint32 buffer_capacity;
    Uint32 image_capacity;
    GpuDrawPipeline presentation;
    uint64_t draw_calls;
    RenderMetrics *metrics;
    uint64_t last_material[GPU_DRAW_SAMPLERS];
    bool has_material;
};

bool gpu_draw_init(GpuDraw *draw, SDL_GPUDevice *device);
void gpu_draw_destroy(GpuDraw *draw);
GpuVertex gpu_vertex(Vec2 position, float u, float v, double width, double height, uint32_t color);
bool gpu_draw_triangles(GpuDraw *draw, SDL_GPUCommandBuffer *commands, GpuTarget target,
                        SDL_GPUTextureFormat format, const GpuDrawSource *sources, size_t source_count,
                        bool presenting, const GpuComposition *composition, const GpuMesh *mesh);
bool gpu_image_prepare(GpuDraw *draw, GpuImage *image, ImageView view);
void gpu_image_destroy(GpuImage *image);
GpuTexture *gpu_texture_create(GpuDraw *draw, const SDL_GPUTextureCreateInfo *info);
void gpu_texture_retain(GpuTexture *texture);
void gpu_texture_release(GpuTexture *texture);
bool gpu_texture_upload(GpuDraw *draw, GpuTexture *texture, ImageView image, GpuUploadRegion region,
                        SDL_GPUCommandBuffer *commands);

#endif
