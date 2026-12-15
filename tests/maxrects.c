#include "maxrects.h"

#include <limits.h>
#include <stdio.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        goto done; \
    } \
} while (0)

static bool overlaps(PixelRect a, PixelRect b)
{
    return a.x < b.x + b.width && a.x + a.width > b.x && a.y < b.y + b.height && a.y + a.height > b.y;
}

int main(void)
{
    MaxRects packing = {0};
    int status = 1;
    RectPlacement place;
    CHECK(maxrects_init(&packing, 64, 48));
    CHECK(maxrects_find(&packing, 40, 60, &place));
    CHECK(place.rotated && place.rectangle.width == 60 && place.rectangle.height == 40);
    CHECK(maxrects_commit(&packing, place));
    CHECK(!maxrects_commit(&packing, place));
    CHECK(!maxrects_find(&packing, 20, 20, &place));
    maxrects_destroy(&packing);
    CHECK(maxrects_init(&packing, 2048, 2048));
    CHECK(maxrects_find(&packing, 1002, 902, &place) && !place.rotated);
    CHECK(maxrects_commit(&packing, place));
    CHECK(maxrects_find(&packing, 1102, 602, &place) && place.rotated);
    CHECK(maxrects_commit(&packing, place));
    CHECK(maxrects_find(&packing, 1026, 1026, &place));
    CHECK(maxrects_commit(&packing, place));
    CHECK(!maxrects_find(&packing, 1026, 1026, &place));
    maxrects_destroy(&packing);

    CHECK(maxrects_init(&packing, 64, 64));
    CHECK(maxrects_find(&packing, 32, 64, &place));
    PixelRect first = place.rectangle;
    CHECK(maxrects_commit(&packing, place));
    CHECK(maxrects_find(&packing, 32, 64, &place));
    PixelRect second = place.rectangle;
    CHECK(maxrects_commit(&packing, place));
    CHECK(!maxrects_find(&packing, 1, 1, &place));
    CHECK(!maxrects_release(&packing, (PixelRect){INT_MAX, 0, 1, 1}));
    CHECK(!maxrects_release(&packing, (PixelRect){0, 0, 1, 65}));
    CHECK(maxrects_release(&packing, first));
    CHECK(maxrects_find(&packing, 32, 64, &place));
    CHECK(place.rectangle.x == first.x && place.rectangle.y == first.y);
    CHECK(maxrects_release(&packing, second));
    CHECK(maxrects_find(&packing, 64, 64, &place));
    CHECK(packing.count == 1);
    maxrects_destroy(&packing);

    CHECK(maxrects_init(&packing, 256, 256));
    PixelRect occupied[1200];
    size_t count = 0;
    uint32_t seed = 31337;
    for (size_t i = 0; i < 1200; ++i) {
        seed = seed * UINT32_C(1664525) + UINT32_C(1013904223);
        if (!maxrects_find(&packing, 2 + (int)((seed >> 24) % 25), 2 + (int)((seed >> 16) % 25), &place)) {
            continue;
        }
        PixelRect next = place.rectangle;
        CHECK(next.x >= 0 && next.y >= 0 && next.x + next.width <= 256 && next.y + next.height <= 256);
        for (size_t j = 0; j < count; ++j) {
            CHECK(!overlaps(next, occupied[j]));
        }
        CHECK(maxrects_commit(&packing, place));
        occupied[count++] = next;
    }
    CHECK(count > 200);
    for (size_t i = 0; i < 2400; ++i) {
        seed = seed * UINT32_C(1664525) + UINT32_C(1013904223);
        if (count && i % 3 != 0) {
            size_t removed = seed % count;
            CHECK(maxrects_release(&packing, occupied[removed]));
            occupied[removed] = occupied[--count];
        }
        if (count < sizeof occupied / sizeof *occupied &&
            maxrects_find(&packing, 2 + (int)((seed >> 24) % 25), 2 + (int)((seed >> 16) % 25), &place)) {
            for (size_t j = 0; j < count; ++j) {
                CHECK(!overlaps(place.rectangle, occupied[j]));
            }
            CHECK(maxrects_commit(&packing, place));
            occupied[count++] = place.rectangle;
        }
    }
    status = 0;

done:
    maxrects_destroy(&packing);
    return status;
}
