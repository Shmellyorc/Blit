#include "palette.h"

#include <math.h>
#include <stdlib.h>

static uint32_t pixel_rgba(const uint8_t *pixel)
{
    return (uint32_t)pixel[0] << 24 | (uint32_t)pixel[1] << 16 | (uint32_t)pixel[2] << 8 | pixel[3];
}

static void write_rgba(uint8_t *pixel, uint32_t color)
{
    for (unsigned i = 0; i < 4; ++i) {
        pixel[i] = (uint8_t)(color >> (24 - 8 * i));
    }
}

const char *palette_swap(const Image *source, const uint32_t *from, const uint32_t *to, size_t count,
                         bool preserve_alpha, Image **result)
{
    if (!count || count > PALETTE_LIMIT) {
        return "expected 1..256 replacement colors";
    }
    enum { SLOT_BITS = 9, SLOTS = 1 << SLOT_BITS };
    _Static_assert(SLOTS >= 2 * PALETTE_LIMIT, "palette lookup needs spare slots");
    // A zero slot ends a probe. The other slots index the original
    // pairs, so a replacement can never become the input to another swap.
    uint32_t mask = preserve_alpha ? UINT32_C(0xffffff00) : UINT32_MAX;
    uint16_t slots[SLOTS] = {0};
    for (size_t i = 0; i < count; ++i) {
        uint32_t key = from[i] & mask;
        size_t slot = palette_slot(key, SLOT_BITS);
        while (slots[slot]) {
            if ((from[slots[slot] - 1] & mask) == key) {
                return preserve_alpha ? "source palette has duplicate RGB colors" :
                                        "source palette has duplicate colors";
            }
            slot = (slot + 1) & (SLOTS - 1);
        }
        slots[slot] = (uint16_t)(i + 1);
    }
    ImageView view = image_view(source);
    uint8_t *pixels = malloc((size_t)view.width * (size_t)view.height * 4);
    if (!pixels) {
        return "out of memory swapping image colors";
    }
    uint8_t *out = pixels;
    if (count == 1) {
        // A single replacement only needs a direct comparison.
        uint32_t key = from[0] & mask;
        uint32_t replacement = to[0] & mask;
        for (int y = 0; y < view.height; ++y) {
            const uint8_t *pixel = view.pixels + (size_t)y * view.stride;
            for (int x = 0; x < view.width; ++x, pixel += 4, out += 4) {
                uint32_t color = pixel_rgba(pixel);
                if ((color & mask) == key && (!preserve_alpha || (color & 255u))) {
                    color = replacement | (color & ~mask);
                }
                write_rgba(out, color);
            }
        }
        return image_take_pixels(view.width, view.height, pixels, result);
    }
    for (int y = 0; y < view.height; ++y) {
        const uint8_t *pixel = view.pixels + (size_t)y * view.stride;
        for (int x = 0; x < view.width; ++x, pixel += 4, out += 4) {
            uint32_t color = pixel_rgba(pixel);
            // Editable image bytes are straight RGBA. Preserve hidden RGB
            // on clear pixels and let normal texture upload premultiply once.
            if (preserve_alpha && !(color & 255u)) {
                write_rgba(out, color);
                continue;
            }
            uint32_t key = color & mask;
            size_t slot = palette_slot(key, SLOT_BITS);
            while (slots[slot]) {
                size_t index = slots[slot] - 1;
                if ((from[index] & mask) == key) {
                    color = (to[index] & mask) | (color & ~mask);
                    break;
                }
                slot = (slot + 1) & (SLOTS - 1);
            }
            write_rgba(out, color);
        }
    }
    return image_take_pixels(view.width, view.height, pixels, result);
}

const char *palette_cycle(const Image *source, const uint32_t *colors, size_t count, int64_t steps, Image **result)
{
    if (!count || count > PALETTE_LIMIT) {
        return "expected 1..256 cycle colors";
    }
    int64_t offset = steps % (int64_t)count;
    if (offset < 0) {
        offset += (int64_t)count;
    }
    uint32_t rotated[PALETTE_LIMIT];
    for (size_t i = 0; i < count; ++i) {
        rotated[i] = colors[(i + (size_t)offset) % count];
    }
    return palette_swap(source, colors, rotated, count, false, result);
}

uint32_t palette_lerp(uint32_t first, uint32_t second, double amount)
{
    uint32_t color = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        unsigned a = (first >> shift) & 255, b = (second >> shift) & 255;
        color |= (uint32_t)lround(a + ((double)b - a) * amount) << shift;
    }
    return color;
}

typedef struct {
    uint8_t channel[4];
} PalettePoint;

static PalettePoint premultiplied(uint32_t color)
{
    unsigned alpha = color & 255;
    PalettePoint point = {.channel = {0, 0, 0, (uint8_t)alpha}};
    for (unsigned i = 0; i < 3; ++i) {
        unsigned channel = (color >> (24 - 8 * i)) & 255;
        point.channel[i] = (uint8_t)((channel * alpha + 127) / 255);
    }
    return point;
}

typedef struct {
    uint32_t count;
    uint32_t sum[4];
} HistogramBin;

typedef struct {
    PalettePoint point;
    unsigned bin;
    uint32_t count;
} PaletteSample;

typedef struct {
    size_t begin, end;
    unsigned axis;
    uint64_t score;
} ColorBox;

static void box_measure(ColorBox *box, const PaletteSample *samples)
{
    unsigned min[4] = {255, 255, 255, 255}, max[4] = {0};
    uint64_t weight = 0;
    for (size_t i = box->begin; i < box->end; ++i) {
        weight += samples[i].count;
        for (unsigned c = 0; c < 4; ++c) {
            unsigned value = samples[i].point.channel[c];
            min[c] = value < min[c] ? value : min[c];
            max[c] = value > max[c] ? value : max[c];
        }
    }
    unsigned range = 0;
    for (unsigned c = 0; c < 4; ++c) {
        if (max[c] - min[c] > range) {
            range = max[c] - min[c];
            box->axis = c;
        }
    }
    box->score = weight * range * range;
}

static int sample_compare(const PaletteSample *a, const PaletteSample *b, unsigned axis)
{
    int gap = (int)a->point.channel[axis] - (int)b->point.channel[axis];
    return gap ? gap : (int)a->bin - (int)b->bin;
}

#define PALETTE_COMPARE(axis) \
    static int compare_##axis(const void *a, const void *b) { return sample_compare(a, b, axis); }
PALETTE_COMPARE(0)
PALETTE_COMPARE(1)
PALETTE_COMPARE(2)
PALETTE_COMPARE(3)
#undef PALETTE_COMPARE

static ColorBox split_box(ColorBox *box, PaletteSample *samples)
{
    static int (*const compare[])(const void *, const void *) = {compare_0, compare_1, compare_2, compare_3};
    qsort(samples + box->begin, box->end - box->begin, sizeof *samples, compare[box->axis]);
    uint64_t total = 0, left = 0;
    for (size_t i = box->begin; i < box->end; ++i) {
        total += samples[i].count;
    }
    size_t middle = box->begin + 1;
    left = samples[box->begin].count;
    while (middle < box->end - 1 && left * 2 < total) {
        left += samples[middle++].count;
    }
    ColorBox right = {.begin = middle, .end = box->end};
    box->end = middle;
    box_measure(box, samples);
    box_measure(&right, samples);
    return right;
}

static uint32_t box_color(ColorBox box, const PaletteSample *samples)
{
    uint64_t weight = 0, sums[4] = {0};
    for (size_t i = box.begin; i < box.end; ++i) {
        weight += samples[i].count;
        for (unsigned c = 0; c < 4; ++c) {
            sums[c] += (uint64_t)samples[i].count * samples[i].point.channel[c];
        }
    }
    uint32_t color = (uint32_t)((sums[3] + weight / 2) / weight);
    if (sums[3]) {
        for (unsigned c = 0; c < 3; ++c) {
            color |= (uint32_t)((255 * sums[c] + sums[3] / 2) / sums[3]) << (24 - c * 8);
        }
    }
    return color;
}

enum { HISTOGRAM_SIZE = 1 << 19 };

static PaletteSample *image_samples(ImageView view, size_t *used)
{
    HistogramBin *bins = calloc(HISTOGRAM_SIZE, sizeof *bins);
    if (!bins) {
        return NULL;
    }
    *used = 0;
    for (int y = 0; y < view.height; ++y) {
        const uint8_t *pixel = view.pixels + (size_t)y * view.stride;
        for (int x = 0; x < view.width; ++x, pixel += 4) {
            PalettePoint point = premultiplied(pixel_rgba(pixel));
            unsigned r = point.channel[0] / 8, g = point.channel[1] / 8, b = point.channel[2] / 8;
            unsigned index = ((unsigned)point.channel[3] / 16 << 15) | (r << 10) | (g << 5) | b;
            HistogramBin *bin = &bins[index];
            *used += bin->count == 0;
            ++bin->count;
            for (unsigned c = 0; c < 4; ++c) {
                bin->sum[c] += point.channel[c];
            }
        }
    }
    PaletteSample *samples = malloc(*used * sizeof *samples);
    if (samples) {
        size_t j = 0;
        for (unsigned i = 0; i < HISTOGRAM_SIZE; ++i) {
            HistogramBin *bin = &bins[i];
            if (bin->count) {
                PaletteSample sample = {.bin = i, .count = bin->count};
                for (unsigned c = 0; c < 4; ++c) {
                    sample.point.channel[c] = (uint8_t)(((uint64_t)bin->sum[c] + bin->count / 2) / bin->count);
                }
                samples[j++] = sample;
            }
        }
    }
    free(bins);
    return samples;
}

static const char *generate_palette(ImageView view, uint32_t *colors, size_t *count)
{
    size_t used;
    PaletteSample *samples = image_samples(view, &used);
    if (!samples) {
        return "out of memory quantizing image colors";
    }
    ColorBox boxes[PALETTE_LIMIT] = {{.end = used}};
    box_measure(&boxes[0], samples);
    size_t boxes_used = 1;
    while (boxes_used < *count) {
        size_t best = 0;
        for (size_t i = 1; i < boxes_used; ++i) {
            if (boxes[i].score > boxes[best].score) {
                best = i;
            }
        }
        if (!boxes[best].score) {
            break;
        }
        boxes[boxes_used++] = split_box(&boxes[best], samples);
    }
    for (size_t i = 0; i < boxes_used; ++i) {
        colors[i] = box_color(boxes[i], samples);
    }
    *count = boxes_used;
    free(samples);
    return NULL;
}

typedef struct {
    PalettePoint colors[PALETTE_LIMIT];
    uint8_t order[PALETTE_LIMIT];
} PaletteIndex;

static void partition_palette(PaletteIndex *index, size_t begin, size_t end, unsigned depth)
{
    if (end - begin < 2) {
        return;
    }
    unsigned axis = depth % 4;
    for (size_t i = begin + 1; i < end; ++i) {
        uint8_t item = index->order[i];
        size_t j = i;
        while (j > begin && index->colors[index->order[j - 1]].channel[axis] > index->colors[item].channel[axis]) {
            index->order[j] = index->order[j - 1];
            --j;
        }
        index->order[j] = item;
    }
    size_t middle = begin + (end - begin) / 2;
    partition_palette(index, begin, middle, depth + 1);
    partition_palette(index, middle + 1, end, depth + 1);
}

typedef struct {
    unsigned index;
    unsigned distance;
} PaletteMatch;

static void closest_color(const PaletteIndex *index, PalettePoint pixel, size_t begin, size_t end,
                          unsigned depth, PaletteMatch *best)
{
    if (begin == end) {
        return;
    }
    size_t middle = begin + (end - begin) / 2;
    unsigned item = index->order[middle];
    PalettePoint color = index->colors[item];
    unsigned distance = 0;
    for (unsigned c = 0; c < 4; ++c) {
        int difference = (int)pixel.channel[c] - color.channel[c];
        distance += (unsigned)(difference * difference);
    }
    if (distance < best->distance || (distance == best->distance && item < best->index)) {
        *best = (PaletteMatch){item, distance};
    }
    unsigned axis = depth % 4;
    int difference = (int)pixel.channel[axis] - color.channel[axis];
    size_t near_begin = difference < 0 ? begin : middle + 1;
    size_t near_end = difference < 0 ? middle : end;
    closest_color(index, pixel, near_begin, near_end, depth + 1, best);
    if ((unsigned)(difference * difference) <= best->distance) {
        closest_color(index, pixel, difference < 0 ? middle + 1 : begin, difference < 0 ? end : middle, depth + 1, best);
    }
}

static PalettePoint dither_pixel(PalettePoint point, int x, int y)
{
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int alpha = point.channel[3];
    int offset = (4 * bayer[y % 4][x % 4] - 30) * alpha / 255;
    for (unsigned c = 0; c < 3; ++c) {
        int value = (int)point.channel[c] + offset;
        point.channel[c] = (uint8_t)(value < 0 ? 0 : value > alpha ? alpha : value);
    }
    return point;
}

const char *palette_quantize(const Image *source, const uint32_t *colors, size_t count, bool dither, Image **result)
{
    if (!count || count > PALETTE_LIMIT) {
        return "expected a palette of 1..256 colors";
    }
    ImageView view = image_view(source);
    uint32_t generated[PALETTE_LIMIT];
    if (!colors) {
        uint32_t *exact = NULL;
        size_t used;
        bool truncated;
        const char *failure = image_palette_scan(source, count, &exact, &used, &truncated);
        free(exact);
        if (failure || !truncated) {
            return failure ? failure : image_clone(source, result);
        }
        failure = generate_palette(view, generated, &count);
        if (failure) {
            return failure;
        }
        colors = generated;
    }

    PaletteIndex index;
    for (size_t i = 0; i < count; ++i) {
        index.colors[i] = premultiplied(colors[i]);
        index.order[i] = (uint8_t)i;
    }
    partition_palette(&index, 0, count, 0);
    uint8_t *pixels = malloc((size_t)view.width * (size_t)view.height * 4);
    if (!pixels) {
        return "out of memory writing quantized image";
    }
    uint8_t *out = pixels;
    for (int y = 0; y < view.height; ++y) {
        const uint8_t *pixel = view.pixels + (size_t)y * view.stride;
        for (int x = 0; x < view.width; ++x, pixel += 4, out += 4) {
            PalettePoint point = premultiplied(pixel_rgba(pixel));
            PaletteMatch match = {.distance = UINT32_MAX};
            closest_color(&index, dither ? dither_pixel(point, x, y) : point, 0, count, 0, &match);
            write_rgba(out, colors[match.index]);
        }
    }
    return image_take_pixels(view.width, view.height, pixels, result);
}
