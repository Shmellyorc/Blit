#include "font_internal.h"
#include "text_layout.h"

#include "blit_default_font.h"

#include FT_GLYPH_H
#include FT_STROKER_H
#include <hb-ot.h>
#include <unicode/ubrk.h>
#include <monocypher.h>
#include <SheenBidi/SBCodepointSequence.h>

#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

// Disconnected builds can override the downloaded sources with a local tree.
_Static_assert(FREETYPE_MAJOR == 2 && FREETYPE_MINOR == 15 && FREETYPE_PATCH == 0,
               "Blit requires FreeType 2.15.0. Check cached headers and source overrides.");

static void clear_cache(FontBacking *face)
{
    for (size_t i = 0; i < face->cache_capacity; ++i) {
        if (face->cache[i].occupied) {
            image_destroy(face->cache[i].glyph.image);
            face->cache[i] = (FontGlyphCache){0};
        }
    }
    face->cache_count = 0;
    face->cache_bytes = 0;
}

static void destroy_face(void *context)
{
    FontBacking *face = context;
    if (face->previous) {
        face->previous->next = face->next;
    } else if (face->store) {
        face->store->faces = face->next;
    }
    if (face->next) {
        face->next->previous = face->previous;
    }
    clear_cache(face);
    for (size_t i = 0; i < face->bitmap_count; ++i) {
        image_destroy(face->bitmap[i].image);
    }
    free(face->cache);
    free(face->bitmap);
    if (face->shaping) {
        hb_font_destroy(face->shaping);
    }
    if (face->face) {
        FT_Done_Face(face->face);
    }
    if (face->owns_bytes) {
        free(face->bytes.data);
    }
    free(face);
}

static size_t face_bytes(const FontBacking *face)
{
    size_t bytes = sizeof *face + face->cache_capacity * sizeof *face->cache + face->cache_bytes;
    if (face->bitmap) {
        bytes += face->bitmap_characters.length * (sizeof *face->bitmap + 1);
        bytes += image_backing_bytes(face->bitmap[0].image);
    } else if (face->owns_bytes) {
        bytes += face->bytes.capacity < face->bytes.count ? face->bytes.count : face->bytes.capacity;
    }
    return bytes;
}

static void retain_face(FontBacking *face)
{
    if (!face->references++) {
        asset_cache_reactivate(&face->idle);
    }
}

static void release_face(FontBacking *face)
{
    if (face && !--face->references &&
        !(face->store && asset_cache_keep(face->store->idle, &face->idle, face_bytes(face), face, destroy_face))) {
        destroy_face(face);
    }
}

void font_destroy(Font *font)
{
    if (font) {
        text_layout_forget(font);
        release_face(font->primary);
        for (size_t i = 0; i < font->fallback_count; ++i) {
            release_face(font->fallbacks[i]);
        }
        free(font);
    }
}

void font_store_destroy(FontStore *store)
{
    font_destroy(store->builtin);
    ubrk_close(store->graphemes);
    if (store->freetype) {
        FT_Done_FreeType(store->freetype);
    }
    *store = (FontStore){0};
}

static uint64_t next_font_revision(void)
{
    static _Atomic uint64_t last_revision;
    return atomic_fetch_add_explicit(&last_revision, 1, memory_order_relaxed) + 1;
}

uint64_t font_revision(const Font *font)
{
    return font ? font->revision : 0;
}

const char *font_clone(const Font *font, Font **result)
{
    Font *copy = malloc(sizeof *copy);
    if (!copy) {
        return "out of memory creating font handle";
    }
    *copy = *font;
    copy->revision = next_font_revision();
    retain_face(copy->primary);
    for (size_t i = 0; i < copy->fallback_count; ++i) {
        retain_face(copy->fallbacks[i]);
    }
    *result = copy;
    return NULL;
}

const char *font_add_fallback(Font *font, const Font *fallback)
{
    FontBacking *face = fallback->primary;
    if (face == font->primary) {
        return NULL;
    }
    for (size_t i = 0; i < font->fallback_count; ++i) {
        if (font->fallbacks[i] == face) {
            return NULL;
        }
    }
    if (font->fallback_count == FONT_FALLBACK_LIMIT) {
        return "font has reached its fallback limit";
    }
    retain_face(face);
    text_layout_forget(font);
    font->fallbacks[font->fallback_count++] = face;
    font->revision = next_font_revision();
    return NULL;
}

static void cache_face(FontStore *store, FontBacking *face)
{
    face->store = store;
    face->next = store->faces;
    if (store->faces) {
        store->faces->previous = face;
    }
    store->faces = face;
}

static const char *load_face(FontStore *store, FileBytes bytes, unsigned index, bool owned, Font **result)
{
    if (!bytes.count || bytes.count > FONT_FILE_LIMIT || index > 65535) {
        if (owned) {
            free(bytes.data);
        }
        return "invalid font data size or face index";
    }
    if (!store->freetype) {
        FT_Library library;
        if (FT_Init_FreeType(&library)) {
            if (owned) {
                free(bytes.data);
            }
            return "cannot initialize FreeType";
        }
        store->freetype = library;
    }
    uint8_t digest[32];
    crypto_blake2b(digest, sizeof digest, bytes.data, bytes.count);
    asset_cache_collect_now(store->idle);
    for (FontBacking *face = store->faces; face; face = face->next) {
        if (!face->bitmap && face->index == index && !memcmp(face->digest, digest, sizeof digest)) {
            if (owned) {
                free(bytes.data);
            }
            return font_clone(&(Font){.primary = face}, result);
        }
    }
    FontBacking *face = calloc(1, sizeof *face);
    if (!face) {
        if (owned) {
            free(bytes.data);
        }
        return "out of memory creating font face";
    }
    face->references = 1;
    face->bytes = bytes;
    face->index = index;
    face->owns_bytes = owned;
    if (FT_New_Memory_Face(store->freetype, bytes.data, (FT_Long)bytes.count, (FT_Long)index, &face->face) ||
        FT_Select_Charmap(face->face, FT_ENCODING_UNICODE)) {
        release_face(face);
        return "invalid font face or missing Unicode character map";
    }
    hb_blob_t *blob = hb_blob_create((const char *)bytes.data, (unsigned)bytes.count, HB_MEMORY_MODE_READONLY, NULL, NULL);
    hb_face_t *shaping_face = hb_face_create(blob, index);
    face->shaping = hb_font_create(shaping_face);
    hb_face_destroy(shaping_face);
    hb_blob_destroy(blob);
    if (face->shaping == hb_font_get_empty()) {
        release_face(face);
        return "out of memory creating shaping font";
    }
    hb_ot_font_set_funcs(face->shaping);
    memcpy(face->digest, digest, sizeof digest);
    cache_face(store, face);
    const char *failure = font_clone(&(Font){.primary = face}, result);
    release_face(face);
    return failure;
}

const char *font_load(FontStore *store, FileBytes bytes, unsigned index, Font **result)
{
    return load_face(store, bytes, index, true, result);
}

const char *font_builtin(FontStore *store, Font **result)
{
    if (!store->builtin) {
        FileBytes font = {(uint8_t *)default_font_bytes, sizeof default_font_bytes, sizeof default_font_bytes};
        const char *failure = load_face(store, font, 0, false, &store->builtin);
        if (failure) {
            return failure;
        }
    }
    *result = store->builtin;
    return NULL;
}

const char *font_default(FontStore *store, Font **result)
{
    Font *builtin;
    const char *failure = font_builtin(store, &builtin);
    return failure ? failure : font_clone(builtin, result);
}

static const uint8_t *sheet_pixel(ImageView sheet, int x, int y)
{
    return sheet.pixels + (size_t)y * sheet.stride + (size_t)x * 4;
}

static bool separator_row(ImageView sheet, int row, int left, int right, const uint8_t *separator)
{
    for (int x = left; x < right; ++x) {
        if (memcmp(sheet_pixel(sheet, x, row), separator, 4)) {
            return false;
        }
    }
    return true;
}

static bool separator_column(ImageView sheet, int column, int top, int bottom, const uint8_t *separator)
{
    for (int y = top; y < bottom; ++y) {
        if (memcmp(sheet_pixel(sheet, column, y), separator, 4)) {
            return false;
        }
    }
    return true;
}

typedef struct {
    int left, top, right, bottom;
} TextureCell;

static int compare_cell_columns(const void *first, const void *second)
{
    const TextureCell *a = first, *b = second;
    return a->left - b->left;
}

static int compare_cell_rows(const void *first, const void *second)
{
    const TextureCell *a = first, *b = second;
    return a->top == b->top ? a->left - b->left : a->top - b->top;
}

static const char *visit_texture_band(TextureCell *cells, size_t count, int bottom,
                                      TextureCellVisitor visit, void *context)
{
    // Preserve the original offsets and native height over consecutive occupied rows.
    int top = cells[0].top;
    qsort(cells, count, sizeof *cells, compare_cell_columns);
    for (size_t i = 1; i < count; ++i) {
        if (cells[i].left <= cells[i - 1].right) {
            // A band that projects onto overlapping or adjacent columns needs row order.
            qsort(cells, count, sizeof *cells, compare_cell_rows);
            break;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        TextureCell cell = cells[i];
        const char *failure = visit(context, (Rect){cell.left, cell.top, cell.right - cell.left,
                                                   cell.bottom - cell.top}, top, bottom - top);
        if (failure) return failure;
    }
    return NULL;
}

const char *font_texture_visit(const Image *image, TextureCellVisitor visit, void *context)
{
    ImageView sheet = image_view(image);
    if (!image_dimensions(sheet.width, sheet.height)) {
        return "invalid texture font sheet dimensions";
    }
    const uint8_t *separator = sheet.pixels;
    if (sheet.width < 3 || sheet.height < 3 || !separator_row(sheet, 0, 0, sheet.width, separator) ||
        !separator_row(sheet, sheet.height - 1, 0, sheet.width, separator) ||
        !separator_column(sheet, 0, 0, sheet.height, separator) ||
        !separator_column(sheet, sheet.width - 1, 0, sheet.height, separator)) {
        return "texture font needs a complete separator border";
    }

    // Each run needs one interior pixel and a separator before the next run.
    size_t row_capacity = (size_t)(sheet.width - 1) / 2;
    // A font's character order bounds its cell count. Retain the wider legacy
    // bands that could already be inspected without building a font.
    size_t cell_limit = row_capacity > TEXTURE_FONT_ORDER_LIMIT ? row_capacity : TEXTURE_FONT_ORDER_LIMIT;
    uint16_t *runs = malloc(2 * row_capacity * sizeof *runs);
    if (!runs) return "out of memory tracking texture font rows";
    uint16_t *previous = runs, *current = runs + row_capacity;
    TextureCell *cells = NULL;
    size_t count = 0, capacity = 0, previous_count = 0;
    const char *failure = NULL;
    size_t row_bytes = (size_t)sheet.width * 4;

    // Scanline flood fill: an overlapping run is part of the same four-connected
    // region. Every run of a rectangle must have the same left and right edges.
    for (int y = 1; y < sheet.height; ++y) {
        const uint8_t *row = sheet_pixel(sheet, 0, y);
        if (!previous_count && !memcmp(row, separator, row_bytes)) continue;
        size_t above = 0, current_count = 0;
        for (int x = 1; x < sheet.width - 1; ++x) {
            if (!memcmp(row + (size_t)x * 4, separator, 4)) continue;
            int left = x;
            do {
                ++x;
            } while (memcmp(row + (size_t)x * 4, separator, 4)); // The right border is a separator.

            while (above < previous_count && cells[previous[above]].right <= left) ++above;
            if (above < previous_count && cells[previous[above]].left < x) {
                uint16_t index = previous[above++];
                TextureCell *cell = &cells[index];
                if (cell->left != left || cell->right != x) {
                    failure = "separator color occurs inside a texture font glyph cell";
                    goto done;
                }
                cell->bottom = y + 1;
                current[current_count++] = index;
                continue;
            }

            if (count == cell_limit) {
                failure = "texture font exceeds the glyph cell limit in one band";
                goto done;
            }
            if (count == capacity) {
                size_t next = capacity ? capacity * 2 : 16;
                if (next > cell_limit) next = cell_limit;
                TextureCell *grown = realloc(cells, next * sizeof *cells);
                if (!grown) {
                    failure = "out of memory storing texture font cells";
                    goto done;
                }
                cells = grown;
                capacity = next;
            }
            cells[count] = (TextureCell){left, y, x, y + 1};
            current[current_count++] = (uint16_t)count++;
        }
        if (!current_count && count) {
            failure = visit_texture_band(cells, count, y, visit, context);
            if (failure) goto done;
            count = 0;
        }
        uint16_t *swap = previous;
        previous = current;
        current = swap;
        previous_count = current_count;
    }

done:
    free(cells);
    free(runs);
    return failure;
}

typedef struct {
    FontBacking *face;
    const Image *image;
    size_t glyph;
} TextureGlyphs;

static const char *texture_cell(void *context, Rect bounds, int top, int band_height)
{
    TextureGlyphs *glyphs = context;
    FontBacking *face = glyphs->face;
    if (glyphs->glyph >= face->bitmap_count)
        return "texture font contains more glyph cells than characters";
    BitmapGlyph *glyph = &face->bitmap[glyphs->glyph++];
    const char *failure = image_slice(glyphs->image, (int)bounds.x, (int)bounds.y,
                                      (int)bounds.width, (int)bounds.height, &glyph->image);
    if (failure) return failure;
    glyph->advance = fmax(1, bounds.width + face->bitmap_options.spacing);
    glyph->top = (int)bounds.y - top;
    face->bitmap_height = fmax(face->bitmap_height, band_height);
    return NULL;
}

static const char *texture_glyphs(FontBacking *face, const Image *image, Text characters)
{
    SBCodepointSequence sequence = {SBStringEncodingUTF8, characters.data, characters.length};
    SBUInteger index = 0;
    while (index < sequence.stringLength) {
        if (!utf8_width(characters.data + index, characters.length - index)) {
            return "invalid UTF-8 in texture font glyph order";
        }
        SBCodepoint codepoint = SBCodepointSequenceGetCodepointAt(&sequence, &index);
        if (codepoint < 32 || codepoint == 127 ||
            (codepoint == 32 && face->bitmap_options.legacy_space_width) || font_bitmap_index(face, codepoint)) {
            return "texture font glyph order requires unique printable characters";
        }
        face->bitmap[face->bitmap_count++].codepoint = codepoint;
    }
    TextureGlyphs glyphs = {face, image, 0};
    const char *failure = font_texture_visit(image, texture_cell, &glyphs);
    return failure ? failure : glyphs.glyph == face->bitmap_count ? NULL :
                            "texture font contains fewer glyph cells than characters";
}

bool font_texture_spacing_valid(double spacing)
{
    return spacing >= -1024 && spacing <= 1024;
}

const char *font_texture(FontStore *store, const Image *sheet, Text characters,
                         TextureFontOptions options, Font **result)
{
    if (!characters.length || characters.length > TEXTURE_FONT_ORDER_LIMIT || !font_texture_spacing_valid(options.spacing) ||
        !font_texture_spacing_valid(options.line_spacing) ||
        !(options.legacy_space_width >= 0 && options.legacy_space_width <= 1024)) {
        return "invalid glyph order or texture font spacing";
    }
    ImageView view = image_view(sheet);
    asset_cache_collect_now(store->idle);
    for (FontBacking *face = store->faces; face; face = face->next) {
        ImageView previous = face->bitmap_sheet;
        if (previous.pixels == view.pixels && previous.width == view.width &&
            previous.height == view.height && previous.stride == view.stride &&
            options.spacing == face->bitmap_options.spacing &&
            options.line_spacing == face->bitmap_options.line_spacing &&
            options.legacy_space_width == face->bitmap_options.legacy_space_width &&
            text_equal(face->bitmap_characters, characters)) {
            return font_clone(&(Font){.primary = face}, result);
        }
    }
    FontBacking *face = calloc(1, sizeof *face + characters.length);
    if (!face) {
        return "out of memory creating texture font";
    }
    face->references = 1;
    face->bitmap_options = options;
    face->bitmap = calloc(characters.length, sizeof *face->bitmap);
    const char *failure = face->bitmap ? texture_glyphs(face, sheet, characters) : "out of memory storing texture glyphs";
    if (!failure) {
        char *order = (char *)(face + 1);
        memcpy(order, characters.data, characters.length);
        face->bitmap_characters = (Text){order, characters.length};
        // The glyph slices keep this view alive and cause edits to detach the source image.
        face->bitmap_sheet = view;
        cache_face(store, face);
        failure = font_clone(&(Font){.primary = face}, result);
    }
    release_face(face);
    return failure;
}

uint32_t font_bitmap_index(const FontBacking *face, uint32_t codepoint)
{
    for (size_t i = 0; i < face->bitmap_count; ++i) {
        if (face->bitmap[i].codepoint == codepoint) {
            return (uint32_t)i + 1;
        }
    }
    return 0;
}

static bool has_codepoint(FontBacking *face, uint32_t codepoint)
{
    return face->face ? FT_Get_Char_Index(face->face, codepoint) != 0 :
                        (codepoint == 32 && face->bitmap_options.legacy_space_width) ||
                        font_bitmap_index(face, codepoint) != 0;
}

static FontBacking *find_glyph(const Font *font, uint32_t codepoint, FontBacking *previous)
{
    if (previous && has_codepoint(previous, codepoint)) {
        return previous;
    }
    if (has_codepoint(font->primary, codepoint)) {
        return font->primary;
    }
    for (size_t i = 0; i < font->fallback_count; ++i) {
        if (has_codepoint(font->fallbacks[i], codepoint)) {
            return font->fallbacks[i];
        }
    }
    return NULL;
}

FontBacking *font_pick(const Font *font, uint32_t codepoint, FontBacking *previous)
{
    FontBacking *face = find_glyph(font, codepoint, previous);
    return face ? face : previous ? previous : font->primary;
}

const char *font_has_glyph(const Font *font, Text character, bool *result)
{
    size_t width = utf8_width(character.data, character.length);
    if (!width || width != character.length) {
        return "expected one Unicode scalar";
    }
    SBCodepointSequence sequence = {SBStringEncodingUTF8, character.data, character.length};
    SBUInteger index = 0;
    SBCodepoint codepoint = SBCodepointSequenceGetCodepointAt(&sequence, &index);
    *result = find_glyph(font, codepoint, NULL) != NULL;
    return NULL;
}

double font_size(const Font *font, double requested_size)
{
    if (requested_size > 0) {
        return requested_size;
    }
    return !font || font->primary->face ? 16 : font->primary->bitmap_height;
}

const char *font_prepare(FontBacking *face, double size)
{
    if (!face->face) {
        return NULL;
    }
    int pixels64 = (int)lround(size * 64);
    if (face->current_size == pixels64) {
        return NULL;
    }
    face->raster_scale = 1;
    if (FT_IS_SCALABLE(face->face)) {
        if (FT_Set_Char_Size(face->face, 0, pixels64, 72, 72)) {
            return "cannot set scalable font size";
        }
    } else {
        int best = -1;
        long difference = LONG_MAX;
        for (int i = 0; i < face->face->num_fixed_sizes; ++i) {
            long distance = labs(face->face->available_sizes[i].y_ppem - pixels64);
            if (distance < difference) {
                best = i;
                difference = distance;
            }
        }
        if (best < 0 || face->face->available_sizes[best].y_ppem <= 0 || FT_Select_Size(face->face, best)) {
            return "font has no usable bitmap strike";
        }
        face->raster_scale = (double)pixels64 / (double)face->face->available_sizes[best].y_ppem;
    }
    hb_font_set_scale(face->shaping, pixels64, pixels64);
    unsigned ppem = (unsigned)lround(size);
    hb_font_set_ppem(face->shaping, ppem, ppem);
    face->current_size = pixels64;
    return NULL;
}

FontMetrics font_metrics(const FontBacking *face, double size)
{
    if (!face->face) {
        double advance = size + face->bitmap_options.line_spacing * size / face->bitmap_height;
        if (face->bitmap_options.line_spacing < 0) advance = fmax(size / face->bitmap_height, advance);
        return (FontMetrics){size, 0, advance};
    }
    FT_Size_Metrics metrics = face->face->size->metrics;
    double scale = face->raster_scale / 64.0;
    double ascent = (double)metrics.ascender * scale, descent = -(double)metrics.descender * scale;
    return (FontMetrics){ascent, descent, fmax(ascent + descent, (double)metrics.height * scale)};
}

const char *font_query_metrics(const Font *font, double size, FontMetrics *result)
{
    if (size != 0 && !(size >= 1 && size <= FONT_MAX_TEXT_SIZE)) {
        return "font size must be zero or within 1..512 pixels";
    }
    size = font_size(font, size);
    const char *failure = font_prepare(font->primary, size);
    if (!failure) {
        *result = font_metrics(font->primary, size);
    }
    return failure;
}

static uint8_t straight_channel(uint8_t value, unsigned alpha)
{
    unsigned straight = alpha ? (value * 255u + alpha / 2) / alpha : 0;
    return (uint8_t)(straight > 255 ? 255 : straight);
}

static const char *glyph_bitmap(const FT_Bitmap *bitmap, int left, int top, double scale, FontGlyph *result)
{
    *result = (FontGlyph){.left = left * scale, .top = top * scale, .scale = scale};
    if (!bitmap->width || !bitmap->rows) {
        return NULL;
    }
    if (bitmap->width > INT_MAX || bitmap->rows > INT_MAX ||
        !image_dimensions((int)bitmap->width, (int)bitmap->rows)) {
        return "glyph bitmap exceeds the supported size";
    }
    if (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY && bitmap->pixel_mode != FT_PIXEL_MODE_MONO &&
        bitmap->pixel_mode != FT_PIXEL_MODE_BGRA) {
        return "unsupported FreeType glyph pixel format";
    }
    size_t size = (size_t)bitmap->width * bitmap->rows * 4;
    uint8_t *rgba = malloc(size);
    if (!rgba) {
        return "out of memory copying glyph bitmap";
    }
    uint8_t *output = rgba;
    size_t pitch = (size_t)labs((long)bitmap->pitch);
    for (unsigned y = 0; y < bitmap->rows; ++y) {
        unsigned row_index = bitmap->pitch < 0 ? bitmap->rows - y - 1 : y;
        const uint8_t *row = bitmap->buffer + (size_t)row_index * pitch;
        for (unsigned x = 0; x < bitmap->width; ++x, output += 4) {
            if (bitmap->pixel_mode == FT_PIXEL_MODE_BGRA) {
                const uint8_t *pixel = row + x * 4;
                unsigned alpha = pixel[3];
                output[0] = straight_channel(pixel[2], alpha);
                output[1] = straight_channel(pixel[1], alpha);
                output[2] = straight_channel(pixel[0], alpha);
                output[3] = (uint8_t)alpha;
            } else {
                output[0] = output[1] = output[2] = 255;
                if (bitmap->pixel_mode == FT_PIXEL_MODE_MONO) {
                    output[3] = row[x / 8] & (128u >> (x % 8)) ? 255 : 0;
                } else {
                    unsigned shades = bitmap->num_grays > 1 ? bitmap->num_grays - 1u : 255;
                    output[3] = (uint8_t)(row[x] * 255u / shades);
                }
            }
        }
    }
    return image_take_pixels((int)bitmap->width, (int)bitmap->rows, rgba, &result->image);
}

// FreeType can select a color strike even when built without PNG decoding.
// Query that strike at its native size. Reading bearings at the requested
// text size rounds them before scaling and can shift the mask by a texel.
static const char *embedded_png(FontBacking *face, uint32_t index, FontGlyph *result)
{
    hb_font_t *font = face->shaping;
    if (!FT_IS_SCALABLE(face->face)) {
        FT_Size_Metrics metrics = face->face->size->metrics;
        font = hb_font_create(hb_font_get_face(face->shaping));
        if (font == hb_font_get_empty()) return "out of memory reading bitmap font metrics";
        hb_ot_font_set_funcs(font);
        hb_font_set_ppem(font, metrics.x_ppem, metrics.y_ppem);
        hb_font_set_scale(font, metrics.x_ppem * 64, metrics.y_ppem * 64);
    }
    hb_blob_t *blob = hb_ot_color_glyph_reference_png(font, index);
    unsigned length;
    const char *data = hb_blob_get_data(blob, &length);
    hb_glyph_extents_t bounds;
    const char *failure = "FreeType could not load the requested glyph";
    if (length >= 8 && !memcmp(data, "\x89PNG\r\n\x1a\n", 8) &&
        hb_font_get_glyph_extents(font, index, &bounds) && bounds.height < 0) {
        Image *image = NULL;
        failure = image_load(NULL, (FileBytes){.data = (uint8_t *)data, .count = length}, &image);
        if (!failure) {
            ImageView view = image_view(image);
            double left = bounds.x_bearing / 64.0, top = bounds.y_bearing / 64.0;
            double height = -(double)bounds.height / 64.0;
            double scale = font == face->shaping ? 1 : face->raster_scale;
            // Undo conversion through font units only when the metrics
            // describe the native pixel dimensions of this bitmap.
            if (font != face->shaping && round(bounds.width / 64.0) == view.width && round(height) == view.height) {
                left = round(left);
                top = round(top);
                height = view.height;
            }
            *result = (FontGlyph){.image = image, .scale = height / view.height * scale,
                                  .left = left * scale, .top = top * scale};
        }
    }
    hb_blob_destroy(blob);
    if (font != face->shaping) hb_font_destroy(font);
    return failure;
}

static const char *rasterize(FontBacking *face, uint32_t index, int stroke, FontGlyph *result)
{
    if (FT_Load_Glyph(face->face, index, FT_LOAD_DEFAULT | (stroke ? FT_LOAD_NO_BITMAP : FT_LOAD_COLOR))) {
        if (!stroke && FT_HAS_COLOR(face->face)) return embedded_png(face, index, result);
        return "FreeType could not load the requested glyph";
    }
    FT_GlyphSlot slot = face->face->glyph;
    if (slot->format == FT_GLYPH_FORMAT_OUTLINE && !slot->outline.n_points) {
        *result = (FontGlyph){.scale = face->raster_scale};
        return NULL;
    }
    if (stroke <= 0) {
        FT_Render_Mode mode = stroke < 0 ? FT_RENDER_MODE_SDF : FT_RENDER_MODE_NORMAL;
        if (slot->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(slot, mode)) {
            return "FreeType could not rasterize the requested glyph";
        }
        return glyph_bitmap(&slot->bitmap, slot->bitmap_left, slot->bitmap_top, face->raster_scale, result);
    }
    FT_Stroker stroker = NULL;
    FT_Glyph glyph = NULL;
    if (slot->format != FT_GLYPH_FORMAT_OUTLINE || FT_Get_Glyph(slot, &glyph) ||
        FT_Stroker_New(face->face->glyph->library, &stroker)) {
        if (glyph) {
            FT_Done_Glyph(glyph);
        }
        return "FreeType could not prepare the glyph outline";
    }
    FT_Stroker_Set(stroker, stroke, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    const char *failure;
    if (FT_Glyph_StrokeBorder(&glyph, stroker, false, true) ||
        FT_Glyph_To_Bitmap(&glyph, FT_RENDER_MODE_NORMAL, NULL, true)) {
        failure = "FreeType could not render the glyph outline";
    } else {
        FT_BitmapGlyph outline = (FT_BitmapGlyph)glyph;
        failure = glyph_bitmap(&outline->bitmap, outline->left, outline->top, face->raster_scale, result);
    }
    FT_Done_Glyph(glyph);
    FT_Stroker_Done(stroker);
    return failure;
}

static size_t cache_slot(FontGlyphCache *cache, size_t capacity, uint32_t index, int size, int stroke, bool hard_outline)
{
    uint32_t key = index * UINT32_C(2654435761) ^ (uint32_t)size * UINT32_C(2246822519) ^
                   (uint32_t)stroke * UINT32_C(3266489917) ^ (hard_outline ? UINT32_C(0x85ebca6b) : 0);
    size_t slot = key & (capacity - 1);
    while (cache[slot].occupied && (cache[slot].index != index || cache[slot].size != size ||
                                    cache[slot].stroke != stroke || cache[slot].hard_outline != hard_outline)) {
        slot = (slot + 1) & (capacity - 1);
    }
    return slot;
}

static bool grow_cache(FontBacking *face)
{
    if (face->cache_capacity && (face->cache_count + 1) * 4 < face->cache_capacity * 3) {
        return true;
    }
    size_t size = face->cache_capacity ? face->cache_capacity * 2 : 64;
    if (size > 32768) {
        return false;
    }
    FontGlyphCache *cache = calloc(size, sizeof *cache);
    if (!cache) {
        return false;
    }
    for (size_t i = 0; i < face->cache_capacity; ++i) {
        FontGlyphCache entry = face->cache[i];
        if (entry.occupied) {
            cache[cache_slot(cache, size, entry.index, entry.size, entry.stroke, entry.hard_outline)] = entry;
        }
    }
    free(face->cache);
    face->cache = cache;
    face->cache_capacity = size;
    return true;
}

bool font_can_use_sdf(const FontBacking *face)
{
    return face->face && FT_IS_SCALABLE(face->face);
}

static const char *bitmap_outline(FontBacking *face, uint32_t index, double size, double stroke,
                                  bool hard_outline, FontGlyph *result)
{
    FontGlyph glyph;
    const char *failure = font_glyph(face, index, size, 0, false, false, false, &glyph);
    if (failure || !glyph.image) {
        if (!failure) {
            *result = glyph;
        }
        return failure;
    }
    Image *mask;
    int padding;
    failure = image_outline_mask(glyph.image, stroke / glyph.scale, hard_outline, &mask, &padding);
    if (!failure) {
        *result = glyph;
        result->image = mask;
        result->padding = padding;
    }
    return failure;
}

static const char *shadow_mask(FontBacking *face, uint32_t index, double size, FontGlyph *result)
{
    FontGlyph glyph;
    const char *failure = font_glyph(face, index, size, 0, false, false, false, &glyph);
    if (failure) return failure;
    *result = glyph;
    if (!glyph.image) return NULL;
    ImageView view = image_view(glyph.image);
    FileBytes pixels;
    failure = image_copy_pixels(glyph.image, &pixels);
    if (failure) return failure;
    for (size_t i = 0; i < pixels.count; i += 4) {
        pixels.data[i] = pixels.data[i + 1] = pixels.data[i + 2] = 255;
    }
    return image_take_pixels(view.width, view.height, pixels.data, &result->image);
}

const char *font_glyph(FontBacking *face, uint32_t index, double size, double stroke, bool sdf,
                       bool hard_outline, bool shadow, FontGlyph *result)
{
    bool mask = shadow && !sdf && (!face->face || FT_HAS_COLOR(face->face));
    if (!face->face) {
        const BitmapGlyph *cell = index ? face->bitmap + index - 1 : NULL;
        double scale = size / face->bitmap_height;
        if (!cell || cell->codepoint == ' ') {
            *result = (FontGlyph){.top = size, .scale = scale};
            return NULL;
        }
        if (stroke == 0 && !mask) {
            *result = (FontGlyph){.image = cell->image, .top = size - cell->top * scale, .scale = scale};
            return NULL;
        }
    }
    const double sdf_size = 48;
    double scale = sdf ? size / sdf_size : 1;
    const char *failure = font_prepare(face, sdf ? sdf_size : size);
    if (failure) {
        return failure;
    }
    // Negative keys distinguish distance fields and alpha-only shadows from strokes.
    int stroke64 = mask ? -2 : sdf ? -1 : (int)lround(stroke * 64);
    int key_size = (int)lround((sdf ? sdf_size : size) * 64);
    size_t slot = face->cache_capacity ?
        cache_slot(face->cache, face->cache_capacity, index, key_size, stroke64, hard_outline) : 0;
    if (face->cache_capacity && face->cache[slot].occupied) {
        *result = face->cache[slot].glyph;
    } else {
        if (mask) {
            failure = shadow_mask(face, index, size, result);
        } else if (stroke > 0 && !font_can_use_sdf(face)) {
            failure = bitmap_outline(face, index, size, stroke, hard_outline, result);
        } else {
            failure = rasterize(face, index, stroke64, result);
        }
        if (failure) {
            return failure;
        }
        size_t bytes = 0;
        if (result->image) {
            ImageView view = image_view(result->image);
            bytes = (size_t)view.width * (size_t)view.height * 4;
        }
        if (face->cache_count >= 8192 || face->cache_bytes + bytes > 64 * 1024 * 1024) {
            clear_cache(face);
        }
        if (!grow_cache(face)) {
            image_destroy(result->image);
            return "out of memory growing font glyph cache";
        }
        slot = cache_slot(face->cache, face->cache_capacity, index, key_size, stroke64, hard_outline);
        face->cache[slot] = (FontGlyphCache){.glyph = *result, .index = index, .size = key_size,
                                            .stroke = stroke64, .occupied = true, .hard_outline = hard_outline};
        face->cache_bytes += bytes;
        ++face->cache_count;
    }
    result->top *= scale;
    result->left *= scale;
    result->scale *= scale;
    return NULL;
}
