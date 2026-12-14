#include "font.h"
#include "text_layout.h"

#include <stdio.h>
#include <math.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        goto done; \
    } \
} while (0)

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
    options.wrap = layout.width + 3;
    options.align = TEXT_ALIGN_RIGHT;
    text_layout_destroy(&layout);
    CHECK(!text_layout(font, text_from_cstr("hello hello"), &options, &layout));
    CHECK(layout.count == 10 && fabs(layout.height - height * 2) < 0.001);
    CHECK(layout.glyphs[0].x == 3 && layout.glyphs[5].x == 3);
    status = 0;

done:
    text_layout_destroy(&layout);
    font_destroy(font);
    font_store_destroy(&store);
    return status;
}
