#include "font_internal.h"
#include "text_layout.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        goto done; \
    } \
} while (0)

static bool display_layout_reuse(void)
{
    bool ok = false;
    FontStore store = {0};
    Font *font = NULL, *other = NULL;
    TextLayout scratch = {0};
    const TextLayout *view;
    TextLayoutOptions options = {.size = 18};
    char label[] = "WWW";
    CHECK(!font_default(&store, &font));
    FT_Int major, minor, patch;
    FT_Library_Version(store.freetype, &major, &minor, &patch);
    printf("Linked FreeType %d.%d.%d\n", major, minor, patch);
    CHECK(major == FREETYPE_MAJOR && minor == FREETYPE_MINOR && patch == FREETYPE_PATCH);
    CHECK(!font_clone(font, &other));
    CHECK(!text_display_layout(font, text_from_cstr(label), &options, &scratch, &view));
    CHECK(view != &scratch && !scratch.glyphs && view->count == 3);
    const TextGlyph *first = view->glyphs;
    double width = view->width;
    memcpy(label, "iii", 3);
    CHECK(!text_display_layout(font, text_from_cstr("WWW"), &options, &scratch, &view));
    CHECK(view->glyphs == first && view->width == width);
    CHECK(!text_display_layout(font, text_from_cstr(label), &options, &scratch, &view));
    CHECK(view->width < width);
    double narrow = view->width;
    options.spacing = 2;
    CHECK(!text_display_layout(font, text_from_cstr(label), &options, &scratch, &view));
    CHECK(view->width == narrow + 4);
    options.bounded = true;
    options.width = narrow + 4;
    options.height = 100;
    options.align = TEXT_ALIGN_BOTTOM_RIGHT;
    CHECK(!text_display_layout(font, text_from_cstr(label), &options, &scratch, &view));
    CHECK(view->offset_y == 100 - view->height);
    options.width = 1;
    CHECK(!text_display_layout(font, text_from_cstr(label), &options, &scratch, &view));
    CHECK(view->height == 3 * view->line_height);
    options.size = -1;
    CHECK(text_display_layout(font, text_from_cstr(label), &options, &scratch, &view));
    options = (TextLayoutOptions){.size = 18};
    char large[1024];
    memset(large, 'i', sizeof large);
    CHECK(!text_display_layout(font, (Text){large, sizeof large}, &options, &scratch, &view));
    CHECK(view == &scratch && view->count == sizeof large);
    text_layout_destroy(&scratch);
    CHECK(!text_display_layout(other, text_from_cstr(label), &options, &scratch, &view));
    CHECK(view->width == narrow);
    font_destroy(font);
    font = NULL;
    CHECK(store.last_layout);
    font_destroy(other);
    other = NULL;
    CHECK(!store.last_layout);
    ok = true;

done:
    text_layout_destroy(&scratch);
    font_destroy(other);
    font_destroy(font);
    font_store_destroy(&store);
    return ok;
}

static bool hard_breaks(Font *font)
{
    bool ok = false;
    TextLayout layout = {0}, reference = {0};
    TextCaretMap carets = {0};
    Text mixed = text_from_cstr("\x1c" "A\x1d\x1e" "B\xc2\x85\r\nA\xe2\x80\xa8" "B\xe2\x80\xa9");
    Text plain = text_from_cstr("\nA\n\nB\n\nA\nB\n");
    // The source byte offsets retain the original separators, even for CRLF.
    const size_t offsets[] = {0, 1, 2, 3, 4, 5, 7, 9, 10, 13, 14, 17};
    TextLayoutOptions options = {.size = 16, .bounded = true, .width = 80, .height = 180,
                                 .align = TEXT_ALIGN_CENTER, .line_spacing = 0.5};
    CHECK(!text_layout(font, plain, &options, &reference));
    CHECK(!text_edit_layout(font, mixed, &options, &layout, &carets));
    CHECK(carets.count == sizeof offsets / sizeof *offsets);
    CHECK(layout.count == 4 && layout.count == reference.count);
    CHECK(layout.width == reference.width && layout.height == reference.height);
    for (size_t i = 0; i < layout.count; ++i) {
        CHECK(layout.glyphs[i].cluster == reference.glyphs[i].cluster);
        CHECK(layout.glyphs[i].through == reference.glyphs[i].through);
        CHECK(layout.glyphs[i].x == reference.glyphs[i].x && layout.glyphs[i].y == reference.glyphs[i].y);
    }
    for (size_t i = 0; i < carets.count; ++i) {
        CHECK(carets.stops[i].offset == offsets[i]);
        bool newline = i < plain.length && plain.data[i] == '\n';
        CHECK(carets.stops[i].break_edge == newline);
        CHECK(carets.stops[i].break_bytes == (newline ? offsets[i + 1] - offsets[i] : 0));
    }
    text_layout_destroy(&layout);
    for (int64_t i = 0; i <= (int64_t)plain.length; ++i) {
        int64_t visible = i;
        CHECK(!text_reveal_layout(font, mixed, &options, &layout, &visible));
        CHECK(visible == i && layout.count == reference.count && layout.height == reference.height);
        text_layout_destroy(&layout);
    }
    ok = true;

done:
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);
    text_layout_destroy(&reference);
    return ok;
}

static bool texture_carets(Font *font)
{
    bool ok = false;
    TextLayout layout = {0};
    TextCaretMap carets = {0};
    TextLayoutOptions options = {.size = 10, .bounded = true, .width = 30, .height = 120,
                                 .line_spacing = 0.8, .align = TEXT_ALIGN_BOTTOM_RIGHT};
    CHECK(!text_edit_layout(font, text_from_cstr("A\nB\nA"), &options, &layout, &carets));
    CHECK(layout.count == 3 && carets.count == 6);
    CHECK(fabs(layout.height - 31.6) < 1e-12);
    for (size_t i = 0; i < layout.count; ++i) {
        double y = options.height - (double)(2 - i) * layout.line_height;
        CHECK(layout.offset_y + layout.glyphs[i].y == y);
        CHECK(carets.stops[i * 2].position.y == y && carets.stops[i * 2 + 1].position.y == y);
    }
    ok = true;

done:
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);
    return ok;
}

static bool texture_font_reuse(void)
{
    bool ok = false;
    FontStore store = {0};
    Image *sheet = NULL;
    Font *regular = NULL, *first = NULL, *same = NULL, *spaced = NULL, *reordered = NULL, *edited = NULL;
    TextureFontOptions options = {0};
    Text letters = text_from_cstr("AB");
    TextLayout scratch = {0};
    const TextLayout *view;
    TextLayoutOptions settings = {.size = 16};
    Text omega = text_from_cstr("Ω");
    uint32_t pixel;
    CHECK(!image_create(5, 3, UINT32_C(0xff00ffff), &sheet));
    CHECK(!image_set_pixel(sheet, 1, 1, UINT32_C(0x111111ff)));
    CHECK(!image_set_pixel(sheet, 3, 1, UINT32_C(0x222222ff)));
    CHECK(!font_default(&store, &regular));
    CHECK(!font_texture(&store, sheet, letters, options, &first));
    CHECK(hard_breaks(first));
    CHECK(texture_carets(first));
    CHECK(!text_display_layout(first, omega, &settings, &scratch, &view));
    CHECK(view->count == 1 && view->glyphs[0].face == first->primary);
    int64_t visible = 1;
    CHECK(!text_display_reveal(first, text_from_cstr("ΩA"), &settings, &scratch, &view, &visible));
    CHECK(store.last_reveal && view->glyphs[0].face == first->primary);
    CHECK(!font_add_fallback(first, regular));
    CHECK(!store.last_layout && !store.last_reveal);
    CHECK(!text_display_reveal(first, text_from_cstr("ΩA"), &settings, &scratch, &view, &visible));
    CHECK(view->glyphs[0].face == regular->primary);
    CHECK(!text_display_layout(first, omega, &settings, &scratch, &view));
    CHECK(view->count == 1 && view->glyphs[0].face == regular->primary);
    CHECK(!font_texture(&store, sheet, letters, options, &same));
    CHECK(first != same && first->primary == same->primary && same->fallback_count == 0);
    CHECK(!font_texture(&store, sheet, letters, (TextureFontOptions){.spacing = 1}, &spaced));
    CHECK(spaced->primary != first->primary);
    CHECK(!font_texture(&store, sheet, text_from_cstr("BA"), options, &reordered));
    CHECK(reordered->primary != first->primary);
    CHECK(!image_set_pixel(sheet, 1, 1, UINT32_C(0xffffffff)));
    CHECK(!font_texture(&store, sheet, letters, options, &edited));
    CHECK(edited->primary != first->primary);
    image_destroy(sheet);
    sheet = NULL;
    font_destroy(first);
    first = NULL;
    CHECK(!image_get_pixel(same->primary->bitmap[0].image, 0, 0, &pixel) && pixel == UINT32_C(0x111111ff));
    CHECK(!image_get_pixel(edited->primary->bitmap[0].image, 0, 0, &pixel) && pixel == UINT32_MAX);
    CHECK(!text_display_layout(same, omega, &settings, &scratch, &view));
    CHECK(view->count == 1 && view->glyphs[0].face == same->primary);
    CHECK(!font_add_fallback(same, regular));
    CHECK(same->fallback_count == 1);
    ok = true;

done:
    text_layout_destroy(&scratch);
    font_destroy(edited);
    font_destroy(reordered);
    font_destroy(spaced);
    font_destroy(same);
    font_destroy(first);
    font_destroy(regular);
    image_destroy(sheet);
    font_store_destroy(&store);
    return ok;
}

static bool editing_carets(Font *font)
{
    bool ok = false;
    TextLayout layout = {0};
    TextCaretMap carets = {0};
    TextLayoutOptions options = {.size = 20};
    Text logical = text_from_cstr("é🇨🇦👍🏽\r\nX");
    static const uint32_t graphemes[] = {0, 3, 11, 19, 21, 22};
    CHECK(!text_edit_layout(font, logical, &options, &layout, &carets));
    CHECK(carets.count == sizeof graphemes / sizeof *graphemes);
    for (size_t i = 0; i < carets.count; ++i) {
        CHECK(carets.stops[i].offset == graphemes[i]);
    }
    CHECK(carets.stops[3].position.y < carets.stops[4].position.y);
    size_t step;
    CHECK(!text_grapheme_step(logical, 21, false, &step) && step == 19);
    CHECK(!text_grapheme_step(logical, 3, true, &step) && step == 11);
    CHECK(!text_grapheme_snap(text_from_cstr("AéZ"), 2, &step) && step == 4);
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);

    static const uint32_t visual[] = {0, 1, 2, 6, 4, 2, 6, 7, 8};
    CHECK(!text_edit_layout(font, text_from_cstr("X אב Y"), &options, &layout, &carets));
    CHECK(carets.count == sizeof visual / sizeof *visual);
    for (size_t i = 0; i < carets.count; ++i) {
        CHECK(carets.stops[i].offset == visual[i]);
        CHECK(!i || carets.stops[i].position.x >= carets.stops[i - 1].position.x);
    }
    CHECK(carets.stops[2].position.x == carets.stops[3].position.x);
    CHECK(carets.stops[5].position.x == carets.stops[6].position.x);
    CHECK(carets.stops[2].position.x < carets.stops[4].position.x && carets.stops[4].position.x < carets.stops[5].position.x);
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);

    options.width = 2;
    options.bounded = true;
    CHECK(!text_edit_layout(font, text_from_cstr("éé"), &options, &layout, &carets));
    CHECK(carets.count == 4);
    CHECK(carets.stops[0].offset == 0 && carets.stops[1].offset == 3);
    CHECK(carets.stops[2].offset == 3 && carets.stops[3].offset == 6);
    CHECK(carets.stops[1].position.y < carets.stops[2].position.y);
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);

    options.width = 30;
    options.size = 24;
    CHECK(!text_edit_layout(font, text_from_cstr("AVA"), &options, &layout, &carets));
    CHECK(layout.count == 3 && layout.width <= options.width);
    CHECK(layout.height == 3 * layout.line_height && carets.count == 6);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(carets.stops[2 * i].offset == i && carets.stops[2 * i + 1].offset == i + 1);
        CHECK(carets.stops[2 * i].position.y == layout.glyphs[i].y);
    }
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);

    options.bounded = false;
    Text ascii = text_from_cstr("A\r\nB\tC\rD\nE");
    CHECK(!text_edit_layout(font, ascii, &options, &layout, &carets));
    CHECK(carets.count == ascii.length);
    size_t offset = 0;
    for (size_t i = 0; i < carets.count; ++i) {
        CHECK(carets.stops[i].offset == offset);
        CHECK(!text_grapheme_step(ascii, offset, true, &offset));
    }
    CHECK(carets.stops[1].position.y < carets.stops[2].position.y);
    CHECK(carets.stops[2].position.y == carets.stops[4].position.y);
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);

    CHECK(text_edit_layout(font, text_from_cstr("A\xe2\x80"), &options, &layout, &carets));
    CHECK(!layout.count && !carets.count && !layout.glyphs && !carets.stops);
    ok = true;

done:
    text_caret_map_destroy(&carets);
    text_layout_destroy(&layout);
    return ok;
}

static bool reveal_limits(Font *font)
{
    bool ok = false;
    TextLayout all = {0}, part = {0};
    TextLayoutOptions options = {.size = 16};
    Text story = text_from_cstr("A🇨🇦é\r\n👩🏽‍🚀שָׁ!");
    // A, two regional indicators, e + acute, one newline, four emoji
    // components, three Hebrew scalars and the final punctuation.
    static const int64_t limits[] = {0, 1, 1, 3, 3, 5, 6, 6, 6, 6, 10, 10, 10, 13, 14, 15};
    for (int wrap = 0; wrap < 2; ++wrap) {
        options.bounded = wrap != 0;
        options.width = 12;
        CHECK(!text_layout(font, story, &options, &all));
        for (size_t i = 0; i < sizeof limits / sizeof *limits; ++i) {
            int64_t visible = (int64_t)i;
            CHECK(!text_reveal_layout(font, story, &options, &part, &visible));
            CHECK(visible == limits[i]);
            CHECK(part.width == all.width && part.height == all.height && part.count == all.count);
            for (size_t j = 0; j < all.count; ++j) {
                CHECK(part.glyphs[j].x == all.glyphs[j].x && part.glyphs[j].y == all.glyphs[j].y);
            }
            text_layout_destroy(&part);
        }
        text_layout_destroy(&all);
    }
    // Exercise growth beyond the initial estimate and a partial cut in
    // the middle of a long label. Regional indicators pair from the start.
    char label[600];
    memset(label, 'A', 300);
    static const char suffix[] = "🇨🇦🇬🇧🇯🇵é\r\nZ";
    memcpy(label + 300, suffix, sizeof suffix);
    static const int64_t tail[] = {300, 300, 302, 302, 304, 304, 306, 306, 308, 309, 310};
    options.bounded = false;
    for (size_t i = 0; i < sizeof tail / sizeof *tail; ++i) {
        int64_t visible = 300 + (int64_t)i;
        CHECK(!text_reveal_layout(font, text_from_cstr(label), &options, &part, &visible));
        CHECK(visible == tail[i] && part.count > 300);
        text_layout_destroy(&part);
    }
    ok = true;
done:
    text_layout_destroy(&part);
    text_layout_destroy(&all);
    return ok;
}

static bool cached_reveals(Font *font)
{
    bool ok = false;
    TextLayout scratch = {0};
    const TextLayout *view;
    TextLayoutOptions options = {.size = 16, .bounded = true, .width = 42};
    Text hud = text_from_cstr("Score");
    Text caption = text_from_cstr("A\r\né🇨🇦אב");
    CHECK(!text_display_layout(font, hud, &options, &scratch, &view));
    const TextGlyph *score = view->glyphs;
    int64_t visible = 3;
    CHECK(!text_display_reveal(font, caption, &options, &scratch, &view, &visible));
    CHECK(visible == 2 && view != &scratch && !scratch.glyphs);
    const TextGlyph *glyphs = view->glyphs;
    const int64_t cuts[] = {5, 8, 3, 4, 0, -1, INT64_MAX};
    const int64_t expected[] = {4, 8, 2, 4, 0, -1, INT64_MAX};
    for (size_t i = 0; i < sizeof cuts / sizeof *cuts; ++i) {
        CHECK(!text_display_layout(font, hud, &options, &scratch, &view));
        CHECK(view->glyphs == score);
        visible = cuts[i];
        CHECK(!text_display_reveal(font, caption, &options, &scratch, &view, &visible));
        CHECK(view->glyphs == glyphs && visible == expected[i]);
    }

    // A measured layout can serve a reveal. Replacing it clears the old cuts.
    CHECK(!text_display_layout(font, caption, &options, &scratch, &view));
    glyphs = view->glyphs;
    visible = 5;
    CHECK(!text_display_reveal(font, caption, &options, &scratch, &view, &visible));
    CHECK(view->glyphs == glyphs && visible == 4);
    CHECK(!text_display_layout(font, hud, &options, &scratch, &view));
    visible = 3;
    CHECK(!text_display_reveal(font, hud, &options, &scratch, &view, &visible));
    CHECK(visible == 3);

    char label[257];
    memset(label, 'i', sizeof label);
    memcpy(label + 253, "é", 3);
    options.bounded = false;
    for (size_t length = 256; length <= sizeof label; ++length) {
        for (int i = 0; i < 2; ++i) {
            visible = 254;
            CHECK(!text_display_reveal(font, (Text){label, length}, &options, &scratch, &view, &visible));
            CHECK(visible == 253 && (view == &scratch) == (length > 256));
            text_layout_destroy(&scratch);
        }
    }
    ok = true;
done:
    text_layout_destroy(&scratch);
    return ok;
}

static bool label_directions(Font *font)
{
    bool ok = false;
    TextLayout display = {0}, editor = {0}, reveal = {0};
    TextCaretMap carets = {0};
    const char *labels[] = {"~! [42] | Gate #7", "  +1,024.75% ", "[7] (0:42) -> ~", "office AV 123 / ffi",
                            "   ", "A\tB\r\n42", "code 42 אב (3)"};
    TextLayoutOptions options = {.size = 16, .spacing = 0.5, .line_spacing = 2,
                                 .align = TEXT_ALIGN_CENTER_RIGHT, .width = 45, .height = 120};
    for (size_t i = 0; i < sizeof labels / sizeof *labels; ++i) {
        Text input = text_from_cstr(labels[i]);
        for (int dir = 0; dir < TEXT_DIRECTION_COUNT; ++dir) {
            options.direction = (TextDirection)dir;
            for (int wrap = 0; wrap < 2; ++wrap) {
                options.bounded = wrap != 0;
                CHECK(!text_layout(font, input, &options, &display));
                // A partial reveal still shapes the entire line. Compare
                // against the editor path, which always resolves directions.
                int64_t visible = 2;
                CHECK(!text_reveal_layout(font, input, &options, &reveal, &visible));
                CHECK(visible == 2);
                CHECK(!text_edit_layout(font, input, &options, &editor, &carets));
                const TextLayout *views[] = {&display, &reveal};
                for (size_t v = 0; v < sizeof views / sizeof *views; ++v) {
                    const TextLayout *view = views[v];
                    CHECK(view->width == editor.width && view->height == editor.height &&
                          view->offset_y == editor.offset_y && view->count == editor.count);
                    for (size_t j = 0; j < view->count; ++j) {
                        TextGlyph a = view->glyphs[j], b = editor.glyphs[j];
                        CHECK(a.face == b.face && a.index == b.index && a.cluster == b.cluster &&
                              a.through == b.through && a.rtl == b.rtl && a.x == b.x && a.y == b.y &&
                              a.advance == b.advance);
                    }
                }
                text_layout_destroy(&reveal);
                text_layout_destroy(&display);
                text_layout_destroy(&editor);
                text_caret_map_destroy(&carets);
            }
        }
    }
    ok = true;
done:
    text_layout_destroy(&reveal);
    text_layout_destroy(&display);
    text_layout_destroy(&editor);
    text_caret_map_destroy(&carets);
    return ok;
}

int main(void)
{
    int status = 1;
    FontStore store = {0};
    Font *font = NULL;
    TextLayout layout = {0};
    TextLayoutOptions options = {.size = 20};
    CHECK(!font_default(&store, &font));
    CHECK(!text_layout(font, text_from_cstr("office"), &options, &layout));
    CHECK(layout.count < 6 && layout.width > 40 && layout.height > 20);
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("é"), &options, &layout));
    CHECK(layout.count == 1 && layout.glyphs[0].cluster == 0 && layout.glyphs[0].through == 2);
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("אבג"), &options, &layout));
    CHECK(layout.count == 3 && layout.glyphs[0].cluster == 2 && layout.glyphs[2].cluster == 0);
    CHECK(layout.glyphs[2].x > layout.glyphs[0].x);
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("abc אבג def"), &options, &layout));
    CHECK(layout.count == 11 && layout.glyphs[0].cluster == 0 && layout.glyphs[4].cluster == 6 &&
          layout.glyphs[6].cluster == 4 && layout.glyphs[10].cluster == 10);
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("سلام"), &options, &layout));
    CHECK(layout.count == 3 && layout.glyphs[0].cluster > layout.glyphs[2].cluster);
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("hello"), &options, &layout));
    double height = layout.height;
    options.width = layout.width + 3;
    options.bounded = true;
    options.align = TEXT_ALIGN_TOP_RIGHT;
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("hello hello"), &options, &layout));
    CHECK(layout.count == 10 && fabs(layout.height - height * 2) < 0.001);
    CHECK(layout.glyphs[0].x == 3 && layout.glyphs[5].x == 3);
    CHECK(label_directions(font));
    CHECK(display_layout_reuse());
    CHECK(texture_font_reuse());
    CHECK(hard_breaks(font));
    CHECK(editing_carets(font));
    CHECK(reveal_limits(font));
    CHECK(cached_reveals(font));
    status = 0;

done:
    text_layout_destroy(&layout);
    font_destroy(font);
    font_store_destroy(&store);
    return status;
}
