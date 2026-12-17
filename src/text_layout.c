#include "text_layout.h"
#include "font_internal.h"

#include <SheenBidi/SheenBidi.h>

#include <math.h>
#include <stdlib.h>

enum { TEXT_CODEPOINT_LIMIT = 1024 * 1024 };

typedef struct {
    size_t first;
    size_t end;
    FontBacking *face;
    hb_script_t script;
} ShapeRun;

typedef struct {
    const Font *font;
    const TextLayoutOptions *options;
    TextLayout *layout;
    hb_buffer_t *buffer;
    uint32_t *points;
    size_t length;
    ShapeRun *runs;
    size_t run_capacity;
    double baseline;
    double line_height;
} LayoutState;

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

static const char *decode_text(Text text, LayoutState *state)
{
    if (text.length > TEXT_CODEPOINT_LIMIT * 4) {
        return "text input exceeds the layout limit";
    }
    SBCodepointSequence sequence = {SBStringEncodingUTF8, text.data, text.length};
    size_t capacity = 0;
    for (SBUInteger offset = 0; offset < sequence.stringLength;) {
        if (!utf8_width(text.data + offset, text.length - offset)) {
            return "invalid UTF-8 while laying out text";
        }
        SBCodepoint cp = SBCodepointSequenceGetCodepointAt(&sequence, &offset);
        if (cp == '\r') {
            if (offset < text.length && text.data[offset] == '\n') {
                ++offset;
            }
            cp = '\n';
        } else if (cp == 0x2028 || cp == 0x2029) {
            cp = '\n';
        } else if (cp == '\t') {
            cp = ' ';
        }
        if (state->length == TEXT_CODEPOINT_LIMIT ||
            !reserve(&state->points, &capacity, state->length + 1, sizeof *state->points)) {
            return "text input exceeds the layout limit or available memory";
        }
        state->points[state->length++] = cp;
    }
    return NULL;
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
        !reserve(&layout->glyphs, &layout->capacity, layout->count + 1, sizeof *layout->glyphs)) {
        return false;
    }
    layout->glyphs[layout->count++] = glyph;
    return true;
}

static bool shape_bitmap(LayoutState *state, ShapeRun run, bool rtl, double *pen)
{
    double scale = state->layout->size / run.face->bitmap_height;
    for (size_t i = 0; i < run.end - run.first; ++i) {
        size_t position = rtl ? run.end - i - 1 : run.first + i;
        uint32_t cp = state->points[position];
        uint32_t index = font_bitmap_index(run.face, cp);
        if (!index && cp != ' ') {
            index = font_bitmap_index(run.face, '?');
        }
        double advance = (index ? run.face->bitmap[index - 1].advance : run.face->bitmap_options.space_width) * scale;
        advance += state->options->spacing;
        TextGlyph glyph = {run.face, index, (uint32_t)position, (uint32_t)(position + 1), rtl,
                           *pen, state->baseline, advance};
        if (!append_glyph(state->layout, glyph)) {
            return false;
        }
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
    hb_buffer_add_utf32(buffer, state->points, (int)state->length, (unsigned)run.first, (int)(run.end - run.first));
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
        uint32_t cluster = info[i].cluster;
        if (cluster < run.first || cluster >= run.end) {
            return "invalid shaped glyph cluster";
        }
        if (!rtl) {
            through = next < count ? info[next].cluster : (uint32_t)run.end;
        }
        for (unsigned j = i; j < next; ++j) {
            double advance = offsets[j].x_advance / 64.0;
            if (j + 1 == next) {
                advance += state->options->spacing;
            }
            TextGlyph glyph = {run.face, info[j].codepoint, cluster, through, rtl,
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

static const char *shape_bidi_run(LayoutState *state, SBRun run, size_t line_start, size_t line_end, double *pen)
{
    hb_unicode_funcs_t *unicode = hb_unicode_funcs_get_default();
    size_t count = 0;
    FontBacking *previous = NULL;
    for (size_t i = run.offset; i < run.offset + run.length; ++i) {
        uint32_t cp = state->points[i];
        FontBacking *face = font_pick(state->font, cp, combining(unicode, cp) ? previous : NULL);
        hb_script_t script = hb_unicode_script(unicode, cp);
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

static const char *shape_line(LayoutState *state, SBParagraphRef paragraph, size_t first, size_t end, double *width)
{
    *width = 0;
    if (first == end) {
        return NULL;
    }
    SBLineRef line = SBParagraphCreateLine(paragraph, first, end - first);
    if (!line) {
        return "cannot allocate bidirectional text line";
    }
    const SBRun *runs = SBLineGetRunsPtr(line);
    size_t count = SBLineGetRunCount(line);
    const char *failure = NULL;
    size_t before = state->layout->count;
    for (size_t i = 0; i < count && !failure; ++i) {
        failure = shape_bidi_run(state, runs[i], first, end, width);
    }
    if (state->layout->count > before) {
        *width = fmax(0, *width - state->options->spacing);
    }
    SBLineRelease(line);
    return failure;
}

static void finish_line(LayoutState *state, size_t glyph_start, double width)
{
    double display = fmax(width, state->options->wrap);
    double extra = display - width;
    double offset = state->options->align == TEXT_ALIGN_CENTER ? extra / 2 :
                    state->options->align == TEXT_ALIGN_RIGHT ? extra : 0;
    for (size_t i = glyph_start; i < state->layout->count; ++i) {
        state->layout->glyphs[i].x += offset;
    }
    state->layout->width = fmax(state->layout->width, display);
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

static const char *layout_paragraph(LayoutState *state, size_t first, size_t end, SBAlgorithmRef algorithm)
{
    size_t start = state->layout->count;
    if (first == end) {
        finish_line(state, start, 0);
        return NULL;
    }
    SBLevel level = state->options->direction == TEXT_DIRECTION_RTL ? 1 :
                    state->options->direction == TEXT_DIRECTION_LTR ? 0 : SBLevelDefaultLTR;
    SBParagraphRef paragraph = SBAlgorithmCreateParagraph(algorithm, first, end - first, level);
    if (!paragraph) {
        return "cannot allocate bidirectional paragraph";
    }
    double width;
    const char *failure = shape_line(state, paragraph, first, end, &width);
    if (failure || state->options->wrap == 0 || width <= state->options->wrap) {
        if (!failure) {
            finish_line(state, start, width);
        }
        SBParagraphRelease(paragraph);
        return failure;
    }
    double *advances = calloc(end - first, sizeof *advances);
    if (!advances) {
        SBParagraphRelease(paragraph);
        return "out of memory preparing wrapped text";
    }
    for (size_t i = start; i < state->layout->count; ++i) {
        TextGlyph glyph = state->layout->glyphs[i];
        advances[glyph.cluster - first] += glyph.advance;
    }
    state->layout->count = start;
    for (size_t line = first; line < end && !failure;) {
        size_t last_break = line, limit = line;
        double advance = 0;
        while (limit < end) {
            double next = advances[limit - first];
            if (limit > line && next > 0 && advance + next - state->options->spacing > state->options->wrap) {
                if (state->points[limit] == ' ') {
                    do {
                        ++limit;
                    } while (limit < end && state->points[limit] == ' ');
                    last_break = limit;
                }
                break;
            }
            advance += next;
            if (line_break_after(state->points[limit])) {
                last_break = limit + 1;
            }
            ++limit;
        }
        if (limit < end && last_break > line) {
            limit = last_break;
        }
        size_t content = limit;
        while (content > line && state->points[content - 1] == ' ') {
            --content;
        }
        start = state->layout->count;
        failure = shape_line(state, paragraph, line, content, &width);
        if (!failure) {
            finish_line(state, start, width);
        }
        line = limit;
    }
    free(advances);
    SBParagraphRelease(paragraph);
    return failure;
}

const char *text_layout(const Font *font, Text input, const TextLayoutOptions *options, TextLayout *result)
{
    *result = (TextLayout){0};
    if (!(options->size >= 0 && options->size <= FONT_MAX_TEXT_SIZE && options->wrap >= 0 && options->wrap <= 1e6 &&
          options->spacing >= 0 && options->spacing <= 1024 && options->line_spacing >= 0 && options->line_spacing <= 1024)) {
        return "text size, wrapping or spacing is outside the supported range";
    }
    result->size = font_size(font, options->size);
    if (!input.length) {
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
    LayoutState state = {.font = font, .layout = result, .options = options, .baseline = result->ascent,
                         .line_height = result->line_height};
    failure = decode_text(input, &state);
    if (!failure) {
        SBCodepointSequence sequence = {SBStringEncodingUTF32, state.points, state.length};
        SBAlgorithmRef algorithm = SBAlgorithmCreate(&sequence);
        state.buffer = hb_buffer_create();
        if (!algorithm || !hb_buffer_allocation_successful(state.buffer)) {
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
    free(state.runs);
    free(state.points);
    if (failure) {
        text_layout_destroy(result);
    }
    return failure;
}
