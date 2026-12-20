#ifndef BLIT_WEBGL_DRAW_H
#define BLIT_WEBGL_DRAW_H

#include "gpu_draw.h"

WebGlDraw *webgl_create(void);
void webgl_destroy(WebGlDraw *draw);
bool webgl_context_alive(const WebGlDraw *draw);
bool webgl_texture_create(GpuTexture *texture, const SDL_GPUTextureCreateInfo *info);
void webgl_texture_destroy(GpuTexture *texture);
bool webgl_texture_upload(WebGlDraw *draw, GpuTexture *texture, ImageView image,
                          GpuUploadRegion region, Uint32 width, Uint32 height);
void webgl_clear(const GpuTexture *texture, SDL_FColor color);
void webgl_copy(const GpuTexture *from, const GpuTexture *to, int x, int y, int width, int height);
bool webgl_read(const GpuTexture *texture, int width, int height, uint8_t *pixels);
bool webgl_draw_triangles(WebGlDraw *draw, GpuTarget target, const GpuDrawSource *sources,
                          size_t source_count, bool presenting, const GpuComposition *composition,
                          const GpuVertex *vertices, Uint32 count, const float *fragment_uniforms);

#endif
