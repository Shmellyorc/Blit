#include "image_codec.h"

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_endian.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

bool blit_image_decode_canceled(void);

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_MAX_DIMENSIONS 16384
#include <blit_stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

#include <webp/decode.h>
#include <webp/encode.h>
#include <plutosvg.h>

// The generated raster and SVG decoders share the current thread's flag.
// The worker pins it until decoding returns, including cancellation cleanup.
static STBI_THREAD_LOCAL SDL_AtomicInt *decode_canceled;

bool blit_image_decode_canceled(void)
{
    return decode_canceled && SDL_GetAtomicInt(decode_canceled);
}

static bool webp_signature(FileBytes encoded)
{
    return encoded.count >= 12 && !memcmp(encoded.data, "RIFF", 4) && !memcmp(encoded.data + 8, "WEBP", 4);
}

static uint32_t little_word(const uint8_t *p)
{
    uint32_t value;
    memcpy(&value, p, sizeof value);
    return SDL_Swap32LE(value);
}

// Use the same header parser as the pixel decoder. Its byte reader pads EOF
// with zeroes, so prove the entire padded raster fits before allocating it.
static const char *bmp_info(FileBytes encoded, int *width, int *height)
{
    if (encoded.count < 18) return "truncated BMP header";
    uint32_t header = little_word(encoded.data + 14);
    if (header != 12 && header != 40 && header != 56 && header != 108 && header != 124) {
        return "unsupported BMP header";
    }
    if (encoded.count < 14 + header) return "truncated BMP header";
    uint32_t compression = header == 12 ? 0 : little_word(encoded.data + 30);
    if (compression != 0 && compression != 3) {
        return "unsupported BMP compression";
    }

    stbi__context input;
    stbi__start_mem(&input, encoded.data, (int)encoded.count);
    stbi__bmp_data info = {0};
    if (!stbi__bmp_parse_header(&input, &info)) return "invalid BMP header";
    if (!input.img_x || input.img_x > INT32_MAX || !input.img_y) return "invalid BMP dimensions";
    if (input.img_y > INT32_MAX || !image_dimensions((int)input.img_x, (int)input.img_y)) {
        return "decoded image exceeds its dimension or pixel limit";
    }
    int bits = info.bpp;
    if ((bits != 1 && bits != 4 && bits != 8 && bits != 16 && bits != 24 && bits != 32) ||
        (header == 12 && (bits == 16 || bits == 32))) {
        return "unsupported BMP bit depth";
    }

    size_t start = (size_t)info.extra_read + header;
    size_t offset = (size_t)info.offset;
    if (offset < start || offset > encoded.count) return "invalid BMP pixel offset";
    if (bits < 16) {
        size_t available = (offset - start) / (header == 12 ? 3u : 4u);
        if (!available || info.blit_colors > available || info.blit_colors > (1u << bits)) {
            return "invalid BMP palette";
        }
    } else {
        if (offset - start > 1024) return "unsupported BMP pixel offset";
        if (bits != 24) {
            uint32_t masks[] = {info.mr, info.mg, info.mb, info.ma};
            uint32_t used = 0;
            for (int i = 0; i < 4; ++i) {
                uint32_t mask = masks[i];
                if (!mask && i == 3) break;
                uint32_t low = mask & (0u - mask);
                if (!mask || (mask & used) || (mask & (mask + low)) || (bits == 16 && mask > 0xffff)) {
                    return "invalid BMP channel masks";
                }
                if (stbi__bitcount(mask) > 8) return "unsupported BMP channel masks";
                used |= mask;
            }
        }
    }
    // The dimension and depth limits bound this calculation on 32-bit targets.
    size_t stride = (((size_t)input.img_x * (size_t)bits + 31) / 32) * 4;
    if (input.img_y > (encoded.count - offset) / stride) return "truncated BMP pixel data";
    size_t raster = stride * input.img_y;
    size_t size = little_word(encoded.data + 2);
    if (!size) size = encoded.count;
    if (size < offset + raster || size > encoded.count) return "invalid BMP file size";
    size_t declared = header == 12 ? 0 : little_word(encoded.data + 34);
    if (declared && (declared < raster || declared > size - offset)) return "invalid BMP image size";

    // V5 profiles use offsets from the DIB header, not the file start.
    // A profile following a short raster must never supply missing pixels.
    if (header == 124) {
        uint32_t space = little_word(encoded.data + 70);
        if (space == 0x4d424544 || space == 0x4c494e4b) { // PROFILE_EMBEDDED or PROFILE_LINKED
            size_t profile = little_word(encoded.data + 126);
            size_t length = little_word(encoded.data + 130);
            size_t colors = info.blit_colors;
            if (!colors && bits < 16) colors = (size_t)1 << bits;
            if (profile < header || profile > size - 14 || colors > (profile - header) / 4 ||
                !length || length > size - 14 - profile ||
                (profile + 14 < offset + raster && profile + 14 + length > offset)) {
                return "invalid BMP color profile range";
            }
        }
    }
    *width = (int)input.img_x;
    *height = (int)input.img_y;
    return NULL;
}

#ifndef __EMSCRIPTEN__
// WebPIUpdate can finish the pixels before it sees a truncated RIFF.
// Only split complete containers. Let the normal decoder handle other layouts.
static size_t webp_step(FileBytes encoded, size_t *start, size_t *end)
{
    if (little_word(encoded.data + 4) != encoded.count - 8) {
        return 0;
    }
    for (size_t offset = 12; offset <= encoded.count - 8;) {
        const uint8_t *chunk = encoded.data + offset;
        size_t size = little_word(chunk + 4);
        offset += 8;
        if (size > encoded.count - offset) {
            return 0;
        }
        *end = offset + size;
        if (!memcmp(chunk, "VP8L", 4)) {
            // Lossless decoding can replay header and transform work on
            // partial input. Use fewer updates than for lossy blocks.
            *start = offset;
            return (size + 15) / 16;
        }
        if (!memcmp(chunk, "VP8 ", 4) && size >= 10) {
            // Split the compressed rows. The alpha channel and first VP8
            // partition can occupy almost the entire file on a flat sprite.
            size_t header = 10 + ((little_word(encoded.data + offset) & 0xffffffu) >> 5);
            if (header >= size) {
                return 0;
            }
            *start = offset + header;
            return (size - header + 63) / 64;
        }
        offset += size + (size & 1);
    }
    return 0;
}
#endif

static bool decode_webp(FileBytes encoded, SDL_AtomicInt *canceled, uint8_t *pixels, size_t length, int stride)
{
    if (canceled && SDL_GetAtomicInt(canceled)) {
        return false;
    }
#ifndef __EMSCRIPTEN__
    // Small images finish quickly without incremental decoder setup.
    if (canceled && length > 256 * 256 * 4) {
        size_t available = 0, end = 0;
        size_t step = webp_step(encoded, &available, &end);
        if (step) {
            WebPIDecoder *decoder = WebPINewRGB(MODE_RGBA, pixels, length, stride);
            if (!decoder) {
                return false;
            }
            // Map the pinned bytes without copying. Include trailing metadata
            // in the last update so it never extends the decoding loop.
            VP8StatusCode status = VP8_STATUS_SUSPENDED;
            while (status == VP8_STATUS_SUSPENDED && available < end && !SDL_GetAtomicInt(canceled)) {
                available = step < end - available ? available + step : encoded.count;
                status = WebPIUpdate(decoder, encoded.data, available);
            }
            WebPIDelete(decoder);
            return status == VP8_STATUS_OK;
        }
    }
#endif
    return WebPDecodeRGBAInto(encoded.data, encoded.count, pixels, length, stride) != NULL;
}

static bool svg_signature(FileBytes encoded)
{
    size_t i = encoded.count >= 3 && !memcmp(encoded.data, "\xef\xbb\xbf", 3) ? 3 : 0;
    while (i < encoded.count && (encoded.data[i] == ' ' || encoded.data[i] == '\t' ||
                                  encoded.data[i] == '\r' || encoded.data[i] == '\n')) {
        ++i;
    }
    return i < encoded.count && encoded.data[i] == '<';
}

static bool convert_svg_pixels(uint8_t *pixels, int width, int height)
{
    int stride = width * 4;
    while (height > 0) {
        if (blit_image_decode_canceled()) return false;
        int rows = decode_canceled && height > 32 ? 32 : height;
        plutovg_convert_argb_to_rgba(pixels, pixels, width, rows, stride);
        pixels += (size_t)rows * (size_t)stride;
        height -= rows;
    }
    return !blit_image_decode_canceled();
}

static const char *decode_svg(FileBytes encoded, int *width, int *height, uint8_t **rgba)
{
    if (blit_image_decode_canceled()) return "image decoding canceled";
    plutosvg_document_t *document = plutosvg_document_load_from_data((const char *)encoded.data,
        (int)encoded.count, -1, -1, NULL, NULL);
    if (!document) return "invalid SVG image";

    float source_width = plutosvg_document_get_width(document), source_height = plutosvg_document_get_height(document);
    float columns = ceilf(source_width), rows = ceilf(source_height);
    const char *failure = "SVG image exceeds its dimension or pixel limit";
    if (blit_image_decode_canceled()) {
        failure = "image decoding canceled";
    } else if (columns >= 1 && columns <= 16384 && rows >= 1 && rows <= 16384 &&
        image_dimensions((int)columns, (int)rows) &&
        isfinite(columns / source_width) && isfinite(rows / source_height)) {
        int w = (int)columns, h = (int)rows;
        uint8_t *pixels = calloc((size_t)w * (size_t)h, 4);
        failure = "out of memory rasterizing SVG image";
        if (pixels) {
            plutovg_surface_t *surface = plutovg_surface_create_for_data(pixels, w, h, w * 4);
            plutovg_canvas_t *canvas = plutovg_canvas_create(surface);
            plutovg_canvas_scale(canvas, columns / source_width, rows / source_height);
            bool rendered = plutosvg_document_render(document, NULL, canvas, NULL, NULL, NULL);
            plutovg_canvas_destroy(canvas);
            plutovg_surface_destroy(surface);
            if (rendered && convert_svg_pixels(pixels, w, h)) {
                *width = w;
                *height = h;
                *rgba = pixels;
                failure = NULL;
            } else {
                free(pixels);
                failure = rendered ? "image decoding canceled" : "could not rasterize SVG image";
            }
        }
    }
    plutosvg_document_destroy(document);
    return failure;
}

// Only group formats whose decoded dimensions are known before allocation.
// Other images use the usual single-file path, including its diagnostics.
bool image_fits_group(FileBytes encoded, size_t limit)
{
    int w, h, components;
    return encoded.count && encoded.count <= IMAGE_FILE_LIMIT &&
           stbi_info_from_memory(encoded.data, (int)encoded.count, &w, &h, &components) &&
           image_dimensions(w, h) && (size_t)w * (size_t)h <= limit / 4;
}

const char *image_decode_rgba(FileBytes encoded, struct SDL_AtomicInt *canceled,
                              int *width, int *height, uint8_t **rgba)
{
    if (!encoded.count || encoded.count > IMAGE_FILE_LIMIT) {
        return "image input is empty or exceeds the encoded size limit";
    }
    if (webp_signature(encoded)) {
        WebPBitstreamFeatures features;
        VP8StatusCode status = WebPGetFeatures(encoded.data, encoded.count, &features);
        if (status != VP8_STATUS_OK || features.has_animation || !image_dimensions(features.width, features.height)) {
            return "invalid, oversized, or animated WebP image";
        }
        size_t length = (size_t)features.width * (size_t)features.height * 4;
        uint8_t *decoded = malloc(length);
        if (!decoded) {
            return "out of memory decoding WebP image";
        }
        if (!decode_webp(encoded, canceled, decoded, length, features.width * 4)) {
            free(decoded);
            return canceled && SDL_GetAtomicInt(canceled) ? "image decoding canceled" : "corrupt WebP image";
        }
        *width = features.width;
        *height = features.height;
        *rgba = decoded;
        return NULL;
    }
    int components;
    bool bmp = encoded.count >= 2 && encoded.data[0] == 'B' && encoded.data[1] == 'M';
    if (bmp) {
        const char *failure = bmp_info(encoded, width, height);
        if (failure) return failure;
    } else if (!stbi_info_from_memory(encoded.data, (int)encoded.count, width, height, &components)) {
        if (!svg_signature(encoded)) return "invalid or unsupported PNG, JPEG, BMP, WebP, or SVG image";
        SDL_AtomicInt *previous = decode_canceled;
        decode_canceled = canceled;
        const char *failure = decode_svg(encoded, width, height, rgba);
        decode_canceled = previous;
        return failure;
    }
    if (!image_dimensions(*width, *height)) {
        return "decoded image exceeds its dimension or pixel limit";
    }
    SDL_AtomicInt *previous = decode_canceled;
    decode_canceled = canceled;
    *rgba = stbi_load_from_memory(encoded.data, (int)encoded.count, width, height, &components, STBI_rgb_alpha);
    decode_canceled = previous;
    if (!*rgba && canceled && SDL_GetAtomicInt(canceled)) {
        return "image decoding canceled";
    }
    if (!*rgba && bmp) {
        const char *reason = stbi_failure_reason();
        if (reason && !strcmp(reason, "bad palette")) return "invalid BMP palette index";
        return "corrupt or unsupported BMP data";
    }
    return *rgba ? NULL : "corrupt or unsupported image data";
}

typedef struct {
    FileBytes bytes;
    bool failed;
} Encoder;

static bool append_bytes(Encoder *output, const uint8_t *data, size_t length)
{
    if (output->failed || length > IMAGE_FILE_LIMIT - output->bytes.count ||
        !reserve(&output->bytes.data, &output->bytes.capacity, output->bytes.count + length, 1)) {
        output->failed = true;
        return false;
    }
    if (length) {
        memcpy(output->bytes.data + output->bytes.count, data, length);
    }
    output->bytes.count += length;
    return true;
}

static void write_stb(void *context, void *data, int size)
{
    append_bytes(context, data, (size_t)size);
}

static int write_webp(const uint8_t *data, size_t size, const WebPPicture *picture)
{
    return append_bytes(picture->custom_ptr, data, size);
}

static bool encode_webp(ImageView image, int quality, bool lossless, Encoder *output)
{
    WebPConfig config;
    WebPPicture picture;
    if (!WebPConfigInit(&config) || !WebPPictureInit(&picture)) {
        return false;
    }
    config.lossless = lossless;
    config.quality = (float)quality;
    config.exact = 1;
    if (!WebPValidateConfig(&config)) {
        return false;
    }
    picture.width = image.width;
    picture.height = image.height;
    picture.use_argb = lossless;
    picture.writer = write_webp;
    picture.custom_ptr = output;
    bool ok = WebPPictureImportRGBA(&picture, image.pixels, (int)image.stride) && WebPEncode(&config, &picture);
    WebPPictureFree(&picture);
    return ok;
}

const char *image_encode_rgba(ImageView image, ImageFormat format, int quality, bool lossless, FileBytes *result)
{
    Encoder output = {0};
    bool ok;
    switch (format) {
    case IMAGE_PNG:
        ok = stbi_write_png_to_func(write_stb, &output, image.width, image.height, 4, image.pixels, (int)image.stride);
        break;
    case IMAGE_JPEG:
        ok = stbi_write_jpg_to_func(write_stb, &output, image.width, image.height, 4, image.pixels, quality);
        break;
    case IMAGE_BMP:
        ok = stbi_write_bmp_to_func(write_stb, &output, image.width, image.height, 4, image.pixels);
        break;
    case IMAGE_WEBP:
        ok = encode_webp(image, quality, lossless, &output);
        break;
    default: ok = false; break;
    }
    if (!ok || output.failed || !output.bytes.count) {
        free(output.bytes.data);
        return output.failed ? "image encoding exceeded available memory or output limit" : "image encoding failed";
    }
    *result = output.bytes;
    return NULL;
}
