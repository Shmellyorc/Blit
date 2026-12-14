#include "image_codec.h"

#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

#include <webp/decode.h>
#include <webp/encode.h>

static bool webp_signature(FileBytes encoded)
{
    return encoded.count >= 12 && !memcmp(encoded.data, "RIFF", 4) && !memcmp(encoded.data + 8, "WEBP", 4);
}

const char *image_decode_rgba(FileBytes encoded, int *width, int *height, uint8_t **rgba)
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
        return "invalid or unsupported PNG, JPEG, BMP, or WebP image";
    }
    if (!image_dimensions(*width, *height)) {
        return "decoded image exceeds its dimension or pixel limit";
    }
    *rgba = stbi_load_from_memory(encoded.data, (int)encoded.count, width, height, &components, STBI_rgb_alpha);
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
