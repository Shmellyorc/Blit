/* Exercise the first drawing pipeline without a window, swapchain or VM. */
#include "gpu_draw.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>

// A solid draw uses the internal white texture. No image decoder or upload is needed.
void image_copy_premultiplied(uint8_t *destination, size_t pitch, ImageView view, int padding, bool rotated)
{
    (void)destination;
    (void)pitch;
    (void)view;
    (void)padding;
    (void)rotated;
    fputs("Unexpected image upload\n", stderr);
    abort();
}

static bool draw_test(GpuDraw *draw, GpuTexture *surface, SDL_GPUTextureFormat format, TextureMode mode)
{
    GpuTarget target = {.texture = surface, .clear = true, .width = 320, .height = 192};
    GpuVertex vertices[] = {
        gpu_vertex((Vec2){0, 0}, 0, 0, 320, 192, 0xff0000ff),
        gpu_vertex((Vec2){640, 0}, 0, 0, 320, 192, 0xff0000ff),
        gpu_vertex((Vec2){0, 384}, 0, 0, 320, 192, 0xff0000ff),
    };
    GpuMesh mesh = {.vertices = vertices, .count = 3};
    float effect[GPU_EFFECT_VECTORS][4] = {
        {(float)mode, 0, 320, 192}, {1, 1, 1, 1}, {1, 1, 1, 1},
    };
    GpuComposition composition = {.width = 320, .height = 192, .effect = mode ? effect[0] : NULL};
    printf("Batch %d\n", (int)mode);
    Uint64 start = SDL_GetTicks();
    for (int i = 0; i < 61; ++i) {
        SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(draw->device);
        if (!commands) return false;
        if (!i) puts("Record first draw");
        if (!gpu_draw_triangles(draw, commands, target, format, NULL, 0, false, &composition, &mesh)) {
            SDL_CancelGPUCommandBuffer(commands);
            return false;
        }
        if (!i) puts("Submit first draw");
        if (!SDL_SubmitGPUCommandBuffer(commands) || !SDL_WaitForGPUIdle(draw->device)) return false;
        if (!i) {
            printf("First draw %llu ms\n", (unsigned long long)(SDL_GetTicks() - start));
            start = SDL_GetTicks();
        }
    }
    printf("60 warm draws %llu ms\n", (unsigned long long)(SDL_GetTicks() - start));
    return true;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    SDL_GPUDevice *device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV, false, NULL);
    GpuDraw draw = {0};
    GpuTexture *surface = NULL;
    bool ok = false;
    if (device) {
        printf("%s on %s\n", SDL_GetGPUDeviceDriver(device),
               SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device), SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown"));
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width = 320, .height = 192,
            .layer_count_or_depth = 1, .num_levels = 1,
        };
        if (gpu_draw_init(&draw, device)) {
            surface = gpu_texture_create(&draw, &info);
            ok = surface && draw_test(&draw, surface, info.format, 0);
#ifdef TEST_EFFECTS
            if (ok) ok = draw_test(&draw, surface, info.format, TEXTURE_PLAIN);
            if (ok) ok = draw_test(&draw, surface, info.format, TEXTURE_PIXELATE);
            if (ok) ok = draw_test(&draw, surface, info.format, 0);
#endif
        }
    }
    if (!ok) fprintf(stderr, "%s\n", SDL_GetError());
    if (device) {
        gpu_texture_release(surface);
        gpu_draw_destroy(&draw);
        SDL_DestroyGPUDevice(device);
    }
    SDL_Quit();
    return ok ? 0 : 1;
}
