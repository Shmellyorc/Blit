#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "graphics.h"
#include "runtime_clock.h"
#include "gpu_draw.h"
#include "image_gpu.h"
#include "camera.h"
#include "atlas.h"
#include "input.h"
#include "input_trace.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#include "webgl_draw.h"

typedef enum {
    WEBGPU_NO_API,
    WEBGPU_NO_ADAPTER,
    WEBGPU_HAS_ADAPTER,
} BrowserWebGPU;

EM_JS(int, browser_webgpu_support, (int no_api, int no_adapter, int has_adapter), {
    if (!navigator.gpu) {
        return no_api;
    }
    return Module['blitWebGL'] ? no_adapter : has_adapter;
})
#endif

typedef struct ClipLayer {
    GpuTexture *texture;
    ClipMask raster;
    SDL_Rect coverage;
    ClipSpec spec;
    void *geometry;
    struct ClipLayer *mask; // Nearest layer with pixels, including this one.
    struct ClipLayer *next;
} ClipLayer;

typedef struct {
    GpuTexture *texture;
    GpuTexture *backdrop;
    ClipLayer *clips;
    uint64_t generation;
    int width;
    int height;
    Vec2 scale;
    GpuBlend blend;
    Rect scissor;
    bool scissor_enabled;
} RenderSurface;

struct Canvas {
    Graphics *graphics;
    RenderSurface surface;
    int logical_width;
    int logical_height;
    CanvasResolution resolution;
    ViewportFilter filter;
};

typedef struct {
    float vectors[GPU_EFFECT_VECTORS][4];
} Mapping;

struct Graphics {
    GraphicsMetrics *metrics;
    LightVisibility visibility;
    GpuTarget shadow, shadow_spare;
    SDL_Window *window;
    SDL_DisplayID display;
    bool defer_close;
    bool trail_batch;
    SDL_Cursor *cursor;
    SDL_GPUDevice *device;
    RenderSurface screen;
    Viewport viewport;
    SDL_Rect screen_area; // Drawable pixel coordinates of the window raster.
    Canvas *canvas;
    Canvas large_filter;
    Canvas small_filters[2];
    unsigned small_filter_index;
    unsigned large_filter_lifetime;
    CameraTransform transform;
    SDL_GPUCommandBuffer *commands;
    uint64_t first_command_draw;
    unsigned command_draw_limit;
    ClipAlignment clip_alignment;
    GpuDraw drawing;
    Atlas atlas;
    GpuVertex *vertices;
    size_t vertex_count;
    size_t vertex_capacity;
    uint16_t *indices;
    size_t index_count, index_capacity, indexed_vertices;
    GpuDrawSource sources[GPU_DRAW_SOURCES];
    size_t source_count;
    Mapping mapping;
    uint64_t generation;
    WindowPresentation presentation;
    ViewportFilter viewport_filter;
    SDL_FColor letterbox;
    uint64_t frame_interval;
    char error[256];
};

static const char *no_window = "no window is open";

enum { D3D12_SAMPLER_HEAP_SIZE = 2048, SMALL_FILTER_PIXELS = 256 * 256, LARGE_FILTER_FRAMES = 60 };
static const char *flush_batch(Graphics *graphics);
static void drop_window(Graphics *graphics);
static const char *configure_screen(Graphics *graphics, int width, int height, ViewportMode mode);
static const char *sync_screen(Graphics *graphics);
static const char *sync_canvas(Canvas *canvas);
static int scissor_edge(double edge, int limit);

static const char *gpu_error(Graphics *graphics)
{
    snprintf(graphics->error, sizeof graphics->error, "%s", SDL_GetError());
    return graphics->error;
}

static void discard_batch(Graphics *graphics)
{
    for (size_t i = 0; i < graphics->source_count; ++i) {
        gpu_texture_release(graphics->sources[i].texture);
    }
    graphics->source_count = 0;
    graphics->mapping.vectors[0][0] = 0;
    graphics->vertex_count = 0;
    graphics->index_count = graphics->indexed_vertices = 0;
}

static void free_clips(ClipLayer *clip)
{
    while (clip) {
        ClipLayer *next = clip->next;
        gpu_texture_release(clip->texture);
        free(clip->raster.pixels);
        free(clip->geometry);
        free(clip);
        clip = next;
    }
}

static void release_surface(RenderSurface *surface)
{
    gpu_texture_release(surface->texture);
    gpu_texture_release(surface->backdrop);
    free_clips(surface->clips);
    *surface = (RenderSurface){0};
}

static SDL_FColor rgba(uint32_t color)
{
    static const float unit = 1.0f / 255.0f;
    float alpha = (float)(color & 255) * unit;
    float scale = unit * alpha;
    return (SDL_FColor){(float)(color >> 24) * scale, (float)(color >> 16 & 255) * scale,
                        (float)(color >> 8 & 255) * scale, alpha};
}

static bool valid_screen(int width, int height)
{
    return width > 0 && height > 0 && width <= 16384 && height <= 16384;
}

static GpuTexture *create_target_texture(Graphics *graphics, int width, int height)
{
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = (Uint32)width, .height = (Uint32)height, .layer_count_or_depth = 1, .num_levels = 1,
    };
    return gpu_texture_create(&graphics->drawing, &info);
}

static RenderSurface *drawing_surface(Graphics *graphics)
{
    if (!graphics) {
        return NULL;
    }
    if (graphics->canvas) return &graphics->canvas->surface;
    return graphics->screen.texture ? &graphics->screen : NULL;
}

static const char *record(Graphics *graphics)
{
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        return NULL;
    }
#endif
    if (!graphics->commands) {
        graphics->commands = SDL_AcquireGPUCommandBuffer(graphics->device);
        graphics->first_command_draw = graphics->drawing.draw_calls;
    }
    return graphics->commands ? NULL : gpu_error(graphics);
}

static void record_completion(Graphics *graphics, bool timed, uint64_t started, bool completed)
{
    GraphicsMetrics *metrics = graphics->metrics;
    if (metrics && metrics->measure_gpu) {
        ++metrics->gpu_submissions;
        uint64_t now;
        if (completed && timed && runtime_clock_now(&now) && now >= started) {
            metrics->gpu_completion_ns += now - started;
            ++metrics->gpu_timed;
        }
    }
}

static const char *submit(Graphics *graphics)
{
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        if (graphics->atlas.recording) {
            // The next upload runs after earlier draws on the same GL command stream.
            graphics->atlas.completed = ++graphics->atlas.submitted;
            graphics->atlas.recording = false;
        }
        bool ok = webgl_context_alive(graphics->drawing.webgl);
        record_completion(graphics, false, 0, ok);
        return ok ? NULL : gpu_error(graphics);
    }
#endif
    SDL_GPUCommandBuffer *commands = graphics->commands;
    graphics->commands = NULL;
    if (!commands) {
        return NULL;
    }
    bool track_atlas = graphics->atlas.recording;
    bool measure_gpu = graphics->metrics && graphics->metrics->measure_gpu;
    if (track_atlas || measure_gpu) {
        uint64_t started = 0;
        bool timed = measure_gpu && runtime_clock_now(&started);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        bool ok = fence && (!measure_gpu || SDL_WaitForGPUFences(graphics->device, true, &fence, 1));
        record_completion(graphics, timed, started, ok);
        const char *failure = NULL;
        if (!ok) {
            ++graphics->generation;
            failure = gpu_error(graphics);
        }
        if (track_atlas) {
            atlas_submitted(&graphics->atlas, fence);
        } else if (fence) {
            SDL_ReleaseGPUFence(graphics->device, fence);
        }
        return failure;
    }
    if (SDL_SubmitGPUCommandBuffer(commands)) {
        return NULL;
    }
    ++graphics->generation;
    return gpu_error(graphics);
}

static const char *reserve_command_draws(Graphics *graphics, unsigned count)
{
    if (!graphics->command_draw_limit || !graphics->commands ||
        graphics->drawing.draw_calls - graphics->first_command_draw + count <= graphics->command_draw_limit) {
        return NULL;
    }
    const char *failure = submit(graphics);
    return failure ? failure : record(graphics);
}

bool graphics_start_video(void)
{
    SDL_SetMainReady();
    SDL_SetHintWithPriority(SDL_HINT_IME_IMPLEMENTED_UI, "composition", SDL_HINT_DEFAULT);
#ifdef __EMSCRIPTEN__
    SDL_SetHintWithPriority(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR, "#blit-canvas", SDL_HINT_DEFAULT);
#endif
    return SDL_InitSubSystem(SDL_INIT_VIDEO);
}

void graphics_stop_video(void)
{
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static bool initialize(Graphics **slot, char *error, size_t capacity)
{
    if (*slot) {
        return true;
    }
    Graphics *graphics = calloc(1, sizeof *graphics);
    if (!graphics) {
        snprintf(error, capacity, "out of memory creating graphics device");
        return false;
    }
    if (!graphics_start_video()) {
        snprintf(error, capacity, "%s", SDL_GetError());
        free(graphics);
        return false;
    }
#ifdef __EMSCRIPTEN__
    BrowserWebGPU support = (BrowserWebGPU)browser_webgpu_support(WEBGPU_NO_API, WEBGPU_NO_ADAPTER, WEBGPU_HAS_ADAPTER);
    if (support == WEBGPU_HAS_ADAPTER) {
        graphics->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_WGSL, false, "webgpu");
        if (!graphics->device) {
            SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "WebGPU device unavailable, trying WebGL 2: %s", SDL_GetError());
        }
    }
    bool ready;
    if (graphics->device) {
        ready = gpu_draw_init(&graphics->drawing, graphics->device);
        graphics->clip_alignment = CLIP_WEBGPU_ROWS;
        // SDL 3.4.22 WebGPU binds a 32 KiB range at each 256-byte-aligned
        // offset in a 1 MiB uniform buffer. The last range must fit in full.
        _Static_assert((1 + GPU_EFFECT_VECTORS) * 4 * sizeof(float) <= 256,
                       "recalculate the WebGPU uniform stride");
        graphics->command_draw_limit = 1 + (1024 * 1024 - 32 * 1024) / 256;
    } else {
        graphics->drawing.webgl = webgl_create();
        ready = graphics->drawing.webgl != NULL;
    }
#else
    graphics->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                                           SDL_GPU_SHADERFORMAT_MSL, false, NULL);
    bool ready = graphics->device && gpu_draw_init(&graphics->drawing, graphics->device);
#endif
    if (!ready) {
#ifdef __EMSCRIPTEN__
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "%s", SDL_GetError());
        const char *message = "The game could not initialize WebGPU.";
        if (support == WEBGPU_NO_API) {
            message = "WebGPU is unavailable in this browser. WebGL 2 could not start.";
        } else if (support == WEBGPU_NO_ADAPTER) {
            message = "The browser could not find a compatible WebGPU adapter. WebGL 2 could not start.";
        } else if (!graphics->device) {
            message = "The game could not initialize WebGPU. WebGL 2 could not start.";
        }
        snprintf(error, capacity, "%s", message);
#else
        snprintf(error, capacity, "%s", SDL_GetError());
#endif
        graphics_destroy(graphics);
        return false;
    }
    if (graphics->device && strcmp(SDL_GetGPUDeviceDriver(graphics->device), "direct3d12") == 0) {
        graphics->clip_alignment = CLIP_EVEN_EDGES;
        // SDL 3.4.22 can overrun the sampler heap when only part of a draw's table fits.
        graphics->command_draw_limit = D3D12_SAMPLER_HEAP_SIZE / GPU_DRAW_SAMPLERS;
    }
    graphics->generation = 1;
    graphics->atlas.draw = &graphics->drawing;
    *slot = graphics;
    return true;
}

static const char *present_mode(Graphics *graphics, bool vsync)
{
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        if (!vsync) {
            return "this display requires VSync";
        }
        graphics->presentation.vsync = true;
        return NULL;
    }
#endif
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (!vsync) {
        mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
        if (!SDL_WindowSupportsGPUPresentMode(graphics->device, graphics->window, mode)) {
            mode = SDL_GPU_PRESENTMODE_MAILBOX;
            if (!SDL_WindowSupportsGPUPresentMode(graphics->device, graphics->window, mode)) {
                return "this display requires VSync";
            }
        }
    }
    if (!SDL_SetGPUSwapchainParameters(graphics->device, graphics->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
        return gpu_error(graphics);
    }
    graphics->presentation.vsync = vsync;
    return NULL;
}

bool graphics_open(Graphics **slot, const WindowConfig *config, char *error, size_t capacity)
{
    Graphics *graphics = *slot;
    if (graphics_is_open(graphics)) {
        snprintf(error, capacity, "a window is already open");
        return false;
    }
    if (config->width <= 0 || config->height <= 0 || !valid_screen(config->logical_width, config->logical_height) ||
        (unsigned)config->mode > VIEWPORT_V3_PIXEL_PERFECT ||
        (config->has_filter && (unsigned)config->filter >= VIEWPORT_FILTER_COUNT) || !config->title) {
        snprintf(error, capacity, "invalid window size, logical viewport, mode, filter, or title");
        return false;
    }
    bool created = graphics == NULL;
    if (!initialize(&graphics, error, capacity)) {
        return false;
    }
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN;
#ifdef __EMSCRIPTEN__
    // Match the canvas backing size to the browser content area as it changes.
    flags |= SDL_WINDOW_RESIZABLE;
#else
    if (config->resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
#endif
    if (config->high_dpi) {
        flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    }
    const char *failure = NULL;
    SDL_Window *window = SDL_CreateWindow(config->title, config->width, config->height, flags);
    if (!window) {
        failure = gpu_error(graphics);
    }
    if (!failure) {
        if (graphics->device && !SDL_ClaimWindowForGPUDevice(graphics->device, window)) {
#ifdef __EMSCRIPTEN__
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "%s", SDL_GetError());
            failure = "The game could not initialize the GPU.";
#else
            failure = gpu_error(graphics);
#endif
        } else {
            graphics->window = window;
            if (!config->vsync && graphics->device) {
                failure = present_mode(graphics, false);
            }
        }
    }
    if (!failure && !config->hidden && !SDL_ShowWindow(window)) {
        failure = gpu_error(graphics);
    }
    if (!failure) {
        failure = configure_screen(graphics, config->logical_width, config->logical_height, config->mode);
    }
    if (failure) {
        snprintf(error, capacity, "%s", failure);
        if (graphics->window) {
            drop_window(graphics);
        } else if (window) {
            SDL_DestroyWindow(window);
        }
        if (created) {
            graphics_destroy(graphics);
        }
        return false;
    }
    graphics->presentation = (WindowPresentation){.scale = config->mode, .vsync = !graphics->device || config->vsync};
    graphics->viewport_filter = config->has_filter ? config->filter : VIEWPORT_FILTER_NEAREST;
    graphics->display = SDL_GetDisplayForWindow(window);
    graphics->defer_close = false;
    graphics->letterbox = rgba(UINT32_C(0x000000ff));
    graphics->frame_interval = 0;
    *slot = graphics;
    return true;
}

bool graphics_is_open(const Graphics *graphics)
{
    return graphics && graphics->window;
}

static void drop_window(Graphics *graphics)
{
    if (!graphics_is_open(graphics)) {
        return;
    }
    release_surface(&graphics->screen);
    graphics->viewport = (Viewport){0};
    graphics->screen_area = (SDL_Rect){0};
    if (graphics->cursor) {
        SDL_SetCursor(SDL_GetDefaultCursor());
        SDL_DestroyCursor(graphics->cursor);
        graphics->cursor = NULL;
    }
    if (graphics->device) {
        SDL_ReleaseWindowFromGPUDevice(graphics->device, graphics->window);
    }
    SDL_DestroyWindow(graphics->window);
    graphics->window = NULL;
    graphics->display = 0;
    if (!graphics->canvas) {
        discard_batch(graphics);
    }
}

const char *graphics_close(Graphics *graphics)
{
    if (!graphics_is_open(graphics)) {
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    const char *submission = submit(graphics);
    if (!failure && !submission) {
        atlas_maintain(&graphics->atlas);
    }
    drop_window(graphics);
    return submission ? submission : failure;
}

void graphics_destroy(Graphics *graphics)
{
    if (graphics) {
        if (graphics->commands) {
            SDL_CancelGPUCommandBuffer(graphics->commands);
        }
        discard_batch(graphics);
        drop_window(graphics);
        release_surface(&graphics->large_filter.surface);
        release_surface(&graphics->small_filters[0].surface);
        release_surface(&graphics->small_filters[1].surface);
        gpu_texture_release(graphics->shadow.texture);
        gpu_texture_release(graphics->shadow_spare.texture);
        atlas_destroy(&graphics->atlas);
        gpu_draw_destroy(&graphics->drawing);
        if (graphics->device) {
            SDL_DestroyGPUDevice(graphics->device);
        }
        visibility_destroy(&graphics->visibility);
        free(graphics->indices);
        free(graphics->vertices);
        graphics_stop_video();
        free(graphics);
    }
}

static bool monitor_change(MonitorChanges *changes, const SDL_DisplayEvent *event)
{
    static const MonitorChangeKind kinds[] = {
        [SDL_EVENT_DISPLAY_ADDED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_CONNECTED,
        [SDL_EVENT_DISPLAY_REMOVED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_DISCONNECTED,
        [SDL_EVENT_DISPLAY_MOVED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_MOVED,
        [SDL_EVENT_DISPLAY_ORIENTATION - SDL_EVENT_DISPLAY_FIRST] = MONITOR_ORIENTATION_CHANGED,
        [SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_DESKTOP_MODE_CHANGED,
        [SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_MODE_CHANGED,
        [SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_SCALE_CHANGED,
        [SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED - SDL_EVENT_DISPLAY_FIRST] = MONITOR_USABLE_BOUNDS_CHANGED,
    };
    unsigned index = event->type - SDL_EVENT_DISPLAY_FIRST;
    if (!changes || index >= sizeof kinds / sizeof *kinds) {
        return true;
    }
    return VECTOR_PUSH(changes, ((MonitorChange){kinds[index], event->displayID}));
}

static void recover_display(Graphics *graphics, SDL_DisplayID removed)
{
    if (removed != graphics->display || SDL_GetDesktopDisplayMode(removed)) {
        return;
    }
    SDL_DisplayID target = SDL_GetDisplayForWindow(graphics->window);
    if (!target || target == removed) {
        target = SDL_GetPrimaryDisplay();
    }
    if (target) {
        graphics_set_monitor(graphics, target);
    }
    graphics->display = target;
}

static bool window_change(VideoEvents *events, const SDL_WindowEvent *event)
{
    if (!events) {
        return true;
    }
    WindowChange change = {0};
    switch (event->type) {
    case SDL_EVENT_WINDOW_FOCUS_GAINED: change.kind = WINDOW_FOCUS_GAINED; break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: change.kind = WINDOW_FOCUS_LOST; break;
    case SDL_EVENT_WINDOW_RESIZED: case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        change.kind = event->type == SDL_EVENT_WINDOW_RESIZED ? WINDOW_RESIZED : WINDOW_PIXEL_SIZE_CHANGED;
        change.width = event->data1;
        change.height = event->data2;
        break;
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        change.kind = WINDOW_MONITOR_CHANGED;
        change.id = (uint32_t)event->data1;
        break;
    default: return true;
    }
    return VECTOR_PUSH(&events->window, change);
}

static const char *poll_events(Graphics *graphics, Input *input, VideoEvents *events, bool *open, InputTrace *trace)
{
    MonitorChanges *changes = events ? &events->monitors : NULL;
    if (events) {
        events->monitors.count = 0;
        events->window.count = 0;
    }
    *open = graphics_is_open(graphics);
    if (graphics) {
        atlas_maintain(&graphics->atlas);
    }
    if (!*open && !input_gamepads_started(input) && !changes) {
        return NULL;
    }
    SDL_WindowID id = *open ? SDL_GetWindowID(graphics->window) : 0;
    bool close_requested = false;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type >= SDL_EVENT_DISPLAY_FIRST && event.type <= SDL_EVENT_DISPLAY_LAST) {
            if (event.type == SDL_EVENT_DISPLAY_REMOVED && *open) {
                recover_display(graphics, event.display.displayID);
            }
            if (!monitor_change(changes, &event.display)) {
                return "out of memory recording monitor changes";
            }
            continue;
        }
        if (*open && event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED && event.window.windowID == id) {
            graphics->display = (SDL_DisplayID)event.window.data1;
            if (changes && !VECTOR_PUSH(changes, ((MonitorChange){MONITOR_WINDOW_CHANGED, graphics->display}))) {
                return "out of memory recording monitor changes";
            }
        }
        if (*open && (event.type == SDL_EVENT_QUIT ||
            (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == id))) {
            if (!close_requested && events &&
                !VECTOR_PUSH(&events->window, ((WindowChange){.kind = WINDOW_CLOSE_REQUESTED}))) {
                return "out of memory recording window changes";
            }
            close_requested = true;
            if (graphics->defer_close) {
                continue;
            }
            *open = false;
            const char *failure = input_window_closed(input);
            const char *close = graphics_close(graphics);
            return close ? close : failure;
        }
        if (*open && event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST &&
            event.window.windowID == id && !window_change(events, &event.window)) {
            return "out of memory recording window changes";
        }
        if (trace && trace->mode == INPUT_TRACE_REPLAY) {
            continue;
        }
        if (trace && trace->mode == INPUT_TRACE_RECORD) {
            const char *record_error = input_trace_event(trace, id, &event);
            if (record_error) {
                return record_error;
            }
        }
        const char *failure = NULL;
        if (input && *open && event.type >= SDL_EVENT_FINGER_DOWN && event.type <= SDL_EVENT_FINGER_CANCELED &&
            (!event.tfinger.windowID || event.tfinger.windowID == id)) {
            Viewport viewport;
            failure = graphics_viewport(graphics, &viewport);
            if (!failure) {
                failure = input_handle_touch(input, &event.tfinger, &viewport);
            }
        } else {
            failure = input_handle_event(input, id, &event);
        }
        if (failure) {
            return failure;
        }
    }
#ifdef __EMSCRIPTEN__
    return input_browser_gamepad_axes(input, trace);
#else
    return NULL;
#endif
}

const char *graphics_poll_traced(Graphics *graphics, Input *input, VideoEvents *events, bool *open,
                                 InputTrace *trace, uint64_t now)
{
    input_begin_frame(input);
    bool recording = trace && trace->mode == INPUT_TRACE_RECORD;
    const char *error = recording ? input_trace_begin(trace, now) : NULL;
    if (!error) {
        error = poll_events(graphics, input, events, open, trace);
    }
    if (!error && *open) {
        error = sync_screen(graphics);
    }
    if (error || !trace) {
        return error;
    }
    if (trace->mode == INPUT_TRACE_REPLAY) {
        return input_trace_replay(trace, input);
    }
    if (recording) {
        Vec2 position = {0};
        Vec2 movement = input ? input_mouse_delta(input) : (Vec2){0};
        Vec2 wheel = input ? input_mouse_wheel(input) : (Vec2){0};
        if (*open) {
            error = graphics_mouse(graphics, &position);
            if (!error) {
                error = graphics_mouse_delta(graphics, movement, &movement);
            }
        }
        return error ? error : input_trace_end(trace, *open, position, movement, wheel);
    }
    return NULL;
}

const char *graphics_poll(Graphics *graphics, Input *input, VideoEvents *events, bool *open)
{
    return graphics_poll_traced(graphics, input, events, open, NULL, 0);
}

static const char *clear_surface(Graphics *graphics, RenderSurface *surface, uint32_t color)
{
    const char *failure = record(graphics);
    if (failure) {
        return failure;
    }
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        webgl_clear(surface->texture, rgba(color));
        surface->generation = graphics->generation;
        return NULL;
    }
#endif
    SDL_GPUColorTargetInfo target = {
        .texture = surface->texture->handle, .clear_color = rgba(color), .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE, .cycle = true,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(graphics->commands, &target, 1, NULL);
    if (!pass) {
        return gpu_error(graphics);
    }
    SDL_EndGPURenderPass(pass);
    surface->generation = graphics->generation;
    return NULL;
}

const char *graphics_clear(Graphics *graphics, uint32_t color)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    const char *failure = clear_surface(graphics, surface, color);
    if (!failure) {
        discard_batch(graphics);
    }
    return failure;
}

static const char *ensure_surface(Graphics *graphics, RenderSurface *surface)
{
    return surface->generation == graphics->generation ? record(graphics) : clear_surface(graphics, surface, 0);
}

static SDL_Rect backdrop_region(const RenderSurface *surface, SDL_Rect clip, const GpuVertex *vertices, size_t count)
{
    float left = vertices[0].x, right = left, top = vertices[0].y, bottom = top;
    for (size_t i = 1; i < count; ++i) {
        left = fminf(left, vertices[i].x);
        right = fmaxf(right, vertices[i].x);
        top = fmaxf(top, vertices[i].y);
        bottom = fminf(bottom, vertices[i].y);
    }
    double xscale = surface->width * 0.5, yscale = surface->height * 0.5;
    Uint32 x = (Uint32)floor(fmax(clip.x, fmin(clip.x + clip.w, (1.0 + left) * xscale)));
    Uint32 y = (Uint32)floor(fmax(clip.y, fmin(clip.y + clip.h, (1.0 - top) * yscale)));
    Uint32 end_x = (Uint32)ceil(fmax(clip.x, fmin(clip.x + clip.w, (1.0 + right) * xscale)));
    Uint32 end_y = (Uint32)ceil(fmax(clip.y, fmin(clip.y + clip.h, (1.0 - bottom) * yscale)));
    return (SDL_Rect){(int)x, (int)y, (int)(end_x - x), (int)(end_y - y)};
}

static bool copy_backdrop(Graphics *graphics, RenderSurface *surface, SDL_Rect clip, bool *visible)
{
    SDL_Rect area = backdrop_region(surface, clip, graphics->vertices, graphics->vertex_count);
    *visible = !SDL_RectEmpty(&area);
    if (!*visible) {
        return true;
    }
    if (!surface->backdrop) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = (Uint32)surface->width, .height = (Uint32)surface->height,
            .layer_count_or_depth = 1, .num_levels = 1,
        };
        surface->backdrop = gpu_texture_create(&graphics->drawing, &info);
        if (!surface->backdrop) {
            return false;
        }
    }
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        webgl_copy(surface->texture, surface->backdrop, area.x, area.y, area.w, area.h);
        return true;
    }
#endif
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(graphics->commands);
    if (!copy) {
        return false;
    }
    SDL_GPUTextureLocation from = {.texture = surface->texture->handle, .x = (Uint32)area.x, .y = (Uint32)area.y};
    SDL_GPUTextureLocation to = {.texture = surface->backdrop->handle, .x = from.x, .y = from.y};
    SDL_CopyGPUTextureToTexture(copy, &from, &to, (Uint32)area.w, (Uint32)area.h, 1, false);
    SDL_EndGPUCopyPass(copy);
    return true;
}

static Vec2 raster_origin(const Graphics *graphics)
{
    return (Vec2){graphics->viewport.frame.x - graphics->screen_area.x,
                  graphics->viewport.frame.y - graphics->screen_area.y};
}

Vec2 graphics_align_to_raster(Graphics *graphics, Vec2 position)
{
    Vec2 origin = {0}, scale = {1, 1};
    const RenderSurface *surface = drawing_surface(graphics);
    if (surface) {
        scale = surface->scale;
        if (surface == &graphics->screen) {
            origin = raster_origin(graphics);
        }
    }
    return (Vec2){(floor(origin.x + position.x * scale.x + 0.5) - origin.x) / scale.x,
                  (floor(origin.y + position.y * scale.y + 0.5) - origin.y) / scale.y};
}

static Vec2 raster_point(const Graphics *graphics, const RenderSurface *surface, Vec2 logical)
{
    Vec2 origin = surface == &graphics->screen ? raster_origin(graphics) : (Vec2){0};
    return (Vec2){origin.x + logical.x * surface->scale.x,
                  origin.y + logical.y * surface->scale.y};
}

static SDL_Rect surface_scissor(const Graphics *graphics, const RenderSurface *surface)
{
    Rect bounds = surface->scissor;
    Vec2 first = raster_point(graphics, surface, (Vec2){bounds.x, bounds.y});
    Vec2 last = raster_point(graphics, surface, (Vec2){bounds.x + bounds.width, bounds.y + bounds.height});
    int x = scissor_edge(first.x, surface->width), y = scissor_edge(first.y, surface->height);
    return (SDL_Rect){x, y, scissor_edge(last.x, surface->width) - x, scissor_edge(last.y, surface->height) - y};
}

static SDL_Rect intersect_clip(SDL_Rect first, SDL_Rect second)
{
    SDL_Rect intersection;
    return SDL_GetRectIntersection(&first, &second, &intersection) ? intersection : (SDL_Rect){0};
}

static GpuTexture *clip_texture(const RenderSurface *surface)
{
    return surface->clips && surface->clips->mask ? surface->clips->mask->texture : NULL;
}

static SDL_Rect drawing_clip(const Graphics *graphics, const RenderSurface *surface)
{
    if (surface->scissor_enabled) {
        SDL_Rect scissor = surface_scissor(graphics, surface);
        return surface->clips ? intersect_clip(scissor, surface->clips->coverage) : scissor;
    }
    return surface->clips ? surface->clips->coverage : (SDL_Rect){0, 0, surface->width, surface->height};
}

// Only shadowed lights need indices. Fill intervening triangle lists in
// order, so sprites, shapes and lamps can still share one submission.
static bool prepare_indices(Graphics *graphics, size_t extra)
{
    size_t ordinary = graphics->vertex_count - graphics->indexed_vertices;
    if (!reserve(&graphics->indices, &graphics->index_capacity, graphics->index_count + ordinary + extra,
                 sizeof *graphics->indices)) return false;
    for (size_t i = graphics->indexed_vertices; i < graphics->vertex_count; ++i) {
        graphics->indices[graphics->index_count++] = (uint16_t)i;
    }
    graphics->indexed_vertices = graphics->vertex_count;
    return true;
}

static const char *flush_effect(Graphics *graphics, const float *effect, GpuTexture *mask)
{
    if (!graphics->vertex_count) {
        discard_batch(graphics);
        return NULL;
    }
    RenderSurface *surface = drawing_surface(graphics);
    SDL_Rect scissor = drawing_clip(graphics, surface);
    if (!scissor.w || !scissor.h) {
        discard_batch(graphics);
        return NULL;
    }
    const char *failure = reserve_command_draws(graphics, 1);
    if (!failure) {
        failure = ensure_surface(graphics, surface);
    }
    if (failure) {
        return failure;
    }
    GpuTarget target = {.texture = surface->texture, .width = surface->width, .height = surface->height};
    // D3D12 software rasterization can drop effect and backdrop blend
    // fragments at odd scissor edges. The mask still defines exact coverage.
    if (graphics->clip_alignment == CLIP_EVEN_EDGES && (effect || surface->blend > BLEND_REPLACE) &&
        surface->clips && !surface->scissor_enabled) {
        int right = (scissor.x + scissor.w + 1) & ~1;
        int bottom = (scissor.y + scissor.h + 1) & ~1;
        scissor.x &= ~1;
        scissor.y &= ~1;
        scissor.w = (right < surface->width ? right : surface->width) - scissor.x;
        scissor.h = (bottom < surface->height ? bottom : surface->height) - scissor.y;
    }
    bool visible = true;
    if (surface->blend >= BLEND_REPLACE && !copy_backdrop(graphics, surface, scissor, &visible)) {
        return gpu_error(graphics);
    }
    if (!visible) {
        discard_batch(graphics);
        return NULL;
    }
    GpuComposition composition = {
        .clip = mask ? mask : clip_texture(surface),
        .backdrop = surface->blend >= BLEND_REPLACE ? surface->backdrop : NULL,
        .width = surface->width, .height = surface->height, .blend = surface->blend, .effect = effect,
        .scissor = surface->scissor_enabled || surface->clips ? &scissor : NULL,
    };
    if (graphics->index_count && !prepare_indices(graphics, 0)) return "out of memory storing drawing indices";
    GpuMesh mesh = {
        .vertices = graphics->vertices, .count = (Uint32)graphics->vertex_count,
        .indices = graphics->indices, .index_count = (Uint32)graphics->index_count,
    };
    if (!gpu_draw_triangles(&graphics->drawing, graphics->commands, target, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                            graphics->sources, graphics->source_count, false, &composition, &mesh)) {
        return gpu_error(graphics);
    }
    if (graphics->drawing.metrics) {
        ++graphics->drawing.metrics->batches;
    }
    discard_batch(graphics);
    return NULL;
}

static const char *flush_batch(Graphics *graphics)
{
    const float *effect = graphics->mapping.vectors[0];
    return flush_effect(graphics, effect[0] != 0 ? effect : NULL, NULL);
}

static const char *finish_draw(Graphics *graphics, const RenderSurface *surface)
{
    if (surface->blend < BLEND_REPLACE) {
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    if (failure) {
        discard_batch(graphics);
    }
    return failure;
}

static bool same_source(GpuDrawSource a, GpuDrawSource b)
{
    return a.texture == b.texture && a.linear == b.linear;
}

static bool matching_mapping(const Graphics *graphics, const Mapping *mapping,
                             GpuDrawSource source, GpuDrawSource map)
{
    const float (*current)[4] = graphics->mapping.vectors;
    if (!mapping) return current[0][0] == 0;
    const float (*next)[4] = mapping->vectors;
    if (current[0][0] != next[0][0]) return false;

    // The primary region, tint and geometry vary per vertex. Plain and
    // tone mappings also select their texture and sampler per vertex.
    if (current[1][0] != next[1][0] || current[1][1] != next[1][1]) return false;
    if (next[0][0] == TEXTURE_PLAIN) return true;
    if (next[0][0] == TEXTURE_TONE) {
        // Opposite signs of zero are equivalent, but even a small nonzero
        // difference can change rounding after the other color operations.
        for (size_t i = 2; i < 5; ++i) {
            for (size_t j = 0; j < 4; ++j) {
                if (current[i][j] != next[i][j]) return false;
            }
        }
        return true;
    }

    // Lightmaps and displacement share a fixed pair of bindings on Metal.
    // Their map bounds and strengths are uniforms, unlike the primary UVs.
    if (!same_source(graphics->sources[0], source) ||
        !same_source(graphics->sources[graphics->source_count - 1], map) ||
        current[1][2] != next[1][2] || current[1][3] != next[1][3] ||
        current[2][0] != next[2][0] || current[2][1] != next[2][1]) return false;
    for (size_t i = 0; i < 4; ++i) {
        if (current[5][i] != next[5][i]) return false;
    }
    return true;
}

static void add_source(Graphics *graphics, GpuDrawSource source)
{
    gpu_texture_retain(source.texture);
    graphics->sources[graphics->source_count++] = source;
}

static const char *reserve_vertices(Graphics *graphics, size_t count, GpuDrawSource source,
                                    GpuDrawSource map, const Mapping *mapping, uint32_t *slot_out)
{
    // A failed geometry draw can reserve a slot without committing vertices.
    // Start the next batch with its primary texture in slot zero.
    if (!graphics->vertex_count && graphics->source_count) discard_batch(graphics);
    if (graphics->vertex_count + count > VERTEX_BATCH_LIMIT ||
        (graphics->vertex_count && !matching_mapping(graphics, mapping, source, map))) {
        const char *failure = flush_batch(graphics);
        if (failure) return failure;
    }
    size_t slot = 0;
    while (slot < graphics->source_count && !same_source(graphics->sources[slot], source)) {
        ++slot;
    }
    if (slot == GPU_DRAW_SOURCES) {
        const char *failure = flush_batch(graphics);
        if (failure) return failure;
        slot = 0;
    }
    if (!reserve(&graphics->vertices, &graphics->vertex_capacity, graphics->vertex_count + count,
                 sizeof *graphics->vertices)) {
        return "out of memory storing drawing vertices";
    }
    if (slot == graphics->source_count) add_source(graphics, source);
    if (!graphics->vertex_count && mapping) {
        graphics->mapping = *mapping;
        if (map.texture && !same_source(source, map)) {
            add_source(graphics, map);
            graphics->mapping.vectors[6][0] = 1;
        }
    }
    *slot_out = (uint32_t)slot;
    return NULL;
}

static const char *reserve_batch(Graphics *graphics, size_t count, GpuTexture *texture, bool linear, uint32_t *source)
{
    return reserve_vertices(graphics, count, (GpuDrawSource){texture, linear}, (GpuDrawSource){0}, NULL, source);
}

static unsigned clip_edges(SDL_Rect clip, Vec2 point)
{
    // Keep edge pixels even when conversion to GPU float positions rounds outwards.
    double left = clip.x - 1.0, top = clip.y - 1.0;
    double right = clip.x + clip.w + 1.0, bottom = clip.y + clip.h + 1.0;
    return (point.x < left ? 1u : 0u) | (point.x > right ? 2u : 0u) |
           (point.y < top ? 4u : 0u) | (point.y > bottom ? 8u : 0u);
}

static const char *sprite_points(const Graphics *graphics, const RenderSurface *surface, Vec2 dimensions,
                                 const SpriteDraw *options, Vec2 crop, Vec2 points[4], bool *visible)
{
    if (crop.x > 0) {
        dimensions.x *= crop.x;
    }
    if (crop.y > 0) {
        dimensions.y *= crop.y;
    }
    Vec2 first = {-options->origin.x * options->scale.x, -options->origin.y * options->scale.y};
    Vec2 last = {(dimensions.x - options->origin.x) * options->scale.x,
                 (dimensions.y - options->origin.y) * options->scale.y};
    // With both axes independent, opposite corners determine the entire
    // rectangle, including mirrored scales and offscreen extents.
    bool aligned = options->rotation == 0 && (graphics->transform.zoom == 0 || graphics->transform.sine == 0);
    if (aligned) {
        first.x += options->position.x;
        first.y += options->position.y;
        last.x += options->position.x;
        last.y += options->position.y;
        if (graphics->transform.zoom != 0) {
            first = camera_world_to_screen(&graphics->transform, first);
            last = camera_world_to_screen(&graphics->transform, last);
        }
        if (!(fabs(first.x) <= 1e9 && fabs(first.y) <= 1e9 && fabs(last.x) <= 1e9 && fabs(last.y) <= 1e9)) {
            return "sprite coordinate exceeds the supported range";
        }
        first = raster_point(graphics, surface, first);
        last = raster_point(graphics, surface, last);
        points[0] = first;
        points[1] = (Vec2){last.x, first.y};
        points[2] = last;
        points[3] = (Vec2){first.x, last.y};
    } else {
        double cosine = 1, sine = 0;
        if (options->rotation != 0) {
            double radians = fmod(options->rotation, 360) * (3.14159265358979323846 / 180);
            cosine = cos(radians);
            sine = sin(radians);
        }
        Vec2 corners[] = {first, {last.x, first.y}, last, {first.x, last.y}};
        for (size_t i = 0; i < 4; ++i) {
            double x = corners[i].x, y = corners[i].y;
            Vec2 point = {options->position.x + x * cosine - y * sine, options->position.y + x * sine + y * cosine};
            if (graphics->transform.zoom != 0) {
                point = camera_world_to_screen(&graphics->transform, point);
            }
            if (!(fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9)) {
                return "sprite coordinate exceeds the supported range";
            }
            points[i] = raster_point(graphics, surface, point);
        }
    }
    // At 1:1 a half-pixel origin puts every nearest sample on a texel
    // boundary. Round the origin once so atlas placement cannot split
    // a column or row. Leave cropped, rotated and scaled masks alone.
    if (options->glyph && !options->linear && !options->has_region &&
        points[0].y == points[1].y && points[0].x == points[3].x &&
        points[1].x - points[0].x == dimensions.x && points[3].y - points[0].y == dimensions.y) {
        double x = floor(points[0].x + 0.5);
        double y = floor(points[0].y + 0.5);
        points[0] = (Vec2){x, y};
        points[1] = (Vec2){x + dimensions.x, y};
        points[2] = (Vec2){x + dimensions.x, y + dimensions.y};
        points[3] = (Vec2){x, y + dimensions.y};
    }
    SDL_Rect clip = drawing_clip(graphics, surface);
    unsigned outside = clip_edges(clip, points[0]);
    if (outside) outside &= clip_edges(clip, points[2]);
    if (outside && !aligned) {
        outside &= clip_edges(clip, points[1]);
        outside &= clip_edges(clip, points[3]);
    }
    *visible = !outside && clip.w && clip.h;
    return NULL;
}

// Drawing shader tags. Sampled lighting primitives keep the sampler slot
// in their low two bits. The sprite geometry always has unit perspective
// weight, so these tags can carry a rotation there without a larger vertex.
enum { DRAW_LIGHT = 4, DRAW_SUN = 5, DRAW_LIT_POINT = 8, DRAW_LIT_SUN = 12,
       DRAW_NORMAL = 16, NORMAL_FLIP_X = 4, NORMAL_FLIP_Y = 8,
       SPRITE_TEXELS = 32, SPRITE_ROTATED = 64, NORMAL_FLAT = 128 };
_Static_assert(GPU_DRAW_SOURCES == 4, "lighting tags must match the drawing shaders");

static float drawing_angle(double degrees)
{
    return (float)(fmod(degrees, 360) * (3.14159265358979323846 / 180));
}

static const char *draw_sprite(Graphics *graphics, const RenderSurface *surface, GpuTexture *texture,
                               int texture_width, int texture_height, Rect source, bool rotated,
                               const SpriteDraw *options, Vec2 crop, const Vec2 points[4])
{
    GpuVertex base = gpu_vertex((Vec2){0, 0}, 0, 0, 1, 1, options->tint);
    if (options->distance_field) {
        double camera_zoom = graphics->transform.zoom == 0 ? 1 : graphics->transform.zoom;
        Vec2 raster_scale = surface->scale;
        double scale = fmin(fabs(options->scale.x * raster_scale.x), fabs(options->scale.y * raster_scale.y)) *
                       camera_zoom;
        base.distance_smoothing = (float)fmin(0.49, fmax(1.0 / 255.0, 1.0 / (32 * scale)));
    }
    Vec2 uv[4];
    uint32_t slot;
    const char *failure = reserve_batch(graphics, 6, texture, options->linear, &slot);
    if (failure) {
        return failure;
    }
    if (options->normal) {
        slot |= DRAW_NORMAL;
        if (options->flat_normal) slot |= NORMAL_FLAT;
        if (options->scale.x < 0) slot |= NORMAL_FLIP_X;
        if (options->scale.y < 0) slot |= NORMAL_FLIP_Y;
    }
    // Interpolating atlas UVs can round the same nearest tie differently
    // on two sprites. Select the texel in the original region first, then
    // apply the atlas offset and packing rotation using integer coordinates.
    // Preserve glyph rasterization, including fractional text placement.
    if (!options->linear && !options->glyph &&
        source.x == floor(source.x) && source.y == floor(source.y) &&
        source.width == floor(source.width) && source.height == floor(source.height)) {
        slot |= SPRITE_TEXELS;
        if (rotated) slot |= SPRITE_ROTATED;
        base.bounds[0] = (float)source.x;
        base.bounds[1] = (float)source.y;
        base.bounds[2] = (float)source.width;
        base.bounds[3] = (float)source.height;
        Vec2 extent = {crop.x > 0 ? crop.x : 1, crop.y > 0 ? crop.y : 1};
        uv[0] = (Vec2){0, 0};
        uv[1] = (Vec2){extent.x, 0};
        uv[2] = extent;
        uv[3] = (Vec2){0, extent.y};
    } else {
        Vec2 start = {source.x / texture_width, source.y / texture_height};
        Vec2 end = {(source.x + source.width) / texture_width, (source.y + source.height) / texture_height};
        Vec2 right_top = {end.x, start.y};
        Vec2 left_bottom = {start.x, end.y};
        uv[0] = rotated ? right_top : start;
        uv[1] = rotated ? end : right_top;
        uv[2] = rotated ? left_bottom : end;
        uv[3] = rotated ? start : left_bottom;
        // Shorten the quad and its UVs while keeping the full sampling bounds.
        if (crop.x > 0 || crop.y > 0) {
            double x = crop.x > 0 ? crop.x : 1;
            double y = crop.y > 0 ? crop.y : 1;
            uv[1] = (Vec2){uv[0].x + (uv[1].x - uv[0].x) * x, uv[0].y + (uv[1].y - uv[0].y) * x};
            uv[3] = (Vec2){uv[0].x + (uv[3].x - uv[0].x) * y, uv[0].y + (uv[3].y - uv[0].y) * y};
            uv[2] = (Vec2){uv[1].x + uv[3].x - uv[0].x, uv[1].y + uv[3].y - uv[0].y};
        }
        double inset_x = fmin(0.5, source.width * 0.5) / texture_width;
        double inset_y = fmin(0.5, source.height * 0.5) / texture_height;
        float bounds[] = {(float)(start.x + inset_x), (float)(start.y + inset_y),
                          (float)(end.x - inset_x), (float)(end.y - inset_y)};
        memcpy(base.bounds, bounds, sizeof bounds);
    }
    base.weight = options->normal ? drawing_angle(options->rotation) : 1;
    base.source = slot;
    GpuVertex *out = graphics->vertices + graphics->vertex_count;
    for (size_t i = 0; i < 4; ++i) {
        GpuVertex vertex = base;
        vertex.x = (float)(points[i].x * 2.0 / surface->width - 1.0);
        vertex.y = (float)(1.0 - points[i].y * 2.0 / surface->height);
        vertex.u = (float)uv[i].x;
        vertex.v = (float)uv[i].y;
        out[i == 3 ? 5 : i] = vertex;
    }
    out[3] = out[0];
    out[4] = out[2];
    graphics->vertex_count += 6;
    if (graphics->metrics) {
        ++graphics->metrics->sprites;
    }
    return finish_draw(graphics, surface);
}

bool graphics_target_linear(const Graphics *graphics)
{
    return graphics && (graphics->canvas ? canvas_linear(graphics->canvas) :
                        graphics->viewport_filter == VIEWPORT_FILTER_LINEAR);
}

static bool sprite_region(const SpriteDraw *options, int width, int height, Rect *result)
{
    Rect region = options->has_region ? options->region : (Rect){0, 0, width, height};
    *result = region;
    return region.x >= 0 && region.y >= 0 && region.width > 0 && region.height > 0 &&
           region.width <= width - region.x && region.height <= height - region.y;
}

static const char *prepare_image(Graphics *graphics, GpuImage *gpu, ImageView backing)
{
    // A pending draw must see the pixels from before this upload.
    if (gpu->texture && gpu->dirty) {
        for (size_t slot = 0; slot < graphics->source_count; ++slot) {
            if (graphics->sources[slot].texture == gpu->texture) {
                const char *failure = flush_batch(graphics);
                if (failure) return failure;
                break;
            }
        }
    }
    return gpu_image_prepare(&graphics->drawing, gpu, backing) ? NULL : gpu_error(graphics);
}

static const char *blit_image_region(Graphics *graphics, Image *image, const SpriteDraw *options, Vec2 crop)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    SpriteDraw config = *options;
    if (!config.has_filter && !config.linear) {
        config.linear = graphics_target_linear(graphics);
    }
    options = &config;
    ImageView view = image_view(image);
    Rect region;
    if (!sprite_region(options, view.width, view.height, &region)) {
        return "sprite region is outside the source bounds";
    }
    if ((!(options->tint & 255) && surface->blend != BLEND_REPLACE) ||
        options->scale.x == 0 || options->scale.y == 0) {
        return NULL;
    }
    Vec2 points[4];
    bool visible;
    const char *failure = sprite_points(graphics, surface, (Vec2){region.width, region.height},
                                        options, crop, points, &visible);
    if (failure || !visible) {
        return failure;
    }
    ImageView backing;
    int x, y;
    GpuImage *gpu = image_gpu_view(image, &backing, &x, &y);
    failure = ensure_surface(graphics, surface);
    if (failure) {
        return failure;
    }
    bool resident = gpu->texture && gpu->texture->owner == &graphics->drawing;
    AtlasLocation placed;
    if ((gpu->placements || !resident) && atlas_place(&graphics->atlas, graphics->commands, gpu, backing,
                    (PixelRect){x, y, view.width, view.height}, &placed)) {
        Rect relative = region;
        int left = placed.rectangle.x, top = placed.rectangle.y;
        if (placed.rotated) {
            region = (Rect){left + view.height - relative.y - relative.height, top + relative.x,
                            relative.height, relative.width};
        } else {
            region.x += left;
            region.y += top;
        }
        return draw_sprite(graphics, surface, placed.texture, placed.page_size, placed.page_size,
                           region, placed.rotated, options, crop, points);
    }
    if (!resident || gpu->dirty) {
        failure = prepare_image(graphics, gpu, backing);
        if (failure) return failure;
    }
    region.x += x;
    region.y += y;
    return draw_sprite(graphics, surface, gpu->texture, backing.width, backing.height,
                       region, false, options, crop, points);
}

const char *graphics_blit_image(Graphics *graphics, Image *image, const SpriteDraw *options)
{
    return blit_image_region(graphics, image, options, (Vec2){0});
}

static const char *blit_canvas_region(Graphics *graphics, Canvas *canvas, const SpriteDraw *options, Vec2 crop)
{
    RenderSurface *destination = drawing_surface(graphics);
    if (!destination) {
        return no_window;
    }
    if (canvas->graphics != graphics) {
        return "canvas belongs to a different GPU device";
    }
    if (graphics->canvas == canvas) {
        return "cannot sample the active drawing target";
    }
    RenderSurface *source = &canvas->surface;
    Rect region;
    if (!sprite_region(options, canvas->logical_width, canvas->logical_height, &region)) {
        return "sprite region is outside the source bounds";
    }
    if ((!(options->tint & 255) && destination->blend != BLEND_REPLACE) ||
        options->scale.x == 0 || options->scale.y == 0) {
        return NULL;
    }
    const char *failure = sync_canvas(canvas);
    if (failure) {
        return failure;
    }
    SpriteDraw config = *options;
    if (!config.has_filter) {
        config.linear = graphics_target_linear(graphics);
    }
    Vec2 density = source->scale;
    region = (Rect){region.x * density.x, region.y * density.y,
                    region.width * density.x, region.height * density.y};
    config.origin = (Vec2){config.origin.x * density.x, config.origin.y * density.y};
    config.scale = (Vec2){config.scale.x / density.x, config.scale.y / density.y};
    Vec2 points[4];
    bool visible;
    failure = sprite_points(graphics, destination, (Vec2){region.width, region.height}, &config, crop, points, &visible);
    if (failure || !visible) {
        return failure;
    }
    failure = ensure_surface(graphics, source);
    if (!failure) {
        failure = ensure_surface(graphics, destination);
    }
    if (failure) {
        return failure;
    }
    return draw_sprite(graphics, destination, source->texture, source->width, source->height,
                       region, false, &config, crop, points);
}

const char *graphics_blit_canvas(Graphics *graphics, Canvas *canvas, const SpriteDraw *options)
{
    return blit_canvas_region(graphics, canvas, options, (Vec2){0});
}

typedef struct {
    Rect source;
    Rect destination;
    size_t columns;
    size_t rows;
    bool tile_x;
    bool tile_y;
} PatchSlice;

static void patch_axis(double length, double first, double last, double scale, double edges[4])
{
    edges[0] = 0;
    edges[1] = first * scale;
    edges[2] = fmax(edges[1], length - last * scale);
    edges[3] = length;
}

static Rect patch_cell(const double x[4], const double y[4], size_t column, size_t row)
{
    return (Rect){x[column], y[row], x[column + 1] - x[column], y[row + 1] - y[row]};
}

static const char *draw_patch_slice(Graphics *graphics, TextureSource source, const PatchDraw *options,
                                    PatchSlice slice)
{
    double step_x = slice.tile_x ? slice.source.width : slice.destination.width;
    double step_y = slice.tile_y ? slice.source.height : slice.destination.height;
    for (size_t row = 0; row < slice.rows; ++row) {
        double y = (double)row * step_y;
        double height = fmin(step_y, slice.destination.height - y);
        for (size_t column = 0; column < slice.columns; ++column) {
            double x = (double)column * step_x;
            double width = fmin(step_x, slice.destination.width - x);
            if (width <= 0 || height <= 0) {
                continue;
            }
            Vec2 scale = {slice.tile_x ? 1 : width / slice.source.width,
                          slice.tile_y ? 1 : height / slice.source.height};
            SpriteDraw sprite = {
                .position = {options->bounds.x, options->bounds.y},
                .origin = {(options->origin.x - slice.destination.x - x) / scale.x,
                           (options->origin.y - slice.destination.y - y) / scale.y},
                .scale = scale, .region = slice.source, .has_region = true,
                .rotation = options->rotation, .tint = options->tint,
            };
            Vec2 crop = {width < step_x ? width / step_x : 0, height < step_y ? height / step_y : 0};
            const char *failure = source.canvas ? blit_canvas_region(graphics, source.canvas, &sprite, crop) :
                                                  blit_image_region(graphics, source.image, &sprite, crop);
            if (failure) {
                return failure;
            }
        }
    }
    return NULL;
}

const char *graphics_draw_ninepatch(Graphics *graphics, TextureSource source, Ninepatch patch, const PatchDraw *options)
{
    const Rect bounds = options->bounds, region = patch.source;
    if (!(fabs(bounds.x) <= 1e9 && fabs(bounds.y) <= 1e9 &&
          bounds.width > 0 && bounds.width <= 1e9 && bounds.height > 0 && bounds.height <= 1e9 &&
          fabs(options->origin.x) <= 1e9 && fabs(options->origin.y) <= 1e9 && isfinite(options->rotation))) {
        return "invalid ninepatch drawing bounds, origin, or rotation";
    }
    if ((unsigned)patch.mode >= PATCH_MODE_COUNT || (unsigned)patch.edges >= PATCH_FILL_COUNT ||
        (unsigned)patch.center >= PATCH_FILL_COUNT) {
        return "invalid ninepatch mode or fill";
    }
    if (!source.image && !source.canvas) {
        return "ninepatch requires an image or canvas";
    }
    Vec2 size = graphics_source_size(source);
    if (!(region.x >= 0 && region.y >= 0 && region.width > 0 && region.height > 0 &&
          region.width <= size.x - region.x && region.height <= size.y - region.y)) {
        return "ninepatch source region is outside the texture";
    }
    Rect b = patch.borders;
    if (!(b.x >= 0 && b.y >= 0 && b.width >= 0 && b.height >= 0 &&
          isfinite(b.x + b.width) && isfinite(b.y + b.height))) {
        return "ninepatch borders must be finite and nonnegative";
    }
    if (patch.mode == PATCH_HORIZONTAL) b.y = b.height = 0;
    if (patch.mode == PATCH_VERTICAL) b.x = b.width = 0;
    double width = b.x + b.width, height = b.y + b.height;
    if (width > region.width || height > region.height) {
        return "ninepatch borders exceed source dimensions";
    }
    double scale = 1;
    if (width > bounds.width) scale = bounds.width / width;
    if (height > bounds.height) scale = fmin(scale, bounds.height / height);
    double sx[4], sy[4], dx[4], dy[4];
    patch_axis(region.width, b.x, b.width, 1, sx);
    patch_axis(region.height, b.y, b.height, 1, sy);
    patch_axis(bounds.width, b.x, b.width, scale, dx);
    patch_axis(bounds.height, b.y, b.height, scale, dy);

    enum { PATCH_TILE_LIMIT = 65536 };
    PatchSlice slices[9];
    size_t count = 0, quads = 0;
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column) {
            Rect input = patch_cell(sx, sy, column, row);
            Rect output = patch_cell(dx, dy, column, row);
            if (fmin(input.width, input.height) <= 0 || fmin(output.width, output.height) <= 0) continue;
            bool mid_x = column == 1, mid_y = row == 1;
            bool center = mid_x && mid_y;
            PatchFill fill = center ? patch.center : (mid_x || mid_y) && patch.mode == PATCH_NINE ?
                patch.edges : PATCH_STRETCH;
            if (fill == PATCH_NONE) continue;
            bool tile_x = fill == PATCH_TILE && mid_x && patch.mode != PATCH_VERTICAL;
            bool tile_y = fill == PATCH_TILE && mid_y && patch.mode != PATCH_HORIZONTAL;
            double columns = tile_x ? ceil(output.width / input.width) : 1;
            double rows = tile_y ? ceil(output.height / input.height) : 1;
            if (columns * rows > (double)(PATCH_TILE_LIMIT - quads)) {
                return "ninepatch exceeds the drawing tile limit";
            }
            quads += (size_t)columns * (size_t)rows;
            input.x += region.x;
            input.y += region.y;
            slices[count++] = (PatchSlice){input, output, (size_t)columns, (size_t)rows, tile_x, tile_y};
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const char *failure = draw_patch_slice(graphics, source, options, slices[i]);
        if (failure) return failure;
    }
    return NULL;
}

const char *graphics_draw_legacy_ninepatch(Graphics *graphics, TextureSource source, Rect borders, const PatchDraw *options)
{
    if (source.canvas && source.canvas->resolution == CANVAS_WINDOW_DENSITY) {
        Vec2 size = canvas_size(source.canvas);
        Ninepatch patch = {.source = {0, 0, size.x, size.y}, .borders = borders,
                           .mode = PATCH_NINE, .edges = PATCH_STRETCH, .center = PATCH_STRETCH};
        return graphics_draw_ninepatch(graphics, source, patch, options);
    }
    TextureDraw legacy = {.mode = TEXTURE_NINEPATCH, .bounds = options->bounds,
        .tint = options->tint, .linear = graphics_target_linear(graphics),
        .parameters = {{(float)borders.x, (float)borders.y, (float)borders.width, (float)borders.height}},
    };
    return graphics_draw_texture(graphics, source, (TextureSource){0}, &legacy);
}

typedef struct {
    GpuTexture *texture;
    int width, height;
    float uv[4];
} TextureInput;

static const char *texture_source_error(const Graphics *graphics, TextureSource source)
{
    if (source.canvas && source.canvas->graphics != graphics) {
        return "canvas belongs to a different GPU device";
    }
    if (source.canvas && source.canvas == graphics->canvas) {
        return "cannot sample the active drawing target";
    }
    return NULL;
}

static const char *texture_input(Graphics *graphics, TextureSource source, TextureInput *input)
{
    *input = (TextureInput){.width = 1, .height = 1, .uv = {0, 0, 1, 1}};
    const char *failure = texture_source_error(graphics, source);
    if (failure) {
        return failure;
    }
    if (source.canvas) {
        RenderSurface *surface = &source.canvas->surface;
        failure = sync_canvas(source.canvas);
        if (!failure) {
            failure = ensure_surface(graphics, surface);
        }
        if (failure) {
            return failure;
        }
        input->texture = surface->texture;
        input->width = surface->width;
        input->height = surface->height;
    } else if (source.image) {
        ImageView backing, view = image_view(source.image);
        int x, y;
        GpuImage *gpu = image_gpu_view(source.image, &backing, &x, &y);
        AtlasLocation placed;
        int width = backing.width, height = backing.height;
        if (atlas_find(&graphics->atlas, gpu, (PixelRect){x, y, view.width, view.height}, false, &placed)) {
            input->texture = placed.texture;
            x = placed.rectangle.x;
            y = placed.rectangle.y;
            width = height = placed.page_size;
        } else {
            failure = prepare_image(graphics, gpu, backing);
            if (failure) return failure;
            input->texture = gpu->texture;
        }
        input->width = view.width;
        input->height = view.height;
        input->uv[0] = (float)((double)x / width);
        input->uv[1] = (float)((double)y / height);
        input->uv[2] = (float)((double)(x + view.width) / width);
        input->uv[3] = (float)((double)(y + view.height) / height);
    }
    return NULL;
}

// Nearest bounds carry the negative texel stride instead of the far
// corner. Keep the setting with each source, including mixed batches.
static void nearest_bounds(TextureInput *input)
{
    input->uv[2] = (input->uv[0] - input->uv[2]) / (float)input->width;
    input->uv[3] = (input->uv[1] - input->uv[3]) / (float)input->height;
}

static const char *effect_quad(Rect bounds, TexturePoint points[6])
{
    if (!(bounds.width > 0 && bounds.height > 0 && bounds.width <= 1e9 && bounds.height <= 1e9)) {
        return "effect bounds must have positive dimensions";
    }
    Vec2 corners[] = {
        {bounds.x, bounds.y}, {bounds.x + bounds.width, bounds.y},
        {bounds.x + bounds.width, bounds.y + bounds.height}, {bounds.x, bounds.y + bounds.height},
    };
    return texture_quad(corners, false, points);
}

static bool effect_outside(const Graphics *graphics, const RenderSurface *surface,
                           const TexturePoint *points, size_t count)
{
    SDL_Rect clip = drawing_clip(graphics, surface);
    unsigned outside = 15u;
    for (size_t i = 0; i < count; ++i) {
        Vec2 point = points[i].position, uv = points[i].uv;
        if (graphics->transform.zoom != 0) {
            point = camera_world_to_screen(&graphics->transform, point);
        }
        // Let the drawing path report invalid geometry, even outside the viewport.
        if (!(fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9 && fabs(uv.x) <= 1e6 && fabs(uv.y) <= 1e6 &&
              points[i].weight > 0 && isfinite(points[i].weight))) {
            return false;
        }
        outside &= clip_edges(clip, raster_point(graphics, surface, point));
        if (!outside && clip.w && clip.h) {
            return false;
        }
    }
    return outside || !clip.w || !clip.h;
}

static float repeat_offset(double offset, double period)
{
    // Reduce in source units before the float conversion or the addition
    // of a pixel coordinate. Keep small negative fractions near zero.
    double half = period * 0.5;
    if (fabs(offset) > half) offset = remainder(offset, period);
    // Remainder can choose either sign at half-period ties.
    return (float)(offset == -half ? half : offset);
}

static const char *draw_texture_region(Graphics *graphics, TextureSource source, TextureSource map,
                                       const TextureDraw *options, int width, int height)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    Rect bounds = options->bounds;
    TexturePoint quad[6];
    size_t count = options->count;
    const TexturePoint *points = options->points;
    if (!points) {
        const char *failure = effect_quad(bounds, quad);
        if (failure) {
            return failure;
        }
        points = quad;
        count = sizeof quad / sizeof quad[0];
    }
    if (!count || count % 3 || count > VERTEX_BATCH_LIMIT) {
        return "invalid number of texture vertices";
    }
    if (options->mode != TEXTURE_NINEPATCH && effect_outside(graphics, surface, points, count)) {
        const char *failure = texture_source_error(graphics, source);
        return failure ? failure : texture_source_error(graphics, map);
    }
    bool batchable = options->mode == TEXTURE_PLAIN || options->mode == TEXTURE_TONE ||
                     options->mode == TEXTURE_LIGHTMAP || options->mode == TEXTURE_DISPLACE;
    const char *failure = batchable ? NULL : flush_batch(graphics);
    TextureInput texture, displacement;
    if (!failure) {
        failure = texture_input(graphics, source, &texture);
    }
    if (!failure) {
        failure = texture_input(graphics, map, &displacement);
    }
    if (failure) {
        return failure;
    }
    if (width && height) {
        // Restrict sampling to the used top-left rectangle of the scratch
        // canvas using the same texture bounds as an atlas slice.
        texture.uv[2] = (float)width / (float)texture.width;
        texture.uv[3] = (float)height / (float)texture.height;
        texture.width = width;
        texture.height = height;
    }
    Mapping mapping = {.vectors = {
        {(float)options->mode, options->linear, (float)bounds.width, (float)bounds.height},
        {(float)texture.width, (float)texture.height, (float)displacement.width, (float)displacement.height},
    }};
    float (*effect)[4] = mapping.vectors;
    memcpy(effect + 2, options->parameters, sizeof options->parameters);
    if (options->mode == TEXTURE_REPEAT || options->mode == TEXTURE_MODE7) {
        // Repeat uses logical canvas units. Mode 7 projects the physical pixels.
        bool repeat = options->mode == TEXTURE_REPEAT;
        bool logical = repeat && source.canvas;
        Vec2 size = logical ? canvas_size(source.canvas) : (Vec2){texture.width, texture.height};
        float *phase = effect[2] + (repeat ? 2 : 0);
        phase[0] = repeat_offset(options->repeat_origin.x, size.x);
        phase[1] = repeat_offset(options->repeat_origin.y, size.y);
        if (logical) {
            Vec2 density = source.canvas->surface.scale;
            effect[2][0] /= (float)density.x;
            effect[2][1] /= (float)density.y;
            phase[0] *= (float)density.x;
            phase[1] *= (float)density.y;
        }
    } else if (!options->linear) {
        nearest_bounds(&texture);
    }
    if (displacement.texture && !options->map_linear) nearest_bounds(&displacement);
    memcpy(effect[5], displacement.uv, sizeof displacement.uv);
    if (options->mode == TEXTURE_NINEPATCH &&
        (effect[2][0] + effect[2][2] > effect[1][0] || effect[2][1] + effect[2][3] > effect[1][1])) {
        return "ninepatch borders exceed source dimensions";
    }
    uint32_t texture_slot;
    GpuDrawSource primary = {texture.texture, options->linear};
    GpuDrawSource secondary = {displacement.texture, options->map_linear};
    failure = reserve_vertices(graphics, count, primary, secondary, &mapping, &texture_slot);
    if (failure) {
        if (!graphics->vertex_count) discard_batch(graphics);
        return failure;
    }
    for (size_t i = 0; i < count; ++i) {
        Vec2 point = points[i].position, uv = points[i].uv;
        if (graphics->transform.zoom != 0) {
            point = camera_world_to_screen(&graphics->transform, point);
        }
        if (!(fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9 && fabs(uv.x) <= 1e6 && fabs(uv.y) <= 1e6 &&
              points[i].weight > 0)) {
            // Only the completed draws precede vertex_count.
            if (!graphics->vertex_count) discard_batch(graphics);
            return "invalid texture vertex position, UV, or weight";
        }
        point = raster_point(graphics, surface, point);
        GpuVertex vertex = gpu_vertex(point, (float)uv.x, (float)uv.y, surface->width, surface->height, options->tint);
        vertex.source = texture_slot;
        vertex.weight = points[i].weight;
        memcpy(vertex.bounds, texture.uv, sizeof texture.uv);
        graphics->vertices[graphics->vertex_count + i] = vertex;
    }
    graphics->vertex_count += count;
    if (batchable) return finish_draw(graphics, surface);
    failure = flush_batch(graphics);
    if (failure) {
        discard_batch(graphics);
    }
    return failure;
}

const char *graphics_draw_texture(Graphics *graphics, TextureSource source, TextureSource map, const TextureDraw *options)
{
    return draw_texture_region(graphics, source, map, options, 0, 0);
}

Vec2 graphics_source_size(TextureSource source)
{
    if (source.canvas) {
        return canvas_size(source.canvas);
    }
    ImageView view = image_view(source.image);
    return (Vec2){view.width, view.height};
}

static const char *reserve_light(Graphics *graphics, RenderSurface *surface, Canvas *normals, size_t count, uint32_t *slot)
{
    const char *failure = ensure_surface(graphics, surface);
    TextureInput input = {0};
    if (!failure && normals) failure = texture_input(graphics, (TextureSource){.canvas = normals}, &input);
    if (failure) return failure;
    return reserve_batch(graphics, count, input.texture, normals && graphics_target_linear(graphics), slot);
}

static const char *submit_light(Graphics *graphics, RenderSurface *surface, const GpuVertex vertices[4],
                                GpuTexture *mask)
{
    GpuVertex quad[] = {vertices[0], vertices[1], vertices[2], vertices[0], vertices[2], vertices[3]};
    memcpy(graphics->vertices + graphics->vertex_count, quad, sizeof quad);
    graphics->vertex_count += 6;
    if (mask) {
        const char *failure = flush_effect(graphics, NULL, mask);
        if (failure) discard_batch(graphics);
        return failure;
    }
    return finish_draw(graphics, surface);
}

const char *graphics_draw_sun(Graphics *graphics, double direction, double elevation,
                              uint32_t color, double intensity, Canvas *normals)
{
    if (!isfinite(direction)) return "direction must be finite";
    if (!(elevation >= 0 && elevation <= 90)) return "elevation must be between 0 and 90";
    if (!(intensity >= 0 && intensity <= 64)) return "intensity must be between 0 and 64";
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) return no_window;
    const char *failure = texture_source_error(graphics, (TextureSource){.canvas = normals});
    if (failure || !intensity || !(color & 255)) return failure;
    uint32_t slot;
    failure = reserve_light(graphics, surface, normals, 6, &slot);
    if (failure) return failure;
    // Sunlight covers the target. Its direction and stored normals are in
    // world space, independent of the view used to position the sprites.
    double azimuth = fmod(direction, 360) * (3.14159265358979323846 / 180);
    double pitch = elevation * (3.14159265358979323846 / 180);
    float profile[] = {(float)(cos(azimuth) * cos(pitch)), (float)(sin(azimuth) * cos(pitch)),
                       (float)sin(pitch), (float)intensity};
    GpuVertex vertices[4];
    for (size_t i = 0; i < 4; ++i) {
        Vec2 corner = {i == 1 || i == 2, i >= 2};
        vertices[i] = gpu_vertex(corner, 0, 0, 1, 1, color);
        vertices[i].source = normals ? DRAW_LIT_SUN | slot : DRAW_SUN;
        memcpy(vertices[i].bounds, profile, sizeof profile);
    }
    return submit_light(graphics, surface, vertices, NULL);
}

LightVisibility *graphics_visibility(Graphics *graphics)
{
    return &graphics->visibility;
}

static size_t light_triangles(const LightVisibility *view)
{
    size_t triangles = 0;
    double last = view->sides[3].data[view->sides[3].count - 1].right;
    for (unsigned side = 0; side < 4; ++side) {
        LightSide lines = view->sides[side];
        for (size_t i = 0; i < lines.count; ++i) {
            triangles += last == lines.data[i].left ? 1 : 2;
            last = lines.data[i].right;
        }
    }
    return triangles;
}

typedef struct {
    GpuVertex center;
    Vec2 origin, x, y;
    double cosine, sine;
} LightFan;

static GpuVertex light_endpoint(const LightFan *fan, unsigned side, double slope, double inverse)
{
    double x = 1 / inverse, y = x * slope;
    if (side & 1) {
        double swap = x;
        x = -y;
        y = swap;
    }
    if (side & 2) {
        x = -x;
        y = -y;
    }
    GpuVertex point = fan->center;
    point.x = (float)(fan->origin.x + x * fan->x.x + y * fan->y.x);
    point.y = (float)(fan->origin.y + x * fan->x.y + y * fan->y.y);
    point.u = (float)(x * fan->cosine + y * fan->sine);
    point.v = (float)(y * fan->cosine - x * fan->sine);
    return point;
}

static void light_fan(Graphics *graphics, const LightFan *fan, const LightVisibility *view)
{
    // Each triangle contributes one unique perimeter vertex. Adjacent spans
    // share the nearer endpoint even where the visible depth jumps.
    GpuVertex *vertices = graphics->vertices;
    uint16_t *out = graphics->indices + graphics->index_count;
    uint16_t center = (uint16_t)graphics->vertex_count;
    vertices[graphics->vertex_count++] = fan->center;
    uint16_t first = (uint16_t)graphics->vertex_count;
    LightSide previous = view->sides[3];
    double last = previous.data[previous.count - 1].right;
    vertices[graphics->vertex_count++] = light_endpoint(fan, 0, -1, fmax(last, view->sides[0].data[0].left));
    uint16_t a = first;
    for (unsigned side = 0; side < 4; ++side) {
        LightSide lines = view->sides[side];
        for (size_t i = 0; i < lines.count; ++i) {
            LightSpan line = lines.data[i];
            double next = i + 1 < lines.count ? lines.data[i + 1].left : view->sides[(side + 1) % 4].data[0].left;
            uint16_t b = first;
            if (side != 3 || i + 1 < lines.count) {
                b = (uint16_t)graphics->vertex_count;
                vertices[graphics->vertex_count++] = light_endpoint(fan, side, line.hi, fmax(next, line.right));
            }
            *out++ = center;
            *out++ = a;
            *out++ = b;
            if (last > line.left) {
                *out++ = a;
                a = (uint16_t)graphics->vertex_count;
                vertices[graphics->vertex_count++] = light_endpoint(fan, side, line.lo, line.left);
                *out++ = a;
                *out++ = b;
            }
            if (next > line.right) {
                *out++ = a;
                *out++ = (uint16_t)graphics->vertex_count;
                vertices[graphics->vertex_count++] = light_endpoint(fan, side, line.hi, line.right);
                *out++ = b;
            }
            a = b;
            last = line.right;
        }
    }
    graphics->index_count = (size_t)(out - graphics->indices);
    graphics->indexed_vertices = graphics->vertex_count;
}

static const char *shadow_pass(Graphics *graphics, GpuTarget *target, const SDL_Rect *clip,
                               GpuTexture *intersect, const GpuMesh *mesh)
{
    const char *failure = reserve_command_draws(graphics, 1);
    if (failure) return failure;
    GpuComposition composition = {
        .width = target->width, .height = target->height, .scissor = clip,
        .coverage = intersect ? COVERAGE_INTERSECT : COVERAGE_SUM, .clip = intersect,
    };
    if (!gpu_draw_triangles(&graphics->drawing, graphics->commands, *target, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                            NULL, 0, false, &composition, mesh)) return gpu_error(graphics);
    target->clear = false;
    if (graphics->drawing.metrics) ++graphics->drawing.metrics->batches;
    return NULL;
}

static const char *shadow_batch(Graphics *graphics, GpuTarget *target, const SDL_Rect *clip)
{
    GpuMesh mesh = {
        .vertices = graphics->vertices, .count = (Uint32)graphics->vertex_count,
        .indices = graphics->indices, .index_count = (Uint32)graphics->index_count,
    };
    const char *failure = shadow_pass(graphics, target, clip, NULL, &mesh);
    discard_batch(graphics);
    return failure;
}

static const char *shadow_quad(Graphics *graphics, GpuTarget *target, const SDL_Rect *clip,
                               GpuTexture *intersect, unsigned weight)
{
    GpuVertex quad[6];
    const Vec2 corners[] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
    for (unsigned i = 0; i < 6; ++i)
        quad[i] = gpu_vertex(corners[i], 0.5f, 0.5f, 1, 1, 0xffffff00u | weight);
    GpuMesh mesh = {.vertices = quad, .count = 6};
    return shadow_pass(graphics, target, clip, intersect, &mesh);
}

// Each ray runs from a disk sample to a receiver inside the original light.
// Enlarge the visibility square, but keep the final shading profile centered.
static const char *shadow_coverage(Graphics *graphics, RenderSurface *surface, const LightDraw *light,
                                   const Vec2 corners[4], GpuTexture **mask, bool *visible)
{
    SDL_Rect clip = drawing_clip(graphics, surface);
    double left = corners[0].x, top = corners[0].y, right = left, bottom = top;
    for (size_t i = 1; i < 4; ++i) {
        left = fmin(left, corners[i].x);
        right = fmax(right, corners[i].x);
        top = fmin(top, corners[i].y);
        bottom = fmax(bottom, corners[i].y);
    }
    int w = surface->width, h = surface->height;
    int x = scissor_edge(left - 1, w), y = scissor_edge(top - 1, h);
    clip = intersect_clip(clip, (SDL_Rect){x, y, scissor_edge(right + 1, w) - x, scissor_edge(bottom + 1, h) - y});
    if (!clip.w || !clip.h) {
        *visible = false;
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    if (!failure) failure = ensure_surface(graphics, surface);
    if (failure) return failure;
    // Support alternating a lightmap and the main target without allocating
    // per switch. Limit the additional RGBA8 texture to four MiB.
    GpuTarget *target = &graphics->shadow;
    if (target->width != w || target->height != h) {
        const int spare_pixels = 1024 * 1024;
        if (target->width * target->height <= spare_pixels) {
            GpuTarget prior = *target;
            *target = graphics->shadow_spare;
            graphics->shadow_spare = prior;
        } else if (w * h <= spare_pixels) {
            target = &graphics->shadow_spare;
        }
    }
    if (!target->texture || target->width != w || target->height != h) {
        GpuTexture *texture = create_target_texture(graphics, w, h);
        if (!texture) return gpu_error(graphics);
        gpu_texture_release(target->texture);
        *target = (GpuTarget){.texture = texture, .width = w, .height = h};
    }
    target->clear = true;
    target->clear_color = (SDL_FColor){0};
    LightVisibility *view = light->visibility;
    unsigned count = light->shadow_samples, full = 0, total = 0;
    double radius = light->radius + light->shadow_radius;
    // Project offsets in lamp space so a small sample never rounds to a
    // nearby world position before the camera transform.
    CameraTransform camera = graphics->transform;
    camera.focus.x -= light->center.x;
    camera.focus.y -= light->center.y;
    for (unsigned i = 0; i < count; ++i) {
        // Round cumulative coverage to keep a fully visible lamp at exactly
        // 255 even when count does not divide 255. Blocked samples still count.
        unsigned cumulative = ((i + 1) * 255 + count / 2) / count;
        unsigned weight = cumulative - total;
        total = cumulative;
        double angle = 0.26179938779914944 + i * 2.39996322972865332;
        double r = light->shadow_radius * sqrt((i + 0.5) / count);
        Vec2 offset = {r * cos(angle), r * sin(angle)};
        failure = visibility_sample(view, offset, radius);
        if (failure) break;
        if (view->blocked) continue;
        if (!view->clipped) {
            full += weight;
            continue;
        }
        size_t triangles = light_triangles(view);
        if (triangles > VERTEX_BATCH_LIMIT / 3) {
            failure = "blockers exceed the light geometry limit";
            break;
        }
        if (graphics->vertex_count + triangles + 1 > VERTEX_BATCH_LIMIT) {
            failure = shadow_batch(graphics, target, &clip);
            if (failure) break;
        }
        if (!reserve(&graphics->vertices, &graphics->vertex_capacity, graphics->vertex_count + triangles + 1,
                     sizeof *graphics->vertices) || !prepare_indices(graphics, triangles * 3)) {
            failure = "out of memory storing shadow geometry";
            break;
        }
        Vec2 points[] = {offset, {offset.x + radius, offset.y}, {offset.x, offset.y + radius}};
        for (size_t j = 0; j < 3; ++j) {
            if (camera.zoom != 0) {
                points[j] = camera_world_to_screen(&camera, points[j]);
            } else {
                points[j].x += light->center.x;
                points[j].y += light->center.y;
            }
            points[j] = raster_point(graphics, surface, points[j]);
        }
        LightFan fan = {
            .center = gpu_vertex(points[0], 0, 0, w, h, 0xffffff00u | weight),
            .origin = {2 * points[0].x / w - 1, 1 - 2 * points[0].y / h},
            .x = {2 * (points[1].x - points[0].x) / w, 2 * (points[0].y - points[1].y) / h},
            .y = {2 * (points[2].x - points[0].x) / w, 2 * (points[0].y - points[2].y) / h},
        };
        light_fan(graphics, &fan, view);
    }
    if (failure) {
        discard_batch(graphics);
        return failure;
    }
    if (full == 255) return NULL;
    if (target->clear && !graphics->vertex_count && !full) {
        *visible = false;
        return NULL;
    }
    if (graphics->vertex_count) {
        if (target->clear) {
            target->clear_color = rgba(0xffffff00u | full);
            full = 0;
        }
        failure = shadow_batch(graphics, target, &clip);
    }
    if (!failure && full) failure = shadow_quad(graphics, target, &clip, NULL, full);
    // Intersect once, after accumulation, to retain low clip alpha values.
    GpuTexture *texture = clip_texture(surface);
    if (!failure && texture) failure = shadow_quad(graphics, target, &clip, texture, 255);
    *mask = target->texture;
    return failure;
}

const char *graphics_draw_light(Graphics *graphics, const LightDraw *light)
{
    if (!(fabs(light->center.x) <= 1e9 && fabs(light->center.y) <= 1e9)) {
        return "center exceeds the supported drawing range";
    }
    if (!(light->radius >= 0 && light->radius <= 1e6)) return "radius must be between 0 and 1000000";
    if (!(light->intensity >= 0 && light->intensity <= 64)) return "intensity must be between 0 and 64";
    if (!(light->falloff >= 0 && light->falloff <= 64)) return "falloff must be between 0 and 64";
    if (!isfinite(light->direction)) return "direction must be finite";
    if (!(light->spread >= 0 && light->spread <= 360)) return "spread must be between 0 and 360";
    if (!(light->softness >= 0 && light->softness <= 1)) return "softness must be between 0 and 1";

    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) return no_window;
    if (light->normals) {
        if (!(light->height > 0 && light->height <= 1e6)) return "height must be positive and at most 1000000";
        const char *error = texture_source_error(graphics, (TextureSource){.canvas = light->normals});
        if (error) return error;
    }
    if (light->radius == 0 || light->intensity == 0 || light->spread == 0 || !(light->color & 255)) return NULL;

    // Use the sprite transform so the beam rotates and scales with its camera.
    if (light->visibility && light->visibility->blocked) return NULL;
    bool clipped = light->visibility && light->visibility->clipped;
    bool cone = light->spread < 360;
    SpriteDraw placement = {
        .position = light->center, .origin = {1, 1}, .scale = {light->radius, light->radius},
        .rotation = cone && !clipped ? light->direction : 0,
    };
    Vec2 corners[4];
    bool visible;
    const char *failure = sprite_points(graphics, surface, (Vec2){2, 2}, &placement, (Vec2){0}, corners, &visible);
    if (failure || !visible) return failure;
    uint32_t slot;
    size_t triangles = clipped ? light_triangles(light->visibility) : 0;
    if (triangles > VERTEX_BATCH_LIMIT / 3) return "blockers exceed the light geometry limit";
    GpuTexture *mask = NULL;
    if (light->visibility && light->visibility->blockers.count) {
        failure = shadow_coverage(graphics, surface, light, corners, &mask, &visible);
        if (failure || !visible) return failure;
    }
    failure = reserve_light(graphics, surface, light->normals, clipped ? triangles + 1 : 6, &slot);
    if (failure) return failure;

    // Keep one profile per quad without breaking a batch between lights.
    float angle = drawing_angle(cone ? light->direction : 0);
    float height = (float)fmax(1e-8, fmin(light->height / light->radius, 1e8));
    double half_angle = light->spread * (3.14159265358979323846 / 360);
    float outer = cone ? (float)cos(half_angle) : -2;
    float inner = cone ? (float)cos(half_angle * (1 - light->softness)) : -2;
    GpuVertex vertices[4];
    for (size_t i = 0; i < 4; ++i) {
        float x = i == 1 || i == 2 ? 1 : -1, y = i >= 2 ? 1 : -1;
        GpuVertex vertex = gpu_vertex(corners[i], x, y, surface->width, surface->height, light->color);
        vertex.source = light->normals ? DRAW_LIT_POINT | slot : DRAW_LIGHT;
        if (light->normals) {
            vertex.weight = angle;
            vertex.distance_smoothing = height;
        }
        vertex.bounds[0] = (float)light->falloff;
        vertex.bounds[1] = (float)light->intensity;
        vertex.bounds[2] = outer;
        vertex.bounds[3] = inner;
        vertices[i] = vertex;
    }
    if (!clipped) return submit_light(graphics, surface, vertices, mask);

    // Keep the visibility square in world axes. Rotate only the beam coordinates.
    LightFan fan = {
        .center = vertices[0],
        .origin = {(corners[0].x + corners[2].x) / surface->width - 1,
                   1 - (corners[0].y + corners[2].y) / surface->height},
        .x = {(corners[1].x - corners[0].x) / surface->width, (corners[0].y - corners[1].y) / surface->height},
        .y = {(corners[3].x - corners[0].x) / surface->width, (corners[0].y - corners[3].y) / surface->height},
        .cosine = cos(angle), .sine = sin(angle),
    };
    fan.center.x = (float)fan.origin.x;
    fan.center.y = (float)fan.origin.y;
    fan.center.u = fan.center.v = 0;
    if (!prepare_indices(graphics, triangles * 3)) return "out of memory storing drawing indices";
    light_fan(graphics, &fan, light->visibility);
    return finish_draw(graphics, surface);
}

const char *graphics_blur_texture(Graphics *graphics, TextureSource source, Rect bounds, BlurOptions options)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    const char *failure = texture_source_error(graphics, source);
    if (failure) {
        return failure;
    }
    Vec2 size;
    if (source.canvas) {
        failure = canvas_pixel_size(source.canvas, &size);
        if (failure) {
            return failure;
        }
    } else {
        size = graphics_source_size(source);
    }
    int radius = options.radius;
    int width = (int)size.x + 2 * radius, height = (int)size.y + 2 * radius;
    if (!image_dimensions(width, height)) {
        return "padded filter texture dimensions exceed the supported range";
    }
    double xpad = radius * bounds.width / size.x, ypad = radius * bounds.height / size.y;
    TextureDraw vertical = {
        .mode = TEXTURE_BLUR, .tint = options.tint, .linear = graphics_target_linear(graphics),
        .bounds = {bounds.x + options.offset.x - xpad, bounds.y + options.offset.y - ypad,
                   bounds.width + 2 * xpad, bounds.height + 2 * ypad},
        .parameters = {{(float)radius, 0, 1, 0}, {options.shadow, 0, 0, options.intensity}},
    };
    TexturePoint quad[6];
    failure = effect_quad(vertical.bounds, quad);
    if (failure || effect_outside(graphics, surface, quad, sizeof quad / sizeof quad[0])) {
        return failure;
    }
    vertical.points = quad;
    vertical.count = sizeof quad / sizeof quad[0];
    Canvas *previous = graphics->canvas;
    CameraTransform transform = graphics->transform;
    // Keep scene effects independent of the two small sprite sizes. Padding
    // can cross the size limit, so try the larger backing before choosing a slot.
    Canvas *scratch = &graphics->large_filter;
    int extra = scratch->logical_width - width;
    bool fits = extra > 0 && extra <= 64 && scratch->logical_height - height == extra;
    // Changing the backing size shifts rounding at texel boundaries. Only
    // reuse a larger texture for pixel-aligned, one-to-one nearest sampling.
    if (fits) {
        Vec2 origin = raster_point(graphics, surface, (Vec2){vertical.bounds.x, vertical.bounds.y});
        fits = !vertical.linear && transform.zoom == 0 &&
               vertical.bounds.width * surface->scale.x == width &&
               vertical.bounds.height * surface->scale.y == height &&
               floor(origin.x) == origin.x && floor(origin.y) == origin.y;
    }
    if (fits || (size_t)width * (size_t)height > SMALL_FILTER_PIXELS) {
        graphics->large_filter_lifetime = LARGE_FILTER_FRAMES;
    } else {
        scratch = &graphics->small_filters[graphics->small_filter_index];
        if (scratch->logical_width != width || scratch->logical_height != height) {
            graphics->small_filter_index ^= 1;
            scratch = &graphics->small_filters[graphics->small_filter_index];
        }
    }
    if (!fits && (width != scratch->logical_width || height != scratch->logical_height)) {
        scratch->graphics = graphics;
        scratch->resolution = CANVAS_FIXED;
        failure = canvas_resize(scratch, width, height);
        if (!failure && graphics->metrics) {
            ++graphics->metrics->filter_allocations;
        }
    }
    if (!failure) {
        failure = graphics_set_target(graphics, scratch);
    }
    if (failure) {
        return failure;
    }
    graphics->transform = (CameraTransform){0};
    failure = graphics_clear(graphics, 0);
    TextureDraw horizontal = {
        .mode = TEXTURE_BLUR, .bounds = {0, 0, width, height}, .tint = UINT32_MAX,
        .parameters = {{(float)radius, 1, 0, (float)radius}, {0, options.threshold, options.softness, 1}},
    };
    if (!failure) {
        failure = graphics_draw_texture(graphics, source, (TextureSource){0}, &horizontal);
    }
    graphics->transform = transform;
    graphics->canvas = previous;
    if (failure) {
        return failure;
    }
    return draw_texture_region(graphics, (TextureSource){.canvas = scratch}, (TextureSource){0},
                               &vertical, width, height);
}

const char *graphics_set_target(Graphics *graphics, Canvas *canvas)
{
    if (canvas && canvas->graphics != graphics) {
        return "canvas belongs to a different GPU device";
    }
    if (!graphics) {
        return NULL;
    }
    if (graphics->canvas == canvas) {
        return canvas ? sync_canvas(canvas) : NULL;
    }
    const char *failure = flush_batch(graphics);
    if (!failure && canvas) {
        failure = sync_canvas(canvas);
    }
    if (!failure) {
        graphics->canvas = canvas;
    }
    return failure;
}

const char *graphics_set_camera(Graphics *graphics, const Camera *camera)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return NULL;
    }
    CameraTransform next = {0};
    if (camera) {
        camera_transform(camera, size, &next);
    }
    // Pending vertices already use the camera that was active when they were added.
    graphics->transform = next;
    return NULL;
}

bool graphics_target_size(Graphics *graphics, Vec2 *size)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return false;
    }
    *size = surface == &graphics->screen ?
        (Vec2){graphics->viewport.logical_width, graphics->viewport.logical_height} :
        canvas_size(graphics->canvas);
    return true;
}

bool graphics_target_is(const Graphics *graphics, const Canvas *canvas)
{
    return graphics && canvas && graphics->canvas == canvas;
}

const Canvas *graphics_active_canvas(const Graphics *graphics)
{
    return graphics ? graphics->canvas : NULL;
}

static bool save_clip_geometry(ClipLayer *layer, const ClipSpec *spec)
{
    layer->spec = *spec;
    if (spec->kind == CLIP_POLYGON) {
        size_t bytes = spec->count * sizeof *spec->vertices;
        layer->geometry = malloc(bytes);
        if (!layer->geometry) {
            return false;
        }
        memcpy(layer->geometry, spec->vertices, bytes);
        layer->spec.vertices = layer->geometry;
    } else if (spec->kind == CLIP_IMAGE) {
        size_t stride = (size_t)spec->image.width * 4;
        uint8_t *pixels = malloc(stride * (size_t)spec->image.height);
        if (!pixels) {
            return false;
        }
        for (int row = 0; row < spec->image.height; ++row) {
            memcpy(pixels + (size_t)row * stride, spec->image.pixels + (size_t)row * spec->image.stride, stride);
        }
        layer->geometry = pixels;
        layer->spec.image.pixels = pixels;
        layer->spec.image.stride = stride;
    }
    return true;
}

static const char *make_clip_layer(Graphics *graphics, RenderSurface *surface, const ClipSpec *spec,
                                   Vec2 origin, Vec2 scale, bool retain_geometry)
{
    ClipLayer *layer = calloc(1, sizeof *layer);
    if (!layer) {
        return "out of memory allocating clip layer";
    }
    Rect coverage;
    SDL_Rect parent = surface->clips ? surface->clips->coverage : (SDL_Rect){0, 0, surface->width, surface->height};
    ClipLayer *prior = surface->clips ? surface->clips->mask : NULL;
    const char *failure = clip_rasterize(spec, surface->width, surface->height, origin, scale,
                                        (Rect){parent.x, parent.y, parent.w, parent.h},
                                        prior ? &prior->raster : NULL, graphics->clip_alignment,
                                        &layer->raster, &coverage);
    if (!failure && retain_geometry && !save_clip_geometry(layer, spec)) {
        failure = "out of memory storing clip geometry";
    }
    if (!failure) {
        layer->coverage = (SDL_Rect){(int)coverage.x, (int)coverage.y, (int)coverage.width, (int)coverage.height};
    }
    ClipMask mask = layer->raster;
    if (!failure && mask.pixels) {
        // Keep target-relative texture coordinates for drawing and shadows.
        // Only pixels reachable by the clip stack need to be uploaded.
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = (Uint32)surface->width, .height = (Uint32)surface->height,
            .layer_count_or_depth = 1, .num_levels = 1,
        };
        layer->texture = gpu_texture_create(&graphics->drawing, &info);
        ImageView view = {mask.pixels, (size_t)mask.width * 4, mask.width, mask.height};
        GpuUploadRegion region = {.x = mask.x, .y = mask.y};
        if (!layer->texture || !gpu_texture_upload(&graphics->drawing, layer->texture, view, region, NULL)) {
            failure = gpu_error(graphics);
        }
    }
    if (failure) {
        free_clips(layer);
        return failure;
    }
    layer->mask = mask.pixels ? layer : prior;
    layer->next = surface->clips;
    surface->clips = layer;
    return NULL;
}

const char *graphics_push_clip(Graphics *graphics, const ClipSpec *spec)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    const char *failure = flush_batch(graphics);
    if (failure) {
        return failure;
    }
    bool screen = surface == &graphics->screen;
    Vec2 origin = screen ? raster_origin(graphics) : (Vec2){0};
    bool preserve = screen || graphics->canvas->resolution == CANVAS_WINDOW_DENSITY;
    return make_clip_layer(graphics, surface, spec, origin, surface->scale, preserve);
}

const char *graphics_pop_clip(Graphics *graphics)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface || !surface->clips) {
        return "no clip is active";
    }
    const char *failure = flush_batch(graphics);
    if (!failure) {
        ClipLayer *layer = surface->clips;
        surface->clips = layer->next;
        layer->next = NULL;
        free_clips(layer);
    }
    return failure;
}

const char *graphics_clear_clips(Graphics *graphics)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface || !surface->clips) {
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    if (!failure) {
        free_clips(surface->clips);
        surface->clips = NULL;
    }
    return failure;
}

GpuBlend graphics_current_blend(Graphics *graphics)
{
    const RenderSurface *surface = drawing_surface(graphics);
    return surface ? surface->blend : BLEND_ALPHA;
}

bool graphics_scissor(Graphics *graphics, Rect *bounds)
{
    const RenderSurface *surface = drawing_surface(graphics);
    if (!surface || !surface->scissor_enabled) {
        return false;
    }
    *bounds = surface->scissor;
    return true;
}

static int scissor_edge(double edge, int limit)
{
    return (int)fmax(0, fmin(limit, ceil(edge - 0.5)));
}

const char *graphics_set_scissor(Graphics *graphics, const Rect *bounds)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    Rect clip = {0};
    if (bounds) {
        if (!(isfinite(bounds->x) && isfinite(bounds->y) && isfinite(bounds->width) && isfinite(bounds->height) &&
              bounds->width >= 0 && bounds->height >= 0)) {
            return "invalid scissor rectangle";
        }
        clip = *bounds;
    }
    bool enabled = bounds != NULL;
    Rect old = surface->scissor;
    if (surface->scissor_enabled == enabled && (!enabled ||
        (old.x == clip.x && old.y == clip.y && old.width == clip.width && old.height == clip.height))) {
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    if (!failure) {
        surface->scissor_enabled = enabled;
        surface->scissor = clip;
    }
    return failure;
}

const char *graphics_set_blend(Graphics *graphics, GpuBlend mode)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    if ((unsigned)mode >= BLEND_MODE_COUNT) {
        return "unknown blend mode";
    }
    if (surface->blend == mode) {
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    if (!failure) {
        surface->blend = mode;
    }
    return failure;
}

const char *graphics_trail(Graphics *graphics, double retention)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    uint32_t erase = (uint32_t)lround((1 - retention) * 255);
    if (!erase) {
        return NULL;
    }
    const char *failure = flush_batch(graphics);
    if (failure) {
        return failure;
    }
    GpuBlend blend = surface->blend;
    CameraTransform transform = graphics->transform;
    surface->blend = BLEND_ERASE;
    graphics->transform = (CameraTransform){0};
    Vec2 size = {0};
    graphics_target_size(graphics, &size);
    double width = size.x, height = size.y;
    Vec2 area[] = {{0, 0}, {width, 0}, {width, height}, {0, 0}, {width, height}, {0, height}};
    failure = graphics_triangles(graphics, area, sizeof area / sizeof area[0], erase);
    if (!failure) {
        failure = flush_batch(graphics);
    }
    discard_batch(graphics);
    surface->blend = blend;
    graphics->transform = transform;
    return failure;
}

double graphics_shape_scale(Graphics *graphics)
{
    const RenderSurface *surface = drawing_surface(graphics);
    if (!surface) return 1.0;
    double zoom = graphics->transform.zoom;
    return (zoom != 0 ? fabs(zoom) : 1.0) * fmax(surface->scale.x, surface->scale.y);
}

const char *graphics_shape_bounds(Graphics *graphics, const Vec2 corners[4], uint32_t color, bool *visible)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) return no_window;
    *visible = false;
    if (!(color & 255) && surface->blend != BLEND_REPLACE) return NULL;
    SDL_Rect clip = drawing_clip(graphics, surface);
    unsigned outside = 15u;
    double zoom = graphics->transform.zoom;
    for (size_t i = 0; i < 4; ++i) {
        Vec2 point = zoom != 0 ? camera_world_to_screen(&graphics->transform, corners[i]) : corners[i];
        if (!(fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9)) {
            return "drawing coordinate exceeds the supported range";
        }
        outside &= clip_edges(clip, raster_point(graphics, surface, point));
    }
    *visible = !outside && clip.w && clip.h;
    return NULL;
}

const char *graphics_trail_run(Graphics *graphics, bool enabled)
{
    // Each run reads one backdrop. Commit it before a turn or another trail.
    if (graphics->trail_batch) {
        graphics->trail_batch = false;
        const char *failure = finish_draw(graphics, drawing_surface(graphics));
        if (failure) return failure;
    }
    graphics->trail_batch = enabled;
    return NULL;
}

static inline bool project_shape_point(const Graphics *graphics, const RenderSurface *surface, Vec2 point, Vec2 *result)
{
    if (graphics->transform.zoom != 0) point = camera_world_to_screen(&graphics->transform, point);
    if (!(fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9)) return false;
    *result = raster_point(graphics, surface, point);
    return true;
}

static inline const char *submit_shape(Graphics *graphics, const Vec2 *points, size_t count,
                                       uint32_t color, bool quad)
{
    RenderSurface *surface = drawing_surface(graphics);
    if (!surface) {
        return no_window;
    }
    if (!count || (!(color & 255) && surface->blend != BLEND_REPLACE)) {
        return NULL;
    }
    if (count % 3 || count > VERTEX_BATCH_LIMIT) {
        return "invalid number of triangle vertices";
    }
    SDL_Rect clip = drawing_clip(graphics, surface);
    // Reuse the corners visited by the clip test. As with arbitrary triangles,
    // validate the remaining points only after reserving space in the batch.
    const size_t point_count = quad ? 4 : count;
    Vec2 corners[4];
    size_t projected = 0;
    unsigned outside = 15u;
    for (size_t i = 0; i < point_count; ++i) {
        Vec2 point;
        if (!project_shape_point(graphics, surface, points[i], &point)) {
            return "drawing coordinate exceeds the supported range";
        }
        if (quad) corners[projected++] = point;
        outside &= clip_edges(clip, point);
        if (!outside && clip.w && clip.h) {
            break;
        }
    }
    if (outside || !clip.w || !clip.h) {
        return NULL;
    }
    const char *failure = ensure_surface(graphics, surface);
    uint32_t slot;
    if (!failure) {
        failure = reserve_batch(graphics, count, NULL, false, &slot);
    }
    if (failure) {
        return failure;
    }
    GpuVertex vertex = gpu_vertex((Vec2){0}, 0.5f, 0.5f, 1, 1, color);
    vertex.source = slot;
    GpuVertex *out = graphics->vertices + graphics->vertex_count;
    for (size_t i = 0; i < point_count; ++i) {
        Vec2 point;
        if (quad && i < projected) {
            point = corners[i];
        } else if (!project_shape_point(graphics, surface, points[i], &point)) {
            return "drawing coordinate exceeds the supported range";
        }
        vertex.x = (float)(point.x * 2.0 / surface->width - 1.0);
        vertex.y = (float)(1.0 - point.y * 2.0 / surface->height);
        out[quad && i == 3 ? 5 : i] = vertex;
    }
    if (quad) {
        // Keep the original triangle order A B C, A C D.
        out[3] = out[0];
        out[4] = out[2];
    }
    if (graphics->trail_batch) {
        // Apply the same per-segment edge test as an individual backdrop copy.
        SDL_Rect area = backdrop_region(surface, clip, out, count);
        if (!SDL_RectEmpty(&area)) graphics->vertex_count += count;
        return NULL;
    }
    graphics->vertex_count += count;
    return finish_draw(graphics, surface);
}

const char *graphics_triangles(Graphics *graphics, const Vec2 *points, size_t count, uint32_t color)
{
    return submit_shape(graphics, points, count, color, false);
}

const char *graphics_quad(Graphics *graphics, const Vec2 points[4], uint32_t color)
{
    return submit_shape(graphics, points, 6, color, true);
}

static bool composite_surface(Graphics *graphics, GpuTarget target, SDL_GPUTextureFormat format,
                              Rect frame, GpuTexture *texture, bool linear)
{
    Vec2 left_top = {frame.x, frame.y}, right_top = {frame.x + frame.width, frame.y};
    Vec2 left_bottom = {frame.x, frame.y + frame.height};
    Vec2 right_bottom = {right_top.x, left_bottom.y};
    double width = target.width;
    double height = target.height;
    GpuVertex quad[] = {
        gpu_vertex(left_top, 0, 0, width, height, UINT32_MAX),
        gpu_vertex(right_top, 1, 0, width, height, UINT32_MAX),
        gpu_vertex(right_bottom, 1, 1, width, height, UINT32_MAX),
        gpu_vertex(left_top, 0, 0, width, height, UINT32_MAX),
        gpu_vertex(right_bottom, 1, 1, width, height, UINT32_MAX),
        gpu_vertex(left_bottom, 0, 1, width, height, UINT32_MAX),
    };
    GpuDrawSource source = {texture, linear};
    GpuMesh mesh = {.vertices = quad, .count = sizeof quad / sizeof quad[0]};
    return gpu_draw_triangles(&graphics->drawing, graphics->commands, target, format, &source, 1, !target.texture,
                              NULL, &mesh);
}

static Rect screen_in_viewport(const Graphics *graphics, const Viewport *viewport)
{
    Vec2 origin = raster_origin(graphics);
    Vec2 ratio = {viewport->scale.x / graphics->viewport.scale.x, viewport->scale.y / graphics->viewport.scale.y};
    return (Rect){viewport->frame.x - origin.x * ratio.x, viewport->frame.y - origin.y * ratio.y,
                  graphics->screen.width * ratio.x, graphics->screen.height * ratio.y};
}

static const char *present_surfaces(Graphics *graphics, SDL_GPUTexture *target, SDL_GPUTextureFormat format,
                                   int width, int height)
{
    Viewport viewport;
    if (!viewport_set(&viewport, graphics->viewport.logical_width, graphics->viewport.logical_height,
                      width, height, graphics->presentation.scale)) {
        return "invalid drawable dimensions";
    }
    GpuTarget output = {
        .swapchain = target, .clear_color = graphics->letterbox, .width = width, .height = height, .clear = true,
    };
    Rect frame = screen_in_viewport(graphics, &viewport);
    if (!composite_surface(graphics, output, format, frame, graphics->screen.texture,
                           graphics->viewport_filter == VIEWPORT_FILTER_LINEAR)) {
        return gpu_error(graphics);
    }
    return NULL;
}

const char *graphics_present(Graphics *graphics)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    const char *failure = ensure_surface(graphics, &graphics->screen);
    if (!failure) {
        failure = flush_batch(graphics);
    }
    if (!failure) {
        failure = reserve_command_draws(graphics, 1);
    }
    if (failure) {
        return failure;
    }
    SDL_GPUTexture *swapchain = NULL;
    SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_INVALID;
    int width = 0, height = 0;
    bool acquired, drawable;
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        acquired = SDL_GetWindowSizeInPixels(graphics->window, &width, &height);
        drawable = acquired && width > 0 && height > 0;
    } else
#endif
    {
        Uint32 pixel_width, pixel_height;
        // WebGPU can return no texture while its queue is full. Submitting
        // another offscreen frame then keeps the display starved. SDL yields
        // to the browser while waiting for the queued work to finish.
        acquired = SDL_WaitAndAcquireGPUSwapchainTexture(graphics->commands, graphics->window,
                                                         &swapchain, &pixel_width, &pixel_height);
        drawable = acquired && swapchain;
        if (drawable) {
            width = (int)pixel_width;
            height = (int)pixel_height;
            format = SDL_GetGPUSwapchainTextureFormat(graphics->device, graphics->window);
        }
    }
    if (!acquired) {
        failure = gpu_error(graphics);
        const char *submission = submit(graphics);
        return submission ? submission : failure;
    }
    if (drawable) {
        failure = present_surfaces(graphics, swapchain, format, width, height);
    }
    const char *submission = submit(graphics);
    if (!submission && !failure) {
        atlas_maintain(&graphics->atlas);
        // A scene change can leave only sprite effects using the cache.
        if (graphics->large_filter_lifetime && --graphics->large_filter_lifetime == 0) {
            release_surface(&graphics->large_filter.surface);
            graphics->large_filter = (Canvas){0};
        }
    }
    return submission ? submission : failure;
}

static void straight_alpha(unsigned char *pixels, size_t count)
{
    for (size_t i = 0; i < count; i += 4) {
        unsigned alpha = pixels[i + 3];
        if (alpha && alpha < 255) {
            for (size_t channel = i; channel < i + 3; ++channel) {
                unsigned straight = (pixels[channel] * 255u + alpha / 2) / alpha;
                pixels[channel] = (unsigned char)(straight > 255 ? 255 : straight);
            }
        }
    }
}

static const char *capture_surface(Graphics *graphics, RenderSurface *surface, uint8_t *rgba_bytes, size_t capacity)
{
    Uint32 width = (Uint32)surface->width;
    Uint32 height = (Uint32)surface->height;
#ifdef __EMSCRIPTEN__
    // SDL's WebGPU backend removes its internal row padding on download.
    Uint32 pitch = width * 4;
#else
    Uint32 pitch = (width * 4 + 255) & ~UINT32_C(255);
#endif
    if (!rgba_bytes || capacity < (size_t)width * (size_t)height * 4) {
        return "screenshot buffer is too small";
    }
#ifdef __EMSCRIPTEN__
    if (graphics->drawing.webgl) {
        const char *failure = ensure_surface(graphics, surface);
        if (!failure) {
            failure = flush_batch(graphics);
        }
        if (!failure && !webgl_read(surface->texture, (int)width, (int)height, rgba_bytes)) {
            failure = gpu_error(graphics);
        }
        if (!failure) {
            straight_alpha(rgba_bytes, (size_t)width * (size_t)height * 4);
            failure = submit(graphics);
        }
        if (!failure) {
            atlas_maintain(&graphics->atlas);
        }
        return failure;
    }
#endif
    SDL_GPUTransferBufferCreateInfo info = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = pitch * height};
    SDL_GPUTransferBuffer *buffer = SDL_CreateGPUTransferBuffer(graphics->device, &info);
    if (!buffer) {
        return gpu_error(graphics);
    }
    const char *failure = ensure_surface(graphics, surface);
    if (!failure) {
        failure = flush_batch(graphics);
    }
    if (!failure) {
        SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(graphics->commands);
        if (!pass) {
            failure = gpu_error(graphics);
        } else {
            SDL_GPUTextureRegion source = {.texture = surface->texture->handle, .w = width, .h = height, .d = 1};
            SDL_GPUTextureTransferInfo destination = {
                .transfer_buffer = buffer, .pixels_per_row = pitch / 4, .rows_per_layer = height,
            };
            SDL_DownloadFromGPUTexture(pass, &source, &destination);
            SDL_EndGPUCopyPass(pass);
            uint64_t started = 0;
            bool timed = graphics->metrics && graphics->metrics->measure_gpu && runtime_clock_now(&started);
            SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(graphics->commands);
            graphics->commands = NULL;
            bool completed = fence && SDL_WaitForGPUFences(graphics->device, true, &fence, 1);
            record_completion(graphics, timed, started, completed);
            if (!fence) {
                ++graphics->generation;
                failure = gpu_error(graphics);
            } else if (!completed) {
                failure = gpu_error(graphics);
            } else {
                const unsigned char *data = SDL_MapGPUTransferBuffer(graphics->device, buffer, false);
                if (!data) {
                    failure = gpu_error(graphics);
                } else {
                    for (Uint32 row = 0; row < height; ++row) {
                        memcpy(rgba_bytes + (size_t)row * width * 4, data + (size_t)row * pitch, (size_t)width * 4);
                    }
                    SDL_UnmapGPUTransferBuffer(graphics->device, buffer);
                    straight_alpha(rgba_bytes, (size_t)width * (size_t)height * 4);
                }
            }
            if (graphics->atlas.recording) {
                atlas_submitted(&graphics->atlas, fence);
            } else if (fence) {
                SDL_ReleaseGPUFence(graphics->device, fence);
            }
        }
    }
    SDL_ReleaseGPUTransferBuffer(graphics->device, buffer);
    if (!failure) {
        atlas_maintain(&graphics->atlas);
    }
    return failure;
}

const char *graphics_capture(Graphics *graphics, unsigned char *rgba_bytes, size_t capacity)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    RenderSurface *screen = &graphics->screen;
    int width = graphics->viewport.logical_width;
    int height = graphics->viewport.logical_height;
    if (!rgba_bytes || capacity < (size_t)width * (size_t)height * 4) {
        return "screenshot buffer is too small";
    }
    Viewport logical;
    viewport_set(&logical, width, height, width, height, VIEWPORT_NONE);
    Rect frame = screen_in_viewport(graphics, &logical);
    if (frame.x == 0 && frame.y == 0 && screen->width == width && screen->height == height &&
        frame.width == width && frame.height == height) {
        return capture_surface(graphics, screen, rgba_bytes, capacity);
    }
    const char *failure = ensure_surface(graphics, screen);
    if (!failure) {
        failure = flush_batch(graphics);
    }
    if (!failure) {
        failure = reserve_command_draws(graphics, 1);
    }
    if (failure) {
        return failure;
    }
    GpuTexture *texture = create_target_texture(graphics, width, height);
    if (!texture) {
        return gpu_error(graphics);
    }
    GpuTarget output = {.texture = texture, .width = width, .height = height, .clear = true};
    if (composite_surface(graphics, output, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, frame, screen->texture, false)) {
        RenderSurface logical_surface = {
            .texture = texture, .width = width, .height = height, .generation = graphics->generation,
        };
        failure = capture_surface(graphics, &logical_surface, rgba_bytes, capacity);
    } else {
        failure = gpu_error(graphics);
    }
    gpu_texture_release(texture);
    return failure;
}

static const char *capture_image(Graphics *graphics, RenderSurface *surface, Image **result)
{
    if (!image_dimensions(surface->width, surface->height)) {
        return "drawing surface exceeds the image size limit";
    }
    size_t size = (size_t)surface->width * (size_t)surface->height * 4;
    uint8_t *pixels = malloc(size);
    if (!pixels) {
        return "out of memory allocating screenshot pixels";
    }
    const char *failure = capture_surface(graphics, surface, pixels, size);
    if (failure) {
        free(pixels);
        return failure;
    }
    return image_take_pixels(surface->width, surface->height, pixels, result);
}

const char *graphics_capture_raster(Graphics *graphics, Image **result)
{
    return graphics_is_open(graphics) ? capture_image(graphics, &graphics->screen, result) : no_window;
}

const char *graphics_screenshot(Graphics *graphics, Image **result)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    int width = graphics->viewport.logical_width, height = graphics->viewport.logical_height;
    if (!image_dimensions(width, height)) {
        return "drawing surface exceeds the image size limit";
    }
    size_t size = (size_t)width * (size_t)height * 4;
    unsigned char *pixels = malloc(size);
    if (!pixels) {
        return "out of memory allocating screenshot pixels";
    }
    const char *failure = graphics_capture(graphics, pixels, size);
    if (failure) {
        free(pixels);
        return failure;
    }
    return image_take_pixels(width, height, pixels, result);
}

const char *graphics_icon(Graphics *graphics, const Image *image)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    ImageView view = image_view(image);
    SDL_Surface *icon = SDL_CreateSurfaceFrom(view.width, view.height, SDL_PIXELFORMAT_RGBA32,
                                              (void *)view.pixels, (int)view.stride);
    if (!icon) {
        return gpu_error(graphics);
    }
    const char *failure = SDL_SetWindowIcon(graphics->window, icon) ? NULL : gpu_error(graphics);
    SDL_DestroySurface(icon);
    return failure;
}

const char *graphics_notify(Graphics *graphics, bool until_focused)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    SDL_FlashOperation operation = until_focused ? SDL_FLASH_UNTIL_FOCUSED : SDL_FLASH_BRIEFLY;
    return SDL_FlashWindow(graphics->window, operation) ? NULL : gpu_error(graphics);
}

const char *graphics_window_size(Graphics *graphics, bool pixels, Vec2 *size)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    int width, height;
    bool ok = pixels ? SDL_GetWindowSizeInPixels(graphics->window, &width, &height)
                     : SDL_GetWindowSize(graphics->window, &width, &height);
    if (!ok) {
        return gpu_error(graphics);
    }
    *size = (Vec2){width, height};
    return NULL;
}

const char *graphics_viewport(Graphics *graphics, Viewport *viewport)
{
    Vec2 pixels;
    const char *failure = graphics_window_size(graphics, true, &pixels);
    if (failure) {
        return failure;
    }
    return viewport_set(viewport, graphics->viewport.logical_width, graphics->viewport.logical_height,
                        (int)pixels.x, (int)pixels.y, graphics->presentation.scale)
        ? NULL : "invalid drawable dimensions";
}

static SDL_Rect screen_area(const Viewport *viewport)
{
    Rect frame = viewport->frame;
    // Allocate the pixel centers covered by the frame, omitting the letterbox.
    int x = (int)ceil(frame.x - 0.5), y = (int)ceil(frame.y - 0.5);
    int width = (int)ceil(frame.x + frame.width - 0.5) - x;
    int height = (int)ceil(frame.y + frame.height - 0.5) - y;
    if (valid_screen(width, height) && (size_t)width * (size_t)height <=
        fmax(16 * 1024 * 1024, (double)viewport->pixel_width * viewport->pixel_height)) {
        return (SDL_Rect){x, y, width, height};
    }
    // Bound the cropped surface when an extreme aspect ratio projects a much larger frame.
    x = scissor_edge(frame.x, viewport->pixel_width);
    y = scissor_edge(frame.y, viewport->pixel_height);
    width = scissor_edge(frame.x + frame.width, viewport->pixel_width) - x;
    height = scissor_edge(frame.y + frame.height, viewport->pixel_height) - y;
    return (SDL_Rect){x, y, width > 0 ? width : 1, height > 0 ? height : 1};
}

static const char *rebuild_clips(Graphics *graphics, RenderSurface *next, const ClipLayer *clips,
                                        Vec2 origin, Vec2 scale)
{
    size_t count = 0;
    for (const ClipLayer *layer = clips; layer; layer = layer->next) {
        ++count;
    }
    const ClipLayer **ordered = malloc(count * sizeof *ordered);
    if (!ordered) {
        return "out of memory refreshing clips";
    }
    size_t index = count;
    for (const ClipLayer *layer = clips; layer; layer = layer->next) {
        ordered[--index] = layer;
    }
    const char *failure = NULL;
    while (index < count && !failure) {
        failure = make_clip_layer(graphics, next, &ordered[index++]->spec, origin, scale, true);
    }
    free(ordered);
    return failure;
}

static const char *reproject_surface(Graphics *graphics, RenderSurface *source, RenderSurface *destination,
                                     Rect frame, bool linear)
{
    if (!source->texture || source->generation != graphics->generation) {
        return NULL;
    }
    const char *failure = drawing_surface(graphics) == source ? flush_batch(graphics) : NULL;
    if (!failure) {
        failure = record(graphics);
    }
    if (!failure) {
        failure = reserve_command_draws(graphics, 1);
    }
    if (!failure) {
        GpuTarget target = {.texture = destination->texture, .width = destination->width,
                            .height = destination->height, .clear = true};
        if (!composite_surface(graphics, target, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                               frame, source->texture, linear)) {
            failure = gpu_error(graphics);
        } else {
            destination->generation = graphics->generation;
        }
    }
    return failure;
}

static const char *configure_screen(Graphics *graphics, int width, int height, ViewportMode mode)
{
    int pixel_width, pixel_height;
    if (!SDL_GetWindowSizeInPixels(graphics->window, &pixel_width, &pixel_height)) {
        return gpu_error(graphics);
    }
    if (!valid_screen(pixel_width, pixel_height)) {
        return "drawable dimensions exceed the supported range";
    }
    Viewport next;
    viewport_set(&next, width, height, pixel_width, pixel_height, mode);
    SDL_Rect area = screen_area(&next);
    RenderSurface *screen = &graphics->screen;
    Viewport current = graphics->viewport;
    Vec2 origin = raster_origin(graphics);
    bool same_logical = width == current.logical_width && height == current.logical_height;
    if (same_logical && area.w == screen->width && area.h == screen->height &&
        next.scale.x == current.scale.x && next.scale.y == current.scale.y &&
        next.frame.x - area.x == origin.x && next.frame.y - area.y == origin.y) {
        graphics->viewport = next;
        graphics->screen_area = area;
        return NULL;
    }
    GpuTexture *texture = create_target_texture(graphics, area.w, area.h);
    if (!texture) {
        return gpu_error(graphics);
    }
    RenderSurface replacement = {.texture = texture, .width = area.w, .height = area.h,
                                 .scale = next.scale, .blend = screen->blend};
    const char *failure = NULL;
    if (same_logical && screen->clips) {
        Vec2 next_origin = {next.frame.x - area.x, next.frame.y - area.y};
        failure = rebuild_clips(graphics, &replacement, screen->clips, next_origin, next.scale);
    }
    if (!failure && same_logical) {
        Viewport local = next;
        local.frame.x -= area.x;
        local.frame.y -= area.y;
        failure = reproject_surface(graphics, screen, &replacement, screen_in_viewport(graphics, &local),
                                    graphics->viewport_filter == VIEWPORT_FILTER_LINEAR);
    }
    if (!failure && graphics->canvas) {
        graphics->viewport = next;
        failure = sync_canvas(graphics->canvas);
        graphics->viewport = current;
    }
    if (failure) {
        release_surface(&replacement);
        return failure;
    }
    if (same_logical) {
        replacement.scissor = screen->scissor;
        replacement.scissor_enabled = screen->scissor_enabled;
    }
    if (drawing_surface(graphics) == screen) {
        discard_batch(graphics);
    }
    release_surface(screen);
    *screen = replacement;
    graphics->viewport = next;
    graphics->screen_area = area;
    return NULL;
}

static const char *sync_screen(Graphics *graphics)
{
    int width, height;
    if (!SDL_GetWindowSizeInPixels(graphics->window, &width, &height)) {
        return gpu_error(graphics);
    }
    if (width <= 0 || height <= 0 ||
        (width == graphics->viewport.pixel_width && height == graphics->viewport.pixel_height)) {
        return NULL;
    }
    return configure_screen(graphics, graphics->viewport.logical_width, graphics->viewport.logical_height,
                            graphics->presentation.scale);
}

const char *graphics_set_viewport(Graphics *graphics, int width, int height, ViewportMode mode)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    if (!valid_screen(width, height) || (unsigned)mode > VIEWPORT_V3_PIXEL_PERFECT) {
        return "invalid logical viewport size or mode";
    }
    const char *failure = configure_screen(graphics, width, height, mode);
    if (!failure) {
        graphics->presentation.scale = mode;
    }
    return failure;
}

static const char *mouse_pixels(Graphics *graphics, const Viewport *viewport, Vec2 *pixels)
{
    Vec2 window;
    const char *failure = graphics_window_size(graphics, false, &window);
    if (failure) return failure;
    if (window.x <= 0 || window.y <= 0) return "invalid window dimensions";
    float x, y;
    SDL_GetMouseState(&x, &y);
    *pixels = viewport_window_to_pixels(viewport, window, (Vec2){x, y});
    return NULL;
}

bool graphics_viewport_filter(const Graphics *graphics, ViewportFilter *filter)
{
    if (!graphics_is_open(graphics)) {
        return false;
    }
    *filter = graphics->viewport_filter;
    return true;
}

bool graphics_window_presentation(const Graphics *graphics, WindowPresentation *result)
{
    if (!graphics_is_open(graphics)) {
        return false;
    }
    *result = graphics->presentation;
    if (result->scale == VIEWPORT_V3_PIXEL_PERFECT) {
        result->scale = VIEWPORT_PIXEL_PERFECT;
    }
    return true;
}

bool graphics_set_viewport_filter(Graphics *graphics, ViewportFilter filter)
{
    if (!graphics_is_open(graphics) || (unsigned)filter >= VIEWPORT_FILTER_COUNT) {
        return false;
    }
    graphics->viewport_filter = filter;
    return true;
}

static const char *window_pixel_ratio(Graphics *graphics, Vec2 *ratio)
{
    Vec2 window, drawable;
    const char *failure = graphics_window_size(graphics, false, &window);
    if (!failure) {
        failure = graphics_window_size(graphics, true, &drawable);
    }
    if (failure) {
        return failure;
    }
    if (window.x <= 0 || window.y <= 0 || drawable.x <= 0 || drawable.y <= 0) {
        return "invalid window dimensions";
    }
    *ratio = (Vec2){drawable.x / window.x, drawable.y / window.y};
    return NULL;
}

const char *graphics_window_to_pixels(Graphics *graphics, Vec2 point, Vec2 *pixels)
{
    Vec2 ratio;
    const char *failure = window_pixel_ratio(graphics, &ratio);
    if (!failure) {
        *pixels = (Vec2){point.x * ratio.x, point.y * ratio.y};
    }
    return failure;
}

static const char *logical_to_window(Graphics *graphics, Vec2 *points, size_t count)
{
    Viewport viewport;
    Vec2 ratio;
    const char *failure = window_pixel_ratio(graphics, &ratio);
    if (!failure) {
        failure = graphics_viewport(graphics, &viewport);
    }
    if (failure) {
        return failure;
    }
    for (size_t i = 0; i < count; ++i) {
        Vec2 pixels = viewport_to_pixels(&viewport, points[i]);
        points[i] = (Vec2){pixels.x / ratio.x, pixels.y / ratio.y};
        if (!(fabs(points[i].x) <= INT_MAX / 2 && fabs(points[i].y) <= INT_MAX / 2)) {
            return "input coordinates exceed the native window range";
        }
    }
    return NULL;
}

static const char *logical_input_rect(Graphics *graphics, const Rect *area, double caret,
                                      SDL_Rect *rectangle, int *cursor)
{
    if (!(area->width > 0 && area->height > 0 && caret >= 0 && caret <= area->width)) {
        return "input area must be nonempty with a caret inside its width";
    }
    Vec2 points[] = {{area->x, area->y}, {area->x + area->width, area->y + area->height}, {area->x + caret, area->y}};
    const char *failure = logical_to_window(graphics, points, sizeof points / sizeof *points);
    if (failure) {
        return failure;
    }
    int x = (int)floor(points[0].x);
    int y = (int)floor(points[0].y);
    *rectangle = (SDL_Rect){x, y, (int)ceil(points[1].x) - x, (int)ceil(points[1].y) - y};
    *cursor = (int)lround(points[2].x) - x;
    return NULL;
}

const char *graphics_mouse_capture(Graphics *graphics, bool enabled)
{
    return !graphics_is_open(graphics) ? no_window : SDL_CaptureMouse(enabled) ? NULL : gpu_error(graphics);
}

const char *graphics_mouse_confine(Graphics *graphics, bool enabled, const Rect *area)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    SDL_Rect native;
    int unused;
    if (enabled && area) {
        const char *failure = logical_input_rect(graphics, area, 0, &native, &unused);
        if (failure) {
            return failure;
        }
    }
    const SDL_Rect *current = SDL_GetWindowMouseRect(graphics->window);
    bool had_area = current != NULL;
    SDL_Rect previous = current ? *current : (SDL_Rect){0};
    if (!SDL_SetWindowMouseRect(graphics->window, enabled && area ? &native : NULL)) {
        return gpu_error(graphics);
    }
    if (!SDL_SetWindowMouseGrab(graphics->window, enabled)) {
        const char *failure = gpu_error(graphics);
        SDL_SetWindowMouseRect(graphics->window, had_area ? &previous : NULL);
        return failure;
    }
    return NULL;
}

const char *graphics_mouse_relative(Graphics *graphics, bool enabled)
{
    return !graphics_is_open(graphics) ? no_window :
           SDL_SetWindowRelativeMouseMode(graphics->window, enabled) ? NULL : gpu_error(graphics);
}

const char *graphics_mouse_warp(Graphics *graphics, Vec2 position)
{
    const char *failure = logical_to_window(graphics, &position, 1);
    if (failure) {
        return failure;
    }
    SDL_WarpMouseInWindow(graphics->window, (float)position.x, (float)position.y);
    return NULL;
}

static const char *set_cursor(Graphics *graphics, SDL_Cursor *cursor)
{
    if (!cursor) {
        return gpu_error(graphics);
    }
    if (!SDL_SetCursor(cursor)) {
        const char *failure = gpu_error(graphics);
        SDL_DestroyCursor(cursor);
        return failure;
    }
    if (graphics->cursor) {
        SDL_DestroyCursor(graphics->cursor);
    }
    graphics->cursor = cursor;
    return NULL;
}

const char *graphics_cursor(Graphics *graphics, int64_t shape)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    if (shape < 0 || shape >= SDL_SYSTEM_CURSOR_COUNT) {
        return "unknown system cursor shape";
    }
    return set_cursor(graphics, SDL_CreateSystemCursor((SDL_SystemCursor)shape));
}

const char *graphics_cursor_image(Graphics *graphics, const Image *image, Vec2 hotspot)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    ImageView view = image_view(image);
    if (view.width > 512 || view.height > 512 || !(hotspot.x >= 0 && hotspot.x < view.width &&
        hotspot.y >= 0 && hotspot.y < view.height && floor(hotspot.x) == hotspot.x && floor(hotspot.y) == hotspot.y)) {
        return "cursor must fit in 512x512 pixels and have an integer hotspot inside the image";
    }
    SDL_Surface *surface = SDL_CreateSurface(view.width, view.height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        return gpu_error(graphics);
    }
    for (size_t y = 0; y < (size_t)view.height; ++y) {
        memcpy((uint8_t *)surface->pixels + y * (size_t)surface->pitch, view.pixels + y * view.stride, (size_t)view.width * 4);
    }
    SDL_Cursor *cursor = SDL_CreateColorCursor(surface, (int)hotspot.x, (int)hotspot.y);
    const char *failure = set_cursor(graphics, cursor);
    SDL_DestroySurface(surface);
    return failure;
}

const char *graphics_cursor_visible(Graphics *graphics, bool visible)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    return (visible ? SDL_ShowCursor() : SDL_HideCursor()) ? NULL : gpu_error(graphics);
}

const char *graphics_text_input(Graphics *graphics, bool enabled, const Rect *area, double caret)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    if (!enabled) {
        return SDL_StopTextInput(graphics->window) ? NULL : gpu_error(graphics);
    }
    SDL_Rect native;
    int native_caret = 0;
    if (area) {
        const char *failure = logical_input_rect(graphics, area, caret, &native, &native_caret);
        if (failure) {
            return failure;
        }
    } else if (caret != 0) {
        return "a text caret offset requires an input area";
    }
    bool active = SDL_TextInputActive(graphics->window);
    SDL_Rect previous;
    int previous_caret;
    if (active && area && SDL_GetTextInputArea(graphics->window, &previous, &previous_caret) &&
        SDL_RectsEqual(&native, &previous) && native_caret == previous_caret) {
        return NULL;
    }
    if (!SDL_SetTextInputArea(graphics->window, area ? &native : NULL, native_caret) ||
        (!active && !SDL_StartTextInput(graphics->window))) {
        return gpu_error(graphics);
    }
    return NULL;
}

bool graphics_text_active(const Graphics *graphics)
{
    return graphics_is_open(graphics) && SDL_TextInputActive(graphics->window);
}

const char *graphics_resize(Graphics *graphics, int width, int height)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    if (width <= 0 || height <= 0) {
        return "window dimensions must be positive";
    }
#ifdef __EMSCRIPTEN__
    double css_width, css_height;
    if (emscripten_get_element_css_size("#blit-canvas", &css_width, &css_height) == EMSCRIPTEN_RESULT_SUCCESS &&
        css_width >= 1 && css_width <= INT_MAX && css_height >= 1 && css_height <= INT_MAX) {
        width = (int)lround(css_width);
        height = (int)lround(css_height);
    }
#endif
    return SDL_SetWindowSize(graphics->window, width, height) ? sync_screen(graphics) : gpu_error(graphics);
}

const char *graphics_set_title(Graphics *graphics, const char *title)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    return SDL_SetWindowTitle(graphics->window, title) ? NULL : gpu_error(graphics);
}

uint64_t graphics_window_flags(const Graphics *graphics)
{
    return graphics_is_open(graphics) ? SDL_GetWindowFlags(graphics->window) : 0;
}

bool graphics_window_position(const Graphics *graphics, Vec2 *position)
{
    int x, y;
    if (!graphics_is_open(graphics) || !strcmp(SDL_GetCurrentVideoDriver(), "wayland") ||
        !SDL_GetWindowPosition(graphics->window, &x, &y)) {
        return false;
    }
    *position = (Vec2){x, y};
    return true;
}

bool graphics_set_position(Graphics *graphics, Vec2 position)
{
    if (!graphics_is_open(graphics) ||
        !(position.x >= INT_MIN && position.x <= INT_MAX && position.y >= INT_MIN && position.y <= INT_MAX) ||
        trunc(position.x) != position.x || trunc(position.y) != position.y) {
        return false;
    }
    int x = (int)position.x, y = (int)position.y;
    // SDL reserves high bits in the unsigned representation of a window coordinate.
    uint32_t x_flags = (uint32_t)x, y_flags = (uint32_t)y;
    if (SDL_WINDOWPOS_ISUNDEFINED(x_flags) || SDL_WINDOWPOS_ISUNDEFINED(y_flags) ||
        SDL_WINDOWPOS_ISCENTERED(x_flags) || SDL_WINDOWPOS_ISCENTERED(y_flags)) {
        return false;
    }
    return SDL_SetWindowPosition(graphics->window, x, y);
}

bool graphics_window_request(Graphics *graphics, WindowRequest request)
{
    if (!graphics_is_open(graphics)) {
        return false;
    }
    switch (request) {
    case WINDOW_MINIMIZE: return SDL_MinimizeWindow(graphics->window);
    case WINDOW_MAXIMIZE: return SDL_MaximizeWindow(graphics->window);
    case WINDOW_RESTORE: return SDL_RestoreWindow(graphics->window);
    default: return false;
    }
}

bool graphics_window_mode(const Graphics *graphics, WindowMode *mode)
{
    if (!graphics_is_open(graphics)) {
        return false;
    }
    if (!(graphics_window_flags(graphics) & SDL_WINDOW_FULLSCREEN)) {
        *mode = WINDOW_MODE_WINDOWED;
    } else {
        *mode = SDL_GetWindowFullscreenMode(graphics->window) ? WINDOW_MODE_FULLSCREEN : WINDOW_MODE_BORDERLESS;
    }
    return true;
}

static bool fullscreen_mode(SDL_DisplayID display, const SDL_DisplayMode *desktop,
                            int width, int height, float rate, SDL_DisplayMode *result)
{
    if (!width && !height) {
        width = desktop->w;
        height = desktop->h;
    }
    int count;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &count);
    const SDL_DisplayMode *best = NULL;
    float target = rate > 0 ? rate : desktop->refresh_rate;
    float distance = INFINITY;
    for (int i = 0; modes && i < count; ++i) {
        const SDL_DisplayMode *mode = modes[i];
        if (mode->w == width && mode->h == height) {
            float difference = fabsf(mode->refresh_rate - target);
            if (difference < distance) {
                best = mode;
                distance = difference;
            }
        }
    }
    bool found = best && (rate <= 0 || distance <= 0.005f);
    if (found) {
        *result = *best;
    }
    SDL_free(modes);
    return found;
}

bool graphics_set_mode(Graphics *graphics, WindowMode mode, uint32_t display, int width, int height, float refresh_rate)
{
    if (!graphics_is_open(graphics) || (unsigned)mode >= WINDOW_MODE_COUNT) {
        return false;
    }
    SDL_Window *window = graphics->window;
    if (mode == WINDOW_MODE_WINDOWED) {
        return SDL_SetWindowFullscreen(window, false) && SDL_SetWindowFullscreenMode(window, NULL);
    }
    SDL_DisplayID current = graphics_monitor(graphics);
    if (!display) {
        display = current ? current : SDL_GetPrimaryDisplay();
    }
    const SDL_DisplayMode *desktop = SDL_GetDesktopDisplayMode(display);
    SDL_DisplayMode selected;
    if (!desktop || (mode == WINDOW_MODE_FULLSCREEN &&
        !fullscreen_mode(display, desktop, width, height, refresh_rate, &selected))) {
        return false;
    }

    const SDL_DisplayMode *prior = SDL_GetWindowFullscreenMode(window);
    SDL_DisplayMode previous = prior ? *prior : (SDL_DisplayMode){0};
    bool was_fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    bool move = mode == WINDOW_MODE_BORDERLESS && display != current;
    Vec2 position;
    if (move && !graphics_window_position(graphics, &position)) {
        return false;
    }
    bool ready = true;
    if (move) {
        ready = !was_fullscreen || (SDL_SetWindowFullscreen(window, false) && SDL_SyncWindow(window));
        ready = ready && !graphics_set_monitor(graphics, display) && SDL_SyncWindow(window);
    }
    if (ready && SDL_SetWindowFullscreenMode(window, mode == WINDOW_MODE_FULLSCREEN ? &selected : NULL) &&
        SDL_SetWindowFullscreen(window, true)) {
        return true;
    }

    if (move) {
        graphics_set_position(graphics, position);
    }
    SDL_SetWindowFullscreenMode(window, previous.w ? &previous : NULL);
    SDL_SetWindowFullscreen(window, was_fullscreen);
    return false;
}

bool graphics_defer_close(Graphics *graphics, bool enabled)
{
    if (!graphics_is_open(graphics)) {
        return false;
    }
    graphics->defer_close = enabled;
    return true;
}

const char *graphics_set_fullscreen(Graphics *graphics, bool enabled)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    return graphics_set_mode(graphics, enabled ? WINDOW_MODE_BORDERLESS : WINDOW_MODE_WINDOWED, 0, 0, 0, 0.0f)
        ? NULL : gpu_error(graphics);
}

const char *graphics_set_borderless(Graphics *graphics, bool enabled)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    return SDL_SetWindowBordered(graphics->window, !enabled) ? NULL : gpu_error(graphics);
}

const char *graphics_set_vsync(Graphics *graphics, bool enabled)
{
    return graphics_is_open(graphics) ? present_mode(graphics, enabled) : no_window;
}

const char *graphics_set_size_limit(Graphics *graphics, bool maximum, int width, int height)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    if (width < 0 || height < 0) {
        return "window size limits must be nonnegative";
    }
    bool ok = maximum ? SDL_SetWindowMaximumSize(graphics->window, width, height)
                      : SDL_SetWindowMinimumSize(graphics->window, width, height);
    return ok ? NULL : gpu_error(graphics);
}

uint32_t graphics_monitor(const Graphics *graphics)
{
    return graphics_is_open(graphics) ? SDL_GetDisplayForWindow(graphics->window) : 0;
}

const char *graphics_set_monitor(Graphics *graphics, uint32_t id)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    SDL_Rect bounds;
    if (!SDL_GetDisplayUsableBounds(id, &bounds) && !SDL_GetDisplayBounds(id, &bounds)) {
        return gpu_error(graphics);
    }
    int width, height;
    if (!SDL_GetWindowSize(graphics->window, &width, &height)) {
        return gpu_error(graphics);
    }
    int64_t x = (int64_t)bounds.x + ((int64_t)bounds.w - width) / 2;
    int64_t y = (int64_t)bounds.y + ((int64_t)bounds.h - height) / 2;
    if (x < INT_MIN || x > INT_MAX || y < INT_MIN || y > INT_MAX) {
        return "monitor center exceeds the supported coordinate range";
    }
    return SDL_SetWindowPosition(graphics->window, (int)x, (int)y) ? NULL : gpu_error(graphics);
}

bool graphics_has_mouse_focus(const Graphics *graphics)
{
    return graphics_is_open(graphics) && SDL_GetMouseFocus() == graphics->window;
}

const char *graphics_mouse(Graphics *graphics, Vec2 *position)
{
    Viewport viewport;
    Vec2 pixels;
    const char *failure = graphics_viewport(graphics, &viewport);
    if (!failure) {
        failure = mouse_pixels(graphics, &viewport, &pixels);
    }
    if (!failure) {
        *position = viewport_from_pixels(&viewport, pixels);
    }
    return failure;
}

const char *graphics_mouse_delta(Graphics *graphics, Vec2 movement, Vec2 *logical)
{
    Vec2 pixels;
    Viewport viewport;
    const char *error = graphics_window_to_pixels(graphics, movement, &pixels);
    if (!error) {
        error = graphics_viewport(graphics, &viewport);
    }
    if (!error) {
        *logical = (Vec2){pixels.x / viewport.scale.x, pixels.y / viewport.scale.y};
    }
    return error;
}

const char *graphics_set_letterbox(Graphics *graphics, uint32_t color)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    graphics->letterbox = rgba(color);
    return NULL;
}

const char *graphics_set_fps_cap(Graphics *graphics, double fps)
{
    if (!graphics_is_open(graphics)) {
        return no_window;
    }
    if (!isfinite(fps) || (fps != 0 && (fps < 1 || fps > 1000))) {
        return "FPS cap must be zero or between 1 and 1000";
    }
    graphics->frame_interval = fps == 0 ? 0 : (uint64_t)ceil(1e9 / fps);
    graphics->presentation.fps_cap = fps;
    return NULL;
}

uint64_t graphics_frame_interval(const Graphics *graphics)
{
    return graphics_is_open(graphics) ? graphics->frame_interval : 0;
}

const char *graphics_driver(const Graphics *graphics)
{
#ifdef __EMSCRIPTEN__
    if (graphics && graphics->drawing.webgl) {
        return "webgl2";
    }
#endif
    return graphics && graphics->device ? SDL_GetGPUDeviceDriver(graphics->device) : NULL;
}

uint64_t graphics_draw_count(const Graphics *graphics)
{
    return graphics ? graphics->drawing.draw_calls : 0;
}

void graphics_metrics(Graphics *graphics, GraphicsMetrics *metrics)
{
    if (graphics) {
        graphics->metrics = metrics;
    }
}

void graphics_render_metrics(Graphics *graphics, RenderMetrics *metrics)
{
    if (graphics && graphics->drawing.metrics != metrics) {
        graphics->drawing.metrics = metrics;
        graphics->drawing.has_material = false;
    }
}

AtlasUsage graphics_atlas_usage(const Graphics *graphics)
{
    return graphics ? atlas_usage(&graphics->atlas) : (AtlasUsage){0};
}

size_t graphics_atlas_pages(const Graphics *graphics)
{
    return graphics ? graphics->atlas.page_count : 0;
}

uint64_t graphics_atlas_reclaims(const Graphics *graphics)
{
    return graphics ? graphics->atlas.reclaims : 0;
}

static const char *configure_canvas(Canvas *canvas, int width, int height, bool preserve)
{
    if (!image_dimensions(width, height)) {
        return "canvas dimensions exceed the supported range";
    }
    Graphics *graphics = canvas->graphics;
    RenderSurface *surface = &canvas->surface;
    Vec2 density = {1, 1};
    if (canvas->resolution == CANVAS_WINDOW_DENSITY) {
        if (graphics->viewport.scale.x > 0 && graphics->viewport.scale.y > 0) {
            density = graphics->viewport.scale;
        } else if (surface->texture) {
            density = surface->scale;
        }
    }
    double raster_width = fmax(1, round(width * density.x));
    double raster_height = fmax(1, round(height * density.y));
    if (raster_width > INT_MAX || raster_height > INT_MAX ||
        !image_dimensions((int)raster_width, (int)raster_height)) {
        return "canvas backing dimensions exceed the supported range";
    }
    int columns = (int)raster_width, rows = (int)raster_height;
    if (preserve && surface->texture && columns == surface->width && rows == surface->height) {
        return NULL;
    }

    GpuTexture *texture = create_target_texture(graphics, columns, rows);
    if (!texture) {
        return gpu_error(graphics);
    }
    RenderSurface next = {.texture = texture, .width = columns, .height = rows,
                          .scale = {raster_width / width, raster_height / height}, .blend = surface->blend};
    const char *failure = NULL;
    if (preserve && surface->clips) {
        failure = rebuild_clips(graphics, &next, surface->clips, (Vec2){0}, next.scale);
    }
    if (!failure && preserve) {
        failure = reproject_surface(graphics, surface, &next, (Rect){0, 0, columns, rows},
                                    canvas_linear(canvas));
    }
    if (failure) {
        release_surface(&next);
        return failure;
    }
    if (preserve) {
        next.scissor = surface->scissor;
        next.scissor_enabled = surface->scissor_enabled;
    }
    if (drawing_surface(graphics) == surface) {
        discard_batch(graphics);
    }
    release_surface(surface);
    *surface = next;
    canvas->logical_width = width;
    canvas->logical_height = height;
    return NULL;
}

static const char *sync_canvas(Canvas *canvas)
{
    return canvas->resolution == CANVAS_FIXED ? NULL :
        configure_canvas(canvas, canvas->logical_width, canvas->logical_height, true);
}

bool canvas_create(Graphics **slot, int width, int height, CanvasResolution resolution, ViewportFilter filter,
                   Canvas **result, char *error, size_t capacity)
{
    if (!image_dimensions(width, height) || (unsigned)resolution >= CANVAS_RESOLUTION_COUNT || (unsigned)filter > VIEWPORT_FILTER_COUNT) {
        snprintf(error, capacity, "invalid canvas dimensions, resolution mode or filter");
        return false;
    }
    bool created = *slot == NULL;
    Graphics *graphics = *slot;
    if (!initialize(&graphics, error, capacity)) {
        return false;
    }
    Canvas *canvas = malloc(sizeof *canvas);
    if (!canvas) {
        snprintf(error, capacity, "out of memory allocating canvas");
    } else {
        *canvas = (Canvas){.graphics = graphics, .resolution = resolution, .filter = filter};
        const char *failure = configure_canvas(canvas, width, height, false);
        if (!failure) {
            *slot = graphics;
            *result = canvas;
            return true;
        }
        snprintf(error, capacity, "%s", failure);
        free(canvas);
    }
    if (created) {
        graphics_destroy(graphics);
    }
    return false;
}

static void canvas_unbind(Canvas *canvas)
{
    Graphics *graphics = canvas->graphics;
    if (graphics->canvas == canvas) {
        graphics->canvas = NULL;
        discard_batch(graphics);
    }
}

void canvas_destroy(Canvas *canvas)
{
    if (canvas) {
        canvas_unbind(canvas);
        release_surface(&canvas->surface);
        free(canvas);
    }
}

void canvas_release_handle(Canvas *canvas)
{
    if (canvas) canvas_unbind(canvas);
    canvas_destroy(canvas);
}

Vec2 canvas_size(const Canvas *canvas)
{
    return (Vec2){canvas->logical_width, canvas->logical_height};
}

const char *canvas_pixel_size(Canvas *canvas, Vec2 *size)
{
    const char *failure = sync_canvas(canvas);
    if (!failure) {
        *size = (Vec2){canvas->surface.width, canvas->surface.height};
    }
    return failure;
}

bool canvas_linear(const Canvas *canvas)
{
    ViewportFilter filter = canvas->filter == VIEWPORT_FILTER_COUNT ?
        canvas->graphics->viewport_filter : canvas->filter;
    return filter == VIEWPORT_FILTER_LINEAR;
}

const char *canvas_resize(Canvas *canvas, int width, int height)
{
    if (width == canvas->logical_width && height == canvas->logical_height) {
        return sync_canvas(canvas);
    }
    return configure_canvas(canvas, width, height, false);
}

void canvas_set_filter(Canvas *canvas, ViewportFilter filter)
{
    canvas->filter = filter;
}

const char *canvas_to_image(Canvas *canvas, Image **result)
{
    const char *failure = sync_canvas(canvas);
    return failure ? failure : capture_image(canvas->graphics, &canvas->surface, result);
}
