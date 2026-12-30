#ifndef BLIT_IMAGE_H
#define BLIT_IMAGE_H

#include "asset_cache.h"
#include "file_system.h"
#include "value.h"

enum { IMAGE_FILE_LIMIT = 128 * 1024 * 1024 };

typedef enum {
    IMAGE_PNG, IMAGE_JPEG, IMAGE_BMP, IMAGE_WEBP, IMAGE_FORMAT_COUNT,
} ImageFormat;

typedef struct Image Image;
typedef struct ImageBacking ImageBacking;

typedef struct {
    ImageBacking *head;
    AssetCacheLock lock;
    AssetCache *idle;
} ImageCache;

typedef struct {
    const uint8_t *pixels;
    size_t stride;
    int width;
    int height;
} ImageView;

bool image_dimensions(int width, int height);
bool image_format(Text extension, ImageFormat *result);
const char *image_create(int width, int height, uint32_t color, Image **result);
const char *image_from_pixels(int width, int height, const uint8_t *pixels, size_t length, Image **result);
const char *image_take_pixels(int width, int height, uint8_t *pixels, Image **result);
struct SDL_AtomicInt;
const char *image_decode(FileBytes encoded, struct SDL_AtomicInt *canceled, Image **result);
const char *image_load(ImageCache *cache, FileBytes encoded, Image **result);
// Requires the publishing batch lock or single-threaded execution.
const char *image_preload_cached(ImageCache *cache, const uint8_t hash[32], size_t available,
                               size_t *bytes, Image **result);
void image_publish_preloaded(ImageCache *cache, Image *image, const uint8_t hash[32]);
const char *image_encode(const Image *image, ImageFormat format, int quality, bool lossless, FileBytes *result);
const char *image_clone(const Image *image, Image **result);
void image_destroy(Image *image);
void image_swap_backing(Image *image, Image *replacement);
size_t image_backing_references(const Image *image);
size_t image_backing_bytes(const Image *image);
ImageView image_view(const Image *image);
Rect image_alpha_bounds(const Image *image);
void image_copy_premultiplied(uint8_t *destination, size_t pitch, ImageView view, int padding, bool rotated);
const char *image_clone_with_alpha(const Image *image, const Image *source, Image **result);
const char *image_copy_pixels(const Image *image, FileBytes *result);
const char *image_get_pixel(const Image *image, int x, int y, uint32_t *color);
const char *image_set_pixel(Image *image, int x, int y, uint32_t color);
const char *image_fill(Image *image, uint32_t color);
const char *image_flood_fill(Image *image, int x, int y, uint32_t color, size_t *count);
const char *image_replace_color(Image *image, uint32_t from, uint32_t to, size_t *count);
const char *image_slice(const Image *source, int x, int y, int width, int height, Image **result);
const char *image_crop(const Image *source, int x, int y, int width, int height, Image **result);
const char *image_resize(const Image *source, int width, int height, bool linear, Image **result);
const char *image_rotate(const Image *source, double degrees, bool linear, Image **result);
const char *image_flip(const Image *source, bool horizontal, bool vertical, Image **result);
const char *image_palette(const Image *source, size_t limit, uint32_t **colors, size_t *count);
const char *image_palette_scan(const Image *source, size_t limit, uint32_t **colors, size_t *count, bool *truncated);
const char *image_outline_mask(const Image *source, double radius, bool hard_edge, Image **result, int *padding);

#endif
