#include "image.h"
#include "image_codec.h"
#include "image_gpu.h"
#include "palette.h"
#include "atlas.h"

#include <monocypher.h>
#include <SDL3/SDL_endian.h>
#include <SDL3/SDL_mutex.h>

#if defined(__SSE2__) || (defined(_M_X64) && !defined(_M_ARM64EC))
#include <emmintrin.h>
#define BLIT_IMAGE_SSE2 1
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct ImageBacking {
    ImageCache *cache;
    ImageBacking *previous;
    ImageBacking *next;
    AssetIdle idle;
    uint8_t hash[32];
    uint8_t *pixels;
    GpuImage gpu;
    size_t references;
    int width;
    int height;
};

struct Image {
    ImageBacking *backing;
    int x, y;
    int width;
    int height;
};

bool image_dimensions(int width, int height)
{
    return width > 0 && height > 0 && width <= 16384 && height <= 16384 &&
           (size_t)width * (size_t)height <= 16 * 1024 * 1024;
}

bool image_format(Text extension, ImageFormat *result)
{
    char lower[5];
    if (!extension.length || extension.length >= sizeof lower) {
        return false;
    }
    for (size_t i = 0; i < extension.length; ++i) {
        char letter = extension.data[i];
        lower[i] = letter >= 'A' && letter <= 'Z' ? (char)(letter - 'A' + 'a') : letter;
    }
    Text name = {lower, extension.length};
    if (text_equal(name, text_from_cstr("png"))) {
        *result = IMAGE_PNG;
    } else if (text_equal(name, text_from_cstr("jpg")) || text_equal(name, text_from_cstr("jpeg"))) {
        *result = IMAGE_JPEG;
    } else if (text_equal(name, text_from_cstr("bmp"))) {
        *result = IMAGE_BMP;
    } else if (text_equal(name, text_from_cstr("webp"))) {
        *result = IMAGE_WEBP;
    } else {
        return false;
    }
    return true;
}

static size_t byte_count(int width, int height)
{
    return (size_t)width * (size_t)height * 4;
}

static const char *new_image(int width, int height, uint8_t *pixels, Image **result)
{
    if (!image_dimensions(width, height)) {
        free(pixels);
        return "image dimensions exceed the supported range";
    }
    ImageBacking *backing = calloc(1, sizeof *backing);
    Image *image = malloc(sizeof *image);
    if (!pixels) {
        pixels = malloc(byte_count(width, height));
    }
    if (!backing || !image || !pixels) {
        free(backing);
        free(image);
        free(pixels);
        return "out of memory allocating image pixels";
    }
    backing->references = 1;
    backing->width = width;
    backing->height = height;
    backing->pixels = pixels;
    *image = (Image){.backing = backing, .width = width, .height = height};
    *result = image;
    return NULL;
}

// Only the game thread changes source membership, edits pixels, evicts
// idle entries or touches GPU state. The worker can retain verified hits.
static SDL_Mutex *lock_cache(ImageCache *cache)
{
    return cache ? asset_cache_lock(&cache->lock) : NULL;
}

static void remove_from_cache(ImageBacking *backing)
{
    if (!backing->cache) {
        return;
    }
    if (backing->previous) {
        backing->previous->next = backing->next;
    } else {
        backing->cache->head = backing->next;
    }
    if (backing->next) {
        backing->next->previous = backing->previous;
    }
    backing->cache = NULL;
    backing->previous = NULL;
    backing->next = NULL;
}

static size_t backing_bytes(const ImageBacking *backing)
{
    size_t pixels = byte_count(backing->width, backing->height);
    return sizeof *backing + pixels + (backing->gpu.texture ? pixels : 0);
}

static void destroy_backing(void *context)
{
    ImageBacking *backing = context;
    SDL_Mutex *lock = lock_cache(backing->cache);
    remove_from_cache(backing);
    asset_cache_unlock(lock);
    atlas_forget(&backing->gpu);
    gpu_image_destroy(&backing->gpu);
    free(backing->pixels);
    free(backing);
}

static bool retain_backing(ImageBacking *backing)
{
    SDL_Mutex *lock = lock_cache(backing->cache);
    size_t previous = backing->references;
    if (previous < SIZE_MAX) {
        ++backing->references;
    }
    asset_cache_unlock(lock);
    if (!previous) {
        asset_cache_reactivate(&backing->idle);
    }
    return previous < SIZE_MAX;
}

static void release_backing(ImageBacking *backing)
{
    ImageCache *cache = backing->cache;
    SDL_Mutex *lock = lock_cache(cache);
    bool last = !--backing->references;
    asset_cache_unlock(lock);
    if (last && !(cache && asset_cache_keep(cache->idle, &backing->idle,
                                           backing_bytes(backing), backing, destroy_backing))) {
        destroy_backing(backing);
    }
}

void image_destroy(Image *image)
{
    if (image) {
        release_backing(image->backing);
        free(image);
    }
}

void image_swap_backing(Image *image, Image *replacement)
{
    Image previous = *image;
    *image = *replacement;
    *replacement = previous;
}

size_t image_backing_references(const Image *image)
{
    ImageCache *cache = image->backing->cache;
    SDL_Mutex *lock = lock_cache(cache);
    size_t references = image->backing->references;
    asset_cache_unlock(lock);
    return references;
}

size_t image_backing_bytes(const Image *image)
{
    return backing_bytes(image->backing);
}

const char *image_clone(const Image *image, Image **result)
{
    Image *clone = malloc(sizeof *clone);
    if (!clone) {
        return "out of memory allocating image handle";
    }
    if (!retain_backing(image->backing)) {
        free(clone);
        return "image backing reference limit exceeded";
    }
    *clone = *image;
    *result = clone;
    return NULL;
}

ImageView image_view(const Image *image)
{
    size_t stride = (size_t)image->backing->width * 4;
    return (ImageView){image->backing->pixels + (size_t)image->y * stride + (size_t)image->x * 4,
                       stride, image->width, image->height};
}

Rect image_alpha_bounds(const Image *image)
{
    ImageView view = image_view(image);
    int left = view.width, top = view.height, right = -1, bottom = -1;
    for (int y = 0; y < view.height; ++y) {
        const uint8_t *alpha = view.pixels + (size_t)y * view.stride + 3;
        int first = 0;
        while (first < view.width && !alpha[(size_t)first * 4]) ++first;
        if (first == view.width) continue;
        int last = view.width - 1;
        while (last > right && !alpha[(size_t)last * 4]) --last;
        if (first < left) left = first;
        if (last > right) right = last;
        if (y < top) top = y;
        bottom = y;
    }
    return right < 0 ? (Rect){0} : (Rect){left, top, right - left + 1, bottom - top + 1};
}

static int clamp_pixel(int coordinate, int size)
{
    return coordinate < 0 ? 0 : coordinate < size ? coordinate : size - 1;
}

static void premultiply_pixel(uint8_t *output, const uint8_t *input)
{
    unsigned alpha = input[3];
    if (alpha == 255) {
        memcpy(output, input, 4);
    } else {
        output[0] = (uint8_t)((input[0] * alpha + 127) / 255);
        output[1] = (uint8_t)((input[1] * alpha + 127) / 255);
        output[2] = (uint8_t)((input[2] * alpha + 127) / 255);
        output[3] = (uint8_t)alpha;
    }
}

#ifdef BLIT_IMAGE_SSE2
static __m128i premultiply_two(__m128i pixels)
{
    __m128i alpha = _mm_shufflehi_epi16(_mm_shufflelo_epi16(pixels, 255), 255);
    // Multiplying 255 by the original alpha preserves the alpha lanes.
    pixels = _mm_or_si128(pixels, _mm_set_epi16(255, 0, 0, 0, 255, 0, 0, 0));
    __m128i biased = _mm_add_epi16(_mm_mullo_epi16(pixels, alpha), _mm_set1_epi16(128));
    // The high half of (product + 128) * 257 equals (product + 127) / 255.
    return _mm_mulhi_epu16(biased, _mm_set1_epi16(257));
}
#else
// In each 16-bit lane, round (channel * alpha) / 255 to nearest.
// The biased product is at most 65153, so lanes never carry into each other.
static uint32_t premultiply_pair(uint32_t channels, uint32_t alpha)
{
    uint32_t product = (channels & 0x00ff00ffu) * alpha + 0x00800080u;
    return ((product + ((product >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu;
}
#endif

static void premultiply_row(uint8_t *output, const uint8_t *input, int width)
{
#ifdef BLIT_IMAGE_SSE2
    int x = 0;
    for (; x + 4 <= width; x += 4) {
        __m128i pixels;
        memcpy(&pixels, input + 4 * x, sizeof pixels);
        __m128i low = premultiply_two(_mm_unpacklo_epi8(pixels, _mm_setzero_si128()));
        __m128i high = premultiply_two(_mm_unpackhi_epi8(pixels, _mm_setzero_si128()));
        pixels = _mm_packus_epi16(low, high);
        memcpy(output + 4 * x, &pixels, sizeof pixels);
    }
    for (; x < width; ++x) {
        premultiply_pixel(output + 4 * x, input + 4 * x);
    }
#else
    for (int x = 0; x < width; ++x) {
        uint32_t pixel;
        memcpy(&pixel, input + 4 * x, sizeof pixel);
        pixel = SDL_Swap32LE(pixel);
        uint32_t alpha = pixel >> 24;
        uint32_t rb = premultiply_pair(pixel, alpha);
        uint32_t g = premultiply_pair((pixel >> 8) & 255, alpha);
        pixel = SDL_Swap32LE(rb | (g << 8) | (alpha << 24));
        memcpy(output + 4 * x, &pixel, sizeof pixel);
    }
#endif
}

void image_copy_premultiplied(uint8_t *destination, size_t pitch, ImageView view, int padding, bool rotated)
{
    if (!rotated && view.width >= 4) {
        for (int y = -padding; y < view.height + padding; ++y) {
            int v = clamp_pixel(y, view.height);
            const uint8_t *row = view.pixels + (size_t)v * view.stride;
            uint8_t *output = destination + (size_t)(y + padding) * pitch;
            premultiply_row(output + 4 * padding, row, view.width);
            // Do not read back the transfer buffer to extend atlas edges.
            for (int x = 0; x < padding; ++x) {
                premultiply_pixel(output + 4 * x, row);
                premultiply_pixel(output + 4 * (padding + view.width + x), row + 4 * (view.width - 1));
            }
        }
        return;
    }

    int width = rotated ? view.height : view.width;
    int height = rotated ? view.width : view.height;
    for (int y = -padding; y < height + padding; ++y) {
        int v = clamp_pixel(y, height);
        uint8_t *output = destination + (size_t)(y + padding) * pitch;
        for (int x = -padding; x < width + padding; ++x, output += 4) {
            int u = clamp_pixel(x, width);
            int column = rotated ? v : u;
            int row = rotated ? view.height - u - 1 : v;
            const uint8_t *input = view.pixels + (size_t)row * view.stride + (size_t)column * 4;
            premultiply_pixel(output, input);
        }
    }
}

GpuImage *image_gpu_view(Image *image, ImageView *backing, int *x, int *y)
{
    ImageBacking *storage = image->backing;
    *backing = (ImageView){storage->pixels, (size_t)storage->width * 4, storage->width, storage->height};
    *x = image->x;
    *y = image->y;
    return &storage->gpu;
}

static void copy_rows(uint8_t *dest, ImageView view)
{
    size_t width = (size_t)view.width * 4;
    for (int y = 0; y < view.height; ++y) {
        memcpy(dest + (size_t)y * width, view.pixels + (size_t)y * view.stride, width);
    }
}

const char *image_copy_pixels(const Image *image, FileBytes *result)
{
    size_t size = byte_count(image->width, image->height);
    uint8_t *bytes = malloc(size);
    if (!bytes) {
        return "out of memory copying image pixels";
    }
    copy_rows(bytes, image_view(image));
    *result = (FileBytes){bytes, size, size};
    return NULL;
}

// Keep matching sheets shared. A masked copy keeps the source's GPU
// placement policy, including dedicated textures for edited images.
const char *image_clone_with_alpha(const Image *image, const Image *source, Image **result)
{
    ImageView src = image_view(image), mask = image_view(source);
    if (src.width != mask.width || src.height != mask.height) {
        return "image dimensions must match when copying alpha";
    }
    FileBytes pixels = {0};
    for (int y = 0; y < src.height; ++y) {
        const uint8_t *a = src.pixels + (size_t)y * src.stride;
        const uint8_t *b = mask.pixels + (size_t)y * mask.stride;
        for (int x = 3; x < src.width * 4; x += 4) {
            if (a[x] == b[x]) continue;
            if (!pixels.data) {
                const char *failure = image_copy_pixels(image, &pixels);
                if (failure) return failure;
            }
            pixels.data[(size_t)y * (size_t)src.width * 4 + (size_t)x] = b[x];
        }
    }
    if (!pixels.data) return image_clone(image, result);
    const char *failure = image_take_pixels(src.width, src.height, pixels.data, result);
    if (!failure) (*result)->backing->gpu.dynamic = image->backing->gpu.dynamic;
    return failure;
}

static const char *prepare_edit(Image *image)
{
    ImageBacking *backing = image->backing;
    SDL_Mutex *lock = lock_cache(backing->cache);
    bool in_place = backing->references == 1 && image->width == backing->width && image->height == backing->height;
    if (in_place) {
        remove_from_cache(backing);
    }
    asset_cache_unlock(lock);
    if (in_place) {
        atlas_forget(&backing->gpu);
        backing->gpu.dirty = true;
        backing->gpu.dynamic = true;
        return NULL;
    }
    Image *detached;
    const char *failure = new_image(image->width, image->height, NULL, &detached);
    if (failure) {
        return failure;
    }
    copy_rows(detached->backing->pixels, image_view(image));
    detached->backing->gpu.dynamic = true;
    *image = *detached;
    free(detached);
    release_backing(backing);
    return NULL;
}

static uint32_t pixel_color(const uint8_t *pixel)
{
    return (uint32_t)pixel[0] << 24 | (uint32_t)pixel[1] << 16 | (uint32_t)pixel[2] << 8 | pixel[3];
}

static void store_color(uint8_t *pixel, uint32_t color)
{
    pixel[0] = (uint8_t)(color >> 24);
    pixel[1] = (uint8_t)(color >> 16);
    pixel[2] = (uint8_t)(color >> 8);
    pixel[3] = (uint8_t)color;
}

static void fill_pixels(Image *image, uint32_t color)
{
    size_t length = byte_count(image->width, image->height);
    for (size_t offset = 0; offset < length; offset += 4) {
        store_color(image->backing->pixels + offset, color);
    }
}

const char *image_create(int width, int height, uint32_t color, Image **result)
{
    const char *failure = new_image(width, height, NULL, result);
    if (!failure) {
        fill_pixels(*result, color);
    }
    return failure;
}

const char *image_from_pixels(int width, int height, const uint8_t *pixels, size_t length, Image **result)
{
    if (!image_dimensions(width, height) || length != byte_count(width, height) || !pixels) {
        return "image dimensions and RGBA byte count do not match";
    }
    const char *failure = new_image(width, height, NULL, result);
    if (!failure) {
        memcpy((*result)->backing->pixels, pixels, length);
    }
    return failure;
}

const char *image_take_pixels(int width, int height, uint8_t *pixels, Image **result)
{
    return new_image(width, height, pixels, result);
}

static ImageBacking *find_image(ImageCache *cache, const uint8_t hash[32])
{
    for (ImageBacking *backing = cache->head; backing; backing = backing->next) {
        if (!memcmp(hash, backing->hash, sizeof backing->hash)) {
            return backing;
        }
    }
    return NULL;
}

// Claim an idle entry only while it is still linked and unexpired.
// The batch lock covers lookup, removal from the idle list and publication.
const char *image_preload_cached(ImageCache *cache, const uint8_t hash[32], size_t available,
                               size_t *bytes, Image **result)
{
    *bytes = 0;
    *result = NULL;
    const char *error = NULL;
    ImageBacking *backing = find_image(cache, hash);
    if (backing && backing->references < SIZE_MAX &&
        (backing->references || asset_cache_reusable(cache->idle, &backing->idle))) {
        *bytes = byte_count(backing->width, backing->height);
        if (*bytes <= available) {
            Image *image = malloc(sizeof *image);
            if (image) {
                // The same lock still protects the capacity check above.
                retain_backing(backing);
                *image = (Image){.backing = backing, .width = backing->width, .height = backing->height};
                *result = image;
            } else {
                error = "out of memory allocating image handle";
            }
        }
    }
    return error;
}

static void remember_image(ImageCache *cache, ImageBacking *backing, const uint8_t hash[32])
{
    SDL_Mutex *lock = lock_cache(cache);
    memcpy(backing->hash, hash, sizeof backing->hash);
    backing->cache = cache;
    backing->next = cache->head;
    if (cache->head) {
        cache->head->previous = backing;
    }
    cache->head = backing;
    asset_cache_unlock(lock);
}

void image_publish_preloaded(ImageCache *cache, Image *image, const uint8_t hash[32])
{
    asset_cache_collect_now(cache->idle);
    if (image->backing->cache == cache) {
        return;
    }
    ImageBacking *shared = find_image(cache, hash);
    if (shared && retain_backing(shared)) {
        release_backing(image->backing);
        image->backing = shared;
    } else {
        remember_image(cache, image->backing, hash);
    }
}

const char *image_decode(FileBytes encoded, struct SDL_AtomicInt *canceled, Image **result)
{
    int width, height;
    uint8_t *decoded = NULL;
    const char *failure = image_decode_rgba(encoded, canceled, &width, &height, &decoded);
    return failure ? failure : new_image(width, height, decoded, result);
}

const char *image_load(ImageCache *cache, FileBytes encoded, Image **result)
{
    if (!encoded.count || encoded.count > IMAGE_FILE_LIMIT) {
        return "image input is empty or exceeds the encoded size limit";
    }
    uint8_t hash[32];
    if (cache) {
        crypto_blake2b(hash, sizeof hash, encoded.data, encoded.count);
        asset_cache_collect_now(cache->idle);
        ImageBacking *backing = find_image(cache, hash);
        if (backing) {
            const Image shared = {.backing = backing, .width = backing->width, .height = backing->height};
            return image_clone(&shared, result);
        }
    }
    const char *failure = image_decode(encoded, NULL, result);
    if (!failure && cache) {
        remember_image(cache, (*result)->backing, hash);
    }
    return failure;
}

const char *image_encode(const Image *image, ImageFormat format, int quality, bool lossless, FileBytes *result)
{
    if (quality < 1 || quality > 100) {
        return "image quality must be within 1..100";
    }
    ImageView view = image_view(image);
    FileBytes compact = {0};
    if ((format == IMAGE_JPEG || format == IMAGE_BMP) && view.stride != (size_t)view.width * 4) {
        const char *failure = image_copy_pixels(image, &compact);
        if (failure) {
            return failure;
        }
        view.pixels = compact.data;
        view.stride = (size_t)view.width * 4;
    }
    const char *failure = image_encode_rgba(view, format, quality, lossless, result);
    free(compact.data);
    return failure;
}

static bool has_pixel(const Image *image, int x, int y)
{
    return x >= 0 && y >= 0 && x < image->width && y < image->height;
}

const char *image_get_pixel(const Image *image, int x, int y, uint32_t *color)
{
    if (!has_pixel(image, x, y)) {
        return "image pixel is out of bounds";
    }
    ImageView view = image_view(image);
    *color = pixel_color(view.pixels + (size_t)y * view.stride + (size_t)x * 4);
    return NULL;
}

const char *image_set_pixel(Image *image, int x, int y, uint32_t color)
{
    uint32_t prior;
    const char *failure = image_get_pixel(image, x, y, &prior);
    if (failure || prior == color) {
        return failure;
    }
    failure = prepare_edit(image);
    if (!failure) {
        store_color(image->backing->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4, color);
    }
    return failure;
}

const char *image_fill(Image *image, uint32_t color)
{
    const char *failure = prepare_edit(image);
    if (!failure) {
        fill_pixels(image, color);
    }
    return failure;
}

static void flood_neighbor(uint8_t *pixels, uint32_t position, uint32_t prior, uint32_t color,
                           uint32_t *queue, size_t *count)
{
    uint8_t *pixel = pixels + (size_t)position * 4;
    if (pixel_color(pixel) == prior) {
        store_color(pixel, color);
        queue[(*count)++] = position;
    }
}

const char *image_flood_fill(Image *image, int x, int y, uint32_t color, size_t *count)
{
    uint32_t prior;
    *count = 0;
    const char *failure = image_get_pixel(image, x, y, &prior);
    if (failure || prior == color) {
        return failure;
    }
    uint32_t width = (uint32_t)image->width;
    uint32_t limit = width * (uint32_t)image->height;
    uint32_t *queue = malloc((size_t)limit * sizeof *queue);
    if (!queue) {
        return "out of memory allocating flood-fill queue";
    }
    failure = prepare_edit(image);
    if (!failure) {
        uint8_t *pixels = image->backing->pixels;
        flood_neighbor(pixels, (uint32_t)y * width + (uint32_t)x, prior, color, queue, count);
        for (size_t i = 0; i < *count; ++i) {
            uint32_t position = queue[i], column = position % width;
            if (column > 0) {
                flood_neighbor(pixels, position - 1, prior, color, queue, count);
            }
            if (column + 1 < width) {
                flood_neighbor(pixels, position + 1, prior, color, queue, count);
            }
            if (position >= width) {
                flood_neighbor(pixels, position - width, prior, color, queue, count);
            }
            if (position + width < limit) {
                flood_neighbor(pixels, position + width, prior, color, queue, count);
            }
        }
    }
    free(queue);
    return failure;
}

const char *image_replace_color(Image *image, uint32_t from, uint32_t to, size_t *count)
{
    *count = 0;
    if (from == to) {
        return NULL;
    }
    const char *failure = prepare_edit(image);
    if (failure) {
        return failure;
    }
    uint8_t *pixels = image->backing->pixels;
    size_t length = byte_count(image->width, image->height);
    for (size_t i = 0; i < length; i += 4) {
        if (pixel_color(pixels + i) == from) {
            store_color(pixels + i, to);
            ++*count;
        }
    }
    return NULL;
}

static bool within_image(const Image *image, int x, int y, int width, int height)
{
    return has_pixel(image, x, y) && width > 0 && height > 0 &&
           width <= image->width - x && height <= image->height - y;
}

static Image subimage(const Image *source, int x, int y, int width, int height)
{
    return (Image){source->backing, source->x + x, source->y + y, width, height};
}

const char *image_slice(const Image *source, int x, int y, int width, int height, Image **result)
{
    if (!within_image(source, x, y, width, height)) {
        return "image slice is outside the source bounds";
    }
    Image slice = subimage(source, x, y, width, height);
    return image_clone(&slice, result);
}

const char *image_crop(const Image *source, int x, int y, int width, int height, Image **result)
{
    if (!within_image(source, x, y, width, height)) {
        return "image crop is outside the source bounds";
    }
    const char *failure = new_image(width, height, NULL, result);
    if (!failure) {
        Image crop = subimage(source, x, y, width, height);
        copy_rows((*result)->backing->pixels, image_view(&crop));
    }
    return failure;
}

static const uint8_t *pixel_at(ImageView image, int x, int y, bool clamp)
{
    static const uint8_t transparent[4] = {0};
    if (clamp) {
        x = x < 0 ? 0 : x >= image.width ? image.width - 1 : x;
        y = y < 0 ? 0 : y >= image.height ? image.height - 1 : y;
    } else if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
        return transparent;
    }
    return image.pixels + (size_t)y * image.stride + (size_t)x * 4;
}

static void sample_image(ImageView image, double x, double y, bool linear, bool clamp, uint8_t *output)
{
    if (!linear) {
        memcpy(output, pixel_at(image, (int)floor(x + 0.5), (int)floor(y + 0.5), clamp), 4);
        return;
    }
    int ix = (int)floor(x), iy = (int)floor(y);
    double fx = x - ix, fy = y - iy;
    const uint8_t *samples[] = {
        pixel_at(image, ix, iy, clamp), pixel_at(image, ix + 1, iy, clamp),
        pixel_at(image, ix, iy + 1, clamp), pixel_at(image, ix + 1, iy + 1, clamp),
    };
    double weights[] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    double alpha = 0, channels[] = {0, 0, 0};
    for (size_t i = 0; i < 4; ++i) {
        double weight = weights[i] * samples[i][3];
        alpha += weight;
        for (size_t j = 0; j < 3; ++j) {
            channels[j] += samples[i][j] * weight;
        }
    }
    output[3] = (uint8_t)lround(alpha);
    for (size_t j = 0; j < 3; ++j) {
        output[j] = output[3] ? (uint8_t)lround(channels[j] / alpha) : 0;
    }
}

const char *image_resize(const Image *source, int width, int height, bool linear, Image **result)
{
    const char *failure = new_image(width, height, NULL, result);
    if (failure) {
        return failure;
    }
    ImageView view = image_view(source);
    double x_scale = (double)view.width / width, y_scale = (double)view.height / height;
    uint8_t *out = (*result)->backing->pixels;
    for (int y = 0; y < height; ++y) {
        double sample_y = (y + 0.5) * y_scale - 0.5;
        for (int x = 0; x < width; ++x, out += 4) {
            sample_image(view, (x + 0.5) * x_scale - 0.5, sample_y, linear, true, out);
        }
    }
    return NULL;
}

const char *image_rotate(const Image *source, double degrees, bool linear, Image **result)
{
    if (!isfinite(degrees)) {
        return "image rotation requires a finite number of degrees";
    }
    double angle = fmod(degrees, 360);
    if (angle < 0) {
        angle += 360;
    }
    double cosine, sine;
    if (fmod(angle, 90) == 0) {
        static const double cosines[] = {1, 0, -1, 0};
        static const double sines[] = {0, 1, 0, -1};
        unsigned quarter = (unsigned)(angle / 90) % 4;
        cosine = cosines[quarter];
        sine = sines[quarter];
        linear = false;
    } else {
        double radians = angle * (3.14159265358979323846 / 180);
        cosine = cos(radians);
        sine = sin(radians);
    }
    ImageView view = image_view(source);
    int width = (int)ceil(fabs(cosine) * view.width + fabs(sine) * view.height);
    int height = (int)ceil(fabs(sine) * view.width + fabs(cosine) * view.height);
    const char *failure = new_image(width, height, NULL, result);
    if (failure) {
        return failure;
    }
    uint8_t *out = (*result)->backing->pixels;
    for (int y = 0; y < height; ++y) {
        double dy = y - (height - 1) * 0.5;
        for (int x = 0; x < width; ++x, out += 4) {
            double dx = x - (width - 1) * 0.5;
            double sx = dx * cosine + dy * sine + (view.width - 1) * 0.5;
            double sy = dy * cosine - dx * sine + (view.height - 1) * 0.5;
            sample_image(view, sx, sy, linear, false, out);
        }
    }
    return NULL;
}

const char *image_flip(const Image *source, bool horizontal, bool vertical, Image **result)
{
    ImageView view = image_view(source);
    const char *failure = new_image(view.width, view.height, NULL, result);
    if (failure) {
        return failure;
    }
    uint8_t *out = (*result)->backing->pixels;
    for (int y = 0; y < view.height; ++y) {
        int row = vertical ? view.height - y - 1 : y;
        for (int x = 0; x < view.width; ++x, out += 4) {
            int column = horizontal ? view.width - x - 1 : x;
            memcpy(out, pixel_at(view, column, row, false), 4);
        }
    }
    return NULL;
}

const char *image_palette_scan(const Image *source, size_t limit, uint32_t **colors, size_t *count, bool *truncated)
{
    *truncated = false;
    if (!limit || limit > 65536) {
        return "palette color limit must be within 1..65536";
    }
    ImageView view = image_view(source);
    size_t pixels = (size_t)view.width * (size_t)view.height;
    size_t largest = pixels < limit ? pixels : limit;
    unsigned bits = 1;
    while ((1u << bits) < largest * 2) {
        ++bits;
    }
    size_t capacity = 1u << bits;
    uint32_t *entries = malloc(largest * sizeof *entries);
    uint32_t *table = calloc(capacity, sizeof *table);
    if (!entries || !table) {
        free(entries);
        free(table);
        return "out of memory scanning image palette";
    }
    size_t used = 0;
    for (int y = 0; y < view.height; ++y) {
        const uint8_t *pixel = view.pixels + (size_t)y * view.stride;
        for (int x = 0; x < view.width; ++x, pixel += 4) {
            uint32_t color = pixel_color(pixel);
            size_t slot = palette_slot(color, bits);
            while (table[slot] && entries[table[slot] - 1] != color) {
                slot = (slot + 1) & (capacity - 1);
            }
            if (!table[slot]) {
                if (used == largest) {
                    free(entries);
                    free(table);
                    *colors = NULL;
                    *count = 0;
                    *truncated = true;
                    return NULL;
                }
                entries[used++] = color;
                table[slot] = (uint32_t)used;
            }
        }
    }
    free(table);
    *colors = entries;
    *count = used;
    return NULL;
}

const char *image_palette(const Image *source, size_t limit, uint32_t **colors, size_t *count)
{
    bool truncated;
    const char *failure = image_palette_scan(source, limit, colors, count, &truncated);
    return truncated ? "image has more colors than the palette limit" : failure;
}

static void distance_line(uint32_t *field, int count, size_t stride, uint32_t *values, int *sites, double *limits)
{
    int last = -1;
    for (int i = 0; i < count; ++i) {
        values[i] = field[(size_t)i * stride];
        if (values[i] == UINT32_MAX) {
            continue;
        }
        double boundary = -INFINITY;
        while (last >= 0) {
            int prior = sites[last];
            boundary = ((double)values[i] + (double)i * i - values[prior] - (double)prior * prior) /
                       (2.0 * (i - prior));
            if (boundary > limits[last]) {
                break;
            }
            --last;
        }
        ++last;
        sites[last] = i;
        limits[last] = last ? boundary : -INFINITY;
    }
    if (last < 0) {
        return;
    }
    int nearest = 0;
    for (int i = 0; i < count; ++i) {
        while (nearest < last && limits[nearest + 1] < i) {
            ++nearest;
        }
        int difference = i - sites[nearest];
        field[(size_t)i * stride] = values[sites[nearest]] + (uint32_t)(difference * difference);
    }
}

const char *image_outline_mask(const Image *source, double radius, bool hard_edge, Image **result, int *padding)
{
    if (!(radius > 0 && radius <= 8191)) {
        return "image outline radius exceeds the supported range";
    }
    ImageView view = image_view(source);
    int pad = (int)ceil(radius + (hard_edge ? 0 : 0.5));
    int width = view.width + pad * 2;
    int height = view.height + pad * 2;
    if (!image_dimensions(width, height)) {
        return "image outline exceeds the supported dimensions";
    }
    size_t cells = (size_t)width * (size_t)height;
    size_t span = (size_t)(width > height ? width : height);
    uint32_t *field = malloc(cells * sizeof *field);
    uint32_t *values = malloc(span * sizeof *values);
    int *sites = malloc(span * sizeof *sites);
    double *limits = malloc(span * sizeof *limits);
    const char *failure = "out of memory creating image outline";
    if (!field || !values || !sites || !limits) {
        goto done;
    }
    failure = new_image(width, height, NULL, result);
    if (failure) {
        goto done;
    }
    for (size_t i = 0; i < cells; ++i) {
        field[i] = UINT32_MAX;
    }
    for (int y = 0; y < view.height; ++y) {
        for (int x = 0; x < view.width; ++x) {
            if (view.pixels[(size_t)y * view.stride + (size_t)x * 4 + 3]) {
                field[(size_t)(y + pad) * (size_t)width + (size_t)(x + pad)] = 0;
            }
        }
    }
    for (int y = 0; y < height; ++y) {
        distance_line(field + (size_t)y * (size_t)width, width, 1, values, sites, limits);
    }
    for (int x = 0; x < width; ++x) {
        distance_line(field + x, height, (size_t)width, values, sites, limits);
    }
    if (hard_edge) {
        double radius_squared = radius * radius;
        for (size_t i = 0; i < cells; ++i) {
            uint32_t alpha = field[i] <= radius_squared ? 255 : 0;
            store_color((*result)->backing->pixels + i * 4, UINT32_C(0xffffff00) | alpha);
        }
    } else {
        for (size_t i = 0; i < cells; ++i) {
            double coverage = fmax(0, fmin(1, radius + 0.5 - sqrt(field[i])));
            store_color((*result)->backing->pixels + i * 4, UINT32_C(0xffffff00) | (uint32_t)lround(coverage * 255));
        }
    }
    *padding = pad;

done:
    free(limits);
    free(sites);
    free(values);
    free(field);
    return failure;
}
