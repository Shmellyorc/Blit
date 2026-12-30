#ifndef BLIT_GRAPHICS_H
#define BLIT_GRAPHICS_H

#include "viewport.h"
#include "clipping.h"
#include "light_visibility.h"

typedef struct Graphics Graphics;
typedef struct InputTrace InputTrace;

/* Values at BLEND_REPLACE and above are also used by the fragment shader. */
typedef enum {
    BLEND_ALPHA = 0, BLEND_SCREEN = 1, BLEND_ERASE = 2, BLEND_REPLACE = 3,
    BLEND_MULTIPLY = 4, BLEND_ADD = 5, BLEND_SUBTRACT = 6, BLEND_DARKEN = 7,
    BLEND_LIGHTEN = 8, BLEND_DIFFERENCE = 9, BLEND_OVERLAY = 10, BLEND_MODE_COUNT,
} GpuBlend;

typedef struct {
    uint64_t sprites;
    uint64_t filter_allocations;
    uint64_t gpu_submissions;
    uint64_t gpu_timed;
    uint64_t gpu_completion_ns;
    bool measure_gpu;
} GraphicsMetrics;
typedef struct {
    uint64_t draw_calls;
    uint64_t batches;
    uint64_t texture_switches;
    uint64_t vertex_uploads;
    uint64_t texture_uploads;
    uint64_t upload_bytes;
} RenderMetrics;

typedef struct {
    size_t pages;
    uint64_t used_pixels;
    uint64_t capacity_pixels;
} AtlasUsage;
typedef struct Input Input;
typedef struct Image Image;
typedef struct Canvas Canvas;
typedef struct Camera Camera;
typedef enum {
    CANVAS_WINDOW_DENSITY, CANVAS_FIXED, CANVAS_RESOLUTION_COUNT,
} CanvasResolution;
typedef struct {
    Image *image;
    Canvas *canvas;
} TextureSource;

typedef struct {
    Vec2 position;
    Vec2 uv;
    float weight;
} TexturePoint;

/* The values are also used in texture_mapping.inc. */
typedef enum {
    TEXTURE_PLAIN = 1, TEXTURE_REPEAT, TEXTURE_NINEPATCH, TEXTURE_WAVE, TEXTURE_DISTORT,
    TEXTURE_DISPLACE, TEXTURE_MODE7, TEXTURE_GRADIENT,
    TEXTURE_PIXELATE, TEXTURE_DISSOLVE, TEXTURE_DITHER, TEXTURE_TONE, TEXTURE_OUTLINE, TEXTURE_BLUR,
    TEXTURE_TRANSITION, TEXTURE_LIGHTMAP, TEXTURE_RIPPLE,
} TextureMode;

/* Transition values are also used in texture_filters.inc. */
typedef enum {
    SCENE_CROSSFADE = 0, SCENE_FADE = 1, SCENE_CIRCLE = 2, SCENE_WIPE = 3,
    SCENE_SLIDE = 4, SCENE_PIXELATE = 5, SCENE_DISSOLVE = 6, SCENE_TRANSITION_COUNT,
} SceneTransition;
typedef enum { SCENE_LEFT, SCENE_RIGHT, SCENE_UP, SCENE_DOWN, SCENE_DIRECTION_COUNT } SceneDirection;

typedef struct {
    TextureMode mode;
    Rect bounds;
    const TexturePoint *points;
    size_t count;
    uint32_t tint;
    bool linear;
    bool map_linear;
    // Keep full precision until the sampled frame or canvas dimensions are known.
    Vec2 repeat_origin;
    float parameters[3][4];
} TextureDraw;

typedef struct {
    int radius;
    Vec2 offset;
    bool shadow;
    uint32_t tint;
    float intensity, threshold, softness;
} BlurOptions;

typedef struct {
    Vec2 center;
    double radius, intensity, falloff, direction, spread, softness, height;
    Canvas *normals;
    LightVisibility *visibility;
    double shadow_radius;
    unsigned shadow_samples;
    uint32_t color;
} LightDraw;

typedef struct {
    Vec2 position;
    Vec2 scale;
    Vec2 origin;
    Rect region;
    double rotation;
    bool distance_field;
    bool glyph;
    bool normal;
    bool flat_normal;
    uint32_t tint;
    bool linear;
    bool has_filter;
    bool has_region;
} SpriteDraw;

typedef struct {
    Rect bounds;
    Vec2 origin;
    double rotation;
    uint32_t tint;
} PatchDraw;

typedef enum { VIEWPORT_FILTER_NEAREST, VIEWPORT_FILTER_LINEAR, VIEWPORT_FILTER_COUNT } ViewportFilter;
typedef struct {
    ViewportMode scale;
    double fps_cap;
    bool vsync;
} WindowPresentation;

typedef struct {
    const char *title;
    int width;
    int height;
    int logical_width;
    int logical_height;
    ViewportMode mode;
    ViewportFilter filter;
    bool has_filter;
    bool hidden;
    bool resizable;
    bool high_dpi;
    bool vsync;
} WindowConfig;

typedef enum {
    MONITOR_CONNECTED, MONITOR_DISCONNECTED, MONITOR_MOVED, MONITOR_ORIENTATION_CHANGED,
    MONITOR_DESKTOP_MODE_CHANGED, MONITOR_MODE_CHANGED, MONITOR_SCALE_CHANGED, MONITOR_USABLE_BOUNDS_CHANGED,
    MONITOR_WINDOW_CHANGED, MONITOR_CHANGE_COUNT,
} MonitorChangeKind;

typedef struct {
    MonitorChangeKind kind;
    uint32_t id;
} MonitorChange;

typedef struct {
    MonitorChange *data;
    size_t count, capacity;
} MonitorChanges;

typedef enum { WINDOW_MODE_WINDOWED, WINDOW_MODE_BORDERLESS, WINDOW_MODE_FULLSCREEN, WINDOW_MODE_COUNT } WindowMode;
typedef enum { WINDOW_MINIMIZE, WINDOW_MAXIMIZE, WINDOW_RESTORE } WindowRequest;
typedef enum {
    WINDOW_FOCUS_GAINED, WINDOW_FOCUS_LOST, WINDOW_RESIZED, WINDOW_PIXEL_SIZE_CHANGED,
    WINDOW_MONITOR_CHANGED, WINDOW_CLOSE_REQUESTED, WINDOW_CHANGE_COUNT,
} WindowChangeKind;

typedef struct {
    WindowChangeKind kind;
    int width, height;
    uint32_t id;
} WindowChange;

typedef struct {
    MonitorChanges monitors;
    struct {
        WindowChange *data;
        size_t count, capacity;
    } window;
} VideoEvents;

bool graphics_start_video(void);
void graphics_stop_video(void);
bool graphics_open(Graphics **graphics, const WindowConfig *config, char *error, size_t capacity);
bool graphics_is_open(const Graphics *graphics);
const char *graphics_close(Graphics *graphics);
void graphics_destroy(Graphics *graphics);
const char *graphics_poll(Graphics *graphics, Input *input, VideoEvents *events, bool *open);
const char *graphics_poll_traced(Graphics *graphics, Input *input, VideoEvents *events, bool *open,
                                 InputTrace *trace, uint64_t now);
const char *graphics_clear(Graphics *graphics, uint32_t color);
double graphics_shape_scale(Graphics *graphics);
const char *graphics_shape_bounds(Graphics *graphics, const Vec2 corners[4], uint32_t color, bool *visible);
// End the current run, optionally starting the next before drawing its first segment.
const char *graphics_trail_run(Graphics *graphics, bool enabled);
const char *graphics_quad(Graphics *graphics, const Vec2 points[4], uint32_t color);
const char *graphics_triangles(Graphics *graphics, const Vec2 *points, size_t count, uint32_t color);
const char *graphics_blit_image(Graphics *graphics, Image *image, const SpriteDraw *options);
const char *graphics_blit_canvas(Graphics *graphics, Canvas *canvas, const SpriteDraw *options);
const char *graphics_set_target(Graphics *graphics, Canvas *canvas);
const char *graphics_set_camera(Graphics *graphics, const Camera *camera);
bool graphics_target_size(Graphics *graphics, Vec2 *size);
bool graphics_target_is(const Graphics *graphics, const Canvas *canvas);
const Canvas *graphics_active_canvas(const Graphics *graphics);
const char *graphics_push_clip(Graphics *graphics, const ClipSpec *spec);
const char *graphics_pop_clip(Graphics *graphics);
const char *graphics_clear_clips(Graphics *graphics);
const char *graphics_set_blend(Graphics *graphics, GpuBlend mode);
GpuBlend graphics_current_blend(Graphics *graphics);
bool graphics_scissor(Graphics *graphics, Rect *bounds);
const char *graphics_set_scissor(Graphics *graphics, const Rect *bounds);
const char *graphics_draw_texture(Graphics *graphics, TextureSource source, TextureSource map, const TextureDraw *options);
const char *graphics_draw_ninepatch(Graphics *graphics, TextureSource source, Ninepatch patch, const PatchDraw *options);
const char *graphics_draw_legacy_ninepatch(Graphics *graphics, TextureSource source, Rect borders, const PatchDraw *options);
Vec2 graphics_source_size(TextureSource source);
bool graphics_target_linear(const Graphics *graphics);
Vec2 graphics_align_to_raster(Graphics *graphics, Vec2 position);
LightVisibility *graphics_visibility(Graphics *graphics);
const char *graphics_draw_light(Graphics *graphics, const LightDraw *light);
const char *graphics_draw_sun(Graphics *graphics, double direction, double elevation,
                              uint32_t color, double intensity, Canvas *normals);
const char *graphics_blur_texture(Graphics *graphics, TextureSource source, Rect bounds, BlurOptions options);
const char *graphics_trail(Graphics *graphics, double retention);
const char *texture_quad(const Vec2 corners[4], bool perspective, TexturePoint points[6]);
const char *graphics_present(Graphics *graphics);
void graphics_metrics(Graphics *graphics, GraphicsMetrics *metrics);
void graphics_render_metrics(Graphics *graphics, RenderMetrics *metrics);
AtlasUsage graphics_atlas_usage(const Graphics *graphics);
const char *graphics_capture(Graphics *graphics, unsigned char *rgba, size_t capacity);
const char *graphics_screenshot(Graphics *graphics, Image **result);
const char *graphics_capture_raster(Graphics *graphics, Image **result);
const char *graphics_icon(Graphics *graphics, const Image *image);
const char *graphics_notify(Graphics *graphics, bool until_focused);
const char *graphics_window_size(Graphics *graphics, bool pixels, Vec2 *size);
const char *graphics_viewport(Graphics *graphics, Viewport *viewport);
const char *graphics_set_viewport(Graphics *graphics, int width, int height, ViewportMode mode);
bool graphics_viewport_filter(const Graphics *graphics, ViewportFilter *filter);
bool graphics_window_presentation(const Graphics *graphics, WindowPresentation *result);
bool graphics_set_viewport_filter(Graphics *graphics, ViewportFilter filter);
const char *graphics_window_to_pixels(Graphics *graphics, Vec2 point, Vec2 *pixels);
const char *graphics_mouse_capture(Graphics *graphics, bool enabled);
const char *graphics_mouse_confine(Graphics *graphics, bool enabled, const Rect *area);
const char *graphics_mouse_relative(Graphics *graphics, bool enabled);
const char *graphics_mouse_warp(Graphics *graphics, Vec2 position);
const char *graphics_cursor(Graphics *graphics, int64_t shape);
const char *graphics_cursor_image(Graphics *graphics, const Image *image, Vec2 hotspot);
const char *graphics_cursor_visible(Graphics *graphics, bool visible);
const char *graphics_text_input(Graphics *graphics, bool enabled, const Rect *area, double caret);
bool graphics_text_active(const Graphics *graphics);
const char *graphics_resize(Graphics *graphics, int width, int height);
const char *graphics_set_title(Graphics *graphics, const char *title);
uint64_t graphics_window_flags(const Graphics *graphics);
bool graphics_window_position(const Graphics *graphics, Vec2 *position);
bool graphics_set_position(Graphics *graphics, Vec2 position);
bool graphics_window_request(Graphics *graphics, WindowRequest request);
bool graphics_window_mode(const Graphics *graphics, WindowMode *mode);
bool graphics_set_mode(Graphics *graphics, WindowMode mode, uint32_t display, int width, int height, float refresh_rate);
bool graphics_defer_close(Graphics *graphics, bool enabled);
const char *graphics_set_fullscreen(Graphics *graphics, bool enabled);
const char *graphics_set_borderless(Graphics *graphics, bool enabled);
const char *graphics_set_vsync(Graphics *graphics, bool enabled);
const char *graphics_set_size_limit(Graphics *graphics, bool maximum, int width, int height);
uint32_t graphics_monitor(const Graphics *graphics);
const char *graphics_set_monitor(Graphics *graphics, uint32_t id);
const char *graphics_mouse(Graphics *graphics, Vec2 *position);
bool graphics_has_mouse_focus(const Graphics *graphics);
const char *graphics_mouse_delta(Graphics *graphics, Vec2 movement, Vec2 *logical);
const char *graphics_set_letterbox(Graphics *graphics, uint32_t color);
const char *graphics_set_fps_cap(Graphics *graphics, double fps);
uint64_t graphics_frame_interval(const Graphics *graphics);
const char *graphics_driver(const Graphics *graphics);
uint64_t graphics_draw_count(const Graphics *graphics);
size_t graphics_atlas_pages(const Graphics *graphics);
uint64_t graphics_atlas_reclaims(const Graphics *graphics);
bool canvas_create(Graphics **graphics, int width, int height, CanvasResolution resolution, ViewportFilter filter, Canvas **result,
                   char *error, size_t capacity);
void canvas_destroy(Canvas *canvas);
void canvas_release_handle(Canvas *canvas);
Vec2 canvas_size(const Canvas *canvas);
const char *canvas_pixel_size(Canvas *canvas, Vec2 *size);
bool canvas_linear(const Canvas *canvas);
const char *canvas_resize(Canvas *canvas, int width, int height);
void canvas_set_filter(Canvas *canvas, ViewportFilter filter);
const char *canvas_to_image(Canvas *canvas, Image **result);

#endif
