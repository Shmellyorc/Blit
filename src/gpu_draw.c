#include "gpu_draw.h"

#include "shaders/drawing_embedded.h"

#include <stddef.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static SDL_GPUShader *create_shader(SDL_GPUDevice *device, bool fragment)
{
    SDL_GPUShaderFormat flags = SDL_GetGPUShaderFormats(device);
    SDL_GPUShaderCreateInfo info = {
        .entrypoint = fragment ? "draw_fragment" : "draw_vertex",
        .stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX,
        .num_samplers = fragment ? GPU_DRAW_SOURCES + 2 : 0,
        .num_uniform_buffers = fragment ? 1 : 0,
    };
    if (flags & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.code = fragment ? (const Uint8 *)shader_fragment_spirv : (const Uint8 *)shader_vertex_spirv;
        info.code_size = fragment ? sizeof shader_fragment_spirv : sizeof shader_vertex_spirv;
    } else if (flags & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        info.code = fragment ? shader_fragment_dxil : shader_vertex_dxil;
        info.code_size = fragment ? sizeof shader_fragment_dxil : sizeof shader_vertex_dxil;
    } else if (flags & SDL_GPU_SHADERFORMAT_MSL) {
        info.format = SDL_GPU_SHADERFORMAT_MSL;
        info.code = shader_metal;
        info.code_size = sizeof shader_metal;
    } else {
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
    draw->vertex_shader = create_shader(device, false);
    if (!draw->vertex_shader) {
        return false;
    }
    draw->fragment_shader = create_shader(device, true);
    if (!draw->fragment_shader) {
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

void gpu_draw_destroy(GpuDraw *draw)
{
    SDL_GPUDevice *device = draw->device;
    if (!device) {
        return;
    }
    for (size_t i = 0; i <= BLEND_REPLACE; ++i) {
        if (draw->targets[i].pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(device, draw->targets[i].pipeline);
        }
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
    if (draw->white) {
        SDL_ReleaseGPUTexture(device, draw->white);
    }
    if (draw->fragment_shader) {
        SDL_ReleaseGPUShader(device, draw->fragment_shader);
    }
    if (draw->vertex_shader) {
        SDL_ReleaseGPUShader(device, draw->vertex_shader);
    }
    *draw = (GpuDraw){0};
}

static SDL_GPUGraphicsPipeline *create_pipeline(GpuDraw *draw, SDL_GPUTextureFormat format, unsigned blend)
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
    SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader = draw->vertex_shader, .fragment_shader = draw->fragment_shader,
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

bool gpu_draw_triangles(GpuDraw *draw, SDL_GPUCommandBuffer *commands, SDL_GPUColorTargetInfo target,
                        SDL_GPUTextureFormat format, const GpuDrawSource *sources, size_t source_count,
                        bool presenting, const GpuComposition *composition, const GpuVertex *vertices, Uint32 count)
{
    unsigned blend = composition ? composition->blend : BLEND_ALPHA;
    unsigned pipeline_mode = blend >= BLEND_REPLACE ? BLEND_REPLACE : blend;
    GpuDrawPipeline *slot = presenting ? &draw->presentation : &draw->targets[pipeline_mode];
    if (!slot->pipeline || slot->format != format) {
        SDL_GPUGraphicsPipeline *pipeline = create_pipeline(draw, format, pipeline_mode);
        if (!pipeline) {
            return false;
        }
        if (slot->pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(draw->device, slot->pipeline);
        }
        *slot = (GpuDrawPipeline){format, pipeline};
    }
    if (count > UINT32_MAX / sizeof *vertices) {
        return SDL_SetError("GPU vertex upload exceeds its supported range");
    }
    Uint32 size = count * (Uint32)sizeof *vertices;
    if (!ensure_buffers(draw, size)) {
        return false;
    }
    void *upload = SDL_MapGPUTransferBuffer(draw->device, draw->upload, true);
    if (!upload) {
        return false;
    }
    memcpy(upload, vertices, size);
    SDL_UnmapGPUTransferBuffer(draw->device, draw->upload);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) {
        return false;
    }
    SDL_GPUTransferBufferLocation from = {.transfer_buffer = draw->upload};
    SDL_GPUBufferRegion to = {.buffer = draw->vertices, .size = size};
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
    SDL_EndGPUCopyPass(copy);
    if (draw->metrics) {
        ++draw->metrics->vertex_uploads;
        draw->metrics->upload_bytes += size;
    }
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
    if (!pass) {
        return false;
    }
    SDL_GPUBufferBinding binding = {.buffer = draw->vertices};
    SDL_GPUTextureSamplerBinding material[GPU_DRAW_SOURCES + 2];
    for (size_t i = 0; i < GPU_DRAW_SOURCES; ++i) {
        GpuDrawSource source = i < source_count ? sources[i] : (GpuDrawSource){0};
        material[i] = (SDL_GPUTextureSamplerBinding){
            .texture = source.texture ? source.texture->handle : draw->white,
            .sampler = draw->sampler[source.linear],
        };
    }
    float fragment_uniforms[1 + GPU_EFFECT_VECTORS][4] = {0};
    float *clip_options = fragment_uniforms[0];
    GpuTexture *clip = composition ? composition->clip : NULL;
    GpuTexture *backdrop = composition ? composition->backdrop : NULL;
    material[GPU_DRAW_SOURCES] = (SDL_GPUTextureSamplerBinding){
        .texture = clip ? clip->handle : draw->white, .sampler = draw->sampler[0],
    };
    material[GPU_DRAW_SOURCES + 1] = (SDL_GPUTextureSamplerBinding){
        .texture = backdrop ? backdrop->handle : draw->white, .sampler = draw->sampler[0],
    };
    if (clip || backdrop) {
        clip_options[0] = 1.0f / (float)composition->width;
        clip_options[1] = 1.0f / (float)composition->height;
        clip_options[2] = clip != NULL;
        clip_options[3] = (float)blend;
    }
    if (composition && composition->effect) {
        memcpy(fragment_uniforms + 1, composition->effect, sizeof fragment_uniforms - sizeof fragment_uniforms[0]);
    }
    SDL_PushGPUFragmentUniformData(commands, 0, fragment_uniforms, sizeof fragment_uniforms);
    SDL_BindGPUGraphicsPipeline(pass, slot->pipeline);
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_BindGPUFragmentSamplers(pass, 0, material, GPU_DRAW_SOURCES + 2);
    if (composition && composition->scissor) {
        SDL_SetGPUScissor(pass, composition->scissor);
    }
    SDL_DrawGPUPrimitives(pass, count, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    ++draw->draw_calls;
    if (draw->metrics) {
        ++draw->metrics->draw_calls;
        uint64_t identities[GPU_DRAW_SOURCES + 2] = {0};
        for (size_t i = 0; i < source_count; ++i) {
            if (sources[i].texture) {
                identities[i] = sources[i].texture->identity;
            }
        }
        identities[GPU_DRAW_SOURCES] = clip ? clip->identity : 0;
        identities[GPU_DRAW_SOURCES + 1] = backdrop ? backdrop->identity : 0;
        if (draw->has_material) {
            for (size_t i = 0; i < GPU_DRAW_SOURCES + 2; ++i) {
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

static int clamp_pixel(int coordinate, int size)
{
    return coordinate < 0 ? 0 : coordinate >= size ? size - 1 : coordinate;
}

static void convert_pixel(uint8_t *output, const uint8_t *input, bool premultiply)
{
    unsigned alpha = input[3];
    if (!premultiply || alpha == 255) {
        memcpy(output, input, 4);
    } else {
        output[0] = (uint8_t)((input[0] * alpha + 127) / 255);
        output[1] = (uint8_t)((input[1] * alpha + 127) / 255);
        output[2] = (uint8_t)((input[2] * alpha + 127) / 255);
        output[3] = (uint8_t)alpha;
    }
}

void gpu_copy_pixels(uint8_t *destination, size_t pitch, ImageView image, int padding, bool rotated, bool premultiply)
{
    int width = rotated ? image.height : image.width;
    int height = rotated ? image.width : image.height;
    for (int y = -padding; y < height + padding; ++y) {
        int v = clamp_pixel(y, height);
        uint8_t *output = destination + (size_t)(y + padding) * pitch;
        for (int x = -padding; x < width + padding; ++x, output += 4) {
            int u = clamp_pixel(x, width);
            int column = rotated ? v : u;
            int row = rotated ? image.height - u - 1 : v;
            const uint8_t *input = image.pixels + (size_t)row * image.stride + (size_t)column * 4;
            convert_pixel(output, input, premultiply);
        }
    }
}

bool gpu_texture_upload(GpuDraw *draw, GpuTexture *texture, ImageView image, GpuUploadRegion region)
{
    Uint32 width = (Uint32)((region.rotated ? image.height : image.width) + 2 * region.padding);
    Uint32 height = (Uint32)((region.rotated ? image.width : image.height) + 2 * region.padding);
    // SDL's Metal upload reads tightly packed rows.
    Uint32 pitch = strcmp(SDL_GetGPUDeviceDriver(draw->device), "metal") == 0
        ? width * 4 : (width * 4 + 255) & ~UINT32_C(255);
    if (!image_transfer(draw, pitch * height)) {
        return false;
    }
    uint8_t *mapped = SDL_MapGPUTransferBuffer(draw->device, draw->image_upload, true);
    if (!mapped) {
        return false;
    }
    gpu_copy_pixels(mapped, pitch, image, region.padding, region.rotated, true);
    SDL_UnmapGPUTransferBuffer(draw->device, draw->image_upload);

    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(draw->device);
    if (!commands) {
        return false;
    }
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    if (!pass) {
        char error[256];
        SDL_strlcpy(error, SDL_GetError(), sizeof error);
        SDL_CancelGPUCommandBuffer(commands);
        return SDL_SetError("%s", error);
    }
    SDL_GPUTextureTransferInfo from = {
        .transfer_buffer = draw->image_upload, .pixels_per_row = pitch / 4, .rows_per_layer = height,
    };
    SDL_GPUTextureRegion to = {.texture = texture->handle, .x = (Uint32)region.x, .y = (Uint32)region.y,
                               .w = width, .h = height, .d = 1};
    SDL_UploadToGPUTexture(pass, &from, &to, region.cycle);
    SDL_EndGPUCopyPass(pass);
    bool submitted = SDL_SubmitGPUCommandBuffer(commands);
    if (submitted && draw->metrics) {
        ++draw->metrics->texture_uploads;
        draw->metrics->upload_bytes += (uint64_t)width * height * 4;
    }
    return submitted;
}

bool gpu_image_prepare(GpuDraw *draw, GpuImage *image, ImageView view)
{
    if (image->texture && image->texture->device != draw->device) {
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
        image->texture = gpu_texture_create(draw->device, &info);
        if (!image->texture) {
            return false;
        }
        image->dirty = true;
    }
    if (!gpu_texture_upload(draw, image->texture, view, (GpuUploadRegion){.cycle = true})) {
        return false;
    }
    image->dirty = false;
    return true;
}

void gpu_image_destroy(GpuImage *image)
{
    gpu_texture_release(image->texture);
}

GpuTexture *gpu_texture_create(SDL_GPUDevice *device, const SDL_GPUTextureCreateInfo *info)
{
    GpuTexture *texture = malloc(sizeof *texture);
    if (!texture) {
        SDL_OutOfMemory();
        return NULL;
    }
    SDL_GPUTexture *handle = SDL_CreateGPUTexture(device, info);
    if (!handle) {
        free(texture);
        return NULL;
    }
    static _Atomic uint64_t last_identity;
    uint64_t identity = atomic_fetch_add_explicit(&last_identity, 1, memory_order_relaxed) + 1;
    *texture = (GpuTexture){.device = device, .handle = handle, .references = 1, .identity = identity};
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
        SDL_ReleaseGPUTexture(texture->device, texture->handle);
        free(texture);
    }
}
