#include "image.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        goto done; \
    } \
} while (0)

static bool rotated_upload_pixels(void)
{
    const uint8_t source[] = {
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255,
        255, 255, 0, 255, 255, 0, 255, 255, 0, 255, 255, 128,
    };
    const uint8_t column[][4] = {
        {255, 255, 0, 255}, {255, 0, 255, 255}, {0, 128, 128, 128},
    };
    uint8_t output[5][24] = {{0}};
    image_copy_premultiplied(output[0], sizeof output[0], (ImageView){source, 12, 3, 2}, 1, true);
    for (size_t y = 0; y < 5; ++y) {
        size_t row = y <= 1 ? 0 : y >= 3 ? 2 : 1;
        for (size_t x = 0; x < 4; ++x) {
            const uint8_t *expected = x < 2 ? column[row] : source + row * 4;
            if (memcmp(output[y] + x * 4, expected, 4) != 0) {
                return false;
            }
        }
        if (memcmp(output[y] + 16, (const uint8_t[8]){0}, 8) != 0) {
            return false;
        }
    }
    return true;
}

int main(void)
{
    int status = 1;
    ImageCache cache = {0};
    Image *source = NULL, *first = NULL, *second = NULL, *slice = NULL, *third = NULL;
    Image *paired = NULL, *aligned = NULL;
    FileBytes encoded = {0}, cropped = {0}, copied = {0};
    uint32_t color;
    CHECK(rotated_upload_pixels());
    CHECK(!image_create(5, 4, UINT32_C(0x375bae89), &source));
    CHECK(!image_set_pixel(source, 1, 2, UINT32_C(0x11223300)));
    CHECK(!image_encode(source, IMAGE_WEBP, 90, true, &encoded));
    CHECK(!image_load(&cache, encoded, &first));
    CHECK(!image_load(&cache, encoded, &second));
    CHECK(first != second && image_view(first).pixels == image_view(second).pixels);
    CHECK(!image_get_pixel(second, 1, 2, &color) && color == UINT32_C(0x11223300));
    CHECK(!image_set_pixel(first, 1, 2, UINT32_C(0xffffffff)));
    CHECK(image_view(first).pixels != image_view(second).pixels);
    CHECK(!image_get_pixel(second, 1, 2, &color) && color == UINT32_C(0x11223300));
    CHECK(!image_slice(second, 1, 2, 2, 2, &slice));
    CHECK(image_view(slice).stride == 20);
    CHECK(image_clone_with_alpha(slice, first, &paired) && !paired);
    CHECK(!image_clone_with_alpha(slice, slice, &aligned));
    CHECK(image_view(aligned).pixels == image_view(slice).pixels);
    image_destroy(aligned);
    aligned = NULL;
    CHECK(!image_slice(first, 1, 2, 2, 2, &aligned));
    CHECK(!image_clone_with_alpha(slice, aligned, &paired));
    CHECK(image_view(paired).stride == 8);
    CHECK(!image_get_pixel(paired, 0, 0, &color) && color == UINT32_C(0x112233ff));
    CHECK(!image_get_pixel(paired, 1, 1, &color) && color == UINT32_C(0x375bae89));
    CHECK(!image_encode(slice, IMAGE_BMP, 100, true, &cropped));
    image_destroy(first);
    first = NULL;
    image_destroy(second);
    second = NULL;
    CHECK(!image_get_pixel(slice, 0, 0, &color) && color == UINT32_C(0x11223300));
    CHECK(!image_fill(slice, UINT32_C(0x77ff99a1)));
    CHECK(image_view(slice).stride == 8 && !cache.head);
    CHECK(!image_load(&cache, cropped, &third));
    CHECK(!image_get_pixel(third, 0, 0, &color) && color == UINT32_C(0x11223300));
    CHECK(!image_copy_pixels(third, &copied) && copied.count == 16);
    CHECK(!memcmp(copied.data, (uint8_t[]){0x11, 0x22, 0x33, 0, 0x37, 0x5b, 0xae, 0x89}, 8));
    status = 0;

done:
    image_destroy(paired);
    image_destroy(aligned);
    image_destroy(first);
    image_destroy(second);
    image_destroy(third);
    image_destroy(slice);
    image_destroy(source);
    free(encoded.data);
    free(cropped.data);
    free(copied.data);
    return status || cache.head != NULL;
}
