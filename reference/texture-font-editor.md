# Texture Font Editor

Map the glyphs in a PNG sheet to characters and save a reusable `.texturefont`.
The standalone editor ships with the native SDK for this documentation edition.

```sh
texture-font-editor
texture-font-editor assets/fonts/alphabet.png
```

## Prepare a PNG

The pixel at `(0, 0)` defines the separator color. Surround each glyph with
that color and leave a border around the sheet. The editor flood-fills the
separator to find each cell. Use transparency inside a cell for blank space
or a blank glyph. Cells are assigned in reading order from the top left.

## Map glyphs and preview text

Open or drop the PNG. Choose a character preset or enter the exact character
order for your sheet. Select a cell in the image or a row in the glyph list
to inspect its assignment. Scroll over the image to zoom and drag with the
middle mouse button to pan.

Set glyph spacing and line spacing in source pixels. Enter sample text to
check how the font draws. Negative spacing tightens the spacing, with a
minimum advance of one pixel. Use the platform shortcut key with Z to
undo and Y to redo.

## Save and use the font

Save the descriptor beside the sheet or in another folder on the same
volume. Keep both files in the game project. The descriptor stores the PNG
path relative to itself, the character order and the spacing settings.
Open the descriptor in the editor to continue editing.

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

The publisher includes the PNG when it packages the descriptor.
See the [font reference](library.md#fonts-and-text) for separator and mapping rules.
