#ifndef BLIT_FONT_INTERNAL_H
#define BLIT_FONT_INTERNAL_H

#include "font.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>

enum { FONT_FALLBACK_LIMIT = 8 };

typedef struct {
    uint32_t codepoint;
    int top;
    Image *image;
    double advance;
} BitmapGlyph;

typedef struct {
    Image *image;
    double left;
    double top;
    double scale;
    int padding;
} FontGlyph;

typedef struct {
    FontGlyph glyph;
    uint32_t index;
    int size;
    int stroke;
    bool occupied;
    bool hard_outline;
} FontGlyphCache;

struct FontBacking {
    FontStore *store;
    FontBacking *previous;
    FontBacking *next;
    AssetIdle idle;
    uint8_t digest[32];
    FileBytes bytes;
    unsigned index;
    size_t references;
    bool owns_bytes;
    FT_Face face;
    hb_font_t *shaping;
    int current_size;
    double raster_scale;
    FontGlyphCache *cache;
    size_t cache_count;
    size_t cache_capacity;
    size_t cache_bytes;
    ImageView bitmap_sheet;
    Text bitmap_characters;
    BitmapGlyph *bitmap;
    size_t bitmap_count;
    double bitmap_height;
    TextureFontOptions bitmap_options;
};

struct Font {
    FontBacking *primary;
    FontBacking *fallbacks[FONT_FALLBACK_LIMIT];
    size_t fallback_count;
    uint64_t revision;
};

const char *font_builtin(FontStore *store, Font **result);
const char *font_prepare(FontBacking *face, double size);
double font_size(const Font *font, double requested_size);
FontMetrics font_metrics(const FontBacking *face, double size);
FontBacking *font_pick(const Font *font, uint32_t codepoint, FontBacking *previous);
uint32_t font_bitmap_index(const FontBacking *face, uint32_t codepoint);
bool font_can_use_sdf(const FontBacking *face);
const char *font_glyph(FontBacking *face, uint32_t index, double size, double stroke, bool sdf,
                       bool hard_outline, bool shadow, FontGlyph *result);

#endif
