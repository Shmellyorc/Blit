#include "text_layout.h"
#include "font_internal.h"

#include <SheenBidi/SheenBidi.h>
#include <unicode/ubrk.h>
#include <unicode/uchar.h>
#include <unicode/utf8.h>

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { TEXT_CODEPOINT_LIMIT = 1024 * 1024 };
enum { COVERAGE_COUNT = 128, INITIAL_TEXT_CAPACITY = 256 };

typedef struct {
    size_t first;
    size_t end;
    FontBacking *face;
    hb_script_t script;
} ShapeRun;

typedef struct {
    uint32_t cluster;
    uint32_t offset;
} GraphemeBoundary;

typedef struct {
    uint32_t codepoint;
    hb_script_t script;
    FontBacking *face;
} CharacterCoverage;

typedef struct {
    const Font *font;
    const TextLayoutOptions *options;
    TextLayout *layout;
    hb_buffer_t *buffer;
    uint32_t *points;
    size_t length;
    ShapeRun *runs;
    size_t run_capacity;
    TextCaretMap *carets;
    GraphemeBoundary *boundaries;
    size_t boundary_count;
    uint32_t break_offset;
    uint8_t break_bytes;
    CharacterCoverage *coverage;
    double baseline;
    size_t lines;
    double line_height;
    double bitmap_ink_right;
    Text input;
    bool bottom_texture;
    bool checked_boundaries;
    bool color_sequences;
} LayoutState;

static UBreakIterator *open_graphemes(UBreakIterator *iterator, Text text, UErrorCode *status)
{
    if (!iterator) iterator = ubrk_open(UBRK_CHARACTER, "root", NULL, 0, status);
    UText utf8 = UTEXT_INITIALIZER;
    if (U_SUCCESS(*status)) utext_openUTF8(&utf8, text.data, (int64_t)text.length, status);
    if (U_SUCCESS(*status)) ubrk_setUText(iterator, &utf8, status);
    utext_close(&utf8);
    return iterator;
}

static const char *grapheme_boundary(Text text, size_t offset, bool forward, bool inclusive, size_t *result)
{
    if (offset > text.length || text.length > INT32_MAX) return "text caret is outside the editing range";
    *result = offset;
    if ((forward && offset == text.length) || (!forward && !offset)) return NULL;
    UErrorCode status = U_ZERO_ERROR;
    UBreakIterator *iterator = open_graphemes(NULL, text, &status);
    if (U_SUCCESS(status) && (!inclusive || !ubrk_isBoundary(iterator, (int32_t)offset))) {
        int32_t boundary = forward ? ubrk_following(iterator, (int32_t)offset) : ubrk_preceding(iterator, (int32_t)offset);
        if (boundary != UBRK_DONE) *result = (size_t)boundary;
    }
    ubrk_close(iterator);
    return U_FAILURE(status) ? "cannot find a Unicode grapheme boundary" : NULL;
}

const char *text_grapheme_step(Text text, size_t offset, bool forward, size_t *result)
{
    return grapheme_boundary(text, offset, forward, false, result);
}

const char *text_grapheme_snap(Text text, size_t offset, size_t *result)
{
    *result = offset;
    if (offset == 0 || offset == text.length) return NULL;
    if (offset < text.length && (unsigned char)text.data[offset - 1] < 0x80 &&
        (unsigned char)text.data[offset] < 0x80 && !(text.data[offset - 1] == '\r' && text.data[offset] == '\n')) return NULL;
    return grapheme_boundary(text, offset, true, true, result);
}

static bool ascii_text(Text text)
{
    for (size_t i = 0; i < text.length; ++i) {
        if ((unsigned char)text.data[i] >= 0x80) return false;
    }
    return true;
}

void text_caret_map_destroy(TextCaretMap *carets)
{
    free(carets->stops);
    *carets = (TextCaretMap){0};
}

void text_layout_destroy(TextLayout *layout)
{
    free(layout->glyphs);
    *layout = (TextLayout){0};
}

bool text_color_run(TextColorCursor *cursor, Text chunk, TextColorRun *style, bool *changed)
{
    style->start = cursor->position;
    for (size_t i = 0; i < chunk.length;) {
        size_t width = utf8_width(chunk.data + i, chunk.length - i);
        if (!width) return false;
        // Keep the style offsets in the same cluster units as decode_text.
        cursor->position += chunk.data[i] != '\n' || !cursor->previous_cr;
        cursor->previous_cr = chunk.data[i] == '\r';
        i += width;
    }
    *changed = cursor->position != style->start &&
               (cursor->last.color != style->color || cursor->last.inherited != style->inherited);
    if (*changed) cursor->last = *style;
    return true;
}

static bool emoji_control(uint32_t cp)
{
    return cp == 0x200d || cp == 0xfe0f || (cp >= 0x1f3fb && cp <= 0x1f3ff);
}

static const char *decode_text(Text text, LayoutState *state)
{
    if (text.length > TEXT_CODEPOINT_LIMIT * 4) {
        return "text input exceeds the layout limit";
    }
    const uint8_t *bytes = (const uint8_t *)text.data;
    int32_t end = (int32_t)text.length;
    // Avoid successive reallocations for short labels. Bound the initial
    // estimate since multi-byte characters and ligatures can shrink it.
    size_t initial = text.length < INITIAL_TEXT_CAPACITY ? text.length : INITIAL_TEXT_CAPACITY;
    size_t points_capacity = 0;
    if (!reserve(&state->points, &points_capacity, initial, sizeof *state->points)) {
        return "out of memory decoding text";
    }
    for (int32_t offset = 0; offset < end;) {
        UChar32 cp;
        U8_NEXT(bytes, offset, end, cp);
        if (cp < 0) {
            return "invalid UTF-8 while laying out text";
        }
        if (cp == '\r') {
            if (offset < end && bytes[offset] == '\n') ++offset;
            cp = '\n';
        } else if (cp == 0x2028 || cp == 0x2029 || cp == 0x85 || (cp >= 0x1c && cp <= 0x1e)) {
            // Split at every bidirectional paragraph boundary before shaping a line.
            cp = '\n';
        } else if (cp == '\t') {
            cp = ' ';
        }
        if (state->length == TEXT_CODEPOINT_LIMIT ||
            (state->length == points_capacity &&
             !reserve(&state->points, &points_capacity, state->length + 1, sizeof *state->points))) {
            return "text input exceeds the layout limit or available memory";
        }
        if (cp >= 0x200d && emoji_control((uint32_t)cp) && state->font->fallback_count) state->color_sequences = true;
        state->points[state->length++] = (uint32_t)cp;
    }
    return NULL;
}

// Either collect the stops for layout, resolve one reveal, or remember how
// far each interior cut must move back for repeated reveals of a short label.
static const char *read_boundaries(LayoutState *state, bool ascii, int64_t *visible, uint8_t *backtrack)
{
    Text text = state->input;
    FontStore *store = state->font->primary->store;
    UBreakIterator *iterator = NULL;
    int32_t boundary = 0;
    if (!ascii) {
        UErrorCode status = U_ZERO_ERROR;
        iterator = open_graphemes(store->graphemes, text, &status);
        store->graphemes = NULL;
        if (U_FAILURE(status)) {
            ubrk_close(iterator);
            return "cannot find Unicode grapheme boundaries";
        }
        boundary = ubrk_first(iterator);
    }

    const uint8_t *bytes = (const uint8_t *)text.data;
    int32_t end = (int32_t)text.length;
    size_t capacity = 0;
    const char *failure = NULL;
    int32_t offset = 0;
    size_t cluster = 0;
    do {
        size_t previous = cluster;
        // Match decode_text's CRLF folding while mapping ICU byte offsets.
        while (offset < boundary) {
            U8_FWD_1(bytes, offset, end);
            if (offset < end && bytes[offset - 1] == '\r' && bytes[offset] == '\n') ++offset;
            ++cluster;
        }
        if (backtrack) {
            for (size_t i = previous + 1; i < cluster; ++i) backtrack[i] = (uint8_t)(i - previous);
        } else if (visible) {
            if (cluster >= (size_t)*visible) {
                if (cluster > (size_t)*visible) *visible = (int64_t)previous;
                break;
            }
        } else {
            if (state->boundary_count == capacity &&
                !reserve(&state->boundaries, &capacity, state->boundary_count + 1, sizeof *state->boundaries)) {
                failure = "out of memory preparing Unicode grapheme boundaries";
                break;
            }
            state->boundaries[state->boundary_count++] = (GraphemeBoundary){(uint32_t)cluster, (uint32_t)offset};
        }
        if (offset == end) break;
        if (iterator) {
            boundary = ubrk_next(iterator);
        } else {
            boundary = offset + 1;
        }
    } while (boundary != UBRK_DONE);
    bool complete = visible ? cluster >= (size_t)*visible : offset == end && (backtrack || cluster == state->length);
    if (!failure && !complete) {
        failure = "incomplete Unicode grapheme boundaries";
    }
    if (iterator) {
        // Release the borrowed input before returning the iterator to this store.
        static const UChar empty[] = {0};
        UErrorCode status = U_ZERO_ERROR;
        ubrk_setText(iterator, empty, 0, &status);
        if (U_SUCCESS(status)) store->graphemes = iterator;
        else ubrk_close(iterator);
    }
    return failure;
}

// Reuse the same boundaries for carets, line breaks, color sequences and
// partial reveals. A single grapheme can cross several font runs.
static const char *prepare_boundaries(LayoutState *state, int64_t *visible)
{
    if (state->checked_boundaries) return NULL;
    // A reveal-only query runs after shaping. It needs a single stop,
    // so do not build or mark a complete table for it.
    if (!visible) state->checked_boundaries = true;
    Text text = state->input;
    bool ascii = !visible && (text.length == state->length || ascii_text(text));
    if (!state->carets && !state->color_sequences) {
        if (ascii) return NULL;
        // CRLF was folded during decoding. A cut between two ordinary
        // scalars needs no further context. Otherwise let ICU decide.
        size_t i = visible ? (size_t)*visible - 1 : 0;
        size_t limit = visible ? (size_t)*visible + 1 : state->length;
        for (; i < limit; ++i) {
            uint32_t cp = state->points[i];
            if (cp >= 0x80 && u_getIntPropertyValue((UChar32)cp, UCHAR_GRAPHEME_CLUSTER_BREAK) != U_GCB_OTHER) break;
        }
        if (i == limit) return NULL;
    }
    return read_boundaries(state, ascii, visible, NULL);
}

static bool neutral_script(hb_script_t script)
{
    return script == HB_SCRIPT_COMMON || script == HB_SCRIPT_INHERITED || script == HB_SCRIPT_UNKNOWN;
}

static bool combining(hb_unicode_funcs_t *unicode, uint32_t codepoint)
{
    hb_unicode_general_category_t category = hb_unicode_general_category(unicode, codepoint);
    return category == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
           category == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK ||
           category == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK;
}

static bool append_glyph(TextLayout *layout, TextGlyph glyph)
{
    if (layout->count >= TEXT_CODEPOINT_LIMIT * 4 ||
        (layout->count == layout->capacity &&
         !reserve(&layout->glyphs, &layout->capacity, layout->count + 1, sizeof *layout->glyphs))) {
        return false;
    }
    layout->glyphs[layout->count++] = glyph;
    return true;
}

// Negative font spacing can overlap cells; include their ink in the measured bounds.
static double compact_bitmap_ink(const TextGlyph *glyph, double size)
{
    FontBacking *face = glyph->face;
    if (face->face || face->bitmap_options.spacing >= 0 || !glyph->index) return 0;
    const BitmapGlyph *cell = &face->bitmap[glyph->index - 1];
    if (cell->codepoint == ' ') return 0;
    return image_view(cell->image).width * size / face->bitmap_height;
}

// For bottom-aligned texture text the number of lines is not yet known.
// Keep the row number in bitmap placements and carets until wrapping is done.
static double row_position(const LayoutState *state)
{
    return state->bottom_texture ? (double)state->lines : state->baseline;
}

static bool shape_bitmap(LayoutState *state, ShapeRun run, bool rtl, double *pen)
{
    double scale = state->layout->size / run.face->bitmap_height;
    bool compact = run.face->bitmap_options.spacing < 0;
    double y = row_position(state);
    for (size_t i = 0; i < run.end - run.first; ++i) {
        size_t position = rtl ? run.end - i - 1 : run.first + i;
        uint32_t cp = state->points[position];
        uint32_t index = font_bitmap_index(run.face, cp);
        if (!index && cp != ' ') {
            index = font_bitmap_index(run.face, '?');
        }
        double advance = (index ? run.face->bitmap[index - 1].advance : run.face->bitmap_options.legacy_space_width) * scale;
        advance += state->options->spacing;
        TextGlyph glyph = {run.face, index, (uint32_t)position, (uint32_t)(position + 1), rtl, state->bottom_texture,
                           *pen, y, advance};
        if (!append_glyph(state->layout, glyph)) {
            return false;
        }
        if (compact) state->bitmap_ink_right = fmax(state->bitmap_ink_right, *pen + compact_bitmap_ink(&glyph, state->layout->size));
        *pen += advance;
    }
    return true;
}

static const char *shape_font(LayoutState *state, ShapeRun run, bool rtl, size_t first, size_t end, double *pen)
{
    if (!run.face->face) {
        return shape_bitmap(state, run, rtl, pen) ? NULL : "text layout exceeds available glyph memory";
    }
    double size = state->layout->size;
    const char *failure = font_prepare(run.face, size);
    if (failure) {
        return failure;
    }
    hb_buffer_t *buffer = state->buffer;
    hb_buffer_clear_contents(buffer);
    hb_buffer_flags_t flags = HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES;
    if (run.first == first) {
        flags |= HB_BUFFER_FLAG_BOT;
    }
    if (run.end == end) {
        flags |= HB_BUFFER_FLAG_EOT;
    }
    hb_buffer_set_flags(buffer, flags);
    hb_buffer_set_direction(buffer, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    if (!neutral_script(run.script)) {
        hb_buffer_set_script(buffer, run.script);
    }
    // Joining forms need context from adjacent runs, but never from the next line.
    hb_buffer_add_utf32(buffer, state->points + first, (int)(end - first), (unsigned)(run.first - first),
                        (int)(run.end - run.first));
    hb_buffer_guess_segment_properties(buffer);
    hb_shape(run.face->shaping, buffer, NULL, 0);
    if (!hb_buffer_allocation_successful(buffer)) {
        return "HarfBuzz could not allocate a shaping buffer";
    }
    unsigned count;
    const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buffer, &count);
    const hb_glyph_position_t *offsets = hb_buffer_get_glyph_positions(buffer, NULL);
    uint32_t through = (uint32_t)run.end;
    for (unsigned i = 0; i < count;) {
        unsigned next = i + 1;
        while (next < count && info[next].cluster == info[i].cluster) {
            ++next;
        }
        uint32_t cluster = (uint32_t)first + info[i].cluster;
        if (cluster < run.first || cluster >= run.end) {
            return "invalid shaped glyph cluster";
        }
        if (!rtl) {
            through = next < count ? (uint32_t)first + info[next].cluster : (uint32_t)run.end;
        }
        for (unsigned j = i; j < next; ++j) {
            double advance = offsets[j].x_advance / 64.0;
            if (j + 1 == next) {
                advance += state->options->spacing;
            }
            TextGlyph glyph = {run.face, info[j].codepoint, cluster, through, rtl, false,
                               *pen + offsets[j].x_offset / 64.0, state->baseline - offsets[j].y_offset / 64.0, advance};
            if (!append_glyph(state->layout, glyph)) {
                return "text layout exceeds available glyph memory";
            }
            *pen += advance;
        }
        if (rtl) {
            through = cluster;
        }
        i = next;
    }
    return NULL;
}

static size_t boundary_index(const LayoutState *state, size_t cluster)
{
    if (!state->boundaries) return cluster;
    if (state->boundary_count == state->length + 1) {
        return cluster < state->boundary_count ? cluster : state->boundary_count;
    }
    size_t first = 0, end = state->boundary_count;
    while (first < end) {
        size_t middle = first + (end - first) / 2;
        if (state->boundaries[middle].cluster < cluster) first = middle + 1;
        else end = middle;
    }
    return first;
}

// A text face can cover one component (such as a heart) of a joined
// emoji. Prefer one color face for the whole sequence when available.
static FontBacking *color_sequence(const Font *font, const uint32_t *points, size_t count)
{
    bool requested = false;
    for (size_t i = 1; i < count; ++i) {
        if (emoji_control(points[i])) requested = true;
    }
    if (!requested) return NULL;
    for (size_t f = 0; f <= font->fallback_count; ++f) {
        FontBacking *face = f ? font->fallbacks[f - 1] : font->primary;
        if (!face->face || !FT_HAS_COLOR(face->face)) continue;
        size_t i = 0;
        for (; i < count; ++i) {
            uint32_t cp = points[i];
            if (cp != 0x200d && cp != 0xfe0f && !FT_Get_Char_Index(face->face, cp)) break;
        }
        if (i == count) return face;
    }
    return NULL;
}

static const char *shape_bidi_run(LayoutState *state, SBRun run, size_t line_start, size_t line_end, double *pen)
{
    hb_unicode_funcs_t *unicode = hb_unicode_funcs_get_default();
    size_t count = 0;
    FontBacking *previous = NULL, *sequence = NULL;
    size_t boundary = state->color_sequences ? boundary_index(state, run.offset) : 0;
    for (size_t i = run.offset; i < run.offset + run.length; ++i) {
        uint32_t cp = state->points[i];
        CharacterCoverage character = {0};
        CharacterCoverage *cached = state->coverage ? &state->coverage[(cp ^ (cp >> 7)) % COVERAGE_COUNT] : NULL;
        if (state->color_sequences && state->boundaries[boundary].cluster == i) {
            size_t after = state->boundaries[++boundary].cluster;
            sequence = after > i + 1 ? color_sequence(state->font, state->points + i, after - i) : NULL;
        }
        if (sequence) {
            character = (CharacterCoverage){cp, HB_SCRIPT_COMMON, sequence};
        } else if (cached && cached->face && cached->codepoint == cp) {
            character = *cached;
        } else {
            // Join controls shape the preceding font run even if another
            // face supplies a nominal glyph for the control itself.
            bool join = cp == 0x200c || cp == 0x200d;
            bool mark = join || combining(unicode, cp);
            character = (CharacterCoverage){cp, hb_unicode_script(unicode, cp),
                                            join && previous ? previous : font_pick(state->font, cp, mark ? previous : NULL)};
            // Combining marks may use the font of the preceding character.
            if (cached && !mark) *cached = character;
        }
        FontBacking *face = character.face;
        hb_script_t script = character.script;
        bool compatible = count && state->runs[count - 1].face == face &&
            (neutral_script(script) || neutral_script(state->runs[count - 1].script) ||
             state->runs[count - 1].script == script);
        if (compatible) {
            ShapeRun *current = &state->runs[count - 1];
            current->end = i + 1;
            if (!neutral_script(script)) {
                current->script = script;
            }
        } else {
            if (!reserve(&state->runs, &state->run_capacity, count + 1, sizeof *state->runs)) {
                return "out of memory storing text runs";
            }
            state->runs[count++] = (ShapeRun){i, i + 1, face, script};
        }
        previous = face;
    }
    bool rtl = (run.level & 1) != 0;
    for (size_t i = 0; i < count; ++i) {
        ShapeRun shaped = state->runs[rtl ? count - i - 1 : i];
        const char *failure = shape_font(state, shaped, rtl, line_start, line_end, pen);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static void remember_line_break(LayoutState *state, size_t end, size_t after)
{
    if (end < state->length && state->points[end] == '\n' && after && after < state->boundary_count &&
        state->boundaries[after - 1].cluster == end && state->boundaries[after].cluster == end + 1) {
        state->break_offset = state->boundaries[after - 1].offset;
        state->break_bytes = (uint8_t)(state->boundaries[after].offset - state->break_offset);
    }
}

static bool append_caret(LayoutState *state, GraphemeBoundary boundary, double x, bool leading, bool paragraph_rtl)
{
    TextCaretMap *carets = state->carets;
    double y = row_position(state);
    if (carets->count) {
        TextCaretStop *last = &carets->stops[carets->count - 1];
        if (last->offset == boundary.offset && last->position.y == y && last->position.x == x) {
            last->leading |= leading;
            return true;
        }
    }
    if (carets->count == carets->capacity &&
        !reserve(&carets->stops, &carets->capacity, carets->count + 1, sizeof *carets->stops)) return false;
    carets->stops[carets->count++] = (TextCaretStop){.position = {x, y}, .offset = boundary.offset,
                                                   .leading = leading, .paragraph_rtl = paragraph_rtl};
    return true;
}

static bool blank_carets(LayoutState *state, size_t first, size_t end, double x, bool rtl)
{
    size_t low = boundary_index(state, first);
    size_t high = first == end ? low + (state->boundaries[low].cluster == end) : boundary_index(state, end + 1);
    remember_line_break(state, end, high);
    for (size_t i = 0; i < high - low; ++i) {
        GraphemeBoundary boundary = state->boundaries[rtl ? high - i - 1 : low + i];
        if (!append_caret(state, boundary, x, boundary.cluster < end, rtl)) return false;
    }
    return true;
}

static bool run_carets(LayoutState *state, SBRun run, size_t first_glyph, size_t end_glyph, double pen, bool paragraph_rtl)
{
    const TextLayout *layout = state->layout;
    size_t end = run.offset + run.length;
    size_t low = boundary_index(state, run.offset), high = boundary_index(state, end + 1);
    remember_line_break(state, end, high);
    bool rtl = (run.level & 1) != 0;
    size_t first = first_glyph, after = first_glyph;
    double advance = 0;
    for (size_t i = 0; i < high - low; ++i) {
        GraphemeBoundary boundary = state->boundaries[rtl ? high - i - 1 : low + i];
        double x = pen;
        while (first < end_glyph) {
            const TextGlyph *glyph = &layout->glyphs[first];
            if (first == after) {
                advance = 0;
                do {
                    advance += layout->glyphs[after++].advance;
                } while (after < end_glyph && layout->glyphs[after].cluster == glyph->cluster);
            }
            if (rtl ? glyph->cluster >= boundary.cluster : glyph->through <= boundary.cluster) {
                pen += advance;
                x = pen;
                first = after;
                continue;
            }
            if (boundary.cluster > glyph->cluster && boundary.cluster < glyph->through) {
                uint32_t units = rtl ? glyph->through - boundary.cluster : boundary.cluster - glyph->cluster;
                x += advance * units / (glyph->through - glyph->cluster);
            }
            break;
        }
        if (!append_caret(state, boundary, x, boundary.cluster < end, paragraph_rtl)) return false;
    }
    return true;
}

static bool shaped_carets(LayoutState *state, const SBRun *runs, size_t count, size_t glyph,
                          size_t end, size_t logical_end, double width, bool rtl)
{
    if (rtl && logical_end > end && !blank_carets(state, end + 1, logical_end, 0, true)) return false;
    double pen = 0;
    for (size_t i = 0; i < count; ++i) {
        SBRun run = runs[i];
        size_t first = glyph;
        double start = pen;
        while (glyph < state->layout->count) {
            const TextGlyph *next = &state->layout->glyphs[glyph];
            if (next->cluster < run.offset || next->cluster >= run.offset + run.length) break;
            pen += next->advance;
            ++glyph;
        }
        if (!run_carets(state, run, first, glyph, start, rtl)) return false;
    }
    return rtl || logical_end == end || blank_carets(state, end + 1, logical_end, width, false);
}

static const char *shape_line(LayoutState *state, SBParagraphRef paragraph, size_t first, size_t end,
                              size_t logical_end, bool wrap_check, double *width)
{
    const char *memory = "out of memory preparing text caret positions";
    *width = 0;
    state->bitmap_ink_right = 0;
    state->break_bytes = 0;
    bool rtl = paragraph ? (SBParagraphGetBaseLevel(paragraph) & 1) != 0 : state->options->direction == TEXT_DIRECTION_RTL;
    if (first == end) {
        return !state->carets || blank_carets(state, first, logical_end, 0, rtl) ? NULL : memory;
    }
    SBRun forward = {.offset = first, .length = end - first, .level = 0};
    SBLineRef line = paragraph ? SBParagraphCreateLine(paragraph, first, end - first) : NULL;
    if (paragraph && !line) {
        return "cannot allocate bidirectional text line";
    }
    const SBRun *runs = line ? SBLineGetRunsPtr(line) : &forward;
    size_t count = line ? SBLineGetRunCount(line) : 1;
    const char *failure = NULL;
    size_t before = state->layout->count;
    for (size_t i = 0; i < count && !failure; ++i) {
        failure = shape_bidi_run(state, runs[i], first, end, width);
    }
    if (state->layout->count > before) {
        *width = fmax(state->bitmap_ink_right, *width - state->options->spacing);
    }
    if (!failure && state->carets && (!wrap_check || *width <= state->options->width) &&
        !shaped_carets(state, runs, count, before, end, logical_end, *width, rtl)) failure = memory;
    if (line) SBLineRelease(line);
    return failure;
}

static void mark_line_break(LayoutState *state, size_t caret_start)
{
    TextCaretMap *carets = state->carets;
    if (caret_start == carets->count) return;
    bool rtl = carets->stops[caret_start].paragraph_rtl;
    size_t edge = rtl ? caret_start : carets->count - 1;
    for (size_t distance = 0; distance < carets->count - caret_start; ++distance) {
        TextCaretStop *stop = &carets->stops[rtl ? edge + distance : edge - distance];
        if (stop->offset == state->break_offset) {
            // A mixed-direction run can put the logical end away from the visual line edge.
            stop->break_bytes = state->break_bytes;
            carets->stops[edge].break_edge = true;
            return;
        }
    }
}

static void finish_line(LayoutState *state, size_t glyph_start, size_t caret_start, double width)
{
    const TextLayoutOptions *options = state->options;
    double extra = (options->bounded ? options->width : 0) - width;
    if (options->legacy) extra = fmax(0, extra);
    double offset = extra * (options->align % 3) / 2;
    if (offset != 0) {
        for (size_t i = glyph_start; i < state->layout->count; ++i) {
            state->layout->glyphs[i].x += offset;
        }
    }
    if (state->carets) {
        for (size_t i = caret_start; i < state->carets->count; ++i) {
            TextCaretStop *stop = &state->carets->stops[i];
            stop->position.x = fmin(width, stop->position.x) + offset;
        }
        if (state->break_bytes) mark_line_break(state, caret_start);
    }
    state->layout->width = fmax(state->layout->width, options->legacy ? width + extra : width);
    ++state->lines;
    state->layout->height += state->line_height;
    state->baseline += state->line_height;
}

static bool line_break_after(uint32_t codepoint)
{
    hb_unicode_funcs_t *unicode = hb_unicode_funcs_get_default();
    hb_script_t script = hb_unicode_script(unicode, codepoint);
    return codepoint == ' ' || codepoint == '-' || codepoint == 0x200b ||
           script == HB_SCRIPT_HAN || script == HB_SCRIPT_HIRAGANA || script == HB_SCRIPT_KATAKANA;
}

static size_t cluster_at(const LayoutState *state, size_t index)
{
    return state->boundaries ? state->boundaries[index].cluster : index;
}

static bool wrap_space(const LayoutState *state, size_t index)
{
    size_t start = cluster_at(state, index);
    return state->points[start] == ' ' && cluster_at(state, index + 1) == start + 1;
}

// The paragraph supplies an estimate. A new line can change kerning,
// ligatures, joining forms and the visual order of overlapping bitmap cells.
static size_t estimate_line(const LayoutState *state, const double *advances, size_t first,
                            size_t line, size_t end)
{
    size_t last_break = line, line_start = cluster_at(state, line);
    double advance = 0;
    for (size_t i = line; i < end; ++i) {
        size_t begin = cluster_at(state, i), after = cluster_at(state, i + 1);
        double prior = advance;
        for (size_t j = begin; j < after; ++j) advance += advances[j - first];
        // Subtract trailing spacing once, as in shape_line. Allow for
        // rounding when summing a directional run in the opposite order.
        double width = advance - state->options->spacing;
        double tolerance = 4 * DBL_EPSILON * (double)(after - line_start) * advance;
        if (i > line && advance > prior && width > state->options->width + tolerance) {
            if (wrap_space(state, i)) {
                do { ++i; } while (i < end && wrap_space(state, i));
                return i;
            }
            return last_break > line ? last_break : i;
        }
        if (line_break_after(state->points[begin])) last_break = i + 1;
    }
    return end;
}

static const char *wrap_lines(LayoutState *state, SBParagraphRef paragraph, size_t first, size_t end,
                              const double *advances)
{
    size_t line = boundary_index(state, first), stop = boundary_index(state, end);
    while (line < stop) {
        size_t limit = estimate_line(state, advances, first, line, stop);
        size_t start = state->layout->count;
        size_t caret_start = state->carets ? state->carets->count : 0;
        size_t low = line + 1, high = limit;
        bool retry = false;
        for (;;) {
            size_t content = limit;
            while (content > line && wrap_space(state, content - 1)) --content;
            double width;
            const char *failure = shape_line(state, paragraph, cluster_at(state, line), cluster_at(state, content),
                                             cluster_at(state, limit), false, &width);
            if (failure) return failure;
            bool fits = width <= state->options->width || content <= line + 1;
            if (fits && (!retry || limit == high)) {
                finish_line(state, start, caret_start, width);
                break;
            }
            state->layout->count = start;
            if (state->carets) state->carets->count = caret_start;
            if (fits) {
                low = limit;
            } else {
                high = content - 1;
                if (!retry) {
                    // Prefer a word boundary. Usually just the final character
                    // needs moving. Bound further retries by bisecting the run.
                    for (size_t i = high; i > line; --i) {
                        if (line_break_after(state->points[cluster_at(state, i - 1)])) {
                            high = i;
                            break;
                        }
                    }
                    limit = high;
                    retry = true;
                    continue;
                }
            }
            limit = low + (high - low + 1) / 2;
        }
        line = limit;
    }
    return NULL;
}

static const char *layout_paragraph(LayoutState *state, size_t first, size_t end, SBAlgorithmRef algorithm)
{
    size_t start = state->layout->count;
    size_t caret_start = state->carets ? state->carets->count : 0;
    if (first == end) {
        double width;
        const char *failure = shape_line(state, NULL, first, end, end, false, &width);
        if (!failure) finish_line(state, start, caret_start, width);
        return failure;
    }
    SBLevel level = state->options->direction == TEXT_DIRECTION_RTL ? 1 :
                    state->options->direction == TEXT_DIRECTION_LTR ? 0 : SBLevelDefaultLTR;
    SBParagraphRef paragraph = algorithm ? SBAlgorithmCreateParagraph(algorithm, first, end - first, level) : NULL;
    if (algorithm && !paragraph) {
        return "cannot allocate bidirectional paragraph";
    }
    double width;
    const char *failure = shape_line(state, paragraph, first, end, end, state->options->bounded, &width);
    if (failure || !state->options->bounded || width <= state->options->width) {
        if (!failure) {
            finish_line(state, start, caret_start, width);
        }
        if (paragraph) SBParagraphRelease(paragraph);
        return failure;
    }
    failure = prepare_boundaries(state, NULL);
    if (!failure) {
        double *advances = calloc(end - first, sizeof *advances);
        if (!advances) {
            failure = "out of memory preparing wrapped text";
        } else {
            for (size_t i = start; i < state->layout->count; ++i) {
                const TextGlyph *glyph = &state->layout->glyphs[i];
                advances[glyph->cluster - first] += glyph->advance;
            }
            state->layout->count = start;
            failure = wrap_lines(state, paragraph, first, end, advances);
            free(advances);
        }
    }
    if (paragraph) SBParagraphRelease(paragraph);
    return failure;
}

// Printable ASCII in a left-to-right paragraph always forms one level-zero run.
// Keep direction resolution for controls, explicit RTL and all other scripts.
static bool single_forward_run(Text input)
{
    for (size_t i = 0; i < input.length; ++i) {
        unsigned char byte = (unsigned char)input.data[i];
        if (byte < 0x20 || byte > 0x7e) return false;
    }
    return true;
}

// Texture advances scale linearly. Scale the entire span once so that a
// fractional cell gap repeated over several rows can land on an exact pixel.
static double texture_span(const LayoutState *state, double row, bool trailing_gap)
{
    double below = (double)(state->lines - 1) - row;
    double cells = below + (trailing_gap ? 1 : 0);
    double gaps = state->options->legacy ? cells : below;
    double size = state->layout->size;
    double distance = font_metrics(state->font->primary, cells * size).advance + gaps * state->options->line_spacing;
    return trailing_gap ? distance : size + distance;
}

static void align_texture_bottom(LayoutState *state, double bottom, bool trailing_gap)
{
    TextLayout *layout = state->layout;
    layout->offset_y = bottom;
    double row = -1, y = 0;
    for (size_t i = 0; i < layout->count; ++i) {
        TextGlyph *glyph = &layout->glyphs[i];
        if (glyph->bottom_relative) {
            if (glyph->y != row) {
                row = glyph->y;
                y = layout->ascent - texture_span(state, row, trailing_gap);
            }
            glyph->y = y;
        } else {
            // Scalable fallbacks carry the shaper's vertical offset in pixels.
            glyph->y -= layout->height;
        }
    }
    if (state->carets) {
        for (size_t i = 0; i < state->carets->count; ++i) {
            Vec2 *point = &state->carets->stops[i].position;
            point->y = bottom + (layout->ascent - texture_span(state, point->y, trailing_gap));
        }
    }
}

static const char *layout_text(const Font *font, Text input, const TextLayoutOptions *options,
                               TextLayout *result, TextCaretMap *carets, int64_t *visible)
{
    *result = (TextLayout){0};
    if (carets) *carets = (TextCaretMap){0};
    if (!(options->size >= 0 && options->size <= FONT_MAX_TEXT_SIZE &&
          options->spacing >= 0 && options->spacing <= 1024 && options->line_spacing >= 0 && options->line_spacing <= 1024)) {
        return "text size or spacing is outside the supported range";
    }
    if (!(options->width >= 0 && options->width <= 1e6 && options->height >= 0 && options->height <= 1e9)) {
        return "text bounds are outside the supported range";
    }
    result->size = font_size(font, options->size);
    if (!input.length) {
        if (carets) {
            LayoutState empty = {.carets = carets, .baseline = result->size};
            if (!append_caret(&empty, (GraphemeBoundary){0}, 0, true, options->direction == TEXT_DIRECTION_RTL)) {
                return "out of memory preparing empty text caret";
            }
        }
        return NULL;
    }
    double size = result->size;
    if (size < 1) {
        return "text size must be at least one pixel";
    }
    const char *failure = font_prepare(font->primary, size);
    if (failure) {
        return failure;
    }
    FontMetrics metrics = font_metrics(font->primary, size);
    result->ascent = metrics.ascent;
    result->line_height = metrics.advance + options->line_spacing;
    LayoutState state = {.input = input, .font = font, .layout = result, .options = options, .carets = carets, .baseline = result->ascent,
                         .line_height = result->line_height,
                         .bottom_texture = !font->primary->face && options->align >= TEXT_ALIGN_BOTTOM_LEFT};
    failure = decode_text(input, &state);
    size_t initial = state.length < INITIAL_TEXT_CAPACITY ? state.length : INITIAL_TEXT_CAPACITY;
    if (!failure && !reserve(&result->glyphs, &result->capacity, initial, sizeof *result->glyphs)) {
        failure = "text layout exceeds available glyph memory";
    }
    if (!failure && (carets || state.color_sequences)) failure = prepare_boundaries(&state, NULL);
    if (!failure) {
        CharacterCoverage coverage[COVERAGE_COUNT];
        if (state.length >= COVERAGE_COUNT) {
            memset(coverage, 0, sizeof coverage);
            state.coverage = coverage;
        }
        SBCodepointSequence sequence = {SBStringEncodingUTF32, state.points, state.length};
        bool forward = !carets && options->direction != TEXT_DIRECTION_RTL &&
                       input.length == state.length && single_forward_run(input);
        SBAlgorithmRef algorithm = forward ? NULL : SBAlgorithmCreate(&sequence);
        state.buffer = hb_buffer_create();
        if ((!forward && !algorithm) || !hb_buffer_allocation_successful(state.buffer)) {
            failure = "out of memory initializing text layout";
        } else {
            size_t paragraph = 0;
            for (size_t i = 0; i <= state.length && !failure; ++i) {
                if (i == state.length || state.points[i] == '\n') {
                    failure = layout_paragraph(&state, paragraph, i, algorithm);
                    paragraph = i + 1;
                }
            }
        }
        if (algorithm) {
            SBAlgorithmRelease(algorithm);
        }
        hb_buffer_destroy(state.buffer);
    }
    if (!failure) {
        double height = options->bounded ? options->height : 0;
        double advance = options->legacy ? result->line_height : metrics.advance;
        bool trailing_gap = advance > metrics.ascent;
        if (!font->primary->face) {
            // Tight spacing may overlap rows but never trims the last cell.
            result->height = texture_span(&state, 0, trailing_gap);
        } else if (!options->legacy) {
            result->height -= options->line_spacing;
        }
        if (state.bottom_texture) {
            align_texture_bottom(&state, height, trailing_gap);
        } else {
            result->offset_y = (height - result->height) * (options->align / 3) / 2;
            if (carets && result->offset_y != 0) {
                for (size_t i = 0; i < carets->count; ++i) carets->stops[i].position.y += result->offset_y;
            }
        }
    }
    // Reveal only complete graphemes without changing line shaping, glyph
    // clusters or caret positions. decode_text already folds CRLF.
    if (!failure && visible && *visible > 0 && (uint64_t)*visible < state.length) {
        size_t cut = (size_t)*visible;
        if (state.points[cut - 1] >= 0x80 || state.points[cut] >= 0x80) {
            failure = prepare_boundaries(&state, visible);
            if (!failure && state.boundaries) {
                size_t i = boundary_index(&state, cut);
                if (state.boundaries[i].cluster != cut) *visible = state.boundaries[i - 1].cluster;
            }
        }
    }
    free(state.runs);
    free(state.points);
    free(state.boundaries);
    if (failure) {
        text_layout_destroy(result);
        if (carets) text_caret_map_destroy(carets);
    }
    return failure;
}

const char *text_layout(const Font *font, Text input, const TextLayoutOptions *options, TextLayout *result)
{
    return layout_text(font, input, options, result, NULL, NULL);
}

// Keep one short display layout and, only when needed, a separate reveal.
// A dialogue advancing one character per frame should not evict a static HUD.
// The glyphs refer to faces owned by this revision of the font.
_Static_assert(INITIAL_TEXT_CAPACITY <= UINT8_MAX + 1, "reveal offsets must fit one byte");
typedef struct TextLayoutCache {
    uint64_t revision;
    TextLayoutOptions options;
    TextLayout layout;
    size_t length;
    char bytes[INITIAL_TEXT_CAPACITY];
    bool reveal_ready;
    uint8_t backtrack[INITIAL_TEXT_CAPACITY];
} TextLayoutCache;

static void forget_layout(TextLayoutCache **slot, uint64_t revision)
{
    if (*slot && (*slot)->revision == revision) {
        text_layout_destroy(&(*slot)->layout);
        free(*slot);
        *slot = NULL;
    }
}

void text_layout_forget(const Font *font)
{
    FontStore *store = font->primary->store;
    if (store) {
        forget_layout(&store->last_layout, font_revision(font));
        forget_layout(&store->last_reveal, font_revision(font));
    }
}

static bool same_options(const TextLayoutOptions *a, const TextLayoutOptions *b)
{
    return a->size == b->size && a->width == b->width && a->height == b->height &&
           a->bounded == b->bounded && a->legacy == b->legacy && a->spacing == b->spacing &&
           a->line_spacing == b->line_spacing && a->align == b->align && a->direction == b->direction;
}

static bool matches_layout(const TextLayoutCache *cache, uint64_t revision, Text input, const TextLayoutOptions *options)
{
    return cache && cache->revision == revision && same_options(&cache->options, options) &&
           text_equal((Text){cache->bytes, cache->length}, input);
}

const char *text_display_layout(const Font *font, Text input, const TextLayoutOptions *options,
                                TextLayout *scratch, const TextLayout **result)
{
    return text_display_reveal(font, input, options, scratch, result, NULL);
}

const char *text_display_reveal(const Font *font, Text input, const TextLayoutOptions *options,
                                TextLayout *scratch, const TextLayout **result, int64_t *visible)
{
    *result = scratch;
    FontStore *store = font->primary->store;
    if (!store || !input.length || input.length > INITIAL_TEXT_CAPACITY) {
        return layout_text(font, input, options, scratch, NULL, visible);
    }
    uint64_t revision = font_revision(font);
    TextLayoutCache **slot = &store->last_layout;
    bool hit = matches_layout(*slot, revision, input, options);
    if (visible && !hit) {
        slot = &store->last_reveal;
        hit = matches_layout(*slot, revision, input, options);
    }
    TextLayoutCache *cache = *slot;
    if (hit) {
        // Only repeated partial reveals need a table. UTF-8 byte length
        // bounds the number of code points even after folding CRLF.
        if (visible && *visible > 0 && (uint64_t)*visible < input.length) {
            if (!cache->reveal_ready) {
                memset(cache->backtrack, 0, sizeof cache->backtrack);
                if (!ascii_text(input)) {
                    LayoutState state = {.input = input, .font = font};
                    const char *failure = read_boundaries(&state, false, NULL, cache->backtrack);
                    if (failure) return text_reveal_layout(font, input, options, scratch, visible);
                }
                cache->reveal_ready = true;
            }
            *visible -= cache->backtrack[*visible];
        }
        *result = &cache->layout;
        return NULL;
    }

    const char *failure = layout_text(font, input, options, scratch, NULL, visible);
    if (failure || scratch->capacity > INITIAL_TEXT_CAPACITY) return failure;
    if (!cache) {
        cache = malloc(sizeof *cache);
        if (!cache) return NULL;
        *slot = cache;
    } else {
        text_layout_destroy(&cache->layout);
    }
    memcpy(cache->bytes, input.data, input.length);
    cache->length = input.length;
    cache->reveal_ready = false;
    cache->revision = revision;
    cache->options = *options;
    cache->layout = *scratch;
    *scratch = (TextLayout){0};
    *result = &cache->layout;
    return NULL;
}

const char *text_reveal_layout(const Font *font, Text input, const TextLayoutOptions *options,
                               TextLayout *result, int64_t *visible)
{
    return layout_text(font, input, options, result, NULL, visible);
}

const char *text_edit_layout(const Font *font, Text input, const TextLayoutOptions *options,
                            TextLayout *result, TextCaretMap *carets)
{
    return layout_text(font, input, options, result, carets, NULL);
}
