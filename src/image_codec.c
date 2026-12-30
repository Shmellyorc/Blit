#include "image_codec.h"

#include <SDL3/SDL_atomic.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static bool blit_png_canceled(void);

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

// stb_image has no caller context inside its PNG loops. Only the thread
// doing this decode may observe the batch flag, which the worker pins.
static STBI_THREAD_LOCAL SDL_AtomicInt *png_canceled;

static bool blit_png_canceled(void)
{
    return png_canceled && SDL_GetAtomicInt(png_canceled);
}

static bool webp_signature(FileBytes encoded)
{
    return encoded.count >= 12 && !memcmp(encoded.data, "RIFF", 4) && !memcmp(encoded.data + 8, "WEBP", 4);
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

static const char *decode_svg(FileBytes encoded, int *width, int *height, uint8_t **rgba)
{
    plutosvg_document_t *document = plutosvg_document_load_from_data((const char *)encoded.data,
        (int)encoded.count, -1, -1, NULL, NULL);
    if (!document) return "invalid SVG image";

    float source_width = plutosvg_document_get_width(document), source_height = plutosvg_document_get_height(document);
    float columns = ceilf(source_width), rows = ceilf(source_height);
    const char *failure = "SVG image exceeds its dimension or pixel limit";
    if (columns >= 1 && columns <= 16384 && rows >= 1 && rows <= 16384 &&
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
            if (rendered) {
                plutovg_convert_argb_to_rgba(pixels, pixels, w, h, w * 4);
                *width = w;
                *height = h;
                *rgba = pixels;
                failure = NULL;
            } else {
                free(pixels);
                failure = "could not rasterize SVG image";
            }
        }
    }
    plutosvg_document_destroy(document);
    return failure;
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
        if (!WebPDecodeRGBAInto(encoded.data, encoded.count, decoded, length, features.width * 4)) {
            free(decoded);
            return "corrupt WebP image";
        }
        *width = features.width;
        *height = features.height;
        *rgba = decoded;
        return NULL;
    }
    int components;
    if (!stbi_info_from_memory(encoded.data, (int)encoded.count, width, height, &components)) {
        return svg_signature(encoded) ? decode_svg(encoded, width, height, rgba) :
               "invalid or unsupported PNG, JPEG, BMP, WebP, or SVG image";
    }
    if (!image_dimensions(*width, *height)) {
        return "decoded image exceeds its dimension or pixel limit";
    }
    SDL_AtomicInt *previous = png_canceled;
    png_canceled = canceled;
    *rgba = stbi_load_from_memory(encoded.data, (int)encoded.count, width, height, &components, STBI_rgb_alpha);
    png_canceled = previous;
    if (!*rgba && canceled && SDL_GetAtomicInt(canceled)) {
        return "image decoding canceled";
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
