# Texture Font Editor

Map the glyphs in a PNG sheet to characters and save a reusable `.texturefont`.
The standalone editor ships with the native SDK for this documentation edition.

```sh
fontedit
fontedit assets/fonts/alphabet.png
fontedit assets/fonts/alphabet.texturefont
```

Run `fontedit` from the SDK's `bin` directory or add that directory to
your PATH. Existing installations can also use `texture-font-editor`.

## Prepare a PNG

Use the exact RGBA color at `(0, 0)` for the complete outside border and
the separator around each rectangular cell. The editor finds cells by
flood fill. They can be different sizes, staggered, or stacked alongside
taller cells. Transparent padding and fully transparent blank cells work
when their RGBA values differ from the separator.

The periods in this example represent the separator. The detected order is
`ABC`.

```text
........
.AA.BBB.
.AA.BBB.
.AA.....
.AA.CCC.
.AA.CCC.
........
```

Completely empty rows divide the sheet into groups for ordering and font
height. The editor reads the groups from top to bottom. Within a group, it
reads left to right when all cell extents have separator columns between
them. Otherwise it reads by top edge, with ties broken from left to right.

Keep every cell rectangular and fill it with non-separator pixels. A
separator-colored hole or a broken outer border makes a sheet invalid.
Cells that share a pixel edge form one connected region. Use the detected cell list to check the boundaries and character count.

## Map glyphs and preview text

Open or drop a PNG sheet or a saved `.texturefont` descriptor. Choose a character preset or enter the exact character
order for your sheet. Select a cell in the image or a row in the glyph list
to inspect its assignment. Scroll over the image to zoom and drag with the
middle mouse button to pan.

Set glyph spacing and line spacing in source pixels. Enter sample text to
check how the font draws. Negative spacing tightens the spacing, with a
minimum advance of one pixel. Use the platform shortcut key with Z to
undo and Y to redo.

## Save and use the font

The first **Save** after opening a PNG asks for a descriptor filename and
location. Saving again writes to that descriptor. Opening a descriptor sets
it as the active save destination. **Save As** always asks for a location
and makes the new descriptor active after a successful write.

Save beside the sheet or in another folder on the same volume. The
descriptor stores the PNG path relative to its own folder, along with the
character order and spacing. Keep both files in the game project and
preserve that relative path when moving them. The editor prompts to save,
discard or cancel when you close or replace a document with unsaved edits.

```blit
import draw
import font
import window

window.create(320, 180, "Texture font sample")
letters := font.load("assets/fonts/alphabet.texturefont")

fn draw()
    draw.clear(#101625)
    draw.text("Score 0123", vec2(12, 12), #ffffff, font = letters)
end

fn exit()
    free(letters)
end
```

The publisher follows the descriptor’s relative PNG path and includes the sheet.
See the [font reference](library.md#fonts-and-text) for separator and mapping rules.
