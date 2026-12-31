#include "gpu_draw.h"

#ifdef __EMSCRIPTEN__
#include "webgl_draw.h"
#include "blit_shader_fragment.h"
#include "blit_shader_vertex.h"
#else
#include "shaders/drawing_embedded.h"
#endif

#include <stddef.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef enum { DRAW_VERTEX, DRAW_FRAGMENT, DRAW_MAPPING, DRAW_FILTERS } DrawShader;

static SDL_GPUShader *create_shader(SDL_GPUDevice *device, DrawShader stage)
{
    bool fragment = stage != DRAW_VERTEX;
    SDL_GPUShaderFormat flags = SDL_GetGPUShaderFormats(device);
    SDL_GPUShaderCreateInfo info = {
        .entrypoint = fragment ? "draw_fragment" : "draw_vertex",
        .stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX,
        .num_samplers = fragment ? GPU_DRAW_SAMPLERS : 0,
        .num_uniform_buffers = fragment ? 1 : 0,
    };
#ifdef __EMSCRIPTEN__
    if (flags & SDL_GPU_SHADERFORMAT_WGSL) {
        info.format = SDL_GPU_SHADERFORMAT_WGSL;
        info.code = fragment ? shader_fragment_wgsl : shader_vertex_wgsl;
        info.code_size = fragment ? sizeof shader_fragment_wgsl : sizeof shader_vertex_wgsl;
    }
#else
    if (flags & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.code = fragment ? (const Uint8 *)shader_fragment_spirv : (const Uint8 *)shader_vertex_spirv;
        info.code_size = fragment ? sizeof shader_fragment_spirv : sizeof shader_vertex_spirv;
    } else if (flags & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (stage == DRAW_FILTERS) {
            info.code = shader_fragment_dxil_filters;
            info.code_size = sizeof shader_fragment_dxil_filters;
        } else if (stage == DRAW_MAPPING) {
            info.code = shader_fragment_dxil_mapping;
            info.code_size = sizeof shader_fragment_dxil_mapping;
        } else {
            info.code = fragment ? shader_fragment_dxil_plain : shader_vertex_dxil;
            info.code_size = fragment ? sizeof shader_fragment_dxil_plain : sizeof shader_vertex_dxil;
        }
    } else if (flags & SDL_GPU_SHADERFORMAT_MSL) {
        info.format = SDL_GPU_SHADERFORMAT_MSL;
        info.code = shader_metal;
        info.code_size = sizeof shader_metal;
    }
#endif
    if (!info.code) {
        SDL_SetError("no supported internal GPU shader format");
        return NULL;
    }
    return SDL_CreateGPUShader(device, &info);
}

static bool white_texture(GpuDraw *draw)
{
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = 1, .height = 1, .layer_count_or_depth = 1, .num_levels = 1,
    };
    draw->white = SDL_CreateGPUTexture(draw->device, &info);
    if (!draw->white) {
        return false;
    }
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(draw->device);
    if (!commands) {
        return false;
    }
    SDL_GPUColorTargetInfo color = {
        .texture = draw->white, .clear_color = {1, 1, 1, 1},
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &color, 1, NULL);
    if (!pass) {
        char error[256];
        SDL_strlcpy(error, SDL_GetError(), sizeof error);
        SDL_CancelGPUCommandBuffer(commands);
        return SDL_SetError("%s", error);
    }
    SDL_EndGPURenderPass(pass);
    return SDL_SubmitGPUCommandBuffer(commands);
}

bool gpu_draw_init(GpuDraw *draw, SDL_GPUDevice *device)
{
    draw->device = device;
#ifdef _WIN32
    SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device);
    draw->dxil = !(formats & SDL_GPU_SHADERFORMAT_SPIRV) && (formats & SDL_GPU_SHADERFORMAT_DXIL);
#endif
    draw->vertex_shader = create_shader(device, DRAW_VERTEX);
    if (!draw->vertex_shader) {
        return false;
    }
    draw->fragment.shader = create_shader(device, DRAW_FRAGMENT);
    if (!draw->fragment.shader) {
        return false;
    }
    SDL_GPUSamplerCreateInfo sampler = {
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
    };
    for (unsigned linear = 0; linear < 2; ++linear) {
        sampler.min_filter = sampler.mag_filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        draw->sampler[linear] = SDL_CreateGPUSampler(device, &sampler);
        if (!draw->sampler[linear]) {
            return false;
        }
    }
    return white_texture(draw);
}

static void release_program(SDL_GPUDevice *device, GpuDrawProgram *program)
{
    for (size_t i = 0; i < sizeof program->targets / sizeof program->targets[0]; ++i) {
        if (program->targets[i].pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(device, program->targets[i].pipeline);
        }
    }
    if (program->shader) {
        SDL_ReleaseGPUShader(device, program->shader);
    }
}

void gpu_draw_destroy(GpuDraw *draw)
{
#ifdef __EMSCRIPTEN__
    if (draw->webgl) {
        webgl_destroy(draw->webgl);
        *draw = (GpuDraw){0};
        return;
    }
#endif
    SDL_GPUDevice *device = draw->device;
    if (!device) {
        return;
    }
    if (draw->presentation.pipeline) {
        SDL_ReleaseGPUGraphicsPipeline(device, draw->presentation.pipeline);
    }
    for (size_t i = 0; i < 2; ++i) {
        if (draw->sampler[i]) {
            SDL_ReleaseGPUSampler(device, draw->sampler[i]);
        }
    }
    if (draw->upload) {
        SDL_ReleaseGPUTransferBuffer(device, draw->upload);
    }
    if (draw->image_upload) {
        SDL_ReleaseGPUTransferBuffer(device, draw->image_upload);
    }
    if (draw->vertices) {
        SDL_ReleaseGPUBuffer(device, draw->vertices);
    }
    if (draw->indices) {
        SDL_ReleaseGPUBuffer(device, draw->indices);
    }
    if (draw->white) {
        SDL_ReleaseGPUTexture(device, draw->white);
    }
    release_program(device, &draw->fragment);
#ifdef _WIN32
    release_program(device, &draw->mapping);
    release_program(device, &draw->filters);
#endif
    if (draw->vertex_shader) {
        SDL_ReleaseGPUShader(device, draw->vertex_shader);
    }
    *draw = (GpuDraw){0};
}

static SDL_GPUGraphicsPipeline *create_pipeline(GpuDraw *draw, SDL_GPUShader *fragment,
                                                SDL_GPUTextureFormat format, unsigned blend)
{
    SDL_GPUVertexBufferDescription buffer = {.pitch = sizeof(GpuVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX};
    SDL_GPUVertexAttribute attributes[] = {
        {.location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(GpuVertex, x)},
        {.location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(GpuVertex, u)},
        {.location = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, .offset = offsetof(GpuVertex, color)},
        {.location = 3, .format = SDL_GPU_VERTEXELEMENTFORMAT_UINT, .offset = offsetof(GpuVertex, source)},
        {.location = 4, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(GpuVertex, bounds)},
        {.location = 5, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = offsetof(GpuVertex, distance_smoothing)},
        {.location = 6, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = offsetof(GpuVertex, weight)},
    };
    SDL_GPUColorTargetDescription color = {
        .format = format, .blend_state = {
            .enable_blend = blend != BLEND_REPLACE,
            .src_color_blendfactor = blend == BLEND_ERASE ? SDL_GPU_BLENDFACTOR_ZERO : SDL_GPU_BLENDFACTOR_ONE,
            .dst_color_blendfactor = blend == BLEND_SCREEN ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR :
                                                           SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = blend == BLEND_ERASE ? SDL_GPU_BLENDFACTOR_ZERO : SDL_GPU_BLENDFACTOR_ONE,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
        },
    };
    if (blend == COVERAGE_SUM) {
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    } else if (blend == COVERAGE_INTERSECT) {
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    }
    SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader = draw->vertex_shader, .fragment_shader = fragment,
        .vertex_input_state = {
            .vertex_buffer_descriptions = &buffer, .num_vertex_buffers = 1,
            .vertex_attributes = attributes, .num_vertex_attributes = sizeof attributes / sizeof attributes[0],
        },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
        .target_info = {.color_target_descriptions = &color, .num_color_targets = 1},
    };
    return SDL_CreateGPUGraphicsPipeline(draw->device, &info);
}

static bool ensure_indices(GpuDraw *draw, Uint32 needed)
{
    if (draw->index_capacity >= needed) return true;
#ifdef __EMSCRIPTEN__
    // SDL WebGPU can rebind the previous index buffer on a non-indexed
    // pass. Keep a single buffer alive until device teardown.
    Uint32 size = 3 * VERTEX_BATCH_LIMIT * (Uint32)sizeof(uint16_t);
#else
    Uint32 size = 4096;
    while (size < needed) size *= 2;
#endif
    SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = size};
    SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(draw->device, &info);
    if (!buffer) return false;
    if (draw->indices) SDL_ReleaseGPUBuffer(draw->device, draw->indices);
    draw->indices = buffer;
    draw->index_capacity = size;
    return true;
}

static bool ensure_buffers(GpuDraw *draw, Uint32 needed)
{
    if (draw->buffer_capacity >= needed) {
        return true;
    }
    Uint32 size = draw->buffer_capacity ? draw->buffer_capacity : 4096;
    while (size < needed && size <= UINT32_MAX / 2) {
        size *= 2;
    }
    if (size < needed) {
        size = needed;
    }
    SDL_GPUBufferCreateInfo vertex_info = {.usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = size};
    SDL_GPUBuffer *vertices = SDL_CreateGPUBuffer(draw->device, &vertex_info);
    if (!vertices) {
        return false;
    }
    SDL_GPUTransferBufferCreateInfo transfer_info = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size};
    SDL_GPUTransferBuffer *upload = SDL_CreateGPUTransferBuffer(draw->device, &transfer_info);
    if (!upload) {
        SDL_ReleaseGPUBuffer(draw->device, vertices);
        return false;
    }
    if (draw->vertices) {
        SDL_ReleaseGPUBuffer(draw->device, draw->vertices);
        SDL_ReleaseGPUTransferBuffer(draw->device, draw->upload);
    }
    draw->vertices = vertices;
    draw->upload = upload;
    draw->buffer_capacity = size;
    return true;
}

GpuVertex gpu_vertex(Vec2 position, float u, float v, double width, double height, uint32_t color)
{
    unsigned alpha = color & 255;
    return (GpuVertex){
        .x = (float)(position.x * 2.0 / width - 1.0), .y = (float)(1.0 - position.y * 2.0 / height),
        .u = u, .v = v,
        .weight = 1,
        .bounds = {0, 0, 1, 1},
        .color = {(uint8_t)(((color >> 24) * alpha + 127) / 255),
                  (uint8_t)((((color >> 16) & 255) * alpha + 127) / 255),
                  (uint8_t)((((color >> 8) & 255) * alpha + 127) / 255), (uint8_t)alpha},
    };
}

static bool draw_sdl_triangles(GpuDraw *draw, SDL_GPUCommandBuffer *commands, GpuTarget target,
                        SDL_GPUTextureFormat format, const GpuDrawSource *sources, size_t source_count,
                        bool presenting, const GpuComposition *composition, const GpuMesh *mesh,
                        const float *fragment_uniforms)
{
    unsigned blend = composition ? composition->blend : BLEND_ALPHA;
    unsigned pipeline_mode = blend >= BLEND_REPLACE ? BLEND_REPLACE : blend;
    if (composition && composition->coverage) pipeline_mode = composition->coverage;
    GpuDrawProgram *program = &draw->fragment;
#ifdef _WIN32
    // The combined DXIL shader faults on the ARM64 software renderer. The
    // effect mode is uniform for a batch, so no draw or pass needs splitting.
    if (draw->dxil && composition && composition->effect) {
        float mode = composition->effect[0];
        bool filter = mode >= TEXTURE_PIXELATE && mode <= TEXTURE_TRANSITION;
        program = filter ? &draw->filters : &draw->mapping;
        if (!program->shader) {
            program->shader = create_shader(draw->device, filter ? DRAW_FILTERS : DRAW_MAPPING);
            if (!program->shader) return false;
        }
    }
#endif
    GpuDrawPipeline *slot = presenting ? &draw->presentation : &program->targets[pipeline_mode];
    if (!slot->pipeline || slot->format != format) {
        SDL_GPUGraphicsPipeline *pipeline = create_pipeline(draw, program->shader, format, pipeline_mode);
        if (!pipeline) {
            return false;
        }
        if (slot->pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(draw->device, slot->pipeline);
        }
        *slot = (GpuDrawPipeline){format, pipeline};
    }
    Uint32 size = mesh->count * (Uint32)sizeof *mesh->vertices;
    Uint32 index_bytes = mesh->index_count * (Uint32)sizeof *mesh->indices;
    // WebGPU buffer copies must cover a multiple of four bytes.
    Uint32 padded = (index_bytes + 3u) & ~3u;
    if (!ensure_buffers(draw, size + padded) || !ensure_indices(draw, padded)) {
        return false;
    }
    void *upload = SDL_MapGPUTransferBuffer(draw->device, draw->upload, true);
    if (!upload) {
        return false;
    }
    memcpy(upload, mesh->vertices, size);
    if (index_bytes) {
        unsigned char *indices = (unsigned char *)upload + size;
        memcpy(indices, mesh->indices, index_bytes);
        if (index_bytes < padded) memset(indices + index_bytes, 0, padded - index_bytes);
    }
    SDL_UnmapGPUTransferBuffer(draw->device, draw->upload);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) {
        return false;
    }
    SDL_GPUTransferBufferLocation from = {.transfer_buffer = draw->upload};
    SDL_GPUBufferRegion to = {.buffer = draw->vertices, .size = size};
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
    if (padded) {
        from.offset = size;
        to.buffer = draw->indices;
        to.size = padded;
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
    }
    SDL_EndGPUCopyPass(copy);
    SDL_GPUColorTargetInfo output = {
        .texture = target.texture ? target.texture->handle : target.swapchain,
        .clear_color = target.clear_color,
        .load_op = target.clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &output, 1, NULL);
    if (!pass) {
        return false;
    }
    SDL_GPUBufferBinding binding = {.buffer = draw->vertices};
    SDL_GPUTextureSamplerBinding material[GPU_DRAW_SAMPLERS];
    for (size_t i = 0; i < GPU_DRAW_SOURCES; ++i) {
        GpuDrawSource source = i < source_count ? sources[i] : (GpuDrawSource){0};
        material[i] = (SDL_GPUTextureSamplerBinding){
            .texture = source.texture ? source.texture->handle : draw->white,
            .sampler = draw->sampler[source.linear],
        };
    }
    GpuTexture *clip = composition ? composition->clip : NULL;
    GpuTexture *backdrop = composition ? composition->backdrop : NULL;
    material[GPU_DRAW_SOURCES] = (SDL_GPUTextureSamplerBinding){
        .texture = clip ? clip->handle : draw->white, .sampler = draw->sampler[0],
    };
    material[GPU_DRAW_SOURCES + 1] = (SDL_GPUTextureSamplerBinding){
        .texture = backdrop ? backdrop->handle : draw->white, .sampler = draw->sampler[0],
    };
    SDL_PushGPUFragmentUniformData(commands, 0, fragment_uniforms, (1 + GPU_EFFECT_VECTORS) * 4 * sizeof *fragment_uniforms);
    SDL_BindGPUGraphicsPipeline(pass, slot->pipeline);
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_BindGPUFragmentSamplers(pass, 0, material, GPU_DRAW_SAMPLERS);
    if (composition && composition->scissor) {
        SDL_SetGPUScissor(pass, composition->scissor);
    }
    if (mesh->index_count) {
        SDL_GPUBufferBinding elements = {.buffer = draw->indices};
        SDL_BindGPUIndexBuffer(pass, &elements, SDL_GPU_INDEXELEMENTSIZE_16BIT);
        SDL_DrawGPUIndexedPrimitives(pass, mesh->index_count, 1, 0, 0, 0);
    } else {
        SDL_DrawGPUPrimitives(pass, mesh->count, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
    return true;
}

bool gpu_draw_triangles(GpuDraw *draw, SDL_GPUCommandBuffer *commands, GpuTarget target,
                        SDL_GPUTextureFormat format, const GpuDrawSource *sources, size_t source_count,
                        bool presenting, const GpuComposition *composition, const GpuMesh *mesh)
{
    if (mesh->count > VERTEX_BATCH_LIMIT || mesh->index_count > 3 * VERTEX_BATCH_LIMIT) {
        return SDL_SetError("GPU geometry upload exceeds its supported range");
    }
    float fragment_uniforms[1 + GPU_EFFECT_VECTORS][4] = {0};
    GpuTexture *clip = composition ? composition->clip : NULL;
    GpuTexture *backdrop = composition ? composition->backdrop : NULL;
    // Target-aligned normal canvases need coordinates even without a mask.
    if (composition) {
        fragment_uniforms[0][0] = 1.0f / (float)composition->width;
        fragment_uniforms[0][1] = 1.0f / (float)composition->height;
        fragment_uniforms[0][2] = clip ? 1.0f : 0.0f;
        fragment_uniforms[0][3] = (float)composition->blend;
    }
    if (composition && composition->effect) {
        memcpy(fragment_uniforms + 1, composition->effect, sizeof fragment_uniforms - sizeof fragment_uniforms[0]);
    }
    bool ok;
#ifdef __EMSCRIPTEN__
    if (draw->webgl) {
        ok = webgl_draw_triangles(draw->webgl, target, sources, source_count, presenting, composition,
                                  mesh, &fragment_uniforms[0][0]);
    } else
#endif
    {
        ok = draw_sdl_triangles(draw, commands, target, format, sources, source_count, presenting, composition,
                                mesh, &fragment_uniforms[0][0]);
    }
    if (!ok) {
        return false;
    }
    ++draw->draw_calls;
    if (draw->metrics) {
        ++draw->metrics->draw_calls;
        ++draw->metrics->vertex_uploads;
        draw->metrics->upload_bytes += (uint64_t)mesh->count * sizeof *mesh->vertices +
                                       (uint64_t)mesh->index_count * sizeof *mesh->indices;
        uint64_t identities[GPU_DRAW_SAMPLERS] = {0};
        for (size_t i = 0; i < source_count; ++i) {
            if (sources[i].texture) {
                identities[i] = sources[i].texture->identity;
            }
        }
        identities[GPU_DRAW_SOURCES] = clip ? clip->identity : 0;
        identities[GPU_DRAW_SOURCES + 1] = backdrop ? backdrop->identity : 0;
        if (draw->has_material) {
            for (size_t i = 0; i < GPU_DRAW_SAMPLERS; ++i) {
                draw->metrics->texture_switches += identities[i] != draw->last_material[i];
            }
        }
        memcpy(draw->last_material, identities, sizeof identities);
        draw->has_material = true;
    }
    return true;
}

static bool image_transfer(GpuDraw *draw, Uint32 size)
{
    if (draw->image_capacity >= size) {
        return true;
    }
    SDL_GPUTransferBufferCreateInfo info = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size};
    SDL_GPUTransferBuffer *buffer = SDL_CreateGPUTransferBuffer(draw->device, &info);
    if (!buffer) {
        return false;
    }
    if (draw->image_upload) {
        SDL_ReleaseGPUTransferBuffer(draw->device, draw->image_upload);
    }
    draw->image_upload = buffer;
    draw->image_capacity = size;
    return true;
}

bool gpu_texture_upload(GpuDraw *draw, GpuTexture *texture, ImageView image, GpuUploadRegion region,
                        SDL_GPUCommandBuffer *commands)
{
    Uint32 width = (Uint32)((region.rotated ? image.height : image.width) + 2 * region.padding);
    Uint32 height = (Uint32)((region.rotated ? image.width : image.height) + 2 * region.padding);
#ifdef __EMSCRIPTEN__
    if (draw->webgl) {
        bool uploaded = webgl_texture_upload(draw->webgl, texture, image, region, width, height);
        if (uploaded && draw->metrics) {
            ++draw->metrics->texture_uploads;
            draw->metrics->upload_bytes += (uint64_t)width * height * 4;
        }
        return uploaded;
    }
    // SDL's WebGPU backend adds its own row padding during upload.
    Uint32 pitch = width * 4;
#else
    // SDL's Metal upload reads tightly packed rows.
    Uint32 pitch = strcmp(SDL_GetGPUDeviceDriver(draw->device), "metal") == 0
        ? width * 4 : (width * 4 + 255) & ~UINT32_C(255);
#endif
    if (!image_transfer(draw, pitch * height)) {
        return false;
    }
    uint8_t *mapped = SDL_MapGPUTransferBuffer(draw->device, draw->image_upload, true);
    if (!mapped) {
        return false;
    }
    image_copy_premultiplied(mapped, pitch, image, region.padding, region.rotated);
    SDL_UnmapGPUTransferBuffer(draw->device, draw->image_upload);

    bool submit = !commands;
    if (submit) {
        commands = SDL_AcquireGPUCommandBuffer(draw->device);
    }
    if (!commands) {
        return false;
    }
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    if (!pass) {
        char error[256];
        SDL_strlcpy(error, SDL_GetError(), sizeof error);
        if (submit) {
            SDL_CancelGPUCommandBuffer(commands);
        }
        return SDL_SetError("%s", error);
    }
    SDL_GPUTextureTransferInfo from = {
        .transfer_buffer = draw->image_upload, .pixels_per_row = pitch / 4, .rows_per_layer = height,
    };
    SDL_GPUTextureRegion to = {.texture = texture->handle, .x = (Uint32)region.x, .y = (Uint32)region.y,
                               .w = width, .h = height, .d = 1};
    SDL_UploadToGPUTexture(pass, &from, &to, region.cycle);
    SDL_EndGPUCopyPass(pass);
    bool submitted = !submit || SDL_SubmitGPUCommandBuffer(commands);
    if (submitted && draw->metrics) {
        ++draw->metrics->texture_uploads;
        draw->metrics->upload_bytes += (uint64_t)width * height * 4;
    }
    return submitted;
}

bool gpu_image_prepare(GpuDraw *draw, GpuImage *image, ImageView view)
{
    if (image->texture && image->texture->owner != draw) {
        return SDL_SetError("image texture belongs to a different GPU device");
    }
    if (image->texture && !image->dirty) {
        return true;
    }
    if (!image->texture) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = (Uint32)view.width, .height = (Uint32)view.height,
            .layer_count_or_depth = 1, .num_levels = 1,
        };
        image->texture = gpu_texture_create(draw, &info);
        if (!image->texture) {
            return false;
        }
        image->dirty = true;
    }
    if (!gpu_texture_upload(draw, image->texture, view, (GpuUploadRegion){.cycle = true}, NULL)) {
        return false;
    }
    image->dirty = false;
    return true;
}

void gpu_image_destroy(GpuImage *image)
{
    gpu_texture_release(image->texture);
}

GpuTexture *gpu_texture_create(GpuDraw *draw, const SDL_GPUTextureCreateInfo *info)
{
    GpuTexture *texture = malloc(sizeof *texture);
    if (!texture) {
        SDL_OutOfMemory();
        return NULL;
    }
    static _Atomic uint64_t last_identity;
    uint64_t identity = atomic_fetch_add_explicit(&last_identity, 1, memory_order_relaxed) + 1;
    *texture = (GpuTexture){.owner = draw, .references = 1, .identity = identity};
    bool created;
#ifdef __EMSCRIPTEN__
    if (draw->webgl) {
        created = webgl_texture_create(texture, info);
    } else
#endif
    {
        texture->handle = SDL_CreateGPUTexture(draw->device, info);
        created = texture->handle != NULL;
    }
    if (!created) {
        free(texture);
        return NULL;
    }
    return texture;
}

void gpu_texture_retain(GpuTexture *texture)
{
    if (texture) {
        ++texture->references;
    }
}

void gpu_texture_release(GpuTexture *texture)
{
    if (texture && !--texture->references) {
#ifdef __EMSCRIPTEN__
        if (texture->gl_texture) {
            webgl_texture_destroy(texture);
        } else
#endif
        {
            SDL_ReleaseGPUTexture(texture->owner->device, texture->handle);
        }
        free(texture);
    }
}
