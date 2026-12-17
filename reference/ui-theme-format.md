# Binary UI theme format

A `.uitheme` asset contains layout defaults, typography, palette colors and
component paints for the retained controls. Use `ui.load_theme(path)` with
`ui.set_theme(node, theme)` for programmatic UI. A blueprint can name the
same asset in a node's `theme` property. Loaded themes follow the regular
ancestor, control, variation and per-node override rules. Prepared
blueprints retain themes and their media for subsequent instances.

## Editable document

Author themes with `ui.read_theme`, `ui.save_theme` and `ui.preview_theme`.
A document contains a `rules` array. Each rule has a `control` from
`ui.control` and optional `variation`, `style`, `colors` and `parts`.
Use one rule per control and variation. `ui.control.ALL` sets shared
defaults. Give a node a variation with `ui.set_variation` or a blueprint
`variation` property.

| Record | Fields |
| --- | --- |
| Style | `size`, `minimum`, `padding`, `margin`, `spacing`, `horizontal`, `vertical`, `font`, `font_size`, `text_align`, `wrap`, `letter_spacing`, `line_spacing`, `direction` |
| Palette | `text`, `surface`, `hover`, `pressed`, `disabled`, `accent`, `focus`, `background` |
| Paint | `part`, `state`, `color`, `image`, `region`, `patch` |

A font or an image is a project-relative asset path. Use `ui.align` for
placement, `font.align` for text alignment and `font.direction` for shaping
direction. A paint uses a `ui.part` selector and defaults to
`ui.state.NORMAL`. Supply a color, an image, or both. Color tints an image
and defaults to white. An optional rectangular `region` selects whole
pixels of the source atlas. An optional native ninepatch `patch` uses
coordinates relative to that region when supplied. Choose applicable parts
and states from `ui.control_info`.

`FRAME` paints the outer edge of a UIWindow, Dialog, or FileDialog
independently of its `POPUP` surface. A color draws a border one logical pixel wide.
An image or ninepatch paints over the full window bounds. Use a transparent
image center or `patch.fill.NONE` for the patch center to expose the window
contents. `FOCUSED` applies while the window or its contents hold focus.
An explicit frame takes the place of the default outline on the focused
window. An explicit `FOCUS` paint still draws over the frame.

```blit
import patch
import ui

document := {rules := [
    {control := ui.control.ALL, style := {font := "assets/fonts/interface.ttf", font_size := 17}},
    {control := ui.control.BUTTON, variation := "warning", style := {padding := vec2(12, 8)}, parts := [
        {part := ui.part.BACKGROUND, image := "assets/atlas.png", region := rect(32, 0, 24, 24),
         patch := ninepatch(rect(0, 0, 24, 24), rect(6, 6, 6, 6), center = patch.fill.TILE)},
        {part := ui.part.BACKGROUND, state := ui.state.DISABLED, color := #581d18}
    ]}
]}
ui.save_theme("assets/ui/station.uitheme", document)
free(document)
```

The authoring APIs accept an optional local project root. Preview validates
the same rules and resolves the same resources as saving. A failed theme save
leaves the previous file intact. Saving writes canonical rule and paint order
so reordering independent records produces the same binary asset. A theme
handle and its attachments retain their resources independently.

## Version 1 file structure

The 20-byte header starts with `42 4c 49 54 55 54 00 00`. It contains a u16
version, u16 zero flags, u32 body length and u32 IEEE CRC-32 of the body.
Fixed-width fields use little-endian byte order. Counts and string lengths use
canonical unsigned LEB128 limited to 32 bits. Floating-point fields use
finite IEEE binary64. Paths and variation names use UTF-8 bytes preceded by
their length. An empty font or variation string omits that selector.

The body starts with a rule count. A rule contains the one-byte control ID,
variation string, layout and typography masks with the selected values,
font path, palette mask and colors, paint count and paints. Rules sort by
control ID and then by variation name in unsigned byte order. The layout mask
selects size, minimum, padding, margin, spacing, horizontal, vertical and
font size in that order. Vectors contain two numbers and insets contain four
in left, top, right and bottom order. Alignment values are one-byte enum
ordinals. The typography mask selects text alignment, wrap, letter spacing,
line spacing and text direction in that order. The palette mask orders colors
as shown in the table above. Each color is a u32 Blit RGBA value.

A paint contains one-byte part and state IDs, one-byte flags and the u32
color. Flag bits 0, 1 and 2 select an image path, atlas region and ninepatch
respectively. A region stores four unsigned LEB128 coordinates and
dimensions. Ninepatch data contains four u16 source values, four u16
borders and three bytes for patch mode, edge fill and center fill. Paints
sort by part ID and then state. The codec rejects duplicate keys,
unsupported versions, invalid selectors and out-of-bounds fields.

The runtime reads the binary format directly. Fonts and images are resolved
through the asset system. A theme reuses a source image across atlas regions
and parts. Blueprint preparation shares resolved media between the
blueprint and its themes. Published packages include theme dependencies
automatically, and a theme loaded from an expansion resolves its resources
in the mounted project.

The SDK's Blit UI Designer edits these rules and previews them on retained
controls. See [Blit UI Designer](blitui.md#edit-a-theme) for the authoring workflow.
