#ifndef BLIT_FONT_H
#define BLIT_FONT_H

#include "image.h"
#include "value.h"

typedef struct Font Font;
typedef struct FontBacking FontBacking;

enum { FONT_FILE_LIMIT = 64 * 1024 * 1024, FONT_MAX_TEXT_SIZE = 512 };
enum { TEXTURE_FONT_ORDER_LIMIT = 4096 };

typedef struct {
    double ascent;
    double descent;
    double advance;
} FontMetrics;

typedef struct {
    void *freetype;
    void *graphemes;
    FontBacking *faces;
    Font *builtin;
    struct TextLayoutCache *last_layout;
    struct TextLayoutCache *last_reveal;
    AssetCache *idle;
} FontStore;

typedef struct {
    double spacing;
    double line_spacing;
    double legacy_space_width;
} TextureFontOptions;

const char *font_default(FontStore *store, Font **result);
const char *font_load(FontStore *store, FileBytes bytes, unsigned index, Font **result);
typedef const char *(*TextureCellVisitor)(void *context, Rect bounds, int band_top, int band_height);
const char *font_texture_visit(const Image *image, TextureCellVisitor visit, void *context);
bool font_texture_spacing_valid(double spacing);
const char *font_texture(FontStore *store, const Image *sheet, Text characters,
                         TextureFontOptions options, Font **result);
const char *font_clone(const Font *font, Font **result);
const char *font_add_fallback(Font *font, const Font *fallback);
// Layout caches distinguish font handles and changes to their fallback chains.
uint64_t font_revision(const Font *font);
const char *font_has_glyph(const Font *font, Text character, bool *result);
const char *font_query_metrics(const Font *font, double size, FontMetrics *result);
void font_destroy(Font *font);
void font_store_destroy(FontStore *store);

#endif
