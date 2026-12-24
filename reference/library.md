# Blit library reference

## Resource conventions

Use `create` to allocate a new resource, `load` to read an asset into
memory, and `open` to access a stream, archive or connection. Constructors
named for their result include `physics.world`, `pathfinding.grid` and
`animation.instance`. Use `net.server` and `net.client` to create ENet
hosts with their respective roles.

Pass the resource as the first argument to queries and setters that act
on it. Inspection functions such as `fs.info` and `net.stats` return
dictionary snapshots. Release owned snapshots and handles with `free`.
Each library documents borrowed handles, including physics bodies
returned by queries and children attached to a UI tree.

Storing a borrowed handle in a dictionary or array preserves its lifetime.
Only an owning reference can transfer ownership into a collection. A named
dictionary's `exit` method runs before its owned resources are released. Keep
shared images, fonts and other resources in their importing module and
release them in that module's zero-argument `exit`. Every scene and instance
can borrow the same live handle. Independent loads still get independent
handles and share cached backing where the asset cache permits.

Check for nil when a query can miss, such as `fs.info` or
`physics.raycast`. Check the result of a boolean request such as
`window.set_monitor` before assuming it took effect. Invalid values,
expired handles and other runtime errors can be handled with `try` and
`catch`.

## Window and drawing surface

`import window` · `import draw`

One primary window belongs to each running program. SDL initializes video and
its GPU device when they are first needed. The logical drawing surface starts
transparent. Window operations that return a success boolean return `false`
when a request is unavailable or rejected.

On Linux, SDL normally chooses Wayland in a Wayland session. Set
`SDL_VIDEO_DRIVER=x11` before launching Blit to use X11 or XWayland when a game
needs to move windows between monitors. To let SDL try drivers in order, use a
comma-separated list such as `SDL_VIDEO_DRIVER=wayland,x11`. Video backend
selection happens at initialization and stays fixed while the graphics device
is in use. [SDL video driver selection](https://wiki.libsdl.org/SDL3/SDL_HINT_VIDEO_DRIVER)

| Function | Behavior |
| --- | --- |
| `window.create(width : int, height : int, title = "Blit", logical_width = width, logical_height = height, scale = window.scale.FIT, hidden = false, resizable = true, high_dpi = true, vsync = true, filter) -> void` | Opens the window and creates its logical surface. Logical dimensions are positive and limited to 16,384 per axis, subject to the GPU's limits. |
| `window.is_open() -> bool`, `window.close() -> void` | Query or close the window. Closing an absent window is allowed. |
| `window.poll() -> bool` | Processes native events in a manual loop and returns whether the window is open. During automatic frames it returns the current window state. |
| `window.present() -> void` | Submits and displays the window frame in a manual loop. The automatic loop presents after `draw()`. |
| `window.size() -> vec2`, `window.pixel_size() -> vec2`, `window.logical_size() -> vec2` | Report OS window units, physical drawable pixels and logical surface pixels, respectively. |
| `window.viewport() -> rect` | Returns the logical surface rectangle in drawable pixels, including any area clipped by the OS window. |
| `window.get_scale()`, `window.viewport_scale()` | Return the selected `window.scale` mode and the effective pixels per logical unit on each axis. Both return nil while the window is closed. |
| `window.set_viewport(width : int, height : int, scale = window.scale.FIT, filter) -> void` | Sets the logical dimensions and scaling. A size change creates a new transparent logical surface. Omit `filter` to keep the current sampling setting. |
| `window.get_filter()`, `window.set_filter(filter) -> bool` | Read or change the sampling used when presenting the logical surface. The query returns nil and the setter returns false while the window is closed. |
| `window.to_logical(position : vec2) -> vec2`, `window.to_pixels(position : vec2) -> vec2` | Convert between drawable pixels and logical units. Positions outside the logical surface are preserved. |
| `window.contains(position : vec2) -> bool` | Tests whether a drawable pixel position lies in the visible logical surface. The right and bottom edges are excluded. |
| `window.mouse() -> vec2` | Converts the native pointer position from OS units to logical units using the current window and viewport. |
| `window.resize(width : int, height : int) -> void` | Requests a new client size in OS units. Some window managers apply it asynchronously. |
| `window.set_minimum_size(width : int, height : int) -> void`, `window.set_maximum_size(width : int, height : int) -> void` | Set client size constraints in OS units. Zero clears the limit on that axis. |
| `window.set_title(title : string) -> void` | Sets the UTF-8 title. Embedded zero bytes are invalid. |
| `window.position()`, `window.set_position(position : vec2) -> bool` | Read or request a desktop position in whole desktop units. Coordinates can be negative. The query returns nil when unavailable, including on native Wayland. |
| `window.is_focused()`, `window.is_minimized()`, `window.is_maximized()` | Report the last state observed by SDL. All three return false when the window is closed. |
| `window.minimize()`, `window.maximize()`, `window.restore()` | Request a state change. Return false if the window is closed or the window system rejects the request. |
| `window.get_mode()`, `window.set_mode(mode, id, width, height, refresh_rate) -> bool` | Query or request a window mode. The query returns nil for a closed window. |
| `window.set_icon(image : image) -> bool` | Requests a native window icon. Availability depends on the window system. A freed or invalid image still raises an error. |
| `window.set_fullscreen(enabled : bool) -> bool`, `window.set_borderless(enabled : bool) -> bool` | Request desktop fullscreen or a change in window decorations. |
| `window.monitor()` | Reports the current monitor ID, or nil if the window is closed or its display is unavailable. |
| `window.set_monitor(id : int) -> bool` | Requests centering on the display with this [monitor ID](#monitors). Returns `false` if the display is unavailable, the window is closed or the system rejects positioning. Native Wayland rejects moving ordinary windows. An accepted request may take effect asynchronously. On XWayland a hidden window can report its previous monitor until it is shown. |
| `window.set_vsync(enabled : bool) -> bool`, `window.set_fps_cap(fps : float) -> void` | Control display synchronization and the frame cap. Disable the cap with zero, or set it from 1 to 1,000. Disabling VSync requires a supported unsynchronized or mailbox mode. |
| `window.get_vsync()`, `window.get_fps_cap()` | Return the applied VSync setting and requested frame cap. A cap of zero allows uncapped rendering. Both queries return nil while the window is closed. |
| `window.set_letterbox(color : color) -> void` | Sets the color behind the logical drawing surface. Defaults to opaque black. |
| `window.defer_close(enabled : bool) -> bool`, `window.events()` | Control whether native close requests wait for a decision, and read the window events from the most recent poll. |
| `draw.clear(color : color) -> void` | Replaces the contents of the selected drawing target with the given color. |
| `draw.pixel(position : vec2, color : color) -> void` | Fills the logical pixel containing the position. |
| `draw.line(start : vec2, finish : vec2, color : color, width = 1) -> void` | Draws a centered line of the given logical width with flat ends. Coincident endpoints draw a square. |
| `draw.rect(bounds : rect, color : color, filled = true, thickness = 1) -> void` | Draws a filled rectangle or an inward outline. |
| `draw.triangle(a : vec2, b : vec2, c : vec2, color : color, filled = true, thickness = 1) -> void` | Draws a filled triangle or an inward outline. Collinear points have no area. |
| `draw.circle(center : vec2, radius : float, color : color, filled = true, thickness = 1) -> void` | Draws a filled circle or an inward outline. Zero radius has no area. |
| `draw.blit(source, position : vec2, region : rect, scale = vec2(1, 1), rotation = 0, origin = vec2(0, 0), tint = #ffffffff, linear : bool) -> void` | Draws an image or canvas, with optional scaling, clockwise rotation in degrees, tint and filtering. Omit the region to draw the entire source. The origin is a pivot in region-local pixels and maps to position. A negative scale mirrors that axis. The default filter is nearest on images and the canvas filter on canvases. |
| `draw.target(target) -> void` | Selects a canvas as the drawing target. Pass nil to draw to the logical window surface. |

Coordinates, widths, radii and thicknesses use logical pixels. Window drawing
rasterizes at the drawable's pixel density. A 320×180 logical viewport in a
1280×720 drawable can move one physical pixel with a 0.25 logical-pixel
translation. Offscreen canvases keep their declared raster sizes. Width and
outline thickness must be positive. Primitives draw in call order with
source-over compositing. Colors accept straight RGBA and the GPU composes
premultiplied RGBA. Low-alpha colors may round when read back as straight bytes.
Sprites upload on first draw and after pixel edits. Earlier queued draws retain
their pixel data. Linear filtering clamps within the selected source region.

The five viewport scaling choices are `window.scale.FIT` (uniform scale with
the full surface visible), `window.scale.STRETCH` (independent axis scales),
`window.scale.PIXEL_PERFECT` (largest fitting whole-number scale, at least 1×),
`window.scale.NONE` (one drawable pixel per logical pixel), and
`window.scale.FILL` (uniform scale with the window filled).
`PIXEL_PERFECT` crops the logical surface when the window is too small for
1×. `NONE` and `FILL` can also crop edges. `COVER` is an older spelling of `FILL`.

Choose `window.filter.NEAREST` or `window.filter.LINEAR` with any scale.
When creating a window, omitting the filter selects nearest for any scale.
The filter persists across viewport and window size changes until a call
explicitly sets another filter. Images drawn to the window use that filter
unless the drawing call supplies one. A canvas uses its own selected filter
when sampled. Images drawn into an offscreen canvas default to nearest.
Pointer conversion and viewport bounds depend on geometry.

See [the window example](../examples/window.bl) for the automatic loop.

### Window modes

`window.mode.WINDOWED` restores ordinary windowed mode.
`window.mode.BORDERLESS` fills the selected display at its desktop mode.
`window.mode.FULLSCREEN` requests an exclusive mode from the display's
fullscreen list. Omitting `id` uses the current display, or the primary
display when SDL cannot find the window's display.

For exclusive fullscreen, choose `width`, `height` and `refresh_rate`
from a `monitor.modes(id)` entry. Supply both dimensions or omit both to
use the desktop dimensions. Omit the refresh rate to select the supported
rate nearest the desktop rate. An unavailable requested mode returns
false. SDL and the window manager may apply accepted requests asynchronously.
Poll events before reading the applied state. The logical drawing surface
keeps its dimensions through a window mode change.

`window.set_fullscreen(true)` requests borderless fullscreen.
`window.set_borderless(true)` removes the decorations of an ordinary
window.

### Window events and close requests

`window.events()` returns an owned array. Each record has a `kind` from
`window.event_kind`, a `size` for `RESIZED` or `PIXEL_SIZE_CHANGED`, and
an `id` for `MONITOR_CHANGED`. `RESIZED` uses desktop units and
`PIXEL_SIZE_CHANGED` uses physical pixels. The other event kinds are
`FOCUS_GAINED`, `FOCUS_LOST` and `CLOSE_REQUESTED`.

Native close requests close the window by default. Call
`window.defer_close(true)` after creating a window to receive those
requests while keeping the window open. During an update or after a
manual poll, inspect `window.events()`, finish any confirmation or save
work, and call `window.close()` if the game should close. Programmatic
close remains immediate. Each new window starts with the default native
close behavior.

## Monitors

`import monitor`

Monitor queries can run before opening a window. They start SDL video on
demand and can run without a GPU device. IDs are positive integers tied
to the current connection and run. A display that reconnects may receive
a new ID.

| Function | Result |
| --- | --- |
| `monitor.count()`, `monitor.primary()` | Number of connected displays and ID of the primary display. When video is unavailable the count is zero and the primary is nil. |
| `monitor.list()` | Owned array of connected monitor IDs. The array is empty when video is unavailable. |
| `monitor.connected(id)`, `monitor.name(id)` | Connection status and the system-reported UTF-8 display name. |
| `monitor.position(id)`, `monitor.bounds(id)` | Desktop origin and full bounds in desktop coordinate units. Origins can be negative. |
| `monitor.usable_bounds(id)` | Area available to ordinary windows in desktop coordinates, as reported by the window system. |
| `monitor.size(id)`, `monitor.refresh_rate(id)`, `monitor.scale(id)` | Current pixel resolution, refresh rate in hertz and recommended scale for content. |
| `monitor.modes(id)` | Owned array of supported fullscreen mode dictionaries. Each contains `width` and `height` in display mode units, `size` in pixels, `pixel_density`, and `refresh_rate`, `refresh_numerator` and `refresh_denominator` where reported. |
| `monitor.info(id)` | Owned dictionary with `id`, `name`, `primary`, `position`, `bounds`, `desktop_size`, `usable_bounds`, `size`, `refresh_rate`, `scale`, `pixel_density`, `orientation`, `hdr`, `manufacturer`, `model` and `physical_size_mm`. |

Unavailable values return nil. Use `desktop_size` for the width and height
of the display's desktop bounds, and `size` for its current pixel
resolution. A display's pixel density converts mode units to pixels and
can differ from the recommended content scale. The `hdr` field describes
currently available HDR headroom where SDL reports it. Manufacturer,
model and physical dimensions are nil through the portable SDL display API.
Orientation uses `monitor.orientation.UNKNOWN`, `LANDSCAPE`,
`LANDSCAPE_FLIPPED`, `PORTRAIT` or `PORTRAIT_FLIPPED`.

Save a preferred display's name and optionally its resolution or desktop
position. At startup, compare that information against the current
displays and choose a unique match. Fall back to `monitor.primary()` when
the preferred display is absent or the match is ambiguous. Store the
selected ID only for the duration of the run.

### Monitor events

`monitor.events()` returns an owned array of dictionaries with `id` and
`kind` for the most recent event poll. `monitor.event_kind` includes
`CONNECTED`, `DISCONNECTED`, `MOVED`, `ORIENTATION_CHANGED`,
`DESKTOP_MODE_CHANGED`, `MODE_CHANGED`, `SCALE_CHANGED` and
`USABLE_BOUNDS_CHANGED`. `WINDOW_CHANGED` reports the display a window
moved to. Query the current display information after a change. A
disconnected ID remains in the event even after its information becomes
unavailable.

The automatic frame loop polls before calling game code. Use
`monitor.poll()` to poll manually when no window is open. It returns
`false` when SDL video is unavailable. Manual `window.poll()` and
`input.poll()` process the same events. Reading an event snapshot
leaves it available until the next poll. On removal of the active
display, Blit asks the window system to center the window on an available
display when SDL and the window system permit positioning.

## Canvases

`import canvas`

Create an offscreen render target with `canvas.create(width : int, height : int,
linear = false) -> canvas`. A canvas starts transparent, and its nearest or
linear filter is used by `draw.blit` unless the call supplies a filter. Use
`canvas.size(canvas) -> vec2`, `canvas.resize(canvas, width : int, height : int)
-> void`, and `canvas.set_filter(canvas, linear : bool) -> void` to inspect and
configure it. Resizing creates a new transparent surface.

Use `draw.target(canvas)` to draw offscreen, then `draw.target(nil)` to restore
the window target. Sampling the active target raises an error. To feed one
render pass into another, use two canvases and switch targets between passes.
The caller owns the canvas. Freeing the selected canvas restores the window
target. A canvas can be created and used without opening a window when the host
provides an SDL GPU device. Canvases survive window closure.

`canvas.to_image(canvas) -> image` synchronizes queued drawing and returns an
owned straight RGBA snapshot. `system.screenshot() -> image` captures the
window at the point of the call and returns an image at the logical viewport
dimensions. The capture samples the rendered pixels at logical pixel centers.
In extreme cropped viewports, any region beyond the retained raster is
transparent. Pass the result to
`image.save(snapshot, "screenshot.png")` to save a PNG, then free the snapshot.
`system.notify(until_focused =
false) -> void` requests attention for the native window and reports any
unsupported window-system operation as a runtime error.

## Cameras

`import camera`

`camera.create(position = vec2(0, 0), zoom = 1, rotation = 0, offset =
vec2(0, 0), pixel_snap = false, smoothing = 0) -> camera` creates an owned
camera. Use `draw.camera(camera)` to apply it to subsequent drawing on the
current target. Use `draw.camera(nil)` for logical screen coordinates. The
target holds a borrowed selection. Freeing the camera restores screen-space
drawing on the next draw call.

| Function | Behavior |
| --- | --- |
| `camera.position(camera) -> vec2`, `camera.offset(camera) -> vec2`, `camera.zoom(camera) -> float`, `camera.rotation(camera) -> float` | Query the smoothed world focus, screen offset, zoom and rotation in degrees. |
| `camera.set_position(camera, position : vec2) -> void`, `camera.set_offset(camera, offset : vec2) -> void` | Set the camera focus immediately or move its center by logical screen pixels. |
| `camera.set_zoom(camera, zoom : float) -> void`, `camera.set_rotation(camera, degrees : float) -> void` | Set world scale or camera rotation. Positive rotation rotates the view counterclockwise. |
| `camera.set_bounds(camera, bounds) -> void` | Constrains the centered, rotated view to a world rectangle before applying screen offset and shake. A view larger than the bounds is centered on that axis. Pass nil to remove the constraint. |
| `camera.set_pixel_snap(camera, enabled : bool) -> void` | Rounds the final screen translation to the nearest logical pixel. |
| `camera.set_smoothing(camera, rate : float) -> void`, `camera.follow(camera, position : vec2) -> void` | Set the exponential follow rate in inverse seconds and update the desired world focus. A rate of zero moves immediately. |
| `camera.shake(camera, strength : float, seconds : float, frequency = 18) -> void` | Starts a decaying shake in logical pixels with frequency in cycles per second. |
| `camera.update(camera, seconds : float) -> void` | Advances follow and shake in a manual loop. The automatic loop advances all live cameras by scaled frame time before update. |
| `camera.world_to_screen(camera, position : vec2, size : vec2) -> vec2`, `camera.screen_to_world(camera, position : vec2, size : vec2) -> vec2` | Convert between world and logical screen coordinates. Omit the size to use the current drawing target. |
| `camera.mouse(camera) -> vec2` | Converts the native mouse position through the logical window viewport and the given camera to world coordinates. |

Positive zoom ranges from 0.000001 to 1,000,000. Smoothing and shake strength or
duration allow zero through 1,000,000. Shake frequency is positive and at most
1,000. All drawing uses the selected camera's transform for the destination
size, so the same camera can be applied to differently sized targets.

## Fonts and text

`import font` · `import draw`

Blit uses DejaVu Sans until you choose another font. Load a font from your
project or a mounted archive. Even `font.default()` gives you a handle to
release with `free()` when you finish using it.

You can use the same font for menus and dialogue with a different fallback
list for each. Copies and repeated loads share the font data and any glyphs
Blit has already drawn. Texture fonts can share that work when the sheet
region, glyph order and spacing match. Editing the sheet leaves existing
fonts alone. Blit clears unused fonts over time or when the cache fills.

| Function | Behavior |
| --- | --- |
| `font.default() -> font` | Returns an owned handle to the embedded default face. |
| `font.load(path : string, index = 0) -> font` | Loads an OpenType, TrueType, FreeType-supported bitmap face or `.texturefont` resource. The zero-based index selects a face from a collection and must be zero for a texture font. |
| `font.create(path : string, chars : string, spacing = 1, line_spacing = 2) -> font` | Loads an image sheet as a texture font. Negative spacing and line spacing tighten glyph and line placement, with advances of at least one source pixel. |
| `font.from_image(image : image, chars : string, spacing = 1, line_spacing = 2) -> font` | Builds a texture font from an existing image. Both spacing values may be negative, within -1024..1024 source pixels. |
| `font.texture_cells(image : image) -> array` | Returns the detected glyph rectangles in separator-sheet order using the same validation as the texture font loader. |
| `font.copy(font) -> font` | Returns an independent font handle with the same fallbacks. |
| `font.add_fallback(font, fallback) -> void` | Appends a fallback face. The font retains that face. A font can hold up to eight fallbacks. |
| `font.has_glyph(font, character : string) -> bool` | Checks the primary face and its fallbacks for one Unicode scalar. |
| `font.metrics(font, size = 0) -> dict` | Returns the primary face's `ascent`, `descent` and `line_height` in an owned dictionary. Size zero uses the face's default measurement size. |
| `font.measure(text, font = nil, size = 0, wrap = 0, align = font.align.LEFT, spacing = 0, line_spacing = 0, direction = font.direction.AUTO) -> vec2` | Measures the same layout that `draw.text` uses. Measurement needs no window or GPU. A positive wrap width defines the minimum layout width. |

`draw.text(text, position, color = #ffffffff, font = nil, size = 0, wrap = 0,
align = font.align.LEFT, spacing = 0, line_spacing = 0, direction = font.direction.AUTO, outline = 0,
outline_color = #000000ff, shadow = vec2(0, 0), shadow_color = #0000009f,
visible, sdf = false)` draws at the logical upper-left position. Use
`font.align.LEFT`, `font.align.CENTER` or `font.align.RIGHT` for alignment.
For paragraph direction use `font.direction.AUTO`, `font.direction.LTR` or
`font.direction.RTL`. Size zero uses 16 pixels for scalable faces and the
native cell height for texture fonts. Wrapping and spacing use logical pixels.
`sdf` uses FreeType signed distance fields for scalable glyphs.

Text can be a string or an array of strings and dictionaries containing
`text` and an optional `color`. HarfBuzz shapes each font and script run.
SheenBidi orders directional runs, and line breaks and source text positions
remain consistent between measurement and drawing. Omit `visible` to draw all
text or give it a nonnegative Unicode character count for a typewriter reveal.
Glyph clusters such as ligatures appear together.

For a texture font, the pixel at `(0, 0)` defines the separator color. Keep a
complete separator border around the sheet, one or more separator rows between
glyph bands, and one or more separator columns between cells in each band.
Supply a string with one unique printable Unicode scalar per detected cell
in row-major order. Fill any padding and gaps between strokes with pixels
whose RGBA value differs from the separator. Blit preserves each rectangle's
exact size and padding, including one-pixel widths and heights and fully
transparent cells. The tallest band sets the native size. Each glyph retains
its vertical position within its band and uses nearest-neighbor sampling when
scaled.

Include U+0020 in the string and its corresponding cell in the sheet to give
space an advance. A space paints no pixels and advances by its authored cell
width plus the same `spacing` as the other glyphs. Its cell can be empty with
an opaque background or fully transparent. A font without a space cell can
use a fallback font for spaces. With no matching fallback, an absent space
has zero intrinsic advance. Every cell counts toward the character order.
Blit rejects malformed separators or a mismatched character count.

`font.charset` provides immutable string constants for common orders. Editors
using `blitls` offer them in the `chars` argument with the expected cell count.

| Constant | Cells | Glyph order |
| --- | ---: | --- |
| `font.charset.ASCII` | 95 | U+0020 through U+007E in ascending order. |
| `font.charset.UPPERCASE` | 26 | `ABCDEFGHIJKLMNOPQRSTUVWXYZ` |
| `font.charset.LOWERCASE` | 26 | `abcdefghijklmnopqrstuvwxyz` |
| `font.charset.DIGITS` | 10 | `0123456789` |
| `font.charset.ALPHANUMERIC` | 63 | One leading space followed by `ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789`. |
| `font.charset.RAYLIB` | 95 | U+0020 through U+007E in ascending order, the printable ASCII order of Raylib's default image-font loader. |

The ASCII and Raylib sequences both begin with a space before the exclamation mark.

```text
 !"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\]^_`abcdefghijklmnopqrstuvwxyz{|}~
```

For example, `font.create("assets/hud.png", font.charset.RAYLIB, spacing = 0)`
loads a sheet with all 95 cells. A sheet with only a space, a lowercase i, and
a period can use `font.from_image(sheet, " i.", spacing = 0)`.

BlitUI can create a reusable texture font resource with its Texture Font Editor.
Texture-font glyphs are drawn at whole-pixel positions to keep nearest-filtered
glyphs crisp when alignment places text between pixels. This affects drawing
only. Font size, text measurement and control layout retain their precision.

A `.texturefont` resource is a UTF-8 JSON object containing a PNG source path relative
to the definition, the complete `characters` string, `spacing` and `line_spacing`.
Blueprint font properties and theme font rules accept this path wherever they
accept a scalable font file. Publishing includes the referenced PNG automatically.

## Clips and masks

`import blit`

Each render target has its own clip stack. Drawing uses the combined coverage
of the stack. Geometry uses target-local logical coordinates and stays fixed
when the camera moves. Clearing a target clears every pixel and preserves the
stack. Resizing a target resets its stack.

| Function | Behavior |
| --- | --- |
| `blit.push_rect(bounds, feather = 0, subtract = false)` | Intersects the active clip with a rectangle. |
| `blit.push_circle(center, radius, feather = 0, subtract = false)` | Intersects with a circle. |
| `blit.push_polygon(points, feather = 0, subtract = false)` | Intersects with a polygon of 3 through 512 points. The even-odd fill rule supports concave polygons. |
| `blit.push_mask(source, position, scale = vec2(1, 1), rotation = 0, mode = blit.mask_mode.ALPHA, opacity = 1, key = #ffffffff, subtract = false, linear)` | Intersects with a snapshot of an image or canvas. Position anchors the source's top-left corner and rotation turns clockwise in degrees around that anchor. Scale can reflect either axis. |
| `blit.pop_clip()` | Removes the top layer and restores the previous coverage. An empty stack raises an error. |
| `blit.clear_clips()` | Removes all layers from the active target. |

Positive feather widths soften geometry on both sides of the boundary, in
logical pixels. Set `subtract` to remove the specified coverage from the
previous layer. Use `blit.mask_mode.ALPHA` for fractional alpha,
`blit.mask_mode.INVERSE` for one minus alpha, `blit.mask_mode.STENCIL` for an
alpha threshold of 0.5, and `blit.mask_mode.COLOR` for exact RGBA matches to
`key`. Color masks sample the nearest pixel. Other modes
support optional bilinear sampling. Set opacity to a value from zero through
one to scale coverage. Canvas snapshots include all drawing submitted before
the push. Both kinds of snapshot survive changes to or release of the source.

## Palette operations

`import blit`

| Function | Behavior |
| --- | --- |
| `blit.palette(image, limit = 256) -> array[color]` | Extracts unique RGBA colors in first-seen row order. The limit may be 1 through 65,536. An image exceeding the limit raises an error. |
| `blit.palette_replace(image, from, to) -> image` | Replaces an exact RGBA value in a new image. |
| `blit.palette_swap(image, from, to) -> image` | Performs simultaneous, index-paired substitutions from two equal-length color arrays. Each source color must be unique. |
| `blit.palette_cycle(image, colors, steps = 1) -> image` | Shifts each named color through the array with wraparound. Positive steps move toward later entries. Negative steps move toward earlier entries. |
| `blit.palette_lerp(first, second, amount) -> array[color]` | Interpolates corresponding straight RGBA components. Both palettes must have the same length. Amount ranges from zero through one. |
| `blit.quantize(image, palette, dither = false) -> image` | Maps pixels to the nearest palette entries by premultiplied RGBA distance. Give an explicit color array or an integer maximum to build a palette from a weighted median cut. Optional 4×4 ordered dithering perturbs RGB before matching. |

Transform palettes contain 1 through 256 colors. Each transform returns an
owned result. With an integer limit, quantization preserves exact input colors
when they already fit. Explicit palette ties select the earliest entry.

## Blend modes

`blit.blend(mode : blit.blend_mode)` sets how subsequent drawing combines with the active
target's pixels. Each target starts in `blit.blend_mode.ALPHA` and keeps its own mode
across target changes. Changing blend mode preserves the order of queued work.

| Mode | Behavior |
| --- | --- |
| `blit.blend_mode.ALPHA` | Premultiplied source-over compositing for ordinary drawing. |
| `blit.blend_mode.SCREEN` | Inverts the product of the inverse colors where both are visible. |
| `blit.blend_mode.ERASE` | Reduces destination coverage by the source alpha. |
| `blit.blend_mode.REPLACE` | Replaces destination RGBA, including with transparent pixels. At partially clipped pixels, coverage interpolates between source and destination. |
| `blit.blend_mode.MULTIPLY` | Multiplies the colors where both are visible. |
| `blit.blend_mode.ADD` | Adds the colors, saturating at white. |
| `blit.blend_mode.SUBTRACT` | Subtracts source color from destination color, saturating at black. |
| `blit.blend_mode.DARKEN`, `blit.blend_mode.LIGHTEN` | Select the lesser or greater value of each color channel. |
| `blit.blend_mode.DIFFERENCE` | Uses each channel's absolute difference. |
| `blit.blend_mode.OVERLAY` | Multiplies darker destination channels and screens lighter ones. |

The color blend modes use source-over coverage. Alpha, screen and erase
can batch across draws. The other modes copy each draw's affected region
on the GPU to sample the destination in order. [Compositing and Blending](https://www.w3.org/TR/compositing-1/#blending)

## Texture mapping

These `blit` functions draw on the active target with its camera, clip and
blend mode. Sources can be images or canvases. An active drawing target
cannot also be a source. Source slices keep their own sampling boundaries.
Texture mapping uses dedicated source textures outside the sprite atlas.

Blit packs small sprites and slices into shared textures called atlases.
You can draw the same sprite with nearest or linear filtering without packing
it twice. If a slice fits inside a region already in the atlas, Blit can use
that region too. Each draw samples only the pixels you asked for.

Large images and images you edit often get their own textures. Blit adds
atlas pages as needed, up to the device’s texture limits. When you free a
sprite, Blit waits for the GPU to finish any draws that use it. It then
reclaims space in small batches.

| Function | Behavior |
| --- | --- |
| `blit.gradient(bounds, first, second, start = vec2(0, 0), finish = vec2(1, 0))` | Draws a linear gradient between two RGBA colors. Endpoints use normalized positions in the rectangle. |
| `blit.repeat(source, bounds, scale = vec2(1, 1), offset = vec2(0, 0), linear)` | Tiles the source at its original size multiplied by scale. Offset shifts sampling in source pixels. Linear filtering wraps at tile seams. |
| `blit.ninepatch(source, bounds, left, top, right, bottom, linear)` | Stretches the center and edges around fixed borders measured in source pixels. Borders shrink proportionally when the destination is too small. |
| `blit.patch(source, patch, bounds, tint = #ffffffff, origin = vec2(0, 0), rotation = 0, linear)` | Draws a `ninepatch` from an image or canvas. Origin is in destination pixels and rotation is in clockwise degrees. Eligible images use the sprite atlas. |
| `blit.wave(source, bounds, amplitude, wavelength, phase = 0, linear)` | Offsets source pixels along each axis with a sine wave of the opposite destination axis. Amplitude uses source pixels, wavelength uses destination pixels and phase uses turns. |
| `blit.distort(source, bounds, strength, linear)` | Applies radial distortion about the rectangle's center. The vector scales the strength along each axis. |
| `blit.displace(source, map, bounds, strength, linear, map_linear = true)` | Uses the map's red and green channels to offset horizontal and vertical samples by up to the strength in source pixels. Map alpha scales the offset. |
| `blit.mode7(source, bounds, origin, height, angle = 0, horizon = 0, focal = 0, linear)` | Projects the repeating source onto a floor. Origin and height use source pixels, angle uses clockwise degrees and horizon is a fraction of the rectangle height. Focal length uses destination pixels and defaults to half its height. |
| `blit.quad(source, corners, linear, tint = #ffffffff)` | Draws two affine-textured triangles through the four perimeter positions. Supply the top-left, top-right, bottom-right and bottom-left source correspondences in order. |
| `blit.perspective(source, corners, linear, tint = #ffffffff)` | Draws a convex quad using projective interpolation. |
| `blit.mesh(source, positions, uv, linear, tint = #ffffffff)` | Draws a triangle list of 3 through 32,766 paired positions and normalized UVs. |

Samples outside a deformation's source are transparent. The floor projection
is transparent at and above its horizon. Texture mapping draws consume the
source as it exists when the draw is recorded. Submitted draws keep their
sources alive through GPU execution.

Import `patch` for `patch.mode.NINE`, `HORIZONTAL`, and `VERTICAL`, and for `patch.fill.STRETCH`, `TILE`, and `NONE`. The global `ninepatch` constructor defaults to `NINE` with both fills set to `STRETCH`. Its `source` rectangle selects texture pixels. Its `borders` rectangle stores left, top, right, and bottom widths in that order. Three-patch modes ignore the perpendicular borders and stretch the two caps across that axis. `edges` configures the four edge strips of a nine-patch. `center` configures the middle in all modes. Tiling uses source-pixel dimensions along the tiled axes and crops the final partial tile. Omitted regions submit no geometry. If the destination is too small, borders shrink by one common factor. One draw can submit up to 65,536 tiles.

## Image effects

Like texture mappings, these `blit` operations draw to the selected target and
accept either images or canvases. Bounds define the source's displayed
rectangle. Effects use source pixel coordinates even when bounds scale the
source.

| Function | Behavior |
| --- | --- |
| `blit.pixelate(source, bounds, block = vec2(2, 2), linear)` | Samples the center of each source-pixel block. |
| `blit.dissolve(source, bounds, amount, seed = 0, edge = 0, edge_color = #ffcc66)` | Uses stable seeded thresholds per source pixel. Amount zero draws every pixel and one dissolves every pixel. Edge width and color optionally tint the remaining border. |
| `blit.dither(source, bounds, levels = 2, strength = 1)` | Quantizes each RGB channel to 2 through 256 levels with 4×4 ordered dithering. Strength ranges from zero through one. |
| `blit.brightness(source, bounds, amount)`, `blit.contrast(source, bounds, amount)`, `blit.saturation(source, bounds, amount)` | Multiply brightness, contrast about midpoint gray, or saturation relative to luminance. One preserves the original setting. Allowed multipliers range from zero through 64. |
| `blit.hue(source, bounds, degrees)` | Rotates RGB colors around the neutral gray axis and clamps the result into the color gamut. |
| `blit.channel_mask(source, bounds, mask)` | Multiplies each RGBA channel by its corresponding normalized value in the mask color. |
| `blit.outline(source, bounds, color, radius = 1, inner = false)` | Draws an inner or outer alpha contour with a circular kernel of 1 through 12 source pixels. Draw the original source separately when you also want its fill. |
| `blit.blur(source, bounds, radius = 3)` | Applies a separable Gaussian blur to premultiplied pixels, with a source-pixel radius of 0 through 32. The draw includes the blur outside the original bounds. |
| `blit.shadow(source, bounds, offset = vec2(3, 3), radius = 3, color = #00000080)` | Draws the blurred alpha as a colored shadow. Offset uses logical pixels. |
| `blit.trail(retention = 0.85)` | Multiplies all premultiplied pixels in the target by the retention factor. Draw new pixels after fading the previous frame. The active clip limits the fade. |

See [the animated blit showcase](../examples/blit_showcase.bl) for palette
cycling, moving feathered clips, projection and wave deformation.

## CPU images

`import image`

Load a sprite twice if you want to edit one version and keep the original.
You can also use `image.copy()`. Each call gives you a separate image to
release with `free()`. Assigning an image to another variable just gives you
a second name for the same image.

Blit can share pixels across matching loads. A slice can use the
same pixels. Editing an image makes a private copy of the pixels it needs.
A slice still works after you free the original.

If the next scene loads the same sprite, Blit may reuse pixels it already
decoded. Blit clears unused images over time or when it needs the space.

| Function | Behavior |
| --- | --- |
| `image.create(width : int, height : int, color = #00000000) -> image` | Creates an image filled with a color. |
| `image.load(path : string) -> image`, `image.decode(bytes : array[byte]) -> image` | Decode PNG, JPEG, BMP or WebP. Loading uses the project VFS and accepts files inside mounted archives. |
| `image.save(image, path : string, quality = 90, lossless = true) -> void`, `image.encode(image, format : image.format, quality = 90, lossless = true) -> array[byte]` | Encode using `image.format.PNG`, `image.format.JPEG`, `image.format.BMP` or `image.format.WEBP`. Saving selects the codec from the extension and replaces the file after successful encoding. Quality is 1 through 100 and applies to JPEG and WebP. The lossless option selects the WebP mode. JPEG stores opaque RGB. |
| `image.copy(image) -> image`, `image.size(image) -> vec2` | Create an independent editable handle or query its width and height. |
| `image.from_pixels(width : int, height : int, pixels : array[byte]) -> image`, `image.pixels(image) -> array[byte]` | Copy packed straight RGBA in top-to-bottom row order. The resulting image or byte array owns its data. |
| `image.get_pixel(image, x : int, y : int) -> color`, `image.set_pixel(image, x : int, y : int, color : color) -> void` | Read or write exactly one zero-based pixel. |
| `image.fill(image, color : color) -> void`, `image.flood_fill(image, x : int, y : int, color : color) -> int` | Fill the entire image or the four-connected region of exactly matching pixels. Flood fill returns the number of changed pixels. |
| `image.replace_color(image, from : color, to : color) -> int` | Replaces exact RGBA matches and returns the number changed. |
| `image.slice(image, x : int, y : int, width : int, height : int) -> image`, `image.crop(image, x : int, y : int, width : int, height : int) -> image` | Choose a rectangle inside the image. A slice shares pixels until an edit. A crop copies them immediately. Free either result when you finish with it. |
| `image.resize(image, width : int, height : int, linear = false) -> image` | Returns a scaled image. The optional bilinear mode interpolates premultiplied colors before restoring straight RGBA. |
| `image.rotate(image, degrees : float, linear = false) -> image` | Returns a new image rotated clockwise around its center, expanding the dimensions to contain the result. Whole quarter turns preserve exact pixels. |
| `image.flip(image, horizontal = true, vertical = false) -> image` | Returns a horizontally or vertically reflected copy. |
| `image.palette(image, limit = 256) -> array[color]` | Returns distinct RGBA values in first-seen row order. Raises an error if the image has more colors than the requested limit. |

The maximum width or height is 16,384 pixels, with a maximum of 16,777,216
pixels per image and 128 MiB per encoded input or output. A VFS archive mount is
read-only. The caller owns every new image, palette and byte array. Collection
deep copies of owned images create independently editable image handles.

## Rigid-body physics

`import physics`

Positions and dimensions use logical pixels. Velocities use pixels per second.
Angles use clockwise degrees. Mass uses kilograms, forces use kilogram-pixels
per second squared, and impulses use kilogram-pixels per second. Density uses
kilograms per square meter at the world's configured pixel scale.

| Function | Behavior |
| --- | --- |
| `physics.world(gravity = vec2(0, 980), pixels_per_meter = 100, automatic = true) -> physics_world` | Creates an owned, independent world. |
| `physics.create(kind, position, world = nil, rotation = 0, velocity = vec2(0, 0), fixed_rotation = false, continuous = false) -> physics_body` | Creates an owned body. Use `physics.body.STATIC`, `DYNAMIC`, `KINEMATIC`, or `CHARACTER`. Continuous collision detection for fast dynamic bodies is optional. |
| `physics.update(seconds = 1/60, world = nil)` | Manually advances one world by 0.000001 through 0.25 seconds. |
| `physics.gravity(world = nil)`, `physics.set_gravity(gravity, world = nil)` | Get and set world gravity in pixels per second squared. |
| `physics.position(body)`, `physics.set_position(body, position)`, `physics.rotation(body)`, `physics.set_rotation(body, degrees)` | Get and set the body origin and orientation. |
| `physics.velocity(body)`, `physics.set_velocity(body, velocity)`, `physics.angular_velocity(body)`, `physics.set_angular_velocity(body, degrees_per_second)` | Get and set the linear and angular velocity. Static bodies have no velocity. |
| `physics.mass(body)`, `physics.set_mass(body, kilograms)` | Query mass or set a dynamic body's mass independently of the mass calculated from its shapes. |
| `physics.gravity_scale(body)`, `physics.set_gravity_scale(body, scale)` | Query or change the multiplier for the world's gravity. |
| `physics.apply_force(body, amount, point)`, `physics.apply_impulse(body, amount, point)` | Apply a force or impulse to a dynamic body. Omit the world-space point to act at its center of mass. |

Omit the world argument to use the VM's default world. During the automatic
window loop, automatic worlds step at 60 Hz after each `fixed_update` call
and before `update` and `draw`. Use `physics.update` for headless simulation
or choose `automatic = false` for a manually advanced world. Free a body to
remove all of its shapes. Freeing a world stops its simulation and invalidates
operations on its bodies. The owning body handles can still be freed.

These functions add body-local shapes. Each body can have multiple shapes.
The shared material options are `density = 1`, `friction = 0.6`,
`bounce = 0`, `layer = 1`, `mask = -1`, and `sensor = false`.
Sensor shapes default to zero density. The layer and mask are 64-bit bitsets.
Two shapes collide when each one's layer intersects the other's mask.

| Function | Geometry |
| --- | --- |
| `physics.add_rect(body, size, offset = vec2(0, 0), rotation = 0, …)` | A box with the given full width and height, centered at offset. |
| `physics.add_circle(body, radius, offset = vec2(0, 0), …)` | A circle centered at offset. |
| `physics.add_capsule(body, first, second, radius, …)` | A capsule around the segment joining its centers. |
| `physics.add_polygon(body, vertices, …)` | A convex hull of three through eight distinct non-collinear vertices. |
| `physics.add_line(body, first, second, …)` | A two-sided segment. |
| `physics.add_chain(body, vertices, loop = false, friction = 0.6, bounce = 0, layer = 1, mask = -1)` | A one-sided edge chain on a static body. Open chains require at least two vertices. Loops require at least three. A horizontal segment listed from left to right faces upward. |

`physics.one_way(body, normal = vec2(0, -1), enabled = true)` makes a static
or kinematic body's solid shapes collide only on the specified local-facing
side. The normal rotates with the body. Approaching that side collides.
Moving through from the other side, or moving away faster than the contact
tolerance, passes through. Set `enabled = false` to restore ordinary contact.

### World queries

Each query takes the optional named arguments `world = nil`, `mask = -1`,
`sensors = false`, and `ignore = nil`. Use the mask to include only specified
collision layers. Set sensors to true to include sensor shapes, or supply a
body from the same world to ignore.

| Function | Geometry |
| --- | --- |
| `physics.raycast(start, finish, …)` | A segment connecting two world points. |
| `physics.cast_rect(bounds, motion, …)`, `physics.overlap_rect(bounds, …)` | An axis-aligned world rectangle. |
| `physics.cast_circle(center, radius, motion, …)`, `physics.overlap_circle(center, radius, …)` | A world circle. |
| `physics.cast_capsule(first, second, radius, motion, …)`, `physics.overlap_capsule(first, second, radius, …)` | A capsule joining two world points. |

A cast returns an owned dictionary with a borrowed `body`, a world-space
`point`, a unit `normal`, and a `fraction` from zero through one along the
requested displacement. A miss returns nil. Use an overlap query for bodies
already intersecting the query shape. Overlap queries return an owned array
with one borrowed reference per matching body. Freeing a result leaves its
bodies alive.

### Contact signals

`physics.contact_enter(body)` and `physics.contact_exit(body)` return
signals owned by the body. Each callback receives a borrowed `other` body
and a boolean `sensor`. The solver reports transitions per shape pair, so
two compound bodies can produce more than one event. Events reach listeners
after the physics step while both bodies remain live. Freeing the body also
releases its signals and wakes pending waiters with a destroyed-signal error.

`physics.debug_draw(world = nil, color = nil, contacts = false,
bounds = false)` draws collision shapes and joints on the active target
through its camera. Enable contacts or bounds to show the associated solver
geometry. Pass a color to override the default shape colors.

### Joints

`physics.joint(kind, first, second, anchor, second_anchor, axis = vec2(1, 0),
limits, length = 0, frequency = 0, damping = 0.7, motor_speed = 0,
motor_effort = 0, collide = false) -> physics_joint` connects two different
bodies in one world. At least one body must be dynamic. The optional anchors
are world positions. Distance joints use the two body origins by default.
Other joints default to a common anchor at the second body's origin.

| Kind | Behavior |
| --- | --- |
| `physics.joint.DISTANCE` | Connects the anchors with a fixed distance or a spring. An omitted or zero rest length uses the initial separation. Optional limits specify minimum and maximum separation in pixels. |
| `physics.joint.HINGE` | Allows relative rotation around the anchor. Limits are relative angles in degrees. Motor speed uses degrees per second and motor effort uses kilogram-pixels squared per second squared. |
| `physics.joint.SLIDER` | Allows translation along the specified world axis. Limits use pixels relative to the initial anchor alignment. |
| `physics.joint.WELD` | Holds the attached transforms together. A positive frequency softens the constraint. |

Frequency uses hertz. Damping is a ratio. Distance and slider motors use
pixels per second and kilogram-pixels per second squared. The attached bodies
can collide when `collide` is true.

`physics.joint_force(joint)` and `physics.joint_torque(joint)` return reaction
force and torque. `physics.joint_length(joint)` reports a distance joint's
current length. `physics.set_joint_length(joint, length)` changes its rest
length. A joint handle becomes unusable if an attached body or world is freed.
Release the handle with `free`.

### Character motion

Create a `physics.body.CHARACTER` and attach one solid capsule with
`physics.add_capsule`. Additional sensor shapes can report contacts. Move the
character with `physics.move_and_slide(body, motion, up = vec2(0, -1),
floor_angle = 50, snap = 2, slides = 4)`. Motion and snap use pixels.
Multiply a desired velocity by the timestep before passing it as motion.
Use `up = vec2(0, 0)` for top-down movement.

Blit sweeps the capsule along the requested displacement and projects the
remaining movement along obstacles. Floor angle measures the maximum slope
relative to up in degrees and must be greater than zero and less than 90.
Snap maintains ground contact over small drops. Upward motion disengages
snap. The slide count ranges from 1 through 16. The capsule follows the
translation and rotation of a supporting body between calls.

The owned result contains `position` and `motion`, booleans `on_floor`,
`on_wall`, and `on_ceiling`, the borrowed `floor` body or nil, and
`floor_normal`. Releasing the result leaves the floor body alive. Use
`physics.set_position` to teleport a character.

See [the physics sandbox](../examples/physics_sandbox.bl).

## Audio playback

`import audio`

Audio initializes on demand. Blit mixes stereo at 48,000 frames per second.
Device output uses miniaudio's native backend. An unavailable device raises an
error. Offline output uses the same mixer and returns actual PCM samples.

| Function | Behavior |
| --- | --- |
| `audio.start(offline = false)` | Starts the selected output mode. Call this with `offline = true` before playing a sound for deterministic offline mixing. |
| `audio.backend()` | Returns the current backend name, `"offline"`, or nil before startup. |
| `audio.load(path) -> sound`, `audio.decode(bytes) -> sound` | Decode WAV, FLAC, MP3 or Ogg Vorbis into shared PCM. The input limit is 128 MiB and decoded sounds are limited to ten minutes. Loading uses the project VFS. |
| `audio.stream(path) -> sound` | Open WAV, FLAC, MP3 or Ogg Vorbis as a paged music source from disk or the project VFS. Each voice has its own decoder and cursor. |
| `audio.length(sound) -> float` | Returns the duration in seconds. |
| `audio.play(sound, volume = 1, pitch = 1, pan = 0, loop = false, loop_start = 0, loop_end = sound_length, bus = "Master") -> voice` | Plays an independent voice on the named bus. Loop points use seconds. The loop end is exclusive. |
| `audio.is_alive(voice)`, `audio.is_playing(voice)` | Query a voice. A paused voice is alive. An expired handle returns false. |
| `audio.pause(voice)`, `audio.resume(voice)`, `audio.stop(voice)` | Pause, continue from the existing cursor, or stop and expire the voice. |
| `audio.set_volume(voice, volume)`, `audio.set_pitch(voice, pitch)`, `audio.set_pan(voice, pan)` | Adjust gain from 0 through 16, pitch factor from 0.05 through 8, and balance from −1 through 1. |
| `audio.seek(voice, seconds)`, `audio.cursor(voice)` | Schedule a seek and query the cursor in seconds. Changes take effect in the mixer as processing continues. |
| `audio.set_loop(voice, loop)` | Enable or disable looping. |
| `audio.fade(voice, volume, seconds)` | Ramps the fade gain to a factor from zero through one. Fade gain multiplies the voice volume. |
| `audio.crossfade(from, to, seconds)` | Ramps a playing voice out and an independent voice in on the same mixer clock. Starts the destination if paused and stops the source at the end. A zero duration changes over immediately. |
| `audio.finished(voice) -> signal` | Returns a borrowed signal while the voice exists. Listeners receive `audio.finish_reason.FINISHED`, `STOPPED` or `ERROR` on natural completion, stop or a stream read failure. |
| `audio.spatial(voice, position, near = 32, far = 512)`, `audio.listener(position)` | Position a voice and the listener in two dimensions. Distance attenuation is linear between the specified near and far distances. |
| `audio.render(frames) -> array[float]` | Renders 1 through 480,000 frames in offline mode. The owned array interleaves left and right samples. |

A sound is the clip you load. A voice is one playback of that clip.
For example, playing the same bell twice gives you two voices you can
pause or stop separately.

Call `free()` on the sound when you no longer need to play it again.
Anything already playing will keep going. Blit caches decoded samples and
clears unused audio over time. You don’t need to manage the cache.

A paused voice is still valid. Once playback finishes or you stop the voice,
its handle expires. That handle can never control a later playback, even
if you play the same clip again.

To wait for the bell, use `await audio.finished(voice)` while the voice is
still valid. To respond without waiting, connect a listener to the signal.
Blit owns the signal. The listener receives `FINISHED` when the clip reaches
the end, `STOPPED` when you stop it, or `ERROR` if a stream read fails.

Pausing the game clock won’t pause the music. Device playback, fades and
other mixer changes follow the audio clock. Call `audio.pause(voice)` if
you want the sound to pause with the game.

For a long track, use `audio.stream()`. Blit shares information about the
track but lets each voice play from its own position. With device output,
Blit reads ahead and handles seeks on a worker thread. You can play up to
128 streamed voices per VM at sample rates from 1,000 to 192,000 Hz.

Keep loose music files in place during playback. If you opened the music
from a BLITPACK, the sound keeps access to that archive after you unmount
it. Both existing and new voices can still use the sound. If the format
omits the duration, Blit may scan the file in small chunks when you load
it. Seeking in a Vorbis file through the VFS may require decoding from
the start.

### Audio buses

The mixer has a permanent `Master` bus and supports up to 63 additional named
buses. Names use up to 64 UTF-8 bytes. Every bus routes through its parent to
`Master`. Routing rejects cycles. Call `audio.start(offline = true)` before
configuring buses for offline rendering.

| Function | Behavior |
| --- | --- |
| `audio.bus_create(bus, parent = "Master")` | Creates a bus with unity gain. Names are unique. |
| `audio.bus_rename(bus, name)`, `audio.bus_route(bus, parent)` | Rename a bus or move its entire subtree to another parent. |
| `audio.bus_remove(bus)` | Remove a bus and route its active voices and child buses to its parent. `Master` cannot be removed, renamed, or rerouted. |
| `audio.bus_parent(bus)` | Returns the parent name or nil for `Master`. |
| `audio.route(voice, bus)`, `audio.voice_bus(voice)` | Reroute an active voice or return its current bus name. |
| `audio.bus_volume(bus, volume)`, `audio.bus_mute(bus, enabled)`, `audio.bus_solo(bus, enabled)` | Set gain from 0 through 16, mute a subtree, or solo a subtree. Multiple solos add their subtrees. An ancestor of a soloed bus passes its descendants while excluding its own voices. Mute takes precedence over solo. |

A bus processes effects in the order added, then applies its gain and routes
the result to its parent. Each addition returns an effect ID valid until the
effect or its bus is removed. A bus holds up to 16 effects, with a total of
128 per VM. Effect gain and mix settings apply to stereo PCM at 48,000 Hz.

| Function | Behavior |
| --- | --- |
| `audio.bus_delay(bus, seconds = 0.25, wet = 0.5, dry = 1)` | Mix the original with a delayed copy. Delay spans one audio frame through two seconds. |
| `audio.bus_echo(bus, seconds = 0.25, feedback = 0.35, wet = 0.5, dry = 1)` | Add a repeating delay with feedback from −0.95 through 0.95. |
| `audio.bus_reverb(bus, room = 0.5, damping = 0.5, width = 1, wet = 0.3, dry = 1)` | Add stereo room reflections with all controls in 0 through 1. Delay and echo wet/dry controls use the same range. |
| `audio.bus_filter(bus, kind : audio.filter, hertz, order = 2)` | Apply `audio.filter.LOWPASS`, `HIGHPASS` or `BANDPASS` at 10 through 23,990 Hz. Order is 1 through 8 and even for bandpass. |
| `audio.bus_eq(bus, hertz, gain_db, q = 0.707)` | Boost or cut a band centered at the given frequency by −24 through 24 dB with Q from 0.1 through 16. |
| `audio.bus_compressor(bus, threshold_db = -12, ratio = 4, attack = 0.01, release = 0.1, makeup_db = 0)` | Apply stereo-linked compression. Threshold is −90 through 0 dB, ratio is 1 through 64, times are 0 through 5 seconds, and makeup gain is −24 through 24 dB. |
| `audio.bus_limiter(bus, ceiling_db = -0.5, release = 0.05)` | Apply an instantaneous stereo-linked sample peak ceiling from −90 through 0 dB with release from 0 through 5 seconds. |
| `audio.bus_effect_move(bus, effect, position)`, `audio.bus_effect_remove(bus, effect)`, `audio.bus_effect_clear(bus)` | Move an effect to a zero-based processing position, remove it, or clear a bus's effect chain. |

## Input

`import input`

| Function | Behavior |
| --- | --- |
| `input.key_down(key)`, `input.key_pressed(key, shortcut = false)`, `input.key_released(key)` | Read held state or an edge for a physical key name such as `"Space"`, `"Left Shift"`, or `"A"`. With `shortcut = true`, the latest press of that key must have Ctrl or a GUI modifier held when it occurred. OS key repeats leave the held state unchanged. |
| `input.mouse_down(button)`, `input.mouse_pressed(button)`, `input.mouse_released(button)` | Read a mouse button by name. Use `"left"`, `"middle"`, `"right"`, `"back"`, or `"forward"`. |
| `input.mouse_canceled() -> bool` | Reports that the current input sample canceled mouse interaction, such as when the window lost focus. Check it before committing a custom drag on release. Focus loss still produces the usual button release edges. Retained UI handles cancellation automatically. |
| `input.mouse_position()`, `input.mouse_delta()` | Return position and accumulated movement in logical window coordinates. Position requires a window. |
| `input.mouse_wheel()` | Returns accumulated horizontal and vertical wheel movement as a `vec2`, including fractional scroll values. |
| `input.dropped_files()` | Returns an owned array of up to 32 UTF-8 desktop file paths delivered to the window in the current input poll. File drops are not captured by input replay. |
| `input.poll()` | Reads the next input batch in a manual loop. `window.poll()` also reads input. Automatic frames pump events before running callbacks. |

Use `"Left Alt"` and `"Right Alt"` for Alt or Option, and `"Left GUI"`
and `"Right GUI"` for Windows, Command or Super. Platform names supplied
by SDL also work. Binding capture and completion use the portable names
for these keys.
`input.key_pressed("S", shortcut = true)` still detects the chord when the
modifier is released before the next input poll.

An edge is visible throughout the current update and draw. Fixed updates
consume pending edges and relative motion once, so an event survives frames
without a fixed update and does not repeat during catch-up steps. A tap between
two polls exposes both edges. Window focus loss releases held keyboard and
mouse buttons. Without a window, key and mouse-button queries report an idle
state unless replay is supplying input.

### Input recording and replay

`blit --record-input session.inp main.bl` records normalized physical keys,
mouse buttons, logical pointer position and movement, scroll, committed
UTF-8 text, IME composition and focus loss. It stores input frame boundaries
and elapsed nanoseconds in a bounded, versioned file. The file is written atomically
when the game exits successfully. Recordings that contain composition events
use version 2. The current runtime also reads version 1 recordings.

Use `blit --virtual-time --replay-input session.inp main.bl` or
`blit test --replay-input session.inp input.test.bl` to replay a trace.
Use `blitprof --replay-input session.inp main.bl` to profile the same input.
Automatic virtual frames use recorded durations. In manual or headless
tests, each `input.poll()` advances one recorded input frame and your test
controls time. The existing keyboard and mouse queries, binding rules, UI
and fixed-update edge handling receive the replayed events. Live gameplay
input is suspended during playback. Window management remains active.

The packaged player accepts `--blit-record-input FILE` and
`--blit-replay-input FILE` before the game's arguments. Packaged replay
uses virtual time. A trace supports up to 16 MiB and 4,096 events per frame.
Gamepads, touch, IME composition, network traffic and external state are
outside the captured input. Reproduce the game version and its fixtures
when comparing results.

### Gamepads

Gamepad calls start the SDL gamepad subsystem on demand and can run without a
window. Use `input.poll()` in a headless or manual loop to receive updates.
IDs remain stable for one connection and become invalid on disconnect.
Controller families include `STANDARD`, `XBOX360`, `XBOXONE`, `PS3`,
`PS4`, `PS5`, `SWITCH_PRO`, `JOYCON_LEFT`, `JOYCON_RIGHT`, `JOYCON_PAIR`,
`GAMECUBE` and `STEAM`. Use `input.gamepad_type.UNKNOWN` for devices
whose family is unavailable.

| Function | Behavior |
| --- | --- |
| `input.gamepads()` | Returns an owned array of connected gamepad IDs. |
| `input.gamepad_changes()` | Returns an owned array of dictionaries containing `gamepad` and `connected`. The records follow native event order. The first gamepad query also discovers already connected pads. |
| `input.gamepad_down(gamepad, button)`, `input.gamepad_pressed(gamepad, button)`, `input.gamepad_released(gamepad, button)` | Read held state or an edge. Face buttons use physical position names `"south"`, `"east"`, `"west"` and `"north"`. SDL names such as `"start"` and `"dpup"` also work. |
| `input.gamepad_axis(gamepad, axis, deadzone = 0.2)` | Reads an axis such as `"leftx"` or `"lefttrigger"`. Stick axes use −1 through 1, triggers use 0 through 1, and the interval outside the deadzone is scaled to the full range. |
| `input.gamepad_stick(gamepad, stick, deadzone = 0.2)` | Returns a left or right stick `vec2` with radial deadzone and length at most one. |
| `input.gamepad_assign(gamepad, player)`, `input.gamepad_info(gamepad)` | Assign a device to player 1 through 32 or pass zero to unassign it. The owned info dictionary contains `name`, `type` (an `input.gamepad_type`), `player` and `rumble`. |
| `input.gamepad_label(gamepad, button)` | Returns a button prompt label, such as `"A"` or `"Cross"`, for the controller. |
| `input.device()`, `input.device_gamepad()` | Report the latest meaningful input device as `input.device_type.KEYBOARD_MOUSE` or `input.device_type.GAMEPAD`, and its gamepad ID or nil. Small stick fluctuations leave prompts unchanged. |
| `input.gamepad_rumble(gamepad, low, high, seconds = 0.2)` | Drives supported low- and high-frequency motors at strengths from 0 through 1. Duration is at most 60 seconds. |

Gamepad edges and connection changes use the same fixed-update consumption
rules as keyboard edges. Deadzones are at least zero and strictly below one.
The language server offers control names inside string arguments to keyboard,
mouse button, gamepad button and gamepad axis queries.

### Actions and contexts

Bind several controls to one action with an array of strings. Use `key:Space`,
`mouse:left`, `pad:south` and signed axes such as `axis:leftx-` or
`axis:righttrigger+`. Blit copies the bindings and the caller can free the
array after the call. Rebinding an action replaces all its controls after
validation succeeds. Its value is the strongest active binding from 0 through
1, and it is held once the value meets the threshold. Releasing one control
leaves the action held if another binding still meets the threshold.

| Function | Behavior |
| --- | --- |
| `input.bind(action, bindings, context = "gameplay", player = 0, threshold = 0.5, deadzone = 0.2)` | Set one through 32 bindings and store their control names. Accepts a temporary `bindings` array. Threshold is above zero and at most one. Deadzone is at least zero and below one. |
| `input.rebind(action, slot, binding, context = "gameplay", player = 0)` | Replace a zero-based binding slot of an existing action. Use the current binding count as the slot to append another binding. The threshold and deadzone stay with the action. |
| `input.unbind(action, context = "gameplay", player = 0)` | Remove the action's bindings. An unbound action reads as idle. |
| `input.bindings(action, context = "gameplay", player = 0)` | Returns an owned array of the current binding strings, or an empty array. |
| `input.action_down`, `input.action_pressed`, `input.action_released`, `input.action_value` | Read an action by name with optional `context` and `player`. |
| `input.action_vector(left, right, up, down, context = "gameplay", player = 0)` | Combines four action values into a movement vector of length at most one. |
| `input.context_enable(context, enabled)`, `input.context_enabled(context)` | Set or read whether a named context receives input. New contexts start enabled. Disabling a context releases its held actions. |

Player zero accepts any gamepad and the keyboard and mouse. Player one accepts
the keyboard and mouse plus gamepads assigned to player one. Other player
numbers use their assigned gamepads. Bind UI actions in the `"ui"` context
and enable or disable `"gameplay"` as appropriate for a menu.

#### Saving and rebinding controls

| Function | Behavior |
| --- | --- |
| `input.capture_defaults()`, `input.restore_defaults()` | Snapshot the bindings defined by the game, usually at startup, and restore that snapshot later. |
| `input.save_bindings(path)`, `input.load_bindings(path) -> bool` | Atomically write or load a versioned JSON binding profile. Loading returns false for a missing file. A malformed profile raises an error and leaves the active bindings intact. |
| `input.capture_control(player = 0, axis_threshold = 0.6)` | Arm capture for the first new physical key, mouse button, gamepad button, or signed analog axis that meets the threshold. Held controls, repeated key events and small axis movement leave capture waiting. |
| `input.next_control()`, `input.cancel_capture()` | Read and consume the captured binding string, or receive nil while no control is ready. Canceling drops an unread capture. |

Profiles include action names, context names, player numbers, the full
binding lists, thresholds, and deadzones. Loading replaces the previous
profile. Context enablement and controller assignment are live game state.
Use a writable path from `fs.userdata` for player settings in a published game.
For a menu, arm capture once and poll `input.next_control()` during updates.
Pass the returned string to `input.rebind`. Capture leaves normal input
handling active, so disable gameplay contexts while the rebind menu has focus
if desired.

### Pointer controls, text and touch

| Function | Behavior |
| --- | --- |
| `input.mouse_capture(enabled)` | Keep receiving mouse input outside the focused window while capturing. Requires platform support. |
| `input.mouse_confine(enabled, area = nil)` | Confine the pointer to the window or the supplied logical rectangle. |
| `input.mouse_relative(enabled)` | Activate relative motion with the system cursor hidden. Use `input.mouse_delta()` for motion. |
| `input.mouse_warp(position)` | Move the pointer to the given logical window position where the platform supports pointer warping. |
| `input.cursor(shape : input.cursor_shape)`, `input.cursor_visible(visible)` | Choose a system shape or set visibility. For example, `input.cursor(input.cursor_shape.CROSSHAIR)` selects the crosshair. |
| `input.cursor_image(image, hotspot = vec2(0, 0))` | Copy an image up to 512×512 pixels into a cursor. The hotspot is an integer pixel inside the image. You can free the image after this call. |
| `input.text_start(area = nil, caret = 0)`, `input.text_stop()`, `input.text_active()` | Start or stop native text entry and query its state. The logical input rectangle and horizontal caret offset guide the platform input method. |
| `input.text()`, `input.text_editing()` | Return committed UTF-8 text from the current input batch, or an owned composition dictionary with `text`, `start` and `length`. An empty composition reports `-1` for both offsets. |
| `input.touches()`, `input.touch_changes()` | Return owned arrays of active contacts or ordered changes. Each dictionary contains a contact `id`, logical `position` and `delta`, `pressure` in 0 through 1, and a `kind` of `input.touch_kind.DOWN`, `MOVE`, `UP` or `CANCEL`. |

`input.cursor_shape` includes `DEFAULT`, `TEXT`, `WAIT`, `CROSSHAIR`,
`PROGRESS`, `MOVE`, `NOT_ALLOWED`, `POINTER`, the paired resize shapes
`NWSE_RESIZE`, `NESW_RESIZE`, `EW_RESIZE` and `NS_RESIZE`, and the
individual directions `NW_RESIZE`, `N_RESIZE`, `NE_RESIZE`, `E_RESIZE`,
`SE_RESIZE`, `S_RESIZE`, `SW_RESIZE` and `W_RESIZE`. The operating system
can use the same image for several shapes.

Native text entry requires a window. Blit requests inline composition from the
platform input method. Retained text controls draw it automatically. Custom
editors that call `input.text_start` can draw the provisional text from
`input.text_editing()`. To request the platform's own composition display, set
`SDL_IME_IMPLEMENTED_UI=none` before launching the program.

Committed text and touch changes are available once per fixed update and
throughout the corresponding frame. The latest composition persists until it
changes, commits, or loses focus. Touch positions use the same viewport as the
pointer, and a contact retains its ID until it ends. Blit omits synthetic mouse
events derived from touch and synthetic touch events derived from a mouse.

## Sprite animation

`import animation`

A sheet animation definition divides a sheet into complete cells indexed
across rows from zero. Editable sequence definitions can use images, slices
and regions from multiple sources. Instances share their definition and
have independent playback state. Free a sheet or a definition handle when
finished with it. Existing instances retain their data.

| Function | Behavior |
| --- | --- |
| `animation.create(sheet, width, height) -> animation` | Creates a definition with the given cell dimensions. Omit both dimensions to define frames with rectangles alone. |
| `animation.add(definition, clip, frames, fps = 12, durations, loop = true, events)` | Adds a named clip with 1 through 4,096 frames. A frame can be a sheet cell index or an integral source rectangle. Durations in seconds override FPS. Optional event strings or nil attach one entry per frame. All three array parameters accept temporaries. |
| `animation.sequence() -> animation` | Creates an owned editable definition with an empty `default` clip, 8 FPS and looping enabled. |
| `animation.set_clip(definition, clip, frames, fps = 8, loop = true, source)` | Adds or replaces an editable named clip with up to 4,096 ordered frames. Pass image or slice handles, rectangles with a shared `source`, or records containing `image`, optional `region`, `duration` in seconds and `event`. An empty array clears the frames. |
| `animation.rename_clip(definition, clip, name)`, `animation.duplicate_clip(definition, clip, name)`, `animation.delete_clip(definition, clip)` | Manage editable named clips. Duplicate retains image resources and frame timing. Names are nonempty and unique. |
| `animation.clip_info(source, clip) -> dict`, `animation.frame_count(source, clip) -> int` | Read an owned snapshot with `fps`, `loop` and ordered `frames`, or read a count. Each snapshot frame holds an image handle, optional duration and event. |
| `animation.grid_regions(image_size, cell_size, offset = vec2(0, 0), spacing = vec2(0, 0)) -> array[rect]` | Returns complete pixel regions in row-major order. Dimensions, offsets and spacing must be integral, and cells must be positive and in bounds. |
| `animation.definition(instance) -> animation`, `animation.set_definition(instance, definition)` | Returns an owned handle sharing the player's definition, or replaces the definition and stops playback. |
| `animation.select(instance, clip)`, `animation.speed(instance) -> float` | Selects a clip stopped at its first frame, or queries the current speed multiplier. |
| `animation.instance(definition, automatic = true, unscaled = false) -> animator` | Creates an owned playback instance. Automatic instances advance on the runtime clock. |
| `animation.has_clip(source, clip)`, `animation.clips(source) -> array[string]` | Check an exact clip name or get an owned snapshot of clip names in insertion order. Either an animation definition or a playback instance can supply the clips. |
| `animation.current_clip(instance)`, `animation.progress(instance)` | Return the selected clip name and normalized playback position, respectively. Each returns nil when the instance has no selected clip. |
| `animation.play(instance, clip, direction = animation.direction.FORWARD, loop, restart = true)` | Plays a clip using `animation.direction.FORWARD`, `REVERSE` or `PING_PONG`. Omit `loop` to use the clip setting. Pass `restart = false` to continue a paused or playing instance when the clip and settings match. |
| `animation.pause(instance)`, `animation.resume(instance)`, `animation.stop(instance)` | Control playback. Stop resets to the first frame in the current direction. A completed one-shot stays on its last frame. |
| `animation.set_speed(instance, speed)`, `animation.set_frame(instance, frame)` | Set a 0.01 through 32 speed multiplier, or seek to a zero-based position within the clip. Frame seeks do not emit events. |
| `animation.set_progress(instance, progress)` | Seek within the current playback sequence using a fraction from 0 to 1. The seek preserves playback state and does not emit frame or completion events. |
| `animation.frame(instance)`, `animation.cell(instance)`, `animation.is_playing(instance)`, `animation.is_paused(instance)` | Read the clip frame index, sheet cell index, or playback state. The cell index is nil for a rectangular frame. |
| `animation.update(instance, seconds)` | Advance a manual instance. |
| `animation.event(instance)`, `animation.finished(instance)` | Return borrowed signals. An event listener receives `tag` and zero-based `frame`. A completion listener takes no arguments. Bind a signal to a variable to await its next emission. |

The clip stores its own frame locations and durations and retains each event
string. Pass arrays directly, as in `animation.add(hero, "walk", [0, 1], fps = 4)`.
Blit releases temporary arrays when the call finishes. You can reuse, edit or
free named arrays after the call without changing the clip.

An irregular frame rectangle uses sheet pixel coordinates and must fit
inside the image. Draw the current frame with `draw.blit(instance, position)`.
Draw regions and origins use frame coordinates, and the renderer uses the
same automatic atlas for all frame shapes.

Progress uses frame durations and the current playback direction. A reverse
clip starts at progress 0 on its last source frame. A ping-pong sequence
includes the return leg, visiting each endpoint once in a loop. A
nonlooping ping-pong clip returns to its first frame before finishing. A
completed clip reports progress 1. After a seek to 1, the next positive
advance wraps a loop or completes a one-shot.

For editable sequences, get `clip_info`, edit its frame array and call
`set_clip` with the resulting order and timing. Insert, remove, reorder or
duplicate entries using ordinary array operations. Free the snapshot afterward.
The definition retains the frame image data independently, with shared backing
storage. Edits affect every instance sharing that definition. Replacing a
selected clip restarts its frame position, preserving playing or paused state
when it has frames. Renaming preserves the selection and progress. Deleting
selects `default` or the first remaining clip and stops affected instances;
deleting the last clip creates an empty `default`. Empty clips can be selected
and played safely, remain stopped, report frame `-1` and draw nothing.
A positive duration must be below one hour. An FPS must produce a positive
representable duration below one hour. Speed is independent per player.
The existing single-sheet particle API uses definitions from `animation.create`.

Deep-copying an owner containing an instance creates independent playback state
with fresh signals. Copied definition handles share the clip data.

## Tween timelines

`import tween`

Tweens interpolate numbers, `vec2` values and colors. A property track reads
its starting value when it begins. Two integer endpoints use rounded integer
samples. Color tracks interpolate each channel and clamp it to the byte range.
Tween handles are owned. Property targets are borrowed and releasing a target
cancels the timeline.

| Function | Behavior |
| --- | --- |
| `tween.property(target, key, to, seconds, ease = easing.curve.LINEAR, automatic = true, unscaled = false) -> tween` | Animates an existing dictionary or record field, or an array element. `key` is the dictionary key or array index. Curve members correspond to the direct `easing` functions, for example `easing.curve.IN_QUAD` and `easing.in_quad(amount)`. |
| `tween.callback(from, to, seconds, callback, ease = easing.curve.LINEAR, automatic = true, unscaled = false) -> tween` | Calls a synchronous function with one interpolated value and no return value. A callback can stop or release its own tween. |
| `tween.wait(seconds, automatic = true, unscaled = false) -> tween` | Inserts a delay. A duration of zero is instantaneous. |
| `tween.sequence(children, automatic = true, unscaled = false)`, `tween.parallel(children, automatic = true, unscaled = false)` | Copy child tracks into an owned timeline. The caller can free the child owners afterward. Parallel tracks cannot overlap on the same property. |
| `tween.play(tween)`, `tween.pause(tween)`, `tween.resume(tween)`, `tween.stop(tween)` | Start from the beginning, pause, continue, or stop at the current value. |
| `tween.update(tween, seconds)` | Advances a manual timeline. |
| `tween.status(tween) -> tween.state`, `tween.is_playing(tween) -> bool` | Read the current state or test whether it is playing. The states are `IDLE`, `PLAYING`, `PAUSED`, `FINISHED`, `CANCELED` and `STOPPED`. |
| `tween.finished(tween) -> signal` | Returns a borrowed signal whose listeners receive `tween.state.FINISHED`, `CANCELED` or `STOPPED`. Store it in a variable before awaiting it. |

Automatic timelines follow the scaled game clock unless `unscaled` is enabled.
Completed sequence tracks apply their end values before the next tracks read
their starting values. Deep copying a collection that owns a tween raises an
error. Create a reusable sequence or parallel timeline from the original
tracks to play an independent instance.

## Tilemaps

`import tilemap`

Logical cell coordinates are integral and are shared by both projections.
Orthogonal cells are axis-aligned, and isometric cells are diamonds whose
width and height are supplied at creation. `tile_to_world` gives an
orthogonal cell's upper-left corner or an isometric cell's top vertex.
Set `center` to get the cell center. Artwork aligns to a cell's bottom
edge, with horizontal centering in isometric maps. Orthogonal layers draw
rows top to bottom. Isometric layers draw back to front by increasing
`x + y`, then increasing `x`. Layers draw in index order, starting with
the earliest created layer until you change the order.

| Function | Behavior |
| --- | --- |
| `tilemap.create(width, height, tile_width, tile_height, projection = tilemap.projection.ORTHOGONAL, automatic = true, unscaled = false) -> tilemap` | Creates an owned orthogonal or `tilemap.projection.ISOMETRIC` map with an initial layer named Ground. Give two zero map dimensions for a sparse map with signed cell coordinates. |
| `tilemap.size(map)`, `tilemap.tile_size(map)`, `tilemap.in_bounds(map, x, y)` | Query map size in cells, cell size in pixels, and supported coordinates. |
| `tilemap.pixel_size(map)`, `tilemap.world_position(map)` | Query the level's pixel size and its authored placement in the world. |
| `tilemap.add_layer(map, name, opacity = 1, offset = vec2(0, 0), visible = true) -> int` | Returns a zero-based layer index. `offset` is in world pixels. |
| `tilemap.layer_count(map)`, `tilemap.layer_info(map, layer)` | Query the count or get an owned layer dictionary with its index, name, type, offset, opacity, visibility and available editor metadata. |
| `tilemap.layer(map, name)` | Return the zero-based index for an exact, case-sensitive layer name, or nil for a missing name. If names repeat, the first layer in draw order matches. |
| `tilemap.set_layer(map, layer, visible, opacity, offset)` | Changes only supplied options. |
| `tilemap.add_tileset(map, sheet, tile_width, tile_height, margin = 0, spacing = 0, offset = vec2(0, 0)) -> int` | Returns the first new tile ID. Omitted tile dimensions take the map's cell size. Complete sheet cells are assigned consecutively in row-major order. The map keeps the original sheet pixels after edits to or release of the source image. |
| `tilemap.set(map, x, y, tile, layer = 0, flip_x = false, flip_y = false, rotation = 0)` | Sets a cell. Tile zero erases it. Rotation is clockwise in multiples of 90 degrees, applied after flips. |
| `tilemap.get(map, x, y, layer = 0)`, `tilemap.cell(map, x, y, layer = 0)` | Return a tile ID or an owned dictionary with `tile`, `flip_x`, `flip_y`, and `diagonal`. For the packed transform, transpose first, then flip the indicated output axes. |
| `tilemap.tile_to_world(map, tile, center = false)`, `tilemap.world_to_tile(map, world)` | Convert between local world pixels and logical cell coordinates. |
| `tilemap.pick(map, screen, position = vec2(0, 0), camera, layer)` | Picks a cell from a logical screen position, accounting for the draw position and optional layer offset. An omitted camera uses the current draw camera. Pass `nil` for screen space. A camera uses the current target size. |
| `tilemap.draw(map, position = vec2(0, 0), layer = -1, background = false)`, `tilemap.drawn(map)` | Draw layers to the active window or canvas with culling and the current camera. Layer `-1` draws every visible layer. Pass `background = true` to draw the imported level background first. `drawn` counts the tile and image-layer sprites submitted by the most recent successful draw. |
| `tilemap.animate(map, tile, frames, durations)`, `tilemap.advance(map, seconds)` | Copies parallel arrays of frame tile IDs and positive durations in seconds. Both arrays may be temporaries. Animation repeats on the game clock. Manual maps start at time zero and advance explicitly. Automatic maps use scaled time unless `unscaled` is enabled. |
| `tilemap.set_collision(map, tile, bounds = rect(0, 0, 1, 1))` | Defines a rectangle or polygon of `vec2` points in normalized logical cell coordinates. Pass `nil` to clear it. |
| `tilemap.solid(map, x, y, layer = -1)`, `tilemap.hit(map, world, layer = -1)` | Query whether a cell has a collision shape or whether a local world point intersects one. Point queries apply the cell transform and layer offset. Layer visibility and animation frames leave collision unchanged. |
| `tilemap.raycast(map, start, finish, layer = 0)` | Finds the first occupied cell in the selected layer, including corner and boundary contacts. Uses map-world coordinates with the layer offset. Returns an owned dictionary with `cell`, `tile`, `layer`, `position` and segment `fraction`, or `nil`. |
| `tilemap.properties(map, tile = 0, layer = -1)`, `tilemap.set_properties(map, properties, tile = 0, layer = -1)` | Read an owned dictionary snapshot or replace metadata. Use the defaults for map data, or select a tile or layer. Values must be JSON-compatible. |

A map can own up to 256 layers, 65,535 tile definitions, and 16,384
nonempty 32-by-32 chunks. Sparse coordinates range from −1,048,576 through
1,048,575 per axis. Finite maps are zero-based and support dimensions up
to 1,048,576 cells. Cell sizes range from 1 to 16,384 pixels. Invalid cell
edits, missing layers, invalid tile IDs, and invalid shapes raise errors.
Outside cells are empty for collision queries. A returned pick may be
outside the map. Free the map and any owned dictionaries with `free`.
Deep copies of owners containing a map are unsupported.

Functions with a `layer` argument accept a name or a zero-based index.
For example, `tilemap.get(map, 4, 2, layer = "Terrain")` reads a named layer.
A missing name raises an error when used in an operation. Resolve a name
once with `tilemap.layer` and reuse the index for repeated cell
queries. Drawing, collision and properties keep their numeric `-1`
conventions as listed above.

### Editing maps

Rectangle coordinates are in logical cells. Use integral coordinates and
positive dimensions entirely inside the map. Negative coordinates work
in sparse maps. Bulk edits use the same tile IDs, flips, and clockwise
rotation as individual cell edits.

| Function | Behavior |
| --- | --- |
| `tilemap.fill(map, region, tile, layer = 0, flip_x = false, flip_y = false, rotation = 0)` | Sets every cell in the rectangle. Tile zero clears the rectangle. A fill that would exceed the chunk limit leaves the map unchanged. |
| `tilemap.clear(map, layer = 0, region = nil)` | Clears tile cells in the selected layer. Omit the region to clear the whole layer. Pass `layer = nil` to clear cells across every layer. Image layers, entity records, and layer settings are kept. |
| `tilemap.resize(map, width, height)` | Changes a finite map's logical and pixel extent. Cells within both the old and new bounds keep their positions. New cells start empty. Imported layer metadata keeps its authored dimensions. |
| `tilemap.remove_layer(map, layer)` | Removes a layer, its cells, and its layer-specific data. Later layers shift down. |
| `tilemap.move_layer(map, layer, position)` | Moves a layer to a zero-based index in the final draw order. Use `tilemap.layer` again if you cached the indices of affected layers. |
| `tilemap.dirty_region(map, layer = 0, reset = false) -> any` | Returns an integral rectangle containing cell changes since the last reset, or `nil` when there are none. Pass `reset = true` to read and clear it in one call. Imported maps start with an empty dirty region. |

Cell edits affecting imported artwork replace overlapping art anchored
in those cells. A layer's dirty bounds can include unchanged cells between
edits. Bounds can extend beyond the new map after shrinking it. Read the
dirty region for local navigation updates and reset it after the update
succeeds. Rebuild a generated navigation grid when its required dimensions
change. Existing collision groups follow their original layer through
reordering. Synchronize collision after edits and resize, or to clear the
bodies after removing their layer.

Clear operations visit allocated chunks and release empty chunks.
Drawing visits the visible chunk range and refreshes occupancy only in
changed chunks as they become visible. Tile edits reuse the tileset images
and do not trigger a full-map texture upload.

### Map imports

`tilemap.load(path, format = tilemap.format.AUTO, level = "", automatic = true, unscaled = false) -> tilemap`
loads an owned map through the project filesystem or a mounted archive.
Format detection recognizes LDtk projects and levels. Pass `tilemap.format.TILED`
or `tilemap.format.LDTK` to select the importer explicitly. Images and external files
resolve relative to the map, tileset, or project that references them.
The map retains its tileset pixels after the archive is unmounted.

- Tiled `.tmj` and JSON maps accept embedded or external JSON tilesets,
  sheet or individual tile images, finite or chunked storage, and numeric
  arrays or base64 data with optional zlib, gzip or Zstandard compression.
  Orthogonal and diamond isometric maps preserve tile transforms, layer
  order, group style, image layers and repetition, parallax, transparency keys,
  tile animations, custom properties and collision shapes. Ellipses
  are approximated by 24-sided polygons. Rectangles, ellipses, and
  polygons for tile collision must fit inside the source tile.
  Groups have their own metadata layer and their inherited styles are
  resolved at import. Export XML maps to JSON and convert external
  XML tilesets to JSON or embed them during export.
  [Tiled JSON Map Format](https://doc.mapeditor.org/en/stable/reference/json-map-format/)
- LDtk `.ldtk` projects support inline and external levels. Omit `level`
  to use the first level or provide its identifier or IID. Blit uses a
  common logical grid for layers of different sizes and preserves the
  order, opacity, pixel offsets, flips and overlaps in grid and auto
  tiles. Nonzero IntGrid entries become collision cells and keep their
  original value in the tile's `value` property. Layers with both art
  and IntGrid cells get a separate collision layer immediately above the
  artwork. Custom tile strings appear in the tile's `data` property
  and level fields appear as map properties. Use an external PNG,
  JPEG, BMP or WebP for each referenced tileset image.
  [LDtk JSON documentation](https://ldtk.io/json/)

#### Level metadata

`tilemap.info(map)` returns an owned snapshot. It contains the level
`identifier`, `iid`, `uid` and `name` where available. An LDtk level uses
its editor identifier and can include an `external_path`. A standalone
Tiled map uses its filename stem as the identifier and name. Its numeric
UID and IID are nil.

| Fields | Meaning |
| --- | --- |
| `size`, `cell_size`, `pixel_size`, `projection` | Logical dimensions in cells, cell dimensions in pixels, pixel extent and render projection. An LDtk level can end partway through its last cell. The pixel extent of a finite isometric map is its projected grid rectangle. Unbounded maps report a zero extent. |
| `world_position`, `world_depth` | Authored world placement in pixels and LDtk depth. Standalone maps with no authored placement use the origin. |
| `background_color` | Color from the editor, or nil when unspecified. The resolved LDtk level color uses the project's default when appropriate. |
| `background_path`, `background_mode`, `background_position`, `background_scale`, `background_crop` | LDtk background asset reference, editor placement mode, destination offset, per-axis scale and source rectangle. The position is relative to the level. Crop coordinates are in the source image's pixels. Tiled image backgrounds are exposed through image layers. |
| `fields` | Copy of the current map properties, including imported custom level fields. |
| `neighbors` | Array of LDtk neighbor records with `direction`, `iid` and, where present in older files, `uid`. The direction retains the editor's code. |
| `layers` | Array of layer records in draw order, with the same fields as `tilemap.layer_info`. |
| `tilesets` | Array of imported tileset records with `name`, `source_path`, `image_path`, `image_size`, `tile_size`, `offset`, `margin`, `spacing`, `uid`, `first_gid`, `first_tile` and `tile_count`. `first_tile` is the first Blit tile ID of a contiguous sheet. |

Layer records include `index`, `name`, `offset`, `opacity`, `visible`, `parallax`,
`type`, `id`, `iid`, `definition_uid`, `size`, `cell_size` and
`image_path`. The `type` field uses `tilemap.layer_type.TILES`,
`AUTO_TILES`, `INT_GRID`, `ENTITIES`, `IMAGE` or `GROUP`.
Asset paths retain the editor's relative references.

LDtk reads the layer definition's identifier by UID and falls back to the
layer instance's identifier when no definition name is available. Tiled
reads each layer's name. Look up layers of the same type by their individual
names. For example, find `Actors` with `tilemap.layer(map, "Actors")` and
pass that index to `tilemap.entities(map, layer)`. Inspect
`tilemap.layer_info(map, layer).type` to check the layer's type.

`tilemap.layer_index`, `tilemap.layer_kind` and the layer record's `kind`
field remain available as aliases of `tilemap.layer`, `tilemap.layer_type`
and `type`.

Use `tilemap.background_color(map)`, `tilemap.pixel_size(map)` and
`tilemap.world_position(map)` for individual values. The built-in
background color is separate from custom properties. Use
`tilemap.background_image(map)` to get an owned image handle, or nil if the
level has no background image. The returned image can be edited independently
and remains usable after freeing the map. Free the image separately. Free the
metadata snapshot once to release its nested arrays and dictionaries.
The snapshot remains valid after freeing the source map.

### Level backgrounds

Use `tilemap.draw(map, background = true)` to render the imported level
color and image behind the selected layers. Call
`tilemap.draw_background(map, position = vec2(0, 0))` to draw just the
background, for example when adding game art between the background and the
map layers. Both calls use the active camera and draw blend mode. The map's
finite pixel bounds contain the background. An infinite Tiled map's
background color fills the camera view.

LDtk rendering uses the exported placement, fractional crop, and axis
scales. For exports without computed placement, Blit derives it from the
level bounds and the editor's background mode and pivot. Repeat fills the
level using the editor pivot to align the pattern. A transparent pixel in
the art lets the background color show through with alpha blending. Use
`tilemap.info(map)` to read `background_position`, `background_crop`,
`background_scale`, `background_pivot`, and `background_mode` for custom
drawing. The image from `tilemap.background_image(map)` is an owned copy of
the full source image. [LDtk background fields](https://ldtk.io/json/#ldtk-LevelJson)

Tiled image layers render in their authored order through `tilemap.draw`.
They retain their offsets, repeat axes, tint and opacity. With a camera,
the layer's effective parallax uses the view center and the map's
`parallax_origin` from `tilemap.info`. Groups contribute their parallax
factors to their descendants. Layer-aware `tilemap.pick` uses the same
visual positions. [Tiled layer parallax and image layers](https://doc.mapeditor.org/en/latest/manual/layers/)

`tilemap.objects(map, layer) -> array` returns an owned copy of the
raw Tiled objects or LDtk entity instances in a layer. For overlapping
LDtk art, `get` and `cell` refer to the last tile placed in a cell. Editing
the cell replaces all art anchored there. Imported positions outside the
level can contribute visible art at the edges while logical bounds stay fixed.

### Imported entities

`tilemap.entities(map, layer, include_raw = false) -> array[dict]` returns
normalized LDtk entities or Tiled objects in their source order. Both
entity queries return an empty array for a layer without records. The
returned array owns its dictionaries and remains valid after the map is
freed. Free the array once after use.

| Field | Value |
| --- | --- |
| `identifier`, `name`, `id` | LDtk supplies the definition identifier as both strings and the instance IID as `id`. Tiled supplies the authored name and numeric object ID. Its `identifier` takes the first available value from class, type and name. Missing entries are `nil`. |
| `position`, `size`, `pivot` | Native `vec2` values. Position is the map-local anchor with the current layer offset applied. Size uses the authored dimensions. LDtk exports the normalized pivot. Tiled tile objects use the tileset's object alignment and other shapes use `(0, 0)`. |
| `layer`, `kind`, `rotation`, `visible` | The zero-based layer index, an enum from `tilemap.entity_kind`, clockwise rotation in degrees and the object's visibility. Kinds are `ENTITY`, `RECTANGLE`, `ELLIPSE`, `POINT`, `POLYGON`, `POLYLINE`, `TILE` and `TEXT`. |
| `grid`, `color`, `tags` | LDtk grid coordinates as `vec2` and editor color as `color`, when provided. Tags form a string array from LDtk tags or a Tiled `tags` property containing a string or list of strings. |
| `points`, `tile`, `text`, `template` | Polygon or polyline offsets as an array of `vec2`, a tile reference dictionary, a text object's string and a relative Tiled template path. These fields are `nil` when absent. An LDtk tile reference has `tileset_uid` and `region` (`rect`). A Tiled tile reference has `gid`, `flip_x`, `flip_y` and `diagonal`. Template fields use the data present in the map export. |
| `fields`, `field_types`, `raw` | Custom fields and their declared types keyed by the authored field names. `raw` is present when `include_raw` is true and contains a copy of the original editor record. |

Tiled isometric anchors and polyline or polygon offsets are projected
into map-local pixels. Add the map's draw position to place entities beside
the rendered map. [Tiled object layers](https://doc.mapeditor.org/en/latest/manual/layers/#object-layers)

Custom fields preserve numbers, booleans, strings, nullable values and
enum representations. Color fields become native `color` values and LDtk
grid points become `vec2`. Arrays and lists apply the same conversions to
their elements. File references keep their relative paths with normalized
separators and segments. Entity references have an `id`, plus `layer_iid`,
`level_iid` and `world_iid` for LDtk. The Tiled object reference `0` becomes
`nil`. LDtk tile fields use the same tile reference dictionary as the
entity's `tile`. Tiled class properties retain their exported dictionary.
`field_types` stores the editor's declared type names, including custom
enum or class names. [LDtk JSON format](https://ldtk.io/json/) · [Tiled custom properties](https://doc.mapeditor.org/en/stable/manual/custom-properties/)

LDtk exports custom enum field values as strings. For a required field, pass
the string and the corresponding Blit enum type to `convert()`. For an
array of enum values, convert each string. Check nullable fields for `nil`
before converting them. [Enums](language.md#enums)

```blit
entities := tilemap.entities(map, "Actors")
for entity in entities then
    if entity.identifier == "Spawn" then
        print(entity.position, entity.fields.Team)
    end
end
free(entities)
```

### Entity factories

Use `tilemap.register_entity(registry, identifier, factory, arguments = [])` to associate
an LDtk or Tiled identifier with a Blit function. Start with an empty
`dict[string, fn]` for each registry you want to manage. You can share a
registry across maps and worlds. Identifiers are case-sensitive. Registering
an existing identifier replaces its factory. Use `remove(registry,
identifier)` to remove a registration.

`tilemap.instantiate(registry, entity) -> any` calls the matching factory
with the normalized dictionary from `tilemap.entities` first, followed by
each registered argument in array order. An absent or unregistered
identifier returns `nil`. The first parameter must accept `dict` or `any`.
The factory returns a value synchronously. Omit `arguments` or pass an
empty array for factories that take just the entity. The factory can be a
closure or a function from an imported module, including a named dictionary
factory. Factory errors propagate to the caller. For a function that takes
an entity, a role and a tier, register the two extra values with
`tilemap.register_entity(registry, "Spawn", player.create, ["guard", 3])`.

The registry takes ownership of temporary argument arrays and snapshots the
entries of a named array. Resources with an existing owner are borrowed.
Keep those owners alive while the factory or its results use them. Replacing
or removing a registration releases its stored arguments.

```blit
import tilemap
import player

registry : dict[string, fn] = {}
tilemap.register_entity(registry, "Spawn", player.actor.create)
entities := tilemap.entities(map, "Actors")
actors := []
for entity in entities then
    actor := tilemap.instantiate(registry, entity)
    if actor != nil then add(actors, actor) end
end

// Use actors in the game's update and draw code.
free(actors)
free(entities)
free(registry)
```

Newly owned results transfer to the caller. Keep the source entity array
alive while using any references borrowed from it. Copy any source fields
that an instance needs to own independently. Manage update and draw timing
in the game loop with ordinary functions or callbacks stored on the spawned
values. Factory registration controls instantiation. For additional map,
physics world or scene context, pass those values in `arguments`.

### Generated physics collision

`tilemap.build_collision(map, layer, world, position = vec2(0, 0),
material = nil, values = nil) -> tile_collision` creates an owned group of
static Box2D bodies in the supplied physics world. Pass a layer name or
index. `position` is the map's placement in the physics world. The layer
offset and isometric projection also apply.

- LDtk IntGrid layers generate collision from their nonempty cells. When an
  IntGrid layer has auto art, select its `[IntGrid]` layer. Use `values` to
  restrict collision to specific editor values in `1..255`.
- Tile layers use the current tiles' collision definitions, including
  Tiled tileset shapes and shapes set with `tilemap.set_collision`. Cell
  flips and rotations apply. Full cells with matching materials merge into
  rectangles within each 32-by-32-cell chunk. Each nonempty chunk uses one
  static body.
- Tiled object layers support rectangles, ellipses, polygons, polylines and
  placed tiles with a tileset collision shape. Object position, dimensions,
  rotation and tile alignment apply. Circles in orthogonal maps use native
  circles. Other ellipses use polygonal outlines. Concave polygons use convex
  parts and polylines create two-sided segments. Points and text carry no
  collision geometry. Collision uses the objects present in the map export.
  [Tiled object layers](https://doc.mapeditor.org/en/latest/manual/layers/#object-layers)

The `material` dictionary supplies defaults. Layer, tile and object
properties can override `collision_layer` (default `1`), `collision_mask`
(default `-1`), `friction` (default `0.6`), `bounce` (default `0`), and
`sensor` (default `false`). Layer and mask are 64-bit collision bitsets.
Set `collision = false` to disable a layer, a tile or an object. Layer and
object visibility are drawing settings.

`tilemap.update_collision(collision, cell = nil)` synchronizes with the
current map. Pass an integral `vec2` cell after a localized edit to rebuild
only its chunk. Run it once per affected chunk for a group of edits. Omit
`cell` to rebuild the entire group after changing a layer offset, resizing
the map, or making edits across the layer. Updating a group whose source
layer was removed clears its bodies. A rebuild replaces the prior bodies
only after the new geometry succeeds. Bodies in other chunks keep their identity during
a localized update.

Keep the map and world alive while updating. Physics queries and contacts
return borrowed bodies from the group. These references expire when their
bodies are replaced or the group is freed. Free the group to remove its
bodies from the world.

```blit
import physics
import tilemap

world := physics.world()
collision := tilemap.build_collision(map, "Terrain [IntGrid]", world)
tilemap.set(map, 2, 2, 0, layer = "Terrain [IntGrid]")
tilemap.update_collision(collision, cell = vec2(2, 2))
free(collision)
free(world)
```

### Multi-level worlds

`tilemap.load_world(path) -> tile_world` opens an owned catalog for an
LDtk project or a Tiled `.world` file. This reads metadata without loading
tilesets, background images, or tilemaps. The LDtk catalog reads inline
headers and the headers of referenced levels from the project file. It
computes positions for linear worlds from the level dimensions. The Tiled
catalog resolves map paths relative to the world file and expands filename
patterns against that directory through the project filesystem, including
mounted archives. Patterns use two integer captures for the coordinates.
Maps referenced by a Tiled world must be exported as JSON for level loading.
[LDtk JSON format](https://ldtk.io/json/) · [Tiled world format](https://doc.mapeditor.org/en/stable/manual/worlds/)

| Function | Result |
| --- | --- |
| `tilemap.world_levels(world) -> array[dict]` | Copies level headers in catalog order. Each includes `index`, `id`, `identifier`, `iid`, `uid`, `world_identifier`, `world_iid`, `source_path`, `external_path`, `format`, `world_position`, `pixel_size`, `world_depth`, `background_color`, and `background_path`. Optional fields can be `nil`. |
| `tilemap.world_level(world, level = 0) -> dict` | Copies metadata for one level and adds its `fields` dictionary. This reads the selected external level or Tiled map header when applicable and leaves its graphics unloaded. |
| `tilemap.world_neighbors(world, level = 0) -> array[dict]` | Copies links with `index`, `id`, `iid`, `uid`, and `direction`. Authored LDtk links retain their identifiers even when a destination is absent from the catalog. Linear LDtk layouts and Tiled world entries with declared bounds derive links from levels that touch or overlap. |
| `tilemap.load_level(world, level = 0, automatic = true, unscaled = false) -> tilemap` | Loads just the selected map and its assets. Its `tilemap.world_position` is the position from the catalog. |

Select a level by zero-based index, ID, or an unambiguous identifier.
An LDtk level's ID is its IID when available. A Tiled level's ID is its
normalized filename relative to the world file. Metadata snapshots and
loaded maps retain their data after you free the catalog. Keep the world
source and its dependencies accessible while loading additional levels.

```blit
import tilemap

world := tilemap.load_world("maps/game.ldtk")
levels := tilemap.world_levels(world)
map := tilemap.load_level(world, levels[0].id)
free(levels)
free(world)
tilemap.draw(map, position = tilemap.world_position(map), background = true)
free(map)
```

### Room streaming

Use a room stream to keep nearby rooms ready as the player walks through
a world. Loading the same room again gives you its current state. Two
streams can use the same world and keep different rooms loaded.

Keep the world catalog open while selecting rooms. Let the stream manage
the rooms it loads. When you leave the world, free the stream first, then
free the catalog once all streams have finished with it.

| Function | Result |
| --- | --- |
| `tilemap.room_stream(world, automatic = true, unscaled = false) -> room_stream` | Creates an empty stream. Its time options apply to every map it loads. |
| `tilemap.load_room(stream, level = 0) -> tile_room` | Loads one level and returns a borrowed room. Repeated calls for the same level return the same room and its current state. |
| `tilemap.loaded_room(stream, level = 0) -> any` | Returns a borrowed room if it is loaded, or `nil`. |
| `tilemap.loaded_rooms(stream) -> array[tile_room]` | Returns an owned snapshot of borrowed rooms in load order. Free the snapshot when finished. |
| `tilemap.load_adjacent(stream, level = 0) -> array[tile_room]` | Loads distinct, resolved neighbors in link order and returns an owned snapshot of borrowed rooms. The source level can remain unloaded. If any neighbor fails to load, the previously loaded set is preserved. |
| `tilemap.unload_room(stream, level = 0) -> bool` | Frees one room and returns whether it was loaded. An active iterator over owned room data prevents unloading until iteration ends. |

A room has read-only properties `map` (its tilemap), `data` (its mutable
dictionary), and `index` (its zero-based catalog index). Store owned
entities, collision, navigation grids, images, and other room resources in
`data`. Unloading the room frees the dictionary, its owned contents, and
the map. References into the released room, including entries in earlier
snapshots, become stale. Freeing the stream unloads its remaining rooms.

Keep persistent players, cameras, HUDs, global data, and audio under
separate ownership. Use `remove` to transfer a selected entity or other
owned value out of room data before unloading. When a room needs a
reference to persistent state, use `add(array, value, adopt = false)` to
store a borrowed value in a room-owned array. Games decide when to load rooms,
initialize their data, and move from one room to another.

```blit
import tilemap

world := tilemap.load_world("maps/game.ldtk")
stream := tilemap.room_stream(world)
room := tilemap.load_room(stream, "Arena")
room.data.entities = tilemap.entities(room.map, "Actors")
neighbors := tilemap.load_adjacent(stream, room.index)
free(neighbors)

companion := remove(room.data.entities, 0)
tilemap.unload_room(stream, room.index)
print(companion.identifier)
free(companion)
free(stream)
free(world)
```

## Pathfinding

`import pathfinding`

A path grid is independent of a tilemap. Use integer cell coordinates and
the same dimensions as the map if paths should align with its tiles.
Pass path coordinates through `tilemap.tile_to_world` for either
orthogonal or isometric drawing. Set and clear obstacles as the game
changes. Each query reads the current weights and obstacles.

| Function | Behavior |
| --- | --- |
| `pathfinding.grid(width, height, diagonals = false, corners = pathfinding.corners.STRICT) -> path_grid` | Creates an owned grid with zero-based coordinates and at most 4,194,304 cells. For a diagonal move, `STRICT` requires both adjacent side cells to be open, `ONE_OPEN` requires one open side and `ALLOW` permits the move regardless of the adjacent sides. |
| `pathfinding.size(grid)`, `pathfinding.origin(grid)`, `pathfinding.contains(grid, cell)` | Query dimensions, read the map cell corresponding to grid cell `(0, 0)`, and test whether a coordinate is an integral cell inside the grid. Grids created with `pathfinding.grid` have origin `(0, 0)`. |
| `pathfinding.block(grid, cell, blocked = true)`, `pathfinding.blocked(grid, cell)` | Set or query an obstacle. All cells are initially open. |
| `pathfinding.block_many(grid, cells, blocked = true)` | Set or clear obstacles in a cell array or an integral rectangle. Terrain weights are retained. |
| `pathfinding.set_weight(grid, cell, weight)`, `pathfinding.weight(grid, cell)` | Set or read a destination cell's terrain cost. Default 1. Valid weights run from 0.000001 through 1,000,000. |
| `pathfinding.set_weights(grid, cells, weights)` | Apply one weight to a cell array or integral rectangle. For a cell array, pass a parallel weight array to give each cell its own cost. Obstacles are retained. |
| `pathfinding.find(grid, start, end, smooth = false) -> array[vec2]` | Runs A* and returns an owned array. A route includes both endpoints. A blocked endpoint or unreachable destination gives an empty array. |
| `pathfinding.find_into(grid, start, end, output, smooth = false) -> bool` | Reuse an existing array of `vec2` or `any`. Replace its contents with the path and return `true`, or clear it and return `false` if no route exists. Invalid input leaves the output intact. |
| `pathfinding.cost(grid, start, end)` | Returns the total route cost, or `nil` if no route exists. |
| `pathfinding.reachable(grid, start, max_cost) -> array[vec2]` | Returns every cell within a finite, nonnegative movement budget, in ascending route cost. The start is included at zero cost when open. A blocked start gives an empty array. |

Cardinal moves cost the destination weight. Diagonal moves cost the
destination weight times √2. Starting in an open cell and routing to the
same cell costs zero. Invalid or fractional cells raise errors outside
`contains`. Each grid retains its search workspace between queries.
Free the returned path after use. Existing paths remain valid after grid
updates and after releasing the grid. Deep copies of owners containing
a path grid are unsupported.

Use positive integral rectangle extents for bulk edits. A rectangle must
fit inside the grid, and every coordinate and weight in a list is checked
before applying the edit. When a cell occurs several times in a weighted
batch, its last weight wins.

Use `smooth = true` to get waypoints for continuous movement. Cardinal
and weighted routes combine consecutive steps in the same direction.
Unweighted diagonal routes also take visible shortcuts where the grid's
obstacles and corner rules permit them. Use the default for movement that
needs every visited grid cell. `pathfinding.cost` always reports the
weighted grid distance.

### Map-derived navigation

`tilemap.build_navigation(map, rules = nil, area = nil, diagonals = false,
corners = pathfinding.corners.STRICT) -> path_grid` creates an ordinary
path grid from the selected layers. The default area is the whole finite
map. For a subregion or an infinite map, pass an integral `rect` in logical
map cells. Grid coordinates start at zero even when the area starts at a
negative map cell. Add `pathfinding.origin(grid)` to a route cell to recover
its map coordinate. Layer drawing offsets leave logical cell indices intact.

Omit `rules` to block cells with tile collision shapes on any layer. The
default weight is 1. For custom costs and obstacles, pass an array of
rule dictionaries. Each rule names a `layer` by name or index. Include
only the layers you want to sample. An empty array produces an open grid
with weight 1 everywhere.

| Optional field | Effect |
| --- | --- |
| `block` | Use `tilemap.navigation_block.OCCUPIED` for any tile, `EMPTY` for gaps, or `SOLID` for tiles with a collision shape. `NEVER` is the default. |
| `blocked_field`, `walkable_field` | Read named boolean tile properties. A true blocked value or a false walkable value blocks the cell. |
| `cost_field` | Read a named numeric tile property as the destination weight. |
| `value_field` | Choose a tile property to use as the key for `blocked_values` and `value_costs`. The default key is the LDtk IntGrid value on IntGrid layers and the Blit tile ID on other layers. Empty cells use `0` with these defaults. |
| `blocked_values`, `value_costs` | An array of values to block and a dictionary mapping values to weights. A mapped weight takes precedence over `cost_field` within that rule. |

Missing properties leave the cell's settings alone. A cell is blocked if
any rule blocks it. The last rule that supplies a weight sets its cost.
Weights use the same valid range as `pathfinding.set_weight`. Generated grids
own their data and remain usable after freeing the map and rules.

`tilemap.update_navigation(grid, map, rules = nil, region = nil)` reapplies
the supplied rules or the default collision rule to an integral rectangle in map coordinates. Specify a small
region to update an edited area. Omit `region` to refresh the full grid.
Cells in the refreshed area start open with weight 1 before applying the
rules. Cells outside the area retain their current values. An invalid rule
or property leaves the grid unchanged. You can still edit the generated
grid directly with the pathfinding edit functions.

```blit
import pathfinding
import tilemap

rules := [{ layer := "Terrain [IntGrid]", block := tilemap.navigation_block.OCCUPIED }]
grid := tilemap.build_navigation(map, rules, diagonals = true)
tilemap.set(map, 2, 2, 0, layer = "Terrain [IntGrid]")
tilemap.update_navigation(grid, map, rules, region = rect(2, 2, 1, 1))
route := pathfinding.find(grid, vec2(0, 0), vec2(5, 3))
for cell in route then
    print(tilemap.tile_to_world(map, cell + pathfinding.origin(grid), center = true))
end
free(route)
free(grid)
free(rules)
```

## Particles

`import particles`

An emitter owns a fixed-capacity native pool. The pool does not grow
during simulation. Bursts return the number actually spawned. Continuous
emission fills available slots with the most recent birth events of each
update. Live particles retain their assigned lifetime, starting velocity,
rotation and spin. Changes to acceleration and drag apply to live particles.

| Function | Behavior |
| --- | --- |
| `particles.create(capacity = 1024, position = vec2(0, 0), seed = 0, automatic = true, unscaled = false, local = false) -> particle_emitter` | Reserves a pool of 1 to 1,048,576 particles. Local-space particles move with the emitter. World-space particles keep their own positions. |
| `particles.shape(emitter, shape : particles.shape_type, area)` | Selects `POINT`, `RECT` with a rectangle, `CIRCLE` with a radius in pixels, or `POLYGON` with 3 to 128 vertices of a simple polygon. Areas are relative to the emitter. |
| `particles.motion(emitter, lifetime, speed, direction, spread, acceleration, drag, rotation, spin)` | Changes supplied options only. `lifetime`, `speed`, `rotation`, and `spin` are `vec2(min, max)` ranges. Time is in seconds, distance in pixels and angles in clockwise degrees. Direction 0 points right. Acceleration is in pixels per second squared, drag in inverse seconds and spin in degrees per second. |
| `particles.rate(emitter, rate)`, `particles.start(emitter, seconds)` | Sets a rate from 0 to 1,000,000 births per second and starts continuous or timed emission. Omit seconds to emit until stopped. A start resets the fractional birth clock. |
| `particles.burst(emitter, count) -> int` | Emits once, including when continuous emission is stopped. |
| `particles.stop(emitter)`, `particles.clear(emitter)`, `particles.emitting(emitter)` | Stop future births, clear live particles, or query whether continuous emission is running. |
| `particles.set_position(emitter, position)`, `particles.position(emitter)`, `particles.seed(emitter, seed)` | Move the emitter, query its position, or restart its random stream. |
| `particles.update(emitter, seconds)` | Advances a manual emitter. Automatic emitters follow scaled time unless `unscaled` is enabled. |
| `particles.capacity(emitter)`, `particles.count(emitter)`, `particles.peek(emitter, index)` | Query pool capacity or live count, or read an owned snapshot with world position, velocity, age, lifetime and rotation. Live indices can change as older particles expire. |

Defaults are a point shape, lifetime of one second, zero emission rate,
zero initial speed and spin, and zero acceleration and drag. Lifetimes
range from 0.000001 to 3,600 seconds, speed from 0 to 1,000,000 pixels per
second and spread from 0 to 360 degrees. Use `free` on owned snapshots
and emitters. Deep copies of owners containing an emitter are unsupported.

| Visual function | Behavior |
| --- | --- |
| `particles.style(emitter, primitive : particles.primitive, size, color, blend : blit.blend_mode)` | Sets supplied options only. Primitives are `RECT` and `CIRCLE`. Size gives primitive dimensions in pixels, or scale multipliers for sprites. Circle dimensions must match. Defaults are a 1-by-1 white rectangle and alpha blending. |
| `particles.sprites(emitter, sources, clip = "")` | Sets up to 256 randomly selected visual choices. Supply full images, image slices, or animation definitions. Each animated particle samples its clip using its own age. An empty clip name selects each definition's first clip. Pass an empty source array to return to primitives. |
| `particles.curve(emitter, sizes, colors, positions)` | Copies optional parallel arrays of up to 64 stops. All three arrays may be temporaries. Sizes multiply the style size, colors multiply the style tint and stops interpolate linearly. Omit positions for evenly spaced stops, otherwise provide increasing values from zero to one. With one stop, use position zero. Call with only the emitter to clear the curve. |
| `particles.collision(emitter, bounds = nil, mode : particles.collision_mode, restitution = 1)` | Optionally contains particles inside a rectangle. With a rectangle the default mode is `BOUNCE`. Use `KILL` to remove a particle that exits, including a trajectory that crosses and returns within one update. Bounds for local emitters are relative to the emitter. Pass nil bounds or use `OFF` to disable collisions. Restitution is in 0..1. |
| `particles.trail(emitter, samples, interval = 1 / 60.0, width = 1)` | Reserves a ring of 2 to 32 history positions per particle, drawn with increasing opacity toward the particle. Interval is in seconds and width in pixels. Pass zero samples to disable it. Each emitter supports at most 8,388,608 reserved trail positions. |
| `particles.draw(emitter)`, `particles.drawn(emitter)` | Draw on the current window or canvas through the current camera and clip. The previous target blend is restored afterward. Query how many particles the most recent successful draw submitted. |

An emitter retains shared image pixels and animation definitions, so a
source owner's release or later copy-on-write image edit leaves the
emitter's visuals available. Style and curve updates apply to live particles.
Trail reconfiguration resets history at the current positions. Histories
interpolate positions between simulation samples. Elastic collisions with
constant velocity fold across any number of wall hits. For accelerated or
damped trajectories, an axis that reaches 64 impacts in one update comes
to rest at its wall for the remainder of that update.

## Runtime statistics

`import runtime`

Call `runtime.measure(enabled = true)` to start recording counters and
timings. Call `runtime.measure(false)` to stop and clear the measurements.
Calling with the current setting preserves the accumulated counters.
`runtime.stats() -> dict` returns an owned snapshot. Free it after use.
The snapshot excludes its own allocation and can also be taken before
measurement starts.

| Fields | Meaning |
| --- | --- |
| `measuring`, `frames` | Measurement state and successful window presents since measurement started. |
| `fps`, `frame_time` | Rate and elapsed wall seconds between the two most recent presents. |
| `update_time`, `fixed_update_time`, `draw_submission_time` | CPU seconds in the last presented frame. The fixed interval includes fixed callbacks, automatic physics steps, and contact dispatch. The draw interval includes draw callbacks and the CPU work at presentation. Manual loops record presentation work. |
| `gpu_time` | Nil. The SDL GPU integration currently has no GPU execution timestamps. |
| `draw_calls`, `batches`, `texture_switches` | GPU draws, flushed Blit geometry batches, and changes to texture binding slots between consecutive draws since measurement started. Draw calls include the presentation pass. |
| `vertex_uploads`, `texture_uploads`, `gpu_upload_bytes` | Vertex and texture upload counts and their combined payload bytes since measurement started. Texture row alignment is excluded from the byte count. |
| `atlas_pages`, `atlas_used_pixels`, `atlas_capacity_pixels`, `atlas_occupancy`, `atlas_bytes`, `atlas_reclaims` | Current atlas page count, live padded area, total area, ratio of live to total area, nominal RGBA texture bytes, and the number of regions returned to live pages since the device was created. |
| `active_resources`, `active_voices`, `managed_allocations`, `managed_bytes` | Current managed resource handles plus live voices, live voices alone, live managed allocations, and tracked bytes. Tracked bytes cover managed entries, collection storage, and timer state. |
| `allocations`, `releases` | Managed allocation and release counts since measurement started. |
| `physics_steps`, `physics_time` | Step count and CPU seconds spent stepping physics worlds since measurement started. |
| `tilemap_draws`, `tilemap_backgrounds`, `tilemap_items`, `tilemap_time` | Layer draw calls, separate background draw calls, submitted tiles and layer images, and CPU seconds spent in these drawing calls since measurement started. |

Timings are nil until a corresponding sample is available. Atlas occupancy is
nil before a page is allocated. Managed counts and atlas usage can be read with
measurement disabled. Render counts reflect work recorded by the GPU command
encoder. They can lag draw requests while geometry remains queued in a batch.

### Debug overlays

`import debug`

These functions use the active drawing target and draw camera. Geometry is in
world coordinates and respects draw clipping and blend state.

| Function | Behavior |
| --- | --- |
| `debug.draw_camera(camera, size, color)` | Outlines the rotated view and any configured movement bounds. Omit size to use the active target dimensions. |
| `debug.draw_navigation(grid, cell_size, position, projection, lines, blocked, weighted)` | Shows grid lines, blocked cells, and non-default weights. Cell size is a positive `vec2`. Position is the world position of grid coordinate zero, with the grid's stored origin applied relative to it. Projection defaults to `tilemap.projection.ORTHOGONAL`. Supply transparent colors to hide line or fill layers. |
| `debug.draw_tile_collision(map, position, layer, color)` | Outlines the per-cell shapes used by tilemap collision queries, including flips, layer offsets, and map projection. Omit layer for all layers or specify a zero-based index or name. Position defaults to the origin. |
| `debug.draw_entities(entities, position, color)` | Draws entity position markers and bounds from records returned by `tilemap.entities`. Position adds a world-space offset. |
| `debug.draw_performance(position = vec2(8, 8))` | Draws FPS, frame time, accumulated draw calls and tracked managed memory in screen coordinates on the active target. Enable with `runtime.measure()`. With measurement disabled, it does no layout, snapshot or drawing work. |
| `physics.debug_draw(world, color, contacts, bounds)` | Draws physics collision shapes. Optional flags add contact and bounding-box overlays. |

## Resource inspection

`import resource`

`resource.valid(value) -> bool` checks whether a supported resource is live.
`resource.info(value)` returns an owned dictionary with a `kind` string,
such as `"image"`, and the fields below. It returns nil for an unsupported or
expired resource. Call either function directly on a binding to inspect it after
release. Expressions that dereference a released allocation still raise the
usual runtime error before the call.

| Resource | Snapshot fields |
| --- | --- |
| Image | `size` in pixels, `backing_references` from live image handles |
| Canvas | `size` in pixels, `linear` filter flag |
| Font | `bitmap`, `default_size` in pixels, `fallback_count` |
| Sound | `duration` in seconds, `streaming`, `backing_references` from live handles and voices |
| Voice | `playing`, `cursor` in seconds or nil if unavailable, `bus` name |
| Animation definition | `sheet_size` in pixels, `clip_count` |
| Animation instance | `clip`, `frame`, `progress`, `playing`, `paused`. The first three are nil when no clip is selected. |
| Tilemap | `size` in cells, `tile_size` and `pixel_size` in pixels, `projection`, `layer_count`, `tile_count` |
| Camera | `position`, `target`, `offset`, `zoom`, `rotation` in degrees, `smoothing`, `pixel_snap`, `bounds` or nil |
| Physics world | `gravity`, `pixels_per_meter`, `body_count`, `automatic` |
| Physics body | `body_type`, `position`, `velocity`, `rotation` in degrees, `mass` in kilograms |
| Particle emitter | `position`, `emitting`, `count`, `capacity` |
| Navigation grid | `size` and `origin` in cells, `diagonals`, `corners` |
| Spatial index | Entry `count` and allocated `bytes` |
| Checked binary buffer | Payload `size` in bytes and layout `runs` |
| Preload batch | Request counts `total`, `completed` and `failed` |
| UI node | `control`, `name`, last laid-out `bounds`, `child_count`, `visible` and `enabled` flags set on the node |
| UI theme | `rule_count` including any wildcard rule |

Snapshots contain independent values and hold no resource references. Free
each snapshot when finished. Inspection does not open a window or an audio
device, advance a simulation, or change resource ownership. A physics body
becomes invalid when its world is freed. A voice becomes invalid when it ends
or is stopped.

### Asset preloading

`resource.preload(images, sounds)` reads optional arrays of project-relative
paths and returns an owned `preload_batch`. Entries are indexed from zero,
with images first and then decoded sounds. The batch pins the selected archive
members at submission. An internal worker reads the sources and prepares their
CPU data. The game thread publishes finished results to the usual image and
sound caches. Image textures are uploaded on the first draw as usual. The call
releases anonymous owning path arrays after reading them.

Read `resource.info(batch)` during normal frames for the total, completed and
failed request counts. Failed requests count toward completion.
`resource.take_preloaded(batch, index)` transfers an owned image or sound.
It returns nil while the request is pending and raises an error if the request
failed or has already been taken. Free the batch to cancel outstanding work
and release results still held by it. Taken results have their own lifetimes.

Each running program can process one batch at a time. A batch can hold up to
256 requests and 256 MiB of prepared payload awaiting collection. Virtual-time
runs prepare batches synchronously for repeatable test results.

```sh
blit --root . examples/preloading.bl -- tests/fixtures/audio/bands.flac
```

### Asset watches

Use `resource.watch(asset, path)` during development from source. Pass an
image or decoded sound and an existing loose file in the project. Blit checks
up to 64 watches on unscaled quarter-second intervals using file size and
timestamps. A same-size edit must change a timestamp reported by the file
system. When the file changes, Blit decodes it in the background and
applies a successful update between frames. All names for the watched
handle see the update. Existing image copies and slices keep their pixels.
Other sound handles and voices already playing keep their original audio.
Streaming still follows the usual rules for streamed sounds.

`resource.info(asset)` includes `reload_state`, `reloads` and
`reload_error` for a watched asset. A missing or invalid file leaves the
previous data usable. The next file change triggers another attempt. Use
`resource.unwatch(asset)` to remove a watch. Freeing the asset retires the
watch without keeping the asset alive. Manual graphical games service watches
after `window.present()`. Headless games can service them with `input.poll()`.

## Retained UI

`import ui`

Free the root of a menu when you close it. Every control can own child
controls, including Images, Labels, Buttons and AnimatedImages. Move an
attached child with `ui.reparent`, which transfers ownership without
recreating it. Detach a child to own it again. Cycles and duplicate
attachment are rejected. Ordinary controls let children position themselves
within their parent using offsets, anchors and alignment. Their children
leave the parent's intrinsic dimensions unchanged. Containers apply their
usual layout to direct children. Split panels still provide two panes;
tooltips and collection templates use their dedicated attachment functions.
Visibility, clipping, drawing order and input follow the hierarchy.

You can give a new container a single unattached control or an array of
unattached controls that you own. Blit checks every child before accepting
any of them. On success, the container takes the children and Blit frees
the array. If the call fails, you still own your controls and the array.

| Container | Layout |
| --- | --- |
| `ui.panel`, `ui.stack`, `ui.padding` | Overlay children in a shared content rectangle. Padding reserves space inside the container. |
| `ui.stackpanel`, `ui.hbox`, `ui.vbox` | Lay out children in a horizontal or vertical sequence. StackPanel takes `axis`, defaulting to `ui.axis.HORIZONTAL`. Stretch children share extra space on the flow axis. Use the cross-axis child alignment style to set a default for all children. |
| `ui.flowpanel`, `ui.hflow`, `ui.vflow` | Wrap visible children onto new lines when the layout reaches the available main-axis size. Spacing separates items and lines. FlowPanel takes the same `axis` option as StackPanel. |
| `ui.aspectratiopanel` | Fits a content rectangle of the requested `ratio` inside its available area. The ratio is width divided by height and defaults to 1. Set the panel's `anchor` to position that rectangle. |
| `ui.splitpanel`, `ui.hsplit`, `ui.vsplit` | Lay out up to two panes around a draggable divider. Responsive controls measure against their allocated pane. Spacing defines the divider thickness and defaults to 6 pixels. SplitPanel takes `axis`, defaulting to horizontal. All three accept initial `position` from 0 to 1. |
| `ui.tabpanel(children, spacing, padding, size, name)` | Uses each visible child's name as its tab caption. The first visible enabled child starts selected. Only the active page participates in content layout, drawing, hit testing and focus traversal. |
| `ui.foldpanel(children, spacing, padding, size, name, title, expanded = true)` | Shows a collapsible header and an overlay body. The caption defaults to the node name. Click or activate the header to toggle the body. |
| `ui.canvasview(canvas, children, size, padding, name, stretch = false)` | Displays a live canvas behind optional overlay children. The view retains the canvas, fits it proportionally by default, and updates intrinsic size when the canvas is resized. Omit the canvas to bind one later with `ui.set_canvas`. |
| `ui.grid` | Fills rows using the requested number of columns. Each track holds its largest child and can share surplus space. |
| `ui.center`, `ui.anchor` | Position children within the content rectangle. The anchor is a fraction of the available space on each axis, with `vec2(0.5, 0.5)` centering the child. |
| `ui.scroll`, `ui.listview` | Vertical sequences with a scrollable content rectangle. ListView can also display fixed-height logical items through `ui.set_items`. |

Container arguments are `(children, spacing = 0, padding = 0, size = vec2(-1, -1), name = "", columns = 1, anchor = vec2(0.5, 0.5))`.
Omit children for an empty node. Supply columns to grids and anchor to anchor containers.
The new panels accept `children`, `spacing`, `padding`, `size`, and `name`, followed by their applicable options above.

A split divider can receive focus while both panes are visible. SplitPanel,
HSplit, and VSplit expose `.focused` and `.blurred`. Arrow keys or the
controller D-pad move the focused divider along its axis. Disabling the
split during a pointer drag releases its capture.

After layout, `ui.canvas_bounds(view)` returns the destination rectangle for
a CanvasView's image in root coordinates. It accounts for padding and
proportional fitting. A view with no drawable canvas returns an empty rectangle.
`ui.set_canvas_transform(view, zoom = 1, pan = vec2(0, 0))` magnifies the
already fitted image around the view's center and pans it in root-coordinate
pixels. Zoom ranges from 0.01 to 64. Transformed images clip to the view's
content area. The transform applies to the source image and preserves its
intrinsic size and the layout of overlay children.

| Function | Behavior |
| --- | --- |
| `ui.label(text, size, name = "", font) -> ui_node` | Creates a shaped label from a string or the same color runs accepted by `draw.text`. Omit font and size to use the applicable theme or inherit from an ancestor. When no positive size is resolved, scalable fonts use 16 pixels and texture fonts use their native height. |
| `ui.add(parent, child)`, `ui.reparent(parent, child)`, `ui.detach(parent, child)` | Attach an owned child, move a child within or between UI trees, or return ownership of an immediate child. Detach a child from an ordinary array or dictionary before attaching it to a UI node. |
| `ui.find(node, name)`, `ui.parent(node)`, `ui.child(node, index)` | Return borrowed nodes or nil. Find searches the subtree in insertion order, including the starting node. Child indices are zero-based. |
| `ui.get_tooltip(node) -> any` | Return the node's borrowed tooltip, or nil. |
| `ui.child_count(node)`, `ui.name(node)`, `ui.text(node)` | Read child count, name or text. |
| `ui.set_text(node, text)`, `ui.set_font(node, font)` | Replace a text control's contents or retain a font for this subtree. Labels accept color runs. Other text controls accept strings. Pass nil to inherit a font again. |
| `ui.style(node, size, minimum, offset, padding, margin, horizontal : ui.align, vertical : ui.align, spacing, visible, enabled, clip, columns, anchor, layer, font_size, maximum, stretch_weight, child_horizontal : ui.align, child_vertical : ui.align, text_valign : ui.align, shadow_color, shadow_offset)` | Changes supplied values only. `layer` is a signed integer and defaults to zero. A negative layer puts a child behind an ordinary parent control. Equal sibling layers follow insertion order. Use `ui.align.START`, `CENTER`, `END` or `STRETCH` on either axis. Use `-1` on either size axis for automatic sizing, and font size zero to inherit or use the font’s default if no positive size is inherited. An explicit control size takes precedence over stretch. |
| `ui.layout(node, position = vec2(0, 0), size = vec2(-1, -1)) -> rect` | Measures and arranges the tree. Supply available size per axis or let the root use its natural or explicit size. Can run without a display. |
| `ui.bounds(node)`, `ui.position(node)`, `ui.scroll_offset(node)`, `ui.set_scroll(node, offset)` | Read the last laid-out bounds in root coordinates or the position relative to the parent. Scroll offsets are in pixels and are clamped to the content during layout. |
| `ui.scroll_limit(node) -> vec2` | Read the largest horizontal and vertical pixel offsets allowed by the last layout. Virtualized collections scroll vertically. A control with no scrollable content returns `vec2(0, 0)`. |
| `ui.layout_info(node, preview_overlay = nil) -> dict` | Read owned layout details after layout. The record contains `bounds`, `content`, `margin_bounds`, `visible_bounds`, `size`, `minimum`, `maximum`, `alignment`, `visible`, `enabled`, `previewable`, and an applicable `anchor` point. Pass a sampled retained overlay in the same tree to inspect the visible bounds from its preview draw. |
| `ui.visible_bounds(node, preview_overlay = nil) -> rect` | Read the clipped rectangle from the last layout. Returns the same value as the `visible_bounds` field in `ui.layout_info` and uses the same retained overlay option. |
| `ui.alignment_guides(node, tolerance = vec2(1, 1), preview_overlay = nil) -> array` | Read up to six guide segments for edges and centers shared with visible siblings or the parent's content. Returns an owned array of rectangles in root coordinates, each with a zero width or height. |
| `ui.pick(root, position, preview_overlay = nil, viewport) -> any` | Pick a borrowed node visually in root coordinates after layout, including passive and disabled controls. Uses draw order, visibility, clipping, and the active overlay stack. Pass a retained `preview_overlay` after a preview draw to pick from its sampled layers. Supply the original `viewport` rectangle when picking a preview drawn to another target. Returns nil if no node is available at the point. |
| `ui.split_position(node)`, `ui.set_split_position(node, position)` | Read or set the requested divider fraction. Dragging and the focused divider's axis arrow keys update this value. The arranged divider respects pane minima when space permits. |
| `ui.set_canvas(node, canvas, stretch)` | Rebinds a CanvasView. Omit stretch to use the authored setting, or false for a view without an authored stretch setting. Pass nil to clear the source. A canvas uses its own filter setting. |

Texture fonts in UI controls use their native cell height when no positive
font size is resolved. For an eight-pixel font, zero and eight produce the
same size, four scales by one half and sixteen scales by two. Authored and
theme size values retain their existing precedence. Measurement, spacing,
alignment and drawing use the same font layout as `font.measure` and
`draw.text`.

HBox, VBox, HFlow, VFlow, StackPanel and FlowPanel expose both
`child_horizontal` and `child_vertical`. Along the flow direction, START,
CENTER and END position the entire group after allocating space to
explicitly stretched children. STRETCH also distributes spare space to
auto-sized children whose own alignment is inherited, using their existing
stretch weights and maximum sizes. Explicit child alignment controls
stretch eligibility along the flow direction; children remain in their
sequential order. Overflow stays start-aligned. Automatic container sizes
remain natural, and wrapped flow lines align independently.

Across the flow direction, the container sets the default for each child.
An explicitly set child alignment, including START, takes precedence.
Leaving the container field unset preserves the existing child layout.
The container's own horizontal and vertical properties still place it in
its parent. Previously unused main-axis child alignment on StackPanel and
FlowPanel takes effect with this behavior.

```blit
import ui

row := ui.hbox([ui.label("Status"), ui.button("Ready")], size = vec2(220, 40))
ui.style(row, child_horizontal = ui.align.END, child_vertical = ui.align.CENTER)
ui.style(ui.child(row, 0), vertical = ui.align.START)
free(row)
```


To save a styled Label in a blueprint, set its `text_runs` property to
an array of strings and `{text, color}` records. The saved runs use the
same shaping and color rules as `ui.label`. A later call to `ui.set_text`
replaces the caption and its runs. Collection row caption bindings also
replace the label's contents when assigning the item's text.

The rectangles from `ui.layout_info` use root coordinates. The
`visible_bounds` field accounts for clipping and hidden branches. A floating
overlay and its contents use the overlay's own clipping. The `visible` and
`enabled` fields give the node's local style flags. An inactive page can have
`visible = true` with empty `visible_bounds`.
`previewable` identifies a retained overlay whose visible, enabled path
allows a preview, including paths through closed ancestor windows.
`alignment` gives the fractional placement point on each axis.

For `ui.alignment_guides`, `tolerance` is the distance in logical coordinates
on each axis. A zero tolerance matches exact edges and centers. An invisible
node or a node without a parent returns an empty array. Draw a guide from
`vec2(line.x, line.y)` to `vec2(line.x + line.width, line.y + line.height)`.

`maximum` and `stretch_weight` are per-axis vectors. A maximum of `-1`
leaves that axis unbounded. A minimum takes precedence when it exceeds the
maximum. On a stack or flow line, extra space is distributed in proportion
to the weights of automatically sized stretch children. The default weight
is 1. A weight of zero keeps the natural size on the flow axis. Positive
weights are between 0.000001 and 1,000,000. Space left by a maximum is
redistributed to other stretch children. Each flow line distributes its own
surplus.

Flow panels use their explicit size, an applicable parent offer, or an
axis maximum to choose where to wrap. An unconstrained flow keeps a single
line. An oversized child occupies one line. Split panels give one visible
pane the full content area. With two panes, margins contribute to the pane
minima. If both minima cannot fit, the available pane space is divided in
proportion to those minima. Set `ui.part.DIVIDER` to skin the divider.

Use the focused tab strip's left and right arrow controls to move between
visible enabled tabs. Use `ui.value` and `ui.set_value` to read or set a
zero-based child index. A tab panel without an eligible page returns `-1`.
Fold panels expose a boolean value. Both emit `changed` when explicitly
updated by input or script. Skin their headers and page using `ui.part.TAB`,
`FOLD_HEADER`, and `PAGE`. A collapsed fold hides its page skin while retaining
its header and the panel's background. Set the background of a canvas view with
`ui.part.CANVAS`. Display it on a separate drawing target from its source.

Padding and margin accept one number, a `vec2(horizontal, vertical)`, or
`rect(left, top, right, bottom)`. Hidden children are excluded from
layout. Each node can have up to 4,096 direct children and a tree may be
64 nodes deep. Cycles raise an error. Release the owner with `free(root)`
to release its subtree. Deep copies of UI owners are unsupported.

For a styled label, pass an array of plain strings or dictionaries containing
`text` and an optional `color`. Labels copy the runs, shape and wrap the
combined string, and inherit theme color for plain runs. `ui.text(label)`
returns the combined plain text. Setting text to a string or applying a
localization replaces the spans.

### Fixed-size collections

| Function | Behavior |
| --- | --- |
| `ui.listview(...)`, `ui.gridview(name = "")`, `ui.treeview(name = "")` | Create a list, an automatically flowing grid, or a collapsible tree. Use `ui.set_items` to supply logical items. |
| `ui.set_items(node, items, item_size = vec2(96, 24), multiple = false, virtualized)` | Replace the logical items. Each dictionary needs a unique nonnegative integer `id`, UTF-8 `text`, and may include `disabled = true`. Collections start with virtualization enabled and keep their current mode when `virtualized` is omitted. |
| `ui.set_item(node, id, text, disabled)` | Update supplied fields on an existing item. Disabling a selected item removes it from the selection. |
| `ui.item_selection(node) -> array` | Return an owned array of selected IDs in display order. |
| `ui.select_item(node, id, selected = true)` | Change an enabled item's selection. Selecting a visible item reveals it. |
| `ui.set_item_template(node, factory, caption = "caption", bind)` | Use a synchronous factory function or a prepared UI blueprint for rows or tiles. Pass nil to restore caption-only rendering. |
| `ui.invalidate_item(node, id)` | Run the item's binder again the next time the item is visible. Use this after changing application data that the binder reads. |
| `ui.item_row(node : ui_node, id, position : vec2) -> any` | Return an owned `{id, node}` dictionary for a materialized template row, or nil. Use an item ID, a position in root coordinates, or neither for the first available row. |

Configure an empty ListView, GridView, or TreeView with up to 1,000,000 logical
items. ListView and TreeView fill the available row width and use the height
from `item_size`.
GridView uses both dimensions and computes the number of columns from its
viewport. Use `ui.style` to set the viewport size and spacing, and
`ui.scroll_offset` and `ui.set_scroll` to read and change the pixel offset.

The view clips partial rows and retains caption layouts for a viewport-sized
pool by default. Pass `virtualized = false` on a list, grid, or tree to keep
one row hierarchy per logical item when using a row template. The same
hierarchy follows its item while scrolling, resizing, collapsing branches,
or reordering within the view. Replacing the item list or transferring items
between views rebuilds the affected retained rows. Selection and keyboard
position follow enabled IDs that still exist. The optional retained mode
uses memory proportional to the item count, so use it for small collections
that need per-item node state. Use the ordinary ListView child constructor
for variable-sized retained children.

Query `ui.item_row` after `ui.draw` or `ui.update` has materialized the row
templates. The dictionary borrows its row node from the collection. Requery
after layout, scrolling, or changes to the collection. Virtualized nodes may
be reused for another item. `ui.pick` can select content inside materialized
rows and respects the same cell clipping as drawing.

Click to select an enabled item. A multiple-selection view toggles the clicked
item and preserves the rest. Arrow keys and the gamepad D-pad move the active
item. Home and End move to the first and last enabled item. Space and the
gamepad west button select or toggle the active item. Enter and the gamepad
south button activate it. The `changed` signal passes the ID involved in the
selection change. Query `ui.item_selection` for the current selection.
The `activated` signal passes the ID of the activated item. Use `ui.part.ITEM`
with state-specific theme rules to paint rows and tiles. Hover paint follows
the item under the pointer after scrolling or replacing the item list. The
pressed paint applies while the pointer is over the item ID that received
the press, even when keyboard navigation moves the active item.

Tree items can include a `parent` ID and an `expanded` boolean. Omit `parent`
or use nil for a root item. Parent IDs can appear anywhere in the input
array. Siblings initially follow input order. A replacement preserves an
existing branch's expanded state when its `expanded` field is omitted.
Use Left to collapse or move to a parent and Right to expand or move to a
child. Click the disclosure indicator to toggle a branch. Collapsing a
branch keeps its descendants' selected IDs and moves keyboard focus to an
enabled visible ancestor when needed. `ui.part.EXPANDER` uses the
`CHECKED` and `UNCHECKED` skin states for open and closed branches.
`ui.part.CONNECTOR` paints the lines beside child rows. Set a color, image
or ninepatch for the row's interaction state. Image and ninepatch strokes
take their width from the source on vertical stems and their height from
the source on horizontal branches, limited by the available gutter and row.
A transparent paint hides that state's connectors.

| Function | Behavior |
| --- | --- |
| `ui.item_expanded(node, id)` | Read whether the branch is open. A leaf returns false. |
| `ui.set_item_expanded(node, id, expanded)` | Open or close a branch. A change emits `expansion_changed(id)`. |
| `ui.tree_drop_target(node, position)` | Read the target of a point in the laid-out tree viewport as an owned dictionary with `id` and `position`. The top and bottom quarters of a row return `"before"` and `"after"`. The middle returns `"inside"`. A point outside visible rows returns nil. |
| `ui.move_tree_item(node, id, target, position)` | Move an item and its subtree before, after, or inside another item. An inside move inserts it as the first child. The move preserves selection and expansion by ID. |

Tree selection is returned in depth-first display order, including selected
items inside collapsed branches. Missing parents and parent cycles are
rejected before replacing the tree or changing its hierarchy.

#### Custom collection rows

The factory is a synchronous `fn() -> ui_node` that returns a new owned
hierarchy. It runs when the pool needs a row. If `caption` names a label in
that hierarchy, the view fills it with the item's text. An empty caption
name leaves all labels under application control.

The optional synchronous binder takes `(row : ui_node, id : int)` and
returns void. Use the ID to look up application data and style existing
descendants. The binder runs on reassignment and on text, selection,
disabled-state or explicit invalidation changes. Initialize every property
that depends on the ID, since the hierarchy may have displayed another item.
Build or change the hierarchy in the factory. During a bind, keep edits in
the supplied row.

The view owns the row nodes and sizes the pool from the clipped viewport.
Normal collection input continues through the stable-ID `changed` and
`activated` signals. The row hierarchy presents content, while the
collection handles pointer and keyboard interaction. Pool rows are private
to the view. Configure the template after `ui.set_items` and drop the view
to release its entire pool.

#### Control metadata

| Function | Behavior |
| --- | --- |
| `ui.controls() -> array` | Returns an owned array of the retained control kinds that have constructors. Use `ui.control_info` to inspect each kind. |
| `ui.control_info(control : ui.control) -> dict` | Returns an owned description of a control's constructor, child policy, properties, skin parts and signals. Free the description when finished. |
| `ui.control_accepts(parent : ui.control, child : ui.control) -> bool` | Checks whether those kinds can form an ordinary authoring parent and child pair. `ui.add` also checks live ownership, capacity and depth. Attach a Tooltip with `ui.set_tooltip`. |

The `floating` flag identifies controls that are displayed as overlays.
The description's `parameters` list gives constructor argument names, types
and whether they are required. Each `properties` entry gives a stable ID,
name, type, inspector group and default. The `domain` describes numeric
bounds, text byte limits or collection counts. `special` gives an accepted
value with separate meaning, such as `-1` for automatic size. Enum properties
include typed `choices`. A `default_rule` identifies a default derived from
other data. For example, a FoldPanel title defaults to its name. Entries
marked `runtime_only`, such as the live canvas of a CanvasView, require a
runtime value.

Skin `parts` carry typed `ui.part` values and lists of `ui.state` values. The
`signals` list describes the control kind. Collection signals also require
logical items configured with `ui.set_items`. `ui.control.ALL` describes the
theme selector and its skin parts.

### Binary UI blueprints

| Function | Behavior |
| --- | --- |
| `ui.blueprint(path : string) -> ui_blueprint` | Read a binary blueprint and prepare its assets. Free the owned definition when finished. |
| `ui.instantiate(definition : ui_blueprint) -> ui_node` | Build an independent retained tree from a prepared definition. Free the returned root or transfer it to a UI owner. |
| `ui.load(path : string) -> ui_node` | Prepare and instantiate a binary blueprint in one call. |
| `ui.read_blueprint(path : string, root : string = project) -> dict` | Read the editable tree of a local blueprint. Free the owned result after editing. |
| `ui.save_blueprint(path : string, tree : dict, root : string = project, expected_revision : string, validate : bool = false, authoring : bool = false, source : string = path) -> string` | Compile a data-only tree, check dependencies, atomically write the local file and return its content revision. Set `validate = true` to also construct a temporary instance using the selected validation mode. In authoring mode, pass the original project-relative blueprint as `source` when saving under a different path so unresolved linked components can reuse its saved layout. |
| `ui.check_blueprint(path : string, root : string = working directory) -> void` | Check a saved local blueprint, including its dependency graph and runtime construction. An error identifies the file or dependency chain. Used by `blitui check`. |
| `ui.asset_revision(path : string, root : string = project) -> string` | Return the content revision of a local blueprint, theme or shared definition resource, or an empty string when the file is absent. |
| `ui.preview_blueprint(path : string, tree : dict, root : string = project, authoring : bool = false) -> ui_node` | Compile a draft and instantiate it through the runtime. Use its intended save path for dependency validation. Authoring mode permits an incomplete resource preview while retaining the draft's references. |

Pass a revision from `ui.asset_revision` as `expected_revision` to guard a
blueprint or theme save. An empty expected revision requires a new file.
Omit the argument to save regardless of the current revision.

#### Component contracts

Blueprints with public contracts use binary blueprint version 3. Earlier
blueprints remain readable. A linked component carries its source's retained
control layout and immutable contract metadata. Its public property values
are initialized independently from source defaults and authored overrides.

| Function | Behavior |
| --- | --- |
| `ui.get_property(node : ui_node, name : string) -> any` | Get the current public value. Arrays and dictionaries are independent, owned snapshots. Free an owned snapshot after use. |
| `ui.set_property(node : ui_node, name : string, value : any) -> void` | Validate and copy a value into the component, then update the controls and child properties bound to it. |
| `ui.enum_value(node : ui_node, type : string, member : string) -> string` | Return the immutable identity of a named enum member in the component's contract. |
| `ui.component_signal(node : ui_node, name : string) -> signal` | Borrow the component's typed public signal. Use the ordinary signal connect, disconnect and emit methods. |
| `ui.read_definitions(path : string, root : string = project) -> dict` | Read a local shared enum and dictionary definition resource. Free the owned document. |
| `ui.save_definitions(path : string, document : dict, root : string = project, expected_revision : string) -> string` | Validate and write a versioned shared definition resource using the same revision guard as blueprint saves. |

Use `node.properties.name` on a `ui_node` receiver to read or assign a
whole public blueprint property. The compiler emits the same native calls
as `ui.get_property` and `ui.set_property`. The language server completes the
names from the blueprint's contract and displays their types and descriptions.
Dynamic names use the explicit functions. A receiver reached through `nodes`
can use the same access, for example `hud.nodes.item_card.properties.quantity = 5`.

For component-local and shared enums, `node.enums.EnumName.MEMBER` returns the
same immutable member identity string as `ui.enum_value(node, "EnumName", "MEMBER")`.
It can be compared or assigned to a compatible enum property, including one on
a nested linked component. Reordering members preserves their identities and
associated image slices. The receiver evaluates once. Enum definitions are
read-only, and the intermediate qualifiers require a complete member path.
Use the explicit function for dynamic names.

An inventory card can expose an `item` dictionary, an `apple_type` enum property,
and an `item_selected` signal:

```blit
import ui

fn configure_card(card : ui_node)
    initial := {name := "Apple", quantity := 3}
    card.properties.item = initial
    free(initial)
    card.properties.apple_type = card.enums.AppleType.GOLDEN

    item := card.properties.item
    item.quantity = 5
    card.properties.item = item
    print(item.name)
    free(item)

    ui.component_signal(card, "item_selected").connect(fn(selected : dict)
        print(selected.name)
    end)
end
```

Each instantiated component owns its current data. Supplying a dictionary
or array to a setter leaves the caller's value independent. The component
validates and copies it. Nested collection values are copied recursively.
A whole-property assignment copies the caller's value, so free any owned
snapshot or independently supplied collection when finished. Direct nested
assignments such as `card.properties.item.quantity = 5` are rejected. Retrieve
a snapshot, modify it, then replace the whole property. Store owned collection
reads in a variable before accessing their fields. The `properties` qualifier
requires a literal member name and cannot be stored as a standalone value.
The prepared blueprint and associated immutable image metadata remain live
as long as an instance or prepared definition needs them. A borrowed public
signal becomes invalid when its owning component is released.

The editable tree returned by `ui.read_blueprint` can contain a root
`contract` record, a control's `bindings` array, and an instance's
`overrides` dictionary keyed by property identity. A contract contains
`properties`, `enums`, `dictionaries` and `signals` arrays. Definitions
have stable `id` keys, editable `name` values, a type, and an optional
description. Property definitions have a `default` and may have
`array := true`. Enum and dictionary types reference their schema by
`definition`, and enum selections use stable member IDs.

Bindings contain a target `property`, a structured `path` array of
property IDs, dictionary field IDs and integer array indices, and an
optional `conversion` of `identity`, `number_text` or `enum_image`.
An array index outside the current value reports an incompatible update.
Bindings propagate down the authored hierarchy and never evaluate code.
Signal forwarding records a named internal control and its event, with
one argument binding per public parameter.

Shared `.blitdefs` resources are UTF-8 JSON documents with
`version: 1`, a stable resource `id`, and `enums` and `dictionaries`
arrays. The schemas use the same IDs and fields as local contracts. A
blueprint imports shared resources using the `contract.shared` array of
`{path, id}` records. Resource and definition identities survive renaming
and reordering. Native geometry and color defaults use tagged JSON
records, for example `{"$type":"rect","value":[0,0,16,16]}` and
`{"$type":"color","value":"#FFAA00FF"}`. The designer and
`ui.save_definitions` handle this encoding.

After changing a shared resource externally or through `ui.save_definitions`,
call `ui.rebuild_project(project, changed = path, validate = true)` to
refresh the affected assets. Strict validation and publishing check the
resource revisions captured by compiled contracts. Published blueprints
include the shared resources and image dependencies of their authored data.
The language server completes literal property, enum, member and signal
names from known blueprint origins and exposes their type and description.

Name a control in the BlitUI hierarchy, save the blueprint, and use
`root.nodes.caption` to borrow the live control. Use `root.nodes["Quest title"]`
for names containing spaces or other characters outside a Blit identifier.
Empty names are omitted. A lookup raises an error if the name is missing or
matches more than one node in the scope. Rename the affected hierarchy entry
to make the name unique. When a name changes, update its `.nodes` lookups in
the script.

The `nodes` view is read-only. It follows a borrowed control through detach
and reparent operations. Access raises an error after the control is destroyed.
Freeing the root invalidates its view. A control moved to a different owner
remains live until that owner releases it.

Named controls expose the same data and operations as the corresponding
`ui` functions. Read a label with `root.nodes.caption.text` and update it with
`root.nodes.caption.set_text("Ready")`. A slider exposes `value` and
`set_value`. Common members include `name`, `bounds`, `position`,
`parent`, `child_count`, `child(index)` and `find(name)`.
Use `root.nodes.settings.pressed.connect(open_settings)` to subscribe to
a button and `root.nodes.settings.activate()` to activate it from code.
Completion uses the control kind when BlitLS can resolve the blueprint.
A named control and its bound methods borrow the same live node.

Each linked component and instantiated row template has its own name scope.
Give a linked component instance its own hierarchy name to reach its controls,
for example `root.nodes.left.nodes.caption`. The parent sees the linked root,
and each instance can use the same internal names independently. Ordinary
descendants within a scope share its names. The language server uses saved
local blueprints to complete names, show the control kind and navigate to its
scope. A running game resolves names against the blueprint it loads.

Existing `.refs` lookups still resolve the explicit aliases saved in earlier
projects. To migrate a script, give the control the desired hierarchy name,
save the asset and change the lookup to `.nodes`. BlitUI preserves saved
aliases when editing an older asset.

Each instance keeps its own values, selection, signals and node handles.
Instances retain the resources they need after you free the definition.
Prepare a definition once when creating many instances. Blueprint asset paths
also work in bundled games and mounted expansions. Resource paths within a
mounted blueprint resolve in that expansion's virtual project.

A collection can use `ui.set_item_template(view, definition, bind = bind_row)`
with a prepared blueprint. The collection retains the definition and creates
only the rows needed by its viewport. An embedded item template uses its
label named `caption` for the logical item text when that label exists.

Authoring functions take a project-relative `path`. Supply `root` to edit
another local project. A control record has a `control` enum and optional
`properties`, `children`, `tooltip`, and `item_template` fields. Set `name`
inside `properties` to make a control available through `nodes`. A linked
record has a `component` asset path and may set `properties.name` for that
instance. Saving an opened tree resolves its linked components again and
keeps the instance name. Older editable records may carry an array of legacy
aliases in `refs`. The SDK's blueprint format reference describes resource
descriptors and property value types.

### UI authoring workspaces

| Function | Behavior |
| --- | --- |
| `ui.open_project(path : string = ".") -> dict` | Discover `blit.project` from a directory or `.ui` file, or open an explicit `blit.project` or legacy `.uiproject`. Returns the project `root`, `manifest`, `exists`, `canonical` and authoring `settings`; a directory argument also returns its resolved `directory`, and a blueprint adds `selected`. |
| `ui.save_project(path : string, settings : dict)` | Write the workspace settings view. With an existing `blit.project`, update the `ui` section without modifying publishing properties. Explicit legacy `.uiproject` paths still write version 1 workspace files. |
| `ui.project_assets(project : dict) -> dict` | Discover project assets, authored dependency links and resource paths. Return an `assets` array and an `issues` array. |
| `ui.rebuild_project(project : dict, changed = "", revisions = false, validate = false) -> array` | Recompile dependents of a saved blueprint in dependency order. Omit `changed` or pass an empty string to rebuild all linked blueprints in the workspace. Return the paths whose compiled bytes changed. With `revisions`, return records with `path`, `before`, and `after` content revisions. With `validate`, construct temporary instances of the changed outputs before replacing any rebuilt file. BlitUI enables this check. |

Each valid blueprint entry also reports `root_control` as a
`ui.control` value and `root_floating` as a boolean. Use them with the
recorded `components` links to offer suitable insertion targets in
authoring tools.

Workspace launch paths resolve from the process working directory. The owned
project record contains `root`, `manifest`, `settings`, `exists` and, when
opening a blueprint, `selected`. Opening a directory without a manifest gives
an editable project with its directory name and a suggested manifest path.
Save its `settings` to its `manifest` path to create the file. Use the project's
`root` with blueprint authoring calls. Free the project, catalog and rebuild
results after use.

### UI visuals and values

| Function | Behavior |
| --- | --- |
| `ui.animatedimage(definition, animation, autoplay = true, speed = 1, name = "", mode = ui.image_mode.STRETCH) -> ui_node` | Creates an AnimatedImage with an owned automatic player. Omit the definition for an empty `default` sequence. Use the optional animation name to choose the initial clip. |
| `ui.animator(node) -> animator` | Borrows the AnimatedImage player. Access the same player through `node.animator` and its completion signal through `node.animation_finished`. |
| `ui.image(image, name = "", mode = ui.image_mode.STRETCH)`, `ui.ninepatch(image, borders, name = "")` | Retain an image for display. A `ninepatch` value in the `borders` argument selects the texture region and fill modes. Numeric, vector, and rectangle insets use the stretch-only path. |
| `ui.button(text, name = "")`, `ui.texturebutton(image, name = "", hover, pressed, disabled, borders, focused, mode = ui.image_mode.STRETCH)` | Create caption or image buttons. Omit the texture button image to use a theme skin. Missing states use the normal image. The display mode applies to all the button's plain state textures. |
| `ui.checkbox(text, checked = false, name = "")`, `ui.toggleswitch(text = "", checked = false, name = "")` | Create controls with a boolean value. |
| `ui.toggle(node, enabled = true, group = "")` | Enable boolean toggling on a caption or texture button, or assign a group to a toggle control. |
| `ui.slider(minimum, maximum, value = minimum, increment = 0, name = "", axis, reversed)`, `ui.progressbar(minimum, maximum, value = minimum, increment = 0, name = "", axis, reversed)` | Create controls with a numeric value. A positive increment snaps the value. |
| `ui.hslider(...)`, `ui.vslider(...)` | Create sliders with horizontal and vertical defaults. |
| `ui.scrollbar(minimum, maximum, value = minimum, increment = 0, name = "", axis, reversed, page = 0, arrows = false)`, `ui.hscrollbar(...)`, `ui.vscrollbar(...)` | Create a draggable scrollbar. Use page size to set the proportional thumb length. Enable `arrows` to show step buttons at the ends. |
| `ui.range_style(node, axis, reversed, page, arrows)` | Update supplied range presentation settings. Page size and arrow buttons apply to scrollbars. |
| `ui.spinbox(minimum, maximum, value = minimum, increment = min(1, maximum - minimum), name = "")` | Edit a numeric value with a text field and increment and decrement buttons. |
| `ui.separator(axis = ui.axis.HORIZONTAL, name = "")`, `ui.hseparator(name = "")`, `ui.vseparator(name = "")` | Create a divider along the chosen axis. |
| `ui.set_image_mode(node, mode)` | Change how a plain display or skin image fits the node. The equivalent blueprint property is `image_mode`. |
| `ui.textbox(text = "", name = "")`, `ui.textarea(text = "", name = "")` | Create single-line or multiline text controls. |
| `ui.optionbutton(options, selected = 0, name = "", dropdown = false)` | Copies 1 to 256 captions and stores the selected zero-based index. Set `dropdown = true` to open a choice list on activation. |
| `ui.menubutton(text, options, name = "")` | Opens a menu of 1 to 256 commands. Each choice emits its zero-based index through `changed` and keeps the button caption. |
| `ui.set_choices(node, choices, selected = 0)` | Replace the 1 to 256 captions of an OptionButton or MenuButton in place. OptionButton uses the supplied initial index, or zero when omitted. Omit `selected` for MenuButton. Existing signal connections and dropdown mode are retained. Replacing choices closes an open choice popup and does not emit a selection event. |
| `ui.colorpicker(value = #ffffff, name = "")` | Edit the red, green, blue and alpha channels using sliders, exact numeric entry, or a six- or eight-digit hexadecimal color. |
| `ui.colorpickerbutton(text = "", value = #ffffff, name = "")` | Display a swatch and open the same color editor in a popup. |
| `ui.colorpicker_modes(node)` | Enable the shared four-mode editor on a ColorPicker or ColorPickerButton. |
| `ui.colorpicker_mode(mode?) -> string` | Get or select the preferred editing representation for enabled pickers in the current application (`rgba255`, `rgba1`, `hsv`, `hsl`). Changing the mode never emits a color change. |
| `ui.custom(children, ...)` | Creates an overlay container for custom controls. Container layout options apply. |
| `ui.value(node)`, `ui.set_value(node, value)` | Read or replace a toggle, numeric range, color, text input, option, tab or fold value. |
| `ui.theme(node, text, surface, hover, pressed, disabled, accent, focus)` | Changes supplied palette colors for a subtree. Descendants inherit those styles and can override them. |
| `ui.paint(node, tint, background)` | Changes the supplied tint or a single node's background. Tints multiply through the tree. |
| `ui.skin(node, normal, hover, pressed, disabled, borders, focused)` | Retains replacement skin images for any node. Omit all images to clear the local skin. Borders are optional. |
| `ui.skin_part(node, part, paint, state = ui.state.NORMAL, patch)` | Sets a local component paint. Use a color or image. An optional `ninepatch` defines the image region and fill behavior. Pass `nil` to clear this part and state override. |
| `ui.set_variation(node, variation)` | Selects a named theme variation for the node. Pass an empty string to use the base settings. |
| `ui.typography(node, align : font.align, wrap, spacing, line_spacing, direction : font.direction, valign : ui.align)` | Changes supplied shaping and arrangement options for a caption. Horizontal alignment uses font.align.LEFT, CENTER or RIGHT. Vertical alignment uses ui.align.START (top), CENTER or END (bottom) within the text control. |
| `ui.set_viewport(width : int, height : int, scale = window.scale.FIT, filter) -> void` | Gives window UI its own logical surface. The window must be open. Dimensions use the same limits as the gameplay viewport. The first configuration defaults to `window.filter.NEAREST`. Subsequent calls keep the current UI filter when omitted. |
| `ui.reset_viewport() -> void` | Returns window UI to the gameplay surface and releases the separate surface. Also happens when the window closes. |
| `ui.draw(node, position = vec2(0, 0), size, preview_overlay)` | Lays out and paints a retained tree in logical pixels on the active window or canvas. Omitted dimensions use the root's fixed sizes or the target dimensions. Children paint in ascending layer order with insertion order breaking ties. Scroll, list, and clipped containers restrict rendering to their content bounds. |

The Layer property is a signed 32-bit integer with default zero. Negative
layers paint behind layer zero and positive layers paint in front. Equal layers
follow sibling insertion order. Pointer hit testing follows the resulting visual
order, without altering container layout or ancestor clipping.

Dropdown choices in OptionButton and MenuButton track the pointer against
the current popup layout. Pointer activation requires releasing over the
choice that received the press.

Hover paint follows the control's current visible bounds. Split dividers and
color picker channels use the visible bounds of the divider or row. ScrollBar
and SpinBox arrows show their pressed skin while a held touch remains on
the arrow.

The UI inherits the gameplay resolution until `ui.set_viewport` is called.
With a separate viewport, `ui.draw` on the window paints a transparent layer
above gameplay. `ui.update` uses the UI resolution for layout and converts
mouse and touch coordinates for hover, clicks, drags, and scrolling.
`input.mouse_position()`, `window.to_logical()`, and `system.screenshot()` keep
using the gameplay surface. An explicit `draw.target(canvas)` still directs
`ui.draw` to that canvas, including canvases used by `ui.canvasview`.

Both viewports use `window.scale.FIT`, `STRETCH`, `PIXEL_PERFECT`, `NONE`, and
`FILL`. Each uses the current drawable size and can have its own filter. Use
`PIXEL_PERFECT` with `NEAREST` for integer-scaled pixel art. Transparent parts
of the UI layer and its margins show the world or the window's letterbox color.
UI that extends over the gameplay letterbox can still receive pointer input.
When the window crops a separate UI viewport, popups, tooltips and floating
windows fit within the visible portion. The ordinary UI tree still lays out
at its full logical resolution.
The [independent viewport example](../examples/ui_viewport.bl) draws a 640×360
HUD over a 160×90 world in a 1280×720 window and switches resolution at runtime.

Labels accept `shadow_color` (RGBA, default `#00000000`) and `shadow_offset`
(`vec2(1, 1)`) through `ui.style` or `ui.theme_style`. A transparent shadow
skips painting. Offset components are signed logical pixels. The shadow
uses the same glyph shaping, wrapping and clipping as the text, with both
texture and scalable fonts. Its offset and color leave layout measurements
unchanged.
An explicit zero offset is preserved in authored documents and theme rules.

AnimatedImage uses the same shared layout and image modes as Image. Its
natural dimensions are the maximum frame width and height across the entire
animation definition, so playback and clip selection leave layout stable.
An authored size overrides this natural size. Empty definitions have zero
intrinsic image size. The control owns its automatic player; borrow it for
playback and free the control (or its owning root) for cleanup. Independent
controls can share an editable definition. A completed one-shot emits
`animation_finished()` once. A completed frame stays visible until stopped,
seeked or restarted. The [AnimatedImage example](../examples/ui_animatedimage.bl)
creates a shared definition and a shadowed Label child entirely in code.

Image, AnimatedImage and TextureButton use the same `ui.image_mode` values. `STRETCH` fills
the draw bounds and remains the default. `CENTER` keeps the texture's
original logical dimensions and clips it if it is larger than the draw
bounds. `FIT` preserves the aspect ratio and fits the whole image. `COVER`
preserves the aspect ratio and crops the image to fill the bounds. `TILE`
repeats the source at its original size and clips partial tiles. A slice's
own dimensions and pixels are used in every mode.

The image mode affects painting. The button's layout and clickable area
stay fixed when state images of different sizes switch. `ui.set_image_mode`
also applies to plain node skin images, including a captioned Button with a
skin from `ui.skin`, a theme or an image-backed background paint. Ninepatch
and legacy borders have their own sizing rules. CanvasView retains its
canvas sizing and transform options.

Use the optional `preview_overlay` with a separate retained sample tree.
Pass a closed popup, an enabled popup button, or a tooltip attached to a
sample control. The draw uses the normal overlay placement and skinning.
The live input stack and focus stay in place. Open and close signals belong
to live overlays. The preview opens any retained ancestor popups for the
draw and closes the sample stack before returning. An attached tooltip uses
the visible part of its owner for placement.

Horizontal ranges increase from left to right. Vertical sliders and progress
bars increase from bottom to top. Vertical scrollbars increase from top to
bottom. Set `reversed` to flip the direction. A positive scrollbar page sizes
the thumb relative to the page plus the scrollable span.

The channel sliders in ColorPicker and ColorPickerButton use the same skin
states as ordinary sliders. `ui.part.FILL` follows the track state, and the
thumb has its own hover and press states. A held drag keeps the original
channel and part captured even when the pointer moves over another channel.

Scrollbar buttons step by the configured increment or one twentieth of
the range when the increment is zero. Keyboard navigation uses the same
step. Reversing the bar swaps the locations of its decrement and increment
buttons. Skin them with `ui.part.DECREMENT` and `ui.part.INCREMENT`. A
blueprint's `arrows` property sets their initial visibility.

Sliders and scrollbars resolve hover and press separately for the thumb and
track. The fill uses the track's state. A drag keeps the part it started on
and updates the value at the release position. Scrollbar arrows step once
on press and keep their own hover and press paints.

TreeView expanders apply hover and press paints within the expander's hit
area. Press and release on the same expander to toggle its branch. Tabs
and fold headers show the press paint while the pointer stays over the
captured header. A tab keeps its capture when the header layout changes
and activates only when released over that same enabled tab.

A nonempty toggle group limits selection to one member among siblings with
the same parent and group name. Selecting another member emits the previous
member's boolean change before the new member's change.

SpinBox exposes the committed number through `ui.value` and the editable draft
through `ui.text`. Enter or leaving the field commits a valid draft and restores
the committed value when the draft is invalid. The arrow keys and step buttons
adjust the value. Changes emit the committed numeric value.

Image mode `STRETCH` fills the bounds. `FIT` preserves aspect ratio within
the bounds and `COVER` preserves aspect ratio while filling the bounds.
`CENTER` centers the original image size and `TILE` repeats the original
image across the bounds.

Images, skin states and custom fonts retain their source data independently
of the source owners. UI drawing uses screen space and restores the draw
camera. Layout and typography queries can be exercised before opening a GPU.

### Reusable themes

| Function | Behavior |
| --- | --- |
| `ui.theme_create() -> ui_theme` | Creates a theme that can be shared by several UI trees. |
| `ui.load_theme(path : string) -> ui_theme` | Loads a binary `.uitheme` asset and prepares its referenced fonts and images. |
| `ui.read_theme(path : string, root : string = project) -> dict` | Reads the editable data of a local theme asset. |
| `ui.save_theme(path : string, document : dict, root : string = project, expected_revision : string, authoring : bool = false) -> string` | Validates a theme document and its resources, writes a portable `.uitheme` asset, and returns its content revision. Authoring mode validates the document structure and defers media checks. |
| `ui.preview_theme(document : dict, root : string = project, repair_from : dict, authoring : bool = false) -> ui_theme` | Prepares a draft as a retained theme. Use `repair_from` with ordinary validation to preview a repair while tolerating still-missing references from the previous document. Authoring mode previews the available media while preserving unresolved references in the draft. |
| `ui.theme_info() -> dict` | Returns owned metadata for the editable style fields and palette names in a binary theme rule. Free the result after use. |
| `ui.theme_style(theme, control, size, minimum, padding, margin, spacing, horizontal, vertical, font, font_size, text_align, variation = "", child_horizontal : ui.align, child_vertical : ui.align, text_valign : ui.align, shadow_color, shadow_offset)` | Sets supplied layout and typography defaults. Use `ui.align` for placement, `font.align` for text, and nil to clear the rule's font. |
| `ui.theme_colors(theme, control, text, surface, hover, pressed, disabled, accent, focus, background, variation = "")` | Sets supplied palette colors. Surface and interaction colors apply to built-in controls. Accent colors apply to indicators and focus colors apply to the focus outline. Use background for a flat fill on any node. |
| `ui.theme_skin(theme, control, normal, hover, pressed, disabled, borders, focused)` | Replaces the rule's complete skin. Missing states use normal. Omit all images to clear the rule's skin. Optional borders apply ninepatch to every supplied image and must fit each one. |
| `ui.theme_skin_part(theme, control, part, paint, state = ui.state.NORMAL, patch, variation = "")` | Sets or clears a component paint for a control and state. Use `ui.control.ALL` for a general rule or supply a variation name for a named rule. |
| `ui.set_theme(node, theme)` | Applies the theme to a subtree, including the node itself. Pass nil to remove the attachment and use the remaining ancestor themes. |

Use a `.uitheme` asset with `ui.load_theme` in code or set a blueprint node's
`theme` property to the asset path. Both paths apply the same retained theme
rules. Prepared blueprints retain the theme and its media for repeated
instantiation. Free a theme handle after attaching it to a node. Free the
editable document returned by `ui.read_theme` when finished. The SDK's theme
format reference describes the rule records and binary layout.

Editing an attached theme updates matching controls in every tree that uses
it. Layout changes remeasure the matching controls and the containers that
lay them out. Palette and component paint changes keep cached layout.

Select `ui.control.ALL` for common defaults or one of `PANEL`, `STACK`,
`HBOX`, `VBOX`, `GRID`, `ANCHOR`, `CENTER`, `PADDING`, `SCROLL`,
`LISTVIEW`, `LABEL`, `IMAGE`, `BUTTON`, `TEXTUREBUTTON`, `CHECKBOX`,
`SLIDER`, `PROGRESSBAR`, `TEXTBOX`, `TEXTAREA`, `OPTIONBUTTON`,
`NINEPATCH`, `CUSTOM`, `TOGGLESWITCH`, `HSLIDER`, `VSLIDER`,
`SCROLLBAR`, `HSCROLLBAR`, `VSCROLLBAR`, `SEPARATOR`, `HSEPARATOR`,
`VSEPARATOR`, `SPINBOX`, `MENUBUTTON`, `COLORPICKER`, `COLORPICKERBUTTON`,
`GRIDVIEW`, `TREEVIEW`, `POPUP`, `DIALOG`, `UIWINDOW`, `POPUPMENU`, `MENUBAR`,
`MENUITEM`, `FILEDIALOG`, or `TOOLTIP` for individual control kinds.

```blit
import font
import ui

theme := ui.theme_create()
ui.theme_style(theme, ui.control.ALL, font_size = 18)
ui.theme_style(theme, ui.control.BUTTON, padding = vec2(12, 8), text_align = font.align.CENTER)
ui.theme_colors(theme, ui.control.BUTTON, surface = #304561, hover = #456481, text = #f0f4fa)
root := ui.vbox([ui.button("Continue"), ui.button("Options")], spacing = 6)
ui.set_theme(root, theme)
free(theme)
```

Each setting resolves from the nearest attached theme, using its
control-specific rule before its `ALL` rule. Missing settings fall back
through ancestor themes. An explicit constructor argument, `ui.style`,
`ui.set_font`, or `ui.typography` overrides the corresponding theme setting
on the node. The inherited palette from `ui.theme(node, ...)` can override
theme colors. A local skin takes precedence over a local painted background,
which in turn takes precedence over the theme skin. Skin selection checks
disabled, pressed, hover, focused, and normal in that order. A skin can supply
the track background for sliders and progress bars. Locale font and direction
settings keep their priority on localized controls.

`ui.theme_style` and `ui.theme_colors` also accept a final `variation` argument.
Within each theme, the matching named control and `ALL` style and color
settings take precedence over base settings. Local overrides still apply.

The `ui.part` enum names the independently painted regions. Existing controls
use `BACKGROUND` and `FOCUS`, checkbox uses `INDICATOR`, slider and progress
bar use `TRACK` and `FILL`, sliders and scrollbars use `THUMB`, and option
button uses `ARROW`. Toggle switches use `TRACK` and `THUMB`, separators use
`DIVIDER`, and SpinBox uses `INCREMENT` and `DECREMENT`. SplitPanel,
HSplit, and VSplit use `DIVIDER` for the full drag area and `HANDLE` for its
centered grip. Theme the grip separately or use a transparent paint to hide
it while keeping the drag area. A custom divider without a grip rule paints
the full divider. SpinBox and ScrollBar buttons resolve hover and press for
each button.

On a separator, an image or ninepatch `DIVIDER` takes its thickness from
the image or patch source across the separator's axis. It centers inside
the content bounds and fits within them. Set the separator's size or
minimum to make room for thicker art. Solid dividers use a one-pixel stroke.

Popup buttons use `POPUP` for the overlay surface. It uses the pressed state
during pointer capture, hover while the pointer is inside, and focus while
the opener has keyboard focus. The disabled opener has no popup surface.
Retained windows, menus, and dialogs use their focused surface while a
control in that overlay owns keyboard focus. Title bars can follow the same
focus, while close and resize controls have their own pointer states. On
release after a window drag or resize, the hover paint uses the final
position of the part. Menus and color editors use `ITEM` for rows. Each color
channel resolves hover and pointer capture on its own row. Color editors use
`TRACK`, `FILL` and `THUMB` for channel sliders. `SWATCH` paints beneath the
chosen color in the button and editor, where it shows through according to
alpha. Text entry uses
`SELECTION`, `CARET`, and `COMPOSITION` for the selection, insertion caret,
and composition underline respectively. An image or ninepatch supplies the
caret's width or the underline's height from its source. Selection and
composition artwork spans each continuous highlighted region on a visual
line. Wrapped lines and gaps in bidirectional text start separate regions.
Selected hard line breaks paint a short span at the visual end of the line,
including blank lines. This uses the selection skin and also applies to
line breaks in an active composition.
Solid carets and underlines are one pixel thick. TextBox, TextArea, and SpinBox
lay out provisional IME text with the surrounding caption. The IME's
caret and selected clause use the same skin parts. Committing text updates
the TextBox or TextArea value and the SpinBox draft. SpinBox updates its
numeric value through submission, stepping, or focus loss. Changing focus
discards the provisional text.

The shared editor keeps extended grapheme clusters together during
selection and deletion. Left and Right move through the caret positions
of the shaped line, including right-to-left runs. Home and End follow
the line's paragraph direction. In TextArea, Up and Down retain the
preferred horizontal position across hard and soft line breaks. Text
values keep their original UTF-8 encoding.
Use `ui.control_info(control).parts` to inspect each part's rendered states.
`ui.control.ALL` lists the union across controls. Live component paints and
binary themes also accept selectors allowed by earlier SDKs, including those
that had no rendered state on the chosen part.
Component paint takes precedence over legacy background skins and built-in
geometry. Use a transparent color to omit a component or `nil` to restore
fallback behavior. Images are retained by the skin. Use a zero-border
`ninepatch` to select an image region without fixed edges.

Each component first checks the node's local rules, then attached themes
from nearest to farthest. Within each theme, component paints follow the
same order as style and palette fields. Named control and named `ALL` rules
precede base control and base `ALL` rules. The active interaction state
precedes the checkbox's checked or unchecked fallback, then `NORMAL`.
Focus outlines and editing markers use their own focused or selected states.

Nodes retain attached themes. Themes retain images and fonts independently of
their source handles. Edits to a theme update every attached subtree. Deep
copies of collections retain the same theme resource through a separate handle.

### UI interaction

| Function | Behavior |
| --- | --- |
| `ui.update(node, position = vec2(0, 0), size) -> bool` | Lays out the tree, handles the current input batch, updates hover and focus, and emits signals. It returns true if the UI consumed input. Supply the same position and size to update and draw. |
| `ui.focus(node = nil)`, `ui.focused() -> ui_node` | Focus an enabled, visible control, clear focus with nil, or read a borrow of the currently focused control. Invisible and disabled ancestors exclude their descendants. Focusing a laid-out control scrolls it into view. |
| `ui.select_on_focus(node, enabled = true)` | Opt a TextBox or SpinBox into selecting its contents when it receives focus. Later clicks in an already focused field place the caret normally. |
| `ui.activate(node)` | Activates a visible, enabled control. For popup buttons, focuses the button and opens or closes its popup. |

Call `ui.update` once per input poll, ordinarily in `update(delta)` before
`ui.draw` in `draw()`. Repeated calls in the same input batch skip input
dispatch. A manual loop can call `input.poll()` before updating. A program
with several panels can update one common root to share focus. Headless input
tests can supply an explicit size.

Focus paint follows the control's current visibility, enabled ancestors and
modal scope. Layout or hierarchy changes between input and drawing can hide
an ineligible focus skin immediately. Interaction updates dispatch focus
and blur signals.

The topmost eligible control under the pointer receives the press. Pointer
hit testing uses logical window coordinates and respects ancestor clipping.
Buttons activate on release over the captured control. A captured slider
continues tracking outside its original bounds. Touch uses the first finger
for pointer interaction. Wheel input scrolls the nearest scroll container
under the pointer.

Tab, Shift+Tab, and the gamepad shoulder buttons cycle focus in tree order. Arrows and the gamepad D-pad
navigate or change the focused slider or choice, and Enter, Space, or the
gamepad south button activate a focused control as appropriate. Text editors
accept native Unicode composition and edit in UTF-8 code points. Shift extends
selection, and Ctrl or Command with A, C, X or V selects all, copies, cuts or
pastes. Return submits a textbox. In a textarea Return inserts a newline and
Ctrl+Return or Command+Return submits. The editor scrolls to keep the caret
in view.

By default an OptionButton cycles through its choices. In dropdown mode,
activation or Down opens the list above or below the button, whichever has
room. Up and Down move the active row. Enter, Space, the gamepad south button,
or a press and release in the same row selects it. The mouse wheel scrolls a
list that exceeds the viewport. Escape, the gamepad east button, or a press
outside dismisses it. Tab dismisses the list and moves focus. The overlay
draws above its UI tree and is constrained to the draw target.

MenuButton uses the same navigation. Its `ui.value` is -1 before any
selection and records the last chosen index afterward. Choosing a command
again emits the index again. OptionButton emits `changed` when the selected
index changes.

ColorPicker and ColorPickerButton expose a `color` value and emit it through
`changed` as the user edits. Drag a channel slider, or focus the editor and
use Up and Down to choose a channel. Left and Right change the selected
channel by one. Home and End set it to 0 or 255. The color popup keeps the
current value when dismissed with Escape, Tab, or a press outside. Activating
the focused button also closes its open popup.

#### Retained popups, dialogs and windows

| Function | Behavior |
| --- | --- |
| `ui.popup(children = nil, size = vec2(-1, -1), name = "", modal = false, dismiss_outside = true)` | Owns floating content anchored to the parent's content origin plus its style offset. |
| `ui.dialog(children = nil, title = "", size = vec2(-1, -1), name = "", dismiss_outside = false)` | Owns a centered modal surface with a title bar and a close control. |
| `ui.window(children = nil, title = "", size = vec2(-1, -1), name = "", modal = false, resizable = true)` | Owns an in-game floating window with a draggable title bar, close control and optional resize handle. |
| `ui.open_popup(node)`, `ui.close_popup(node)`, `ui.popup_open(node) -> bool` | Open or close a Popup, PopupMenu, Dialog, UIWindow or FileDialog. `ui.popup_open` also reports whether a Tooltip is visible. |

Attach the overlay to the UI tree before opening it. It stays out of its
parent's layout and draws over the ordinary UI. Use `-1` on either size axis
to measure it from its content. Overlay bounds are constrained to the viewport.
Dropdowns and button-opened color editors join the same layer order. Escape or
the gamepad east button dismisses the top layer first. A press outside closes
the top layer when `dismiss_outside` is true.

A modal overlay blocks input to the underlying controls and confines focus to
its own content. Closing it restores the previous focus when that control
is still eligible. Each overlay emits `.changed(bool)` when opened or closed.

Click a nonmodal window to raise it and bring focus back into it. Drag its
title to move it or drag its lower-right handle to resize it. `ui.style`
sets the offset from the parent's content origin and the minimum and maximum
dimensions. Closing a nonmodal UIWindow also closes overlays it owns.
Closing a Popup, Dialog or modal UIWindow closes the layers above it.

Theme the overlay surface with `ui.part.POPUP` and the backdrop with
`ui.part.BACKDROP`. Use `ui.part.TITLE_BAR` and `ui.part.CLOSE` on Dialog
and UIWindow, and `ui.part.RESIZE` on resizable UIWindow controls.

Run `blit examples/ui_windows.bl` from the source checkout for an audio mixer
window, nested preset menus, and a modal reset dialog.

#### Tooltips

| Function | Behavior |
| --- | --- |
| `ui.tooltip(children = nil, size = vec2(-1, -1), name = "") -> ui_node` | Creates a floating surface that owns a UI node or an array of nodes. Use `ui.label(...)` for plain text. `-1` measures an axis from its content. |
| `ui.set_tooltip(node, tooltip = nil, delay = 0.5)` | Attaches a Tooltip to a retained node, transferring ownership. Pass nil to remove it. Replacing or clearing a Tooltip frees its content. Passing the same Tooltip updates its delay. |

A Tooltip opens after mouse hover for `delay` seconds of unscaled time. It
follows the pointer and fits within the viewport. Leaving the owner, clicking,
scrolling, or navigating dismisses it. The owner may be a passive node such as
a label. Tooltip content is display-only, so focus and input stay with the
underlying UI. Use `ui.control.TOOLTIP` and `ui.part.POPUP` to skin the surface.

#### Drag and drop

| Function | Behavior |
| --- | --- |
| `ui.drag_source(node, get_data = nil, preview = nil, show_preview = true)` | Register a source. `get_data(source, item)` returns a payload or nil to decline. `item` is the stable row ID for a virtualized collection and nil for an ordinary node. Passing nil removes the registration. |
| `ui.drop_target(node, can_drop = nil, on_drop = nil, expand_delay)` | Register a destination. `can_drop(target, payload, position)` returns bool. With nil, the target accepts any payload. `on_drop(target, payload, position)` performs the operation and returns void. Both callbacks can take optional fourth and fifth arguments for the target item and placement. Omit `expand_delay` to leave TreeView branches closed on hover. Pass nil for both callbacks to remove the destination. |
| `ui.start_drag(node, item = nil) -> bool` | Pick up a registered source programmatically. For a collection item, pass its stable ID. Keyboard and controller navigation can then move focus to a drop target. |
| `ui.drop_at(node, position) -> bool` | Attempt a drop at a logical UI coordinate. With no position, use the visible center of the active collection item or the node. The attempt ends the drag and returns whether the drop succeeded. |
| `ui.cancel_drag()`, `ui.dragging() -> bool` | Cancel the current drag or check whether a payload is active. |
| `ui.collection_drop_target(node, position) -> any` | Read an owned `{id, position}` record for a point in the visible part of a laid-out collection. A nil ID with `"after"` appends at the root. A point outside the collection returns nil. Free the record after use. |
| `ui.can_move_item(source, id, destination, target = nil, position = "after") -> bool` | Check whether the stable item ID can move to the requested placement. A nil target appends at the root. |
| `ui.move_item(source, id, destination, target = nil, position = "after")` | Reorder or transfer a logical item. Tree branches transfer together between trees, preserving IDs and expansion. Invalid moves, parent cycles, and ID collisions leave both collections intact. |

Drag callbacks are synchronous. A managed payload such as an array or record
must be owned by `get_data`. Return a new value or an owned copy. The drag
owns it until the operation ends, and the preview and destination callbacks
receive borrowed references. Copy data you need after the callback returns.
Ordinary values such as numbers, colors and strings can be returned directly.

The default preview draws the source using the retained renderer. In a
virtualized collection it draws the dragged item by ID, using its caption and
cell skin if its custom row has scrolled out of the pool. A
`preview(source, payload)` callback can return a new owned UI subtree or nil
to hide the preview. The drag owns and frees a custom preview. Set
`show_preview = false` to skip preview construction and drawing. A preview
draws above the UI and leaves hit testing with the underlying tree.

A pointer drag starts after six logical pixels of movement. Release to drop.
Escape, the gamepad east button, or loss of window focus cancels a drag.
During a programmatic drag, press Enter or the gamepad south button to drop
on the focused target.
Starting a drag dismisses any active IME composition. Text editing resumes
when the drag ends.
Active modals and clipping limit eligible destinations. Programmatic drops
and collection placement queries use the visible UI viewport of the active
window or canvas. Collection queries also respect template cell clipping and
closed overlays. `position` is in the same logical coordinate space as
`ui.bounds`. Use `ui.part.DROP_INDICATOR` with `ui.state.DRAG_ACCEPTED` and
`ui.state.DRAG_REJECTED` to skin the destination feedback. The indicator
paints over the focused destination, including a collection insertion line.
Use transparent paint to leave the focus skin visible in that state.
An open PopupMenu takes input priority and prevents drag interactions.

For a collection destination, five-argument callbacks receive `item` and
`placement` after `position`. `placement` is `"before"`, `"after"`, or, in a
TreeView, `"inside"`. A nil item with `"after"` appends at the root. Ordinary
nodes supply nil for both arguments. Use those values with `ui.can_move_item`
and `ui.move_item`. A visible line shows an insertion boundary, and an inside
drop highlights the tree row. Hold the pointer near a visible collection edge
to scroll. Set `expand_delay` on a TreeView target to expand an accepted
collapsed branch after that many unscaled seconds of hovering inside it.

The source emits `.drag_started` and `.drag_ended(success)`. A destination
emits `.drag_entered` when it comes under consideration and `.drag_exited`
when it loses the drag, including at completion. Run
`blit examples/ui_drag_drop.bl` to move a retained card between two docks.
Run `blit examples/ui_collection_drag.bl` to reorder or transfer assets among
a virtualized list, grid, and tree.

#### Menus and commands

| Function | Behavior |
| --- | --- |
| `ui.popupmenu(children = nil, size = vec2(-1, -1), name = "") -> ui_node` | Owns MenuItem and HSeparator rows. The popup scrolls when its rows exceed the viewport. |
| `ui.menuitem(text, submenu = nil, name = "", enabled = true) -> ui_node` | Creates a command, or owns a PopupMenu that opens when the item is activated. A command emits `.pressed` and closes its menu branch. |
| `ui.menubar(children = nil, spacing, padding, size, name = "") -> ui_node` | Arranges MenuItem controls on a horizontal bar. |

A PopupMenu owned by an item in a MenuBar opens above or below that item.
Nested submenus open to the right or left of their parent menu. A standalone
PopupMenu uses its parent's content origin and style offset, so it can serve
as a context menu opened with `ui.open_popup`. Menus share the retained
overlay stack and emit `.changed(bool)` when opened and closed.

Up, Down, Home, and End move between enabled commands. Right opens a
submenu, and Left or Escape closes it and returns focus to its opener.
Left and Right also navigate the MenuBar. Enter, Space, or the gamepad south
button activates the current item. Use the equivalent D-pad directions to
navigate. A mouse can open submenus and switch MenuBar menus by moving over
their items once the first menu is open. Touch can tap to open and select.
A press outside the menu chain dismisses it. Closing a PopupMenu also closes
its nested submenus. Tab dismisses the chain and moves focus through the
containing tree. A pointer selection requires a release over the captured
command within the visible UI viewport. The pressed paint ends on release,
including when keyboard navigation shares the same input frame.

Skin the bar with `ui.part.BACKGROUND`, the popup with `ui.part.POPUP`, its
rows with `ui.part.ITEM`, submenu indicators with `ui.part.SUBMENU`, and
HSeparator lines with `ui.part.DIVIDER`. The open submenu's item uses the
`SELECTED` paint as its fallback.

#### Local file and folder selection

| Function | Behavior |
| --- | --- |
| `ui.filedialog(location = ".", directories = false, extension = "", title, size, name = "") -> ui_node` | Creates a retained modal picker for an existing local file or folder. The initial location is resolved from the project root. |
| `ui.file_dialog_location(node) -> string` | Returns the picker's current absolute folder. |
| `ui.set_file_dialog_location(node, location)` | Navigates to a folder. Relative paths are resolved from the folder currently shown. An unavailable folder raises an error and preserves the current listing. |

Attach the picker to the UI tree and open it with `ui.open_popup`. The picker
refreshes its current folder on each open. File mode lists folders and
matching regular files. `extension` accepts a single suffix with or without
a leading dot and compares ASCII letters case-insensitively. Folder mode
lists folders. Listings come from the local filesystem and use the
virtualized ListView.

Use Up to navigate to the parent folder. Enter or Go in the location field
opens a typed folder or accepts an existing matching file. Enter on a list
row opens a folder or accepts a file. The confirmation button selects the
highlighted file or folder. In folder mode it chooses the current folder
when no row is selected. Escape, Cancel, and the title-bar close control
dismiss the picker without submitting a selection.

`.submitted` emits the selected absolute path. `ui.value` returns that path
until the picker reopens, when it resets to nil. `.changed` reports whether
the picker opened or closed. The composed parts are private, and
`ui.focused` reports the picker when an internal field or button has focus.
Style the frame with `ui.control.FILEDIALOG` and the same parts as Dialog.
Internal controls use theme variations such as `file_dialog.location`,
`file_dialog.entries`, `file_dialog.cancel`, and `file_dialog.confirm`.

Run `blit examples/ui_file_dialog.bl` for a local JSON-file and folder picker.

Connect a node's signal with `node.pressed.connect(callback)`. Buttons,
texture buttons and custom nodes expose `.pressed`. Focusable controls
expose `.focused` and `.blurred`. The `.changed` signal passes the new
checkbox boolean, slider/progress float, option index, color or text string. Assigning
the same value emits no change. Text controls expose `.submitted`, which
passes the current string. All signals belong to the node and are released
with it.

## Layered scenes

`import scene`

Each `scene.add` loads a project-relative `.bl` entry and creates an independent
instance of its top-level state. An ordinary module imported by several scene
instances initializes once per program run. Scene entry files can import
native libraries and ordinary project modules. An entry used as an ordinary
import has a separate ordinary module state.

| Function | Behavior |
| --- | --- |
| `scene.add(path, layer = 0, active = true, visible = true, input_enabled = true) -> scene_instance` | Queues an instance. Syntax, type and callback signature failures are reported from this call. |
| `scene.get(path : string) -> any` | Returns the unique instance for the path, or `nil` if none is found. Raises an ambiguity error if multiple instances match. |
| `scene.replace(instance, path, layer, active, visible, input_enabled) -> scene_instance` | Queues a replacement for the specified instance. Omitted settings inherit from that instance. A compile failure leaves it in place. |
| `scene.configure(instance, layer, active, visible, input_enabled)` | Changes supplied settings. Layer changes take effect at the next callback boundary. |
| `scene.current() -> any`, `scene.alive(instance) -> bool` | Read the current scene's handle, or nil in the host. Test whether an instance is pending or live. |
| `scene.remove(instance) -> bool`, `scene.clear()` | Queue removal of one instance or every existing instance. Removal immediately stops further update and draw calls. It returns false for an already removed handle. |
| `scene.flush()` | Applies queued lifecycle changes from the host. Inside a scene callback or signal dispatch, changes wait for the next safe boundary. |
| `scene.fixed_update(delta)`, `scene.update(delta)`, `scene.draw()` | Drive the corresponding phases from the host's manual loop. Deltas are finite nonnegative seconds. The automatic loop drives scenes after the host callback for each phase. |

`scene.get` resolves paths the same way as `scene.add`, within the project or
the calling expansion pack. The lookup includes queued additions, inactive
scenes and invisible scenes. Instances queued for removal are excluded
immediately. The scene manager owns the returned handle, so it needs no
`free()` call.

Scene files can define `enter()`, `fixed_update(dt)`, `update(dt)`, `draw()`,
`pause()`, `resume()`, and `exit()`. Callbacks return void and run
synchronously. They may start ordinary coroutines. The runtime dispatches each
phase by ascending layer with insertion order breaking ties. The active flag
controls update callbacks, pending scene coroutines and subscriptions. The
visible flag independently controls drawing. The input flag suppresses input
events, text, action values, pointer readings and UI interaction in that
instance. Input device management and binding configuration remain
program-wide. Adding an instance leaves other layers active.

Coroutines retain their launching scene contexts even when they invoke a
function bound to a different instance. Pausing a participating scene pauses
those tasks, and removing one cancels them. On removal, their defers unwind
before `exit()`. The runtime then removes the scene's signal connections
and releases its owned globals.
The receiver lifecycle runs for owned instances released with those globals.
Imported module globals remain shared across simultaneous scenes and scene
reentry. A module's `exit()` runs at application shutdown, after the scenes
and the entry, in reverse module initialization order.
An outstanding iterator on a borrowed scene collection can delay resource
release until the iterator closes. Scene callbacks and closures carry an
instance identity, so an exported callback saved past removal raises a clear
runtime error. Scene source is loaded from the project filesystem in a
development run. Compilation caches previously loaded files for that run.

### Canvas transitions

`scene.transition(from, to, progress, style = scene.transition_type.CROSSFADE, bounds, direction = scene.direction.LEFT, fade_color = #000000ff, block_size = 24, seed = 0, linear, effect)`
composes two canvases onto the current drawing surface. Progress ranges from
zero to one. Omit bounds to cover the target. Use `scene.transition_type`
members `CROSSFADE`, `FADE`, `CIRCLE`, `WIPE`, `SLIDE`, `PIXELATE` or
`DISSOLVE`. Wipe and slide accept `scene.direction.LEFT`, `RIGHT`, `UP` or
`DOWN`. Fade passes
through the supplied color. Pixelate uses a maximum block size in target
pixels, and dissolve is repeatable for the same seed and bounds.

Inputs use premultiplied alpha. Built-in transitions use screen coordinates
and the target's current blend and clipping settings. A custom `effect` is a
synchronous function receiving the two canvases, a float progress and a
destination rectangle. It can use ordinary drawing and blit calls. The
runtime restores the previous draw camera after composition. Both inputs
must differ from the active drawing target.

## Localization

`import locale`

`locale.load(path)` reads a UTF-8 JSON catalog through the project filesystem
or an archive mount. It returns the canonical BCP 47 language tag. A catalog
can include a `direction` of `"auto"`, `"ltr"` or `"rtl"`. Loading a second
catalog for the same tag replaces its messages.

```json
{
  "language": "en",
  "messages": {
    "greeting": "Welcome, {player}.",
    "crates": {"one": "{count} crate", "other": "{count} crates"}
  }
}
```

| Function | Behavior |
| --- | --- |
| `locale.use(language)`, `locale.language()`, `locale.system_language()` | Select a language, get the active tag or get the host's preferred tag. The host tag is active initially. |
| `locale.fallback(language)` | Set and return the fallback tag. Omit language to query it. The initial fallback is `"en"`. |
| `locale.text(key, parameters, count)` | Resolves a message and substitutes named values. Parameters are strings, booleans or finite numbers. Supply count to select a plural form and provide `{count}`. |
| `locale.has_text(key) -> bool` | Tests the active language, its parents and the fallback chain without formatting a message or issuing a missing-key warning. |
| `locale.languages() -> array[string]` | Returns an owned array of loaded catalog tags in load order. Replacing a catalog keeps its position. |
| `locale.number(value, digits, grouping = true)` | Formats a number for the active language. By default it displays up to three fractional digits. Supply an integer from 0 through 12 to fix the number of fractional digits. |
| `locale.plural(count, language) -> locale.plural_form` | Reads the CLDR cardinal category as `ZERO`, `ONE`, `TWO`, `FEW`, `MANY` or `OTHER`. Omitted language uses the active tag. |
| `locale.direction(language) -> font.direction` | Returns the resolved text direction, either `font.direction.LTR` or `font.direction.RTL`. Omitted language uses the active tag. |
| `locale.set_font(language, font)`, `locale.font(language)` | Store a font for a loaded catalog or obtain an owned copy of the selected font. Omit the font to clear an association. Font lookup tries the selected language, its parents and the fallback chain. |
| `locale.bind(node, key, parameters, count)`, `locale.unbind(node)` | Localize a retained text control. The node owns the binding and a snapshot of its parameters. Unbinding preserves the displayed caption and restores the node's ordinary font and direction. |

Message lookup tries the active tag, its parent tags, the fallback tag and its
parents. A missing key returns the key itself and warns once per active
language and key. A plural object needs an `other` form. Additional forms are
`zero`, `one`, `two`, `few` and `many`. Each plural and numeric substitution
uses the language of the catalog where its message was found. Use `{{` and
`}}` for literal braces in catalog values. A missing parameter raises a runtime
error.

Selecting a language or fallback refreshes bound captions, shaping direction
and locale fonts together before the next layout. If a live binding cannot
format a message, its caption and the active language remain unchanged.
After loading replacement content or selecting a font, call
`locale.use(locale.language())` to refresh existing bindings.
[Unicode CLDR plural rules](https://cldr.unicode.org/index/cldr-spec/plural-rules),
[ICU number formatting](https://unicode-org.github.io/icu/userguide/format_parse/numbers/).

## ENet multiplayer

`import net`

| Function | Behavior |
| --- | --- |
| `net.server(port = 0, address = "127.0.0.1", peers = 16, channels = 2)` | Creates an owned IPv4 UDP host. Port zero lets the OS choose a free port. Use an explicit address to accept connections from other machines. |
| `net.client(peers = 1, channels = 2)`, `net.port(host)` | Creates an owned client host bound to an ephemeral IPv4 port or reads the bound port of a host. |
| `net.connect(host, address, port, channels = 2, data = 0) -> net_peer` | Begins an asynchronous connection. Address resolution can block. The server's connected event includes the unsigned 32-bit connection data. |
| `net.poll(host, timeout = 0, limit = 128)`, `net.flush(host)` | Services and delivers events, returning the count processed. The optional initial wait is at most 0.25 seconds. Flush submits queued outbound traffic without dispatching events. |
| `net.send(peer, value, channel = 0, reliable = true, ordered = true)` | Queues a message on a negotiated channel. Packed byte arrays are binary messages. Other values must be encodable as JSON. |
| `net.peers(host)` | Returns an owned `array[net_peer]` snapshot of connected peers in host slot order. Each peer handle expires with its connection. |
| `net.alive(peer)`, `net.stats(peer)` | Tests the peer handle or returns an owned dictionary with `state` (`net.state`), `connected` (boolean), address, port, channels, smoothed reliable-packet latency in seconds, and loss as a fraction. A connecting peer is alive before it can send. |
| `net.timeout(peer, minimum, maximum, retries = 32)` | Sets ENet's minimum and maximum reliable-packet timeouts in seconds. |
| `net.disconnect(peer, reason = 0, immediate = false)` | Begins a graceful disconnect after queued traffic or retires the peer immediately. The remote side receives the unsigned 32-bit reason when delivered. |

Host signals are `net.connected(host)` and `net.disconnected(host)` with
`(peer, data)`, `net.received(host)` with `(peer, channel, value, reliable)`,
and `net.rejected(host)` with `(peer, channel, reason)`. The host owns these
signals. Free the host to close its socket and retire its peers and signals.
Peer handles identify a single connection, including after a slot is reused.
Callbacks can release a host during dispatch.

JSON messages support strings, booleans, numbers, nil, arrays and dictionaries
with string keys. Received JSON objects are `dict[string, any]`. Encoded
messages are independent of the sender's values, so a temporary dictionary
can be freed after sending. A received collection is borrowed during its
callback. Use `copy(value, deep = true)` to retain a collection after dispatch.
Malformed messages reach the rejected signal instead of the received signal.

Hosts allow at most 128 peers and 32 channels. Each message is limited to
256 KiB, with a 1 MiB send queue per peer. Reliable traffic is ordered within
each channel. Unreliable traffic can use sequencing with fragmentation, or
unordered delivery when the packet fits one datagram. ENet hosts operate
headless. The transport uses Blit's versioned JSON and byte envelope and
leaves gameplay authority and application-level authentication to the game.
[ENet project and protocol documentation](https://github.com/lsalzman/enet).

The `net.state` members are `CONNECTING`, `CONNECTED`, `DISCONNECTING`
and `DISCONNECTED`. The state groups the native handshake and teardown
steps. A disconnected handle expires when its disconnect event is delivered.
Application disconnect data remains an unsigned 32-bit integer.

For local development, run `python3 tools/network_sim.py 7000 --links 2
--latency-ms 35 --jitter-ms 15 --loss 0.1 --seed 7` from the source checkout
with the server listening on `127.0.0.1:7000`. The tool prints one loopback
address per client. Connect each client to its own address. The relay
applies one-way delay, uniform jitter and loss in both directions, including
to ENet control and retransmission traffic. Queue limits bound its memory.
Restart the relay to assign its endpoints to new clients. The seed repeats
sampling for a given arrival order. OS scheduling can change that order.

## Remote procedure calls

`import rpc` · [Runnable loopback example](../examples/multiplayer/rpc.bl)

| Function | Behavior |
| --- | --- |
| `rpc.register(host, name, handler)` | Exposes a synchronous Blit function on the host. Registering the same name replaces its handler. The first parameter receives the sending `net_peer`. |
| `await rpc.call(peer, name, arguments, timeout = 5, channel = 0)` | Queues a request and waits for its result. The timeout uses unscaled seconds, from 0.001 to 60. Disconnects, timeouts and remote errors raise runtime errors. |
| `rpc.notify(peer, name, arguments, channel = 0)` | Queues a call to one peer with no reply. |
| `rpc.broadcast(host, name, arguments, channel = 0)` | Queues a notification for each connected peer and returns the number queued. Peers whose channel or send queue cannot accept it are skipped. |

Omit `arguments` to send zero arguments. Otherwise supply an array of up to
16 positional arguments. Each argument and return value can be nil, a bool,
an integer, a finite float, a UTF-8 string, a packed `array[byte]`, a `vec2`,
a `rect` or a color. Integers are transmitted as `int`. A void handler returns
nil. Handlers borrow byte arguments during their call. Use `copy` to keep
them. Byte results are owned by the requesting coroutine.

Keep calling `net.poll` on each host from an update callback or a separate
coroutine while a request is pending. A handler runs on the polling thread
and cannot suspend or launch a coroutine. Blit checks the number and types
of arguments before it runs the handler. Missing handlers, handler failures
and unsupported return values produce errors for requests. Notification
failures and malformed RPC packets reach `net.rejected`. Only registered
names can dispatch. Use game-specific authorization inside registered handlers
as needed.

RPC version 1 uses ENet's reliable ordered channels and Blit's existing
`BN` version 1 envelope with encoding kind 3. The RPC payload starts with a
version byte, message kind (request 1, notification 2, reply 3, error 4), a
little-endian `u32` request ID, an unsigned name length and an unsigned field
count. Request and notification names contain 1–64 ASCII letters, digits,
dots, hyphens or underscores. Replies and errors omit the name and carry one
field. Only notifications use ID zero. A response matches one connection,
channel and request ID. The payload limit is 64 KiB, with up to 128
registered names per host and 128 pending requests per game.

Value tags 0–9 encode nil, false, true, a little-endian signed 64-bit integer,
an IEEE binary64 float, UTF-8, bytes, a vector, a rectangle and a packed color.
Strings and bytes use an unsigned LEB128 length. Vectors contain two binary64
coordinates and rectangles contain four binary64 components in `x`, `y`,
`width`, `height` order. Colors contain the packed RGBA value as a little-endian
`u32`. Error messages carry a UTF-8 string of at most 256 bytes. RPC versions
and unknown encodings are rejected. Earlier players still exchange the
original raw and JSON packet kinds.

## TCP and UDP

`import tcp` · `import udp` · `import socket`

| Function | Behavior |
| --- | --- |
| `tcp.listen(port = 0, address = "127.0.0.1", backlog = 16)` | Opens an owned TCP listener. |
| `tcp.connect(address, port, timeout = 5)` | Resolves the host and starts a nonblocking connection. Timeout is in seconds and applies after name resolution. |
| `tcp.accept(socket)`, `tcp.status(socket)` | Returns an owned accepted socket or nil when no connection is queued. Status returns `tcp.state.CONNECTING` or `tcp.state.CONNECTED`. A failed or expired connection raises an error. |
| `tcp.send(socket, data)` | Writes as much of a string or packed byte array as the socket can accept. Returns the byte count, which can be zero or shorter than the payload. |
| `tcp.receive(socket, limit = 4096)` | Returns owned packed bytes or nil when no input is available. An empty array means orderly end of the peer's output. A read is limited to 1 MiB. |
| `tcp.shutdown(socket, reading = false, writing = true)` | Shuts down either or both halves of a connected stream. |
| `udp.bind(port = 0, address = "127.0.0.1")` | Binds an owned UDP socket. |
| `udp.send(socket, address, port, data)` | Sends one datagram from a string or packed byte array. Returns whether the kernel accepted it. Payloads can contain up to 65,507 bytes. |
| `udp.receive(socket, limit = 65535)` | Returns an owned dictionary containing `address`, `port`, `bytes`, and `truncated`, or nil when no datagram is queued. Its bytes belong to the dictionary. |
| `socket.local_address(socket)`, `socket.peer_address(socket)` | Returns an owned dictionary with the numeric address and port. Peer addresses require a connected stream. |

Free a socket handle to close it. Port zero requests an ephemeral port.
Use an explicit IPv4 or IPv6 address to choose the listening family. TCP
preserves a byte stream. UDP preserves datagram boundaries, including
zero-length datagrams. A truncated UDP read consumes the full datagram and
retains the first `limit` bytes. Polling code can initialize a variable as
`any` when it may hold either nil or an owned receive result.

## HTTP and WebSockets

`import http` · `import ws`

| Function | Behavior |
| --- | --- |
| `http.start(url, method = http.method.GET, body = omitted, headers = omitted, timeout = 10, max_bytes = 262144, redirects = 0, ca_file = omitted) -> http_request` | Starts an owned HTTP or HTTPS request. The `http.method` members are `GET`, `HEAD`, `POST`, `PUT`, `PATCH`, `DELETE` and `OPTIONS`. Body accepts a string or packed byte array. Headers are a dictionary of strings. |
| `http.poll(request)` | Advances pending web transfers and returns nil while this request is in progress. After completion it returns an owned dictionary with numeric `status`, final `url`, raw `headers`, and `body`. The latter two are packed byte arrays owned by the response. |
| `http.cancel(request)` | Cancels a pending transfer. Polling a cancelled request raises a runtime error. Free the request when done. |
| `ws.open(url, headers = omitted, timeout = 10, max_bytes = 262144, ca_file = omitted) -> websocket` | Starts a `ws://` or `wss://` connection and returns an owned handle. |
| `ws.status(connection)` | Advances the handshake or queued writes. Returns `ws.state.CONNECTING`, `OPEN`, `CLOSING` or `CLOSED`. |
| `ws.send(connection, data)` | Accepts a UTF-8 string as a text message or packed bytes as a binary message. Returns false if the connection is still opening or a previous message is pending. |
| `ws.receive(connection)` | Advances the connection and returns an owned message dictionary, or nil. Messages with `kind` equal to `ws.message_kind.TEXT` or `BINARY` carry `data`. A `CLOSE` message carries a numeric or nil `code` and a UTF-8 `reason`. |
| `ws.close(connection, code = 1000, reason = "")` | Begins the WebSocket close handshake. Continue polling to receive the peer's close message, then free the handle. |

HTTPS and secure WebSockets verify the certificate chain and hostname.
`ca_file` optionally selects a PEM trust bundle from the project's files or
mounted archives. Request and handshake timeouts range from 0.001 to 120
seconds. HTTP methods are GET, HEAD, POST, PUT, PATCH, DELETE and OPTIONS.
Non-success HTTP status codes still return an ordinary response. When enabled,
redirects are limited to eight and HTTPS redirects stay on HTTPS.
[libcurl certificate verification](https://curl.se/libcurl/c/CURLOPT_SSL_VERIFYHOST.html),
[libcurl redirect behavior](https://curl.se/libcurl/c/CURLOPT_FOLLOWLOCATION.html).

Request bodies and outgoing WebSocket messages are limited to 1 MiB.
Response bodies and assembled WebSocket messages accept a configurable
limit up to 8 MiB. Each program can own up to 128 live web handles. The
runtime reassembles incoming WebSocket fragments and validates text before
delivery. libcurl handles automatic responses to ping frames.
[libcurl WebSocket interface](https://curl.se/libcurl/c/libcurl-ws.html).

## Steamworks

`import steam`

Steamworks uses an optional shared bridge built separately from the ordinary
Blit SDK. See [building and packaging the bridge](publishing.md#optional-steamworks-bridge).
Call `steam.init()` to initialize it explicitly. Initialize before creating
a window if the game uses the Steam Overlay. Call `steam.poll()` from the
game thread, typically once per update. It services up to 64 callbacks per
poll and updates mapped Steam Input actions. `steam.shutdown()` releases
the session and retires its tickets. Blit also shuts it down when the game
exits. Bridge, initialization and operation failures raise runtime errors.

| Function | Behavior |
| --- | --- |
| `steam.achieved(name)`, `steam.unlock(name)`, `steam.store_stats()` | Read or set an achievement by its App Admin name. Store stats after an unlock or at a gameplay boundary to persist changes. |
| `steam.leaderboard(name)` | Request the Steam handle of an existing leaderboard. The result has `found` and `id` fields. |
| `steam.upload_score(leaderboard, score, keep_best = true)` | Submit a signed 32-bit score. The result contains `changed`, `rank` and `score`. |
| `steam.leaderboard_entries(leaderboard, first, last)` | Request up to 64 consecutive global ranks, inclusive. The result is an owned array of `{user, rank, score}` dictionaries. |
| `steam.result(ticket)`, `steam.cancel(ticket)` | Collect a completed result once, or return nil while pending. Cancel retires the local ticket. Steam may still carry out the operation. |
| `steam.cloud_read(name)`, `steam.cloud_write(name, bytes)` | Read owned packed bytes or nil if missing. Write packed bytes with a simple filename and up to 16 MiB per file. |
| `steam.workshop_items()` | Return an owned array of up to 64 subscribed item IDs. |
| `steam.mount_workshop(item, file, overlay = false, allow_scripts = false, key)` | Mount a named XPack in an installed item's directory using normal XPack checks. Returns the mount ID, or nil while the item is unavailable. Manage downloads and subscriptions through Steam. |
| `steam.dlc_installed(app_id)` | Check whether the DLC is owned and installed. Mount any bundled DLC XPacks with `xpack.mount`. |
| `steam.lobby_create(members, public = true)`, `steam.lobby_join(id)` | Request lobby creation or membership. The result includes the lobby ID. |
| `steam.lobby_find(limit = 64, key, value)` | Request an owned array of lobby IDs. Pass an optional metadata key and value together for exact filtering. |
| `steam.lobby_members(id)`, `steam.lobby_leave(id)` | List members as an owned array of Steam IDs or leave the lobby. |
| `steam.lobby_get(lobby, key)`, `steam.lobby_set(lobby, key, value)` | Read or set lobby metadata. Use it to advertise information your game needs to connect through its existing transport. |
| `steam.set_presence(key, value)` | Publish a Rich Presence value. Omit `value` to clear the key. |
| `steam.overlay_ready()`, `steam.overlay(name)` | Check overlay availability or open a supported Steam dialog. |
| `steam.input_start(name)`, `steam.input_bind(action, steam_action, context = "gameplay", player = 0, controller = 0)`, `steam.input_stop()` | Activate a configured action set and map a Steam digital action to an existing Blit action. The controller index is zero-based. Poll once per input frame. Stopping releases the Steam contribution to action state. |

Steam object IDs use decimal strings to preserve all 64 bits. Async requests
return integer tickets. A session can hold up to 64 tickets at once. Free
owned dictionaries, arrays and Cloud byte buffers when done. A missing
leaderboard produces `found = false` with a nil ID. Keep calling `steam.poll`
while waiting for a ticket, and use a game deadline to detect stalled requests.

Use `binary.encode` and `binary.decode` for Cloud saves, or transfer the
bytes of a local save with the filesystem package. The same save formats
are used on disk and in Cloud. Lobby metadata leaves peer connections and
traffic to the existing networking libraries. Workshop script permission is
explicit, as with other [XPacks](#expansion-packs). Live Steamworks features
require a running Steam client and a licensed App ID.
[Steamworks SDK](https://partner.steamgames.com/doc/sdk),
[Steamworks initialization](https://partner.steamgames.com/doc/sdk/api#initialization_and_shutdown).

## Core

Core functions are available without an import.

| Function | Behavior |
| --- | --- |
| `print(values...) -> void` | Writes positional values separated by spaces, followed by a newline. Accepts zero or more values, including temporary collections. |
| `assert(condition : bool, message : string) -> void` | Raises a runtime error when the condition is false. The message is optional and defaults to `"assertion failed"`. |
| `count(value) -> number` | Returns the number of collection entries or string code points. Accepts temporary collections. |
| `get(collection, index, fallback)` | Looks up a collection entry or one string code point. Pass a typed enum value to look up an enum key. Managed entries are borrowed. An optional fallback is returned for an absent dictionary key or a nonnegative exact integer index beyond an array or string's end. A present `nil` entry returns `nil`. |
| `set(collection, index, value) -> void` | Sets an array element or a dictionary entry. Transfers an available owning reference; borrowed values stay borrowed. An owned allocation replaced by the write is freed. |
| `add(collection : array, value, adopt : bool, index = i) -> void` | Appends by default. The optional index must be named and allows insertion from zero through the current length. Adoption defaults to true and requires an owning reference. |
| `add(collection : dict, key, value) -> void` | Sets the entry using the same ownership rules as `set` and indexed or dot assignment. |
| `remove(collection : array, index)` | Removes at an index or removes a managed object by identity. Ownership of a removed owned entry transfers to the caller. |
| `remove(collection : array, value = target)` | Removes a matching value. Returns nil when no match exists. |
| `remove(dictionary, key)` | Removes a dictionary entry by key. Returns nil if the key is absent. |
| `find(collection, value)` | Returns the first matching array index or dictionary key, or nil when no entry matches. |
| `find(collection, predicate = callback)` | Calls a synchronous boolean function with each value in collection order and returns the first matching index or key, or nil. The collection and its owned values are protected during the search. |
| `copy(collection, deep : bool)` | Returns an owned copy. Defaults to a shallow copy. Deep copies clone owned descendants that support copying and reject owned handles such as sockets and network hosts that have no copy operation. Borrowed entries remain borrows. |
| `type(value) -> string` | Returns the type name, including array element types, typed dictionary parameters and enum names. Numeric values report `number`. |
| `create(kind : string, size : number)` | Creates an owned collection. The optional size defaults to zero. |
| `convert(value, to : string)` | Converts a supported scalar to `"bool"`, `"string"`, `"number"`, `"byte"`, `"short"`, `"int"` or `"float"`. |
| `convert(value, to : enum type) -> enum` | Converts an exact member name or a declared numeric value and returns a value of the target enum type. |
| `clear(collection) -> void` | Removes all entries, destroys owned children and retains capacity. |
| `free(collection) -> void` | Destroys an owning collection reference and its owned descendants. |

```blit
assert(2 + 2 == 4)
assert(true, message = "expected the flag to be set")
assert(get("Blit", 4, "?") == "?")
print("score", 10)
```

Use a type such as `ore_type` or `ores.ore_type` as the enum conversion target.
The value can be a case-sensitive declared name or an exact whole number
within the signed 64-bit range. An integral float such as `2.0` is accepted
when the enum declares that value. Unknown names, fractional or out-of-range
numbers, undeclared numbers and other input types are errors. An invalid
constant is diagnosed during compilation. A failed conversion of a runtime
value raises an error that `try` and `catch` can handle.
[Enum examples](language.md#enums)

The same keys work in [dictionary literals](language.md#dictionaries), in
brackets and with `get()` and `set()`. For example,
`get(textures, ore_type.Copper)` and `textures[ore_type.Copper]` both use the
enum member's identity, including its declaring enum.

Printing a collection shows its entries, including typed and packed arrays
and named dictionaries. The same representation is available in string
interpolation and debugger previews. Entries appear in array index or
dictionary storage order, and nested strings are quoted and escaped.

```blit
scores := [1, 2, 3]
player := { health := 100, alive := true }
print(scores)
// [1, 2, 3]
print(player)
// {health: 100, alive: true}
free(player)
free(scores)
```

Previews replace cycles and stale nested references with `<cycle>` and
`<freed allocation>`. They show up to 32 entries per collection and eight
levels of entries, with a shared budget of 128 values including keys.
Nested strings are shortened after 128 bytes at a UTF-8 character boundary.
An ellipsis marks a shortened preview.

`create("array", size)` and `create("dict", size)` reserve capacity for empty collections. The kinds `"array[byte]"`, `"array[short]"`, `"array[int]"` and `"array[float]"` produce packed arrays with the specified number of zero-initialized elements.

When removing by value or identity, Blit first checks the current element of active iterators on that array, starting with the most recently opened iterator. If none matches, it removes the first matching entry in array order.

A shallow copy creates an independent outer collection and borrows nested collections. A deep copy creates a copy of every owned descendant. Borrowed references inside the copied ownership tree are redirected to the corresponding copies, preserving aliases and cycles. External borrows remain references to their original allocations. Copying a collection that contains a stale reference raises an error.

An owning collection runs the `exit()` callbacks of its owned named dictionary
instances before releasing their resources, including on replacement and
`clear`. Removing an owned entry returns ownership without running `exit()`.
Adding that owning value to another collection keeps the same instance alive.
A new named dictionary made by `copy` has its own `enter()` and `exit()`.

Dictionary `keys()` and `values()` return owned arrays in storage order.
A direct `keys()` call releases an anonymous owning dictionary after copying
its keys. Direct `contains()` calls release anonymous owning arrays and
dictionaries after the lookup.
`values()` borrows managed entries. Dictionary `contains(key)` checks presence
even when the stored value is `nil`. These methods are available in direct
dot calls when the dictionary has no field with that method's name.

Array methods `sort(comparator)`, `contains(value)`, `reverse()`, `slice(start, length)`, and
`resize(size)` preserve the array's element type. See the language reference
for array lifetimes and bounds.

Numeric conversion targets are `number`, `byte`, `short`, `int` and `float`. They accept numeric values, booleans as 0 or 1, enum member integers and strings holding a complete optional-sign numeric literal. The target’s range and precision checks apply. `bool` accepts booleans, the numeric values 0 and 1, or the exact strings `"true"` and `"false"`. `string` formats scalar values as displayed by `print`, including an enum value’s integer.

## Math

`import math`

| Function | Behavior |
| --- | --- |
| `div(left, right)` | Divides exact signed 64-bit integers and truncates toward zero. Rejects zero and quotient overflow. |
| `clamp(value, minimum, maximum)` | Restricts a value to the inclusive interval. Preserves the representation of the selected argument. |
| `lerp(start, finish, amount)` | Interpolates at 0 through 1 and extrapolates outside that interval. |
| `move_toward(value, target, delta)` | Approaches the target by at most a nonnegative delta. |
| `wrap(value, minimum, maximum)` | Wraps into `[minimum, maximum)`. The interval width and offset must be finite. |
| `remap(value, from_minimum, from_maximum, to_minimum, to_maximum)` | Maps one interval to another with extrapolation. Requires a nonzero finite source width. |
| `snap(value, increment)` | Rounds to the nearest multiple of a positive increment, with ties away from zero. |
| `sin(angle)`, `cos(angle)`, `tan(angle)` | Take degrees. Tangent rejects odd multiples of 90 degrees. |
| `asin(value)`, `acos(value)`, `atan(value)`, `atan2(y, x)` | Return degrees. `asin` and `acos` accept `[-1, 1]`. |
| `min(left, right)`, `max(left, right)` | Compare numeric values exactly and return the selected original value. Equal arguments select the first. |
| `abs(value)`, `sign(value)` | Return the absolute value or the sign as −1, 0, or 1. The absolute value of the minimum signed integer raises an overflow error. |
| `floor(value)`, `ceil(value)`, `round(value)`, `trunc(value)` | Round down, up, to the nearest whole number with ties away from zero, or toward zero. Preserve integer arguments. |
| `sqrt(value)`, `pow(base, exponent)`, `exp(value)` | Compute square roots, powers, and the natural exponential. Invalid real domains and nonfinite results raise errors. |
| `log(value)`, `log2(value)`, `log10(value)` | Compute logarithms of positive inputs in bases e, 2, or 10. |
| `approximately(left, right, epsilon = 1e-9)` | Compare the absolute difference to the tolerance scaled by the greater of 1 and the operands' magnitudes. A zero tolerance uses exact float equality. |
| `deg_to_rad(angle)`, `rad_to_deg(angle)` | Convert between degrees and radians. |
| `lerp_angle(start, finish, amount)`, `move_toward_angle(value, target, delta)` | Follow the shortest arc in degrees. A half-turn follows the negative direction. The result remains relative to the starting angle and can lie outside `[0, 360)`. |

Operations that use binary64 require exact conversion of integer arguments and reject nonfinite results.
`math.PI`, `math.TAU` and `math.E` are binary64 constants.

```blit
import math
assert(math.div(-10, 4) == -2)
```

## Text

`import text`

`text.upper(value)` and `text.lower(value)` return Unicode uppercase and
lowercase strings using the root locale. Casing can change the number of code
points. Strings also support `value.equals(other, ignore_case = false)`.
With `ignore_case = true`, the comparison uses full Unicode case folding.
Case folding preserves distinctions between different normalization forms.

| Function | Behavior |
| --- | --- |
| `trim(value)` | Removes surrounding Unicode whitespace. |
| `split(value, separator)` | Splits on a nonempty string and returns an owned `array[string]`. Adjacent separators and separators at the ends produce empty entries. |
| `join(values, separator)` | Combines strings with a separator. An empty array produces an empty string. The call releases an anonymous owning input array. |
| `replace(value, search, replacement)` | Replaces all nonoverlapping occurrences of a nonempty search string. |
| `starts_with(value, prefix)`, `ends_with(value, suffix)` | Match an exact prefix or suffix. |
| `substring(value, start, length)` | Takes a range measured in Unicode code points. The start is zero-based. A zero-length substring may start at the end. |
| `repeat(value, count)` | Concatenates the value the requested number of times. A zero count returns an empty string. |
| `pad_left(value, length, padding = " ")`, `pad_right(value, length, padding = " ")` | Pad to a minimum length in code points. The padding string must be one code point. |

```blit
import text
assert(text.upper("Straße") == "STRASSE")
assert("Straße".equals("STRASSE", ignore_case = true))
```

See [the text example](../examples/text.bl).

## Geometry

`import geometry`

All queries return a boolean and include boundary contact. Segments are finite and include their endpoints. Polygon vertices are a sequence of at least three `vec2` points. Blit connects the last vertex to the first and uses an even-odd interior test. Circles require nonnegative radii. Tests use floating-point predicates.

| Query | Arguments |
| --- | --- |
| `point_in_rect` | `point, bounds` |
| `point_in_circle` | `point, center, radius` |
| `point_on_segment` | `point, start, finish` |
| `point_in_polygon` | `point, vertices` |
| `rects_intersect` | `a, b` rectangles |
| `circles_intersect` | `a, radius_a, b, radius_b` |
| `circle_intersects_rect` | `center, radius, bounds` |
| `segments_intersect` | `a, b, c, d` endpoints |
| `polygons_intersect` | `a, b` vertex arrays |

## Spatial indexing

`import spatial`

Use `spatial.create()` to create an owned index for game objects identified by
integer IDs. Each entry stores its rectangle. The game keeps its entity data
and chooses when to update indexed bounds. Free the index when finished.

| Function | Behavior |
| --- | --- |
| `spatial.insert(index, id : int, bounds : rect) -> bool` | Adds a rectangle under an unused ID. Returns false for an existing ID. |
| `spatial.update(index, id : int, bounds : rect) -> bool` | Changes the stored bounds. Returns false for an unknown ID. |
| `spatial.remove(index, id : int) -> bool` | Removes the entry. Returns false for an unknown ID. |
| `spatial.query(index, bounds : rect) -> array[int]` | Returns an owned packed array of matching IDs in ascending numeric order. Edge and corner contacts count. A zero-size rectangle queries a point. |

The index uses the standalone Box2D tree to find candidates and tests overlaps
with Blit's double-precision rectangle predicate. Use rectangle endpoints
between −100,000 and 100,000 in the SDK's single-precision configuration.
The width and height of an indexed box after outward conversion must also
be below 100,000. An index holds up to
1,048,576 entries. Free query results independently of the index.
[Runnable spatial query example](../examples/spatial_queries.bl)
[Box2D dynamic tree](https://box2d.org/documentation/group__tree.html)

## Grid

`import grid`

`grid.line(start, finish, output)` traces the segment between the centers of
two whole-number cells and returns an owned `array[vec2]`. Cells touched only
at a corner are included. Simultaneous steps visit the X neighbor, then the
Y neighbor, then the diagonal. Each cell appears once, and a zero-length
line returns its starting cell. The output is limited to 4,194,304 cells.
Pass an optional `output` array of `vec2` or `any` to replace its entries
and receive a borrow of the reused array.

| Function | Behavior |
| --- | --- |
| `cell_to_world(cell, cell_size)`, `world_to_cell(position, cell_size)` | Convert between world coordinates and whole cells. Cell-to-world returns the top-left position. World-to-cell floors both coordinates, including negatives. |
| `to_1d(cell, width)`, `to_2d(index, width)` | Convert to and from zero-based row-major indexing. Width must be a positive integer. |
| `neighbors(cell, connectivity = grid.connectivity.CARDINAL, output)` | Returns the four cardinal neighbors, or eight when given `grid.connectivity.ALL`. Starts with north, east, south and west. |
| `rectangle(cell, size, centered = true, output)` | Lists a rectangle in row-major order. Centered rectangles start at `cell - floor(size / 2)` component by component. An uncentered rectangle starts at `cell`. |
| `circle(cell, radius, output)`, `ring(cell, inner_radius, outer_radius, output)`, `ellipse(cell, radius, output)` | Return cells by inclusive center distance. Radii may be fractional. An ellipse with a zero radius on an axis occupies only the center coordinate on that axis. |
| `in_bounds(cell, size)`, `in_region(cell, origin, size)` | Test a region with inclusive starts and exclusive ends. Bounds start at `(0, 0)`. |
| `in_circle(cell, center, radius)`, `in_ring(cell, center, inner_radius, outer_radius)`, `in_ellipse(cell, center, radius)` | Test membership with the same rules as shape generation. |
| `clamp(cell, size)`, `wrap(cell, size)` | Bring coordinates into a grid of positive whole dimensions. Wrap repeats across both edges, including for negative coordinates. |
| `manhattan(a, b)`, `chebyshev(a, b)`, `euclidean(a, b)` | Measure the sum of axial distances, the larger axial distance, or straight-line distance. |
| `occupied_cells(bounds, cell_size, output)` | Lists cells overlapped by a world-space rectangle. Contacts solely along the right or bottom edge of the bounds are excluded. |

Generators use row-major order unless their operation specifies a traversal
order. Generators accept the same optional reusable array as `line`. Regions
that require scanning more than 4,194,304 candidate cells raise an error.
See [the grid query example](../examples/grid_queries.bl).

## Random

`import random`

| Function | Behavior |
| --- | --- |
| `seed(seed : int)` | Resets the stream. The VM's initial seed is zero. |
| `int(minimum : int, maximum : int)` | Draws uniformly from both bounds inclusive, including the full signed 64-bit range. |
| `float(minimum : float, maximum : float)` | Draws in `[minimum, maximum)`, or `[0, 1)` if both bounds are omitted. |
| `choose(collection : array)` | Returns a uniformly selected element. Returns nil for an empty array and borrows managed elements. |
| `shuffle(collection : array)` | Shuffles in place with Fisher–Yates. Record identities and ownership move with their entries. An active iterator on an array with two or more elements prevents shuffling. |
| `create(seed : int) -> random_generator` | Creates an independent stream. If the seed is omitted, consumes one word from the default stream to seed it. |

An independent generator exposes the same `seed`, `int`, `float`, `choose`, and `shuffle` methods. Call `free(generator)` when its owner finishes with it. The stream uses xoroshiro128++ with SplitMix64 seed expansion. Matching seeds and calls reproduce the integer stream. Integer range selection uses rejection sampling and unit floats use the upper 53 bits of a generated word. These generators are intended for gameplay and reproducible simulations. See the [third-party notices](../THIRD_PARTY.md).

## Noise

`import noise`

Each basis takes `x : float, y : float, seed : int`, with optional seed zero. Samples are stateless and independent of `random`. Each coordinate must be within `[-2^48, 2^48]`.

| Basis | Output |
| --- | --- |
| `perlin` | Square-lattice gradient noise with quintic interpolation, in `[-1, 1]`. |
| `simplex` | Triangular-lattice gradient noise in `[-1, 1]`. |
| `cellular` | Euclidean distance to the closest feature point, divided by `sqrt(2)`, in `[0, 1]`. Each grid cell contains one seeded point. |
| `value` | Interpolated square-lattice values in `[-1, 1]`. |

`fractal(x, y, kind = noise.kind.PERLIN, seed = 0, octaves = 4, lacunarity = 2, gain = 0.5)` samples the selected basis at successively higher frequencies and returns a weighted mean. Pass a `noise.kind` member such as `SIMPLEX`, `CELLULAR` or `VALUE` to change the basis. Frequency multiplies by `lacunarity` each octave and amplitude multiplies by `gain`. Octaves must be in `1..32`, lacunarity must be at least 1, and gain must be in `[0, 1]`. Coordinate limits apply to every octave with nonzero weight.

## Easing

`import easing`

`linear(amount)` and each `in_*`, `out_*`, and `in_out_*` curve take one numeric progress value and clamp it to `[0, 1]`. Available suffixes are `sine`, `quad`, `cubic`, `quart`, `quint`, `expo`, `circ`, `back`, `bounce`, and `elastic`. The endpoints are exact. `back` and `elastic` can overshoot the output interval.

## Paths

`import path`

| Function | Behavior |
| --- | --- |
| `normalize(path)` | Normalizes separators and dot segments. An empty relative path becomes `.`. |
| `join(base, tail)` | Joins and normalizes two paths. An absolute tail supplies the entire resulting path. |
| `basename(path)` | Returns the last component, or the entire root for a root path. |
| `dirname(path)` | Returns the parent, `.` for a single relative component, or the root when already there. |
| `extension(path)` | Returns the part after the last dot, excluding the dot. A single leading dot and a final dot yield an empty extension. |
| `is_absolute(path)` | Recognizes leading separators, rooted drives such as `C:/`, and UNC roots such as `//server/share`. |
| `resolve(path)` | Resolves a relative path against the project root, which can be set with `--root`. |

Path transformations are lexical. They operate on nonexisting paths and do not resolve symbolic links. Normalized separators are `/`. Relative paths retain leading `..` segments. Absolute roots absorb attempts to walk above them. Drive-relative forms such as `C:file` are invalid.

## Files and streams

`import fs`

Filesystem paths use `path.resolve` rules. Relative paths are rooted at the project directory. Absolute paths and parent segments can address files the host process has access to. I/O is synchronous.

| Function | Behavior |
| --- | --- |
| `read_text(path)` | Reads and validates UTF-8. Preserves line endings and embedded zero bytes. |
| `write_text(path, text)`, `append_text(path, text)` | Write UTF-8 bytes. Write replaces existing contents. Append preserves them. |
| `read_bytes(path)` | Returns an owned packed `array[byte]`. |
| `write_bytes(path, bytes)`, `append_bytes(path, bytes)` | Take a packed `array[byte]` and write the bytes unchanged. |
| `exists(path)` | Returns false for a missing path. |
| `info(path)` | Returns an owned dictionary with `kind`, `size` in bytes and `modified` in Unix seconds, or nil for a missing path. Kinds are `fs.kind.FILE`, `DIRECTORY` and `OTHER`. |
| `list(path)` | Returns an owned `array[string]` of names in UTF-8 byte order. |
| `mkdir(path, parents = false)` | Creates a directory. Pass `parents = true` to create missing parents. An existing directory is accepted. |
| `remove(path)` | Removes a file or empty directory. |
| `copy(from, to)` | Copies a regular file via a sibling temporary file and replaces the destination after the copy succeeds. |
| `move(from, to)` | Renames through the host filesystem and replaces an existing file where the host supports that rename. |
| `userdata(game_id)` | Creates and returns an absolute per-user data directory. IDs contain ASCII letters, digits, `_`, `-` and interior dots. |

`open(path, mode = fs.mode.READ) -> file` returns an owned binary-safe stream. Select a typed `file_mode` value from `fs.mode`.

| Mode | Reads | Writes | Existing file | Missing file |
| --- | --- | --- | --- | --- |
| `READ` | Yes | | Preserved | Error |
| `WRITE` | | Yes | Truncated | Created |
| `APPEND` | | At end | Preserved | Created |
| `READ_WRITE` | Yes | Yes | Preserved | Error |
| `WRITE_READ` | Yes | Yes | Truncated | Created |
| `APPEND_READ` | Yes | At end | Preserved | Created |

`read(file, size)` returns an owned packed byte array and can return fewer bytes at EOF. Omit size to read the rest of the stream. Individual reads are limited to 256 MiB. `write(file, bytes)` accepts a packed byte array and returns the number of bytes written. `seek(file, offset, origin = fs.origin.START)` moves by a signed byte offset from the start, current position or end. The other origins are `fs.origin.CURRENT` and `fs.origin.END`. `tell(file)` returns the current byte position. An `APPEND_READ` stream begins at offset zero. Writes in either append mode always go to EOF. `flush(file)` reports buffered write errors. `free(file)` closes the owner and invalidates borrows. A shallow collection copy can borrow its files. Deep copies reject owned open files.

On Linux, `userdata` uses `XDG_DATA_HOME` or `~/.local/share`. On macOS it uses `~/Library/Application Support`. On Windows it uses `LOCALAPPDATA`. File operations report errors through the normal Blit runtime error mechanism.

## Binary primitives

`import binary`

`create(size = 0)` returns an owned, zero-filled packed `array[byte]`. `read_*` and `write_*` work on any packed byte array, including one from `fs.read_bytes`. They use a zero-based byte offset and accept `binary.endian.LITTLE` or `binary.endian.BIG`. The default is little-endian.

| Suffixes | Representation |
| --- | --- |
| `u8`, `u16`, `u32`, `u64` | Unsigned integer. Values above Blit's signed 64-bit maximum cannot be stored as a Blit number. Use `i64` to carry all 64 bits. |
| `i8`, `i16`, `i32`, `i64` | Signed two's-complement integer. |
| `f32`, `f64` | Finite IEEE 754 floating-point value. Writing `f32` rounds to binary32. Both read functions return a Blit `float`. |

Reads return the numeric value. Writes mutate the requested bytes and return no value. Invalid offsets, out-of-range values and nonfinite float encodings raise errors. A rejected write leaves the buffer unchanged.

```blit
import binary
bytes := binary.create(4)
binary.write_u32(bytes, 0, 65536, endian = binary.endian.BIG)
assert(binary.read_u32(bytes, 0, binary.endian.BIG) == 65536)
free(bytes)
```

### Checked binary buffers

Use `binary.checked(size = 0)` to create an owned, zero-initialized buffer
with a fixed capacity in bytes. Checked writes register a field type at an
exact byte offset. Gaps are allowed. A checked read requires a field at its
start offset with the requested type and byte order. Overwrites require the
same width, type and byte order as the existing field. The constructor and
the file format limit decoded data to 64 MiB. A file's limit includes layout
metadata.

| Method | Behavior |
| --- | --- |
| `buffer.read_u16(offset, endian = binary.endian.LITTLE)`, `buffer.write_u16(offset, value, endian = binary.endian.LITTLE)` | Use the same `u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32`, `i64`, `f32` and `f64` primitives as raw buffers. Byte order is immaterial for one-byte fields. |
| `buffer.read_bytes(offset)`, `buffer.write_bytes(offset, bytes)` | Read an owned byte array or write a packed byte array. |
| `buffer.read_text(offset)`, `buffer.write_text(offset, text)` | Read or write UTF-8. Text and byte fields store a four-byte little-endian length prefix followed by their data, including zero-length values. |
| `buffer.size()`, `buffer.field(offset)` | Read the capacity or obtain an owned field descriptor for the field containing the offset. A gap returns nil. |
| `buffer.layout()` | Returns an owned array of field runs with `offset`, `size` in bytes per field, `count`, `type` and `endian`. Consecutive fields with the same size and type share a run when their byte order matches. |
| `buffer.matches_layout(other, offset = 0, other_offset = 0, length)` | Compares types, byte order, boundaries and gaps. Omit `length` to compare both remaining regions through their ends. A partial comparison accepts gaps and requires field boundaries at each edge of a typed region. |
| `buffer.raw()` | Returns an owned byte array containing the complete payload, including gaps and length prefixes. Editing the returned array leaves the checked buffer intact. |
| `buffer.save(path, compress = true, integrity = true)`, `binary.load_checked(path)` | Save atomically and load an owned buffer. Checked files store a versioned header, the layout and the payload. Zstandard is retained only when the complete stored file is smaller. The optional CRC checks the header and decoded body for corruption. |

Call `free(buffer)` when finished. A bound method borrows its receiver.
[Runnable checked binary example](../examples/checked_binary.bl)

### Native saves

`binary.encode(value, compress = false)` returns an owned packed byte array.
`binary.decode(bytes)` reads that representation. `binary.save(path, value,
compress = false)` writes it through a sibling temporary file and replaces the
destination after a successful write. `binary.load(path)` reads it. Free a
loaded collection when its owner finishes with it. With `compress = true`, the
writer retains Zstandard compression when the complete stored file is smaller.

The native save format begins with `BLITSAVE` and a little-endian version word.
Current SDKs write version 2 and read versions 1 and 2. Version 2 uses compact counts,
adaptive integer encodings and binary32 for decimals that round-trip exactly.
Typed boolean and numeric arrays can use packed representations.

Both versions preserve scalar numeric representations, UTF-8 strings, vectors,
rectangles, colors, enums, typed arrays, dictionaries and named dictionary
definitions. Version 2 also supports native `ninepatch` values and collections
that declare the type. Readers from earlier SDKs may reject those values.
Nominal identities use the defining module's project-relative
path and declaration name. A named dictionary loads against its current field
names, order and types, using the saved values in place of its defaults.

The save contains the root and its owned descendants. Borrowed references to
objects inside that tree preserve shared identity and cycles. A borrow outside
that tree raises an error. Functions and active native resources cannot appear
in a save. Loads check lengths, tags, collection and ownership references,
schemas and the size limit. Saves are limited to 64 MiB decoded, 262,144
collections, 1,048,576 collection entries, and 4,096 entries in any dictionary.
Unknown format versions and schemas are errors.

## JSON

`import json`

`parse(text)` accepts UTF-8 JSON text and returns the corresponding Blit value. `null` becomes nil, arrays become `array[any]`, and objects become `dict[string, any]`. Call `free` on the owner of a decoded collection. Booleans, signed 64-bit integers, finite binary64 decimal values, UTF-8 strings and paired Unicode escapes are supported. Duplicate names, unpaired surrogates and trailing data are errors. A parse error reports a zero-based byte position. [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259)

`encode(value)` emits compact JSON with object names in insertion order. It accepts a temporary array or dictionary. Dictionary keys must be strings. Named dictionaries encode as ordinary JSON objects. A repeated reference to the same collection encodes its contents at each occurrence. Cycles, functions and native resources raise an error. Both operations limit documents to 64 MiB, 128 levels of collections, 1,048,576 values and 4,096 members in one object.

## Compression

`import compress`

`encode(bytes, format = compress.format.ZSTD, level)` and `decode(bytes, format = compress.format.AUTO, limit = 268435456)` take packed byte arrays and return independently owned packed byte arrays. The input and output are capped at 256 MiB per call. Set `limit` to bound decompressed output more tightly.

| Format | Behavior |
| --- | --- |
| `compress.format.ZSTD` | Writes checksummed Zstandard frames. The default compression level is 3. Accepted levels range from -5 to the linked Zstandard library maximum. |
| `compress.format.GZIP` | Writes gzip streams. Compression levels run from 0 to 9 and default to 6. The decoder accepts concatenated gzip members. |
| `compress.format.ZIP` | Encodes a single file named `payload`. The decoder accepts ZIP buffers containing one unencrypted stored or DEFLATE file. Levels run from 0 to 9 and default to 6. |
| `compress.format.STORE` | Copies bytes without compression. Use an explicit format to decode. |

`compress.format.AUTO` is a decode option that identifies Zstandard, gzip and ZIP signatures. Invalid checksums, malformed frames and output beyond the selected limit raise errors. The codec dependencies and their notices are listed in [Third-party notices](../THIRD_PARTY.md).

## Asset archives

`import archive`

| Function | Behavior |
| --- | --- |
| `create(path, format = compress.format.ZSTD, level, key)` | Starts a staged archive. Use `compress.format.ZSTD`, `GZIP` or `STORE`. Omit `level` to use the codec's default. |
| `add(archive, name, bytes)` | Adds a packed byte array under a normalized relative path. |
| `add_file(archive, name, file)` | Adds bytes from the current position of an open file through EOF. The caller retains the source stream. |
| `finish(archive)` | Writes the index, replaces the destination, and opens the finalized archive for reading. Freeing a builder before finishing discards it. |
| `open(path, key)` | Opens and validates an existing archive. |
| `list(archive)` | Returns an owned `array[string]` of file names in UTF-8 byte order. |
| `info(archive, name)` | Returns an owned metadata dictionary for a file or directory, or nil when absent. Use an empty name for the archive root. |
| `read(archive, name, offset = 0, size)` | Reads an owned packed byte array starting at the given byte offset. Omit size to read through EOF within 256 MiB. |
| `stream(archive, name)` | Returns an owned, read-only `file` for `fs.read`, `fs.seek`, and `fs.tell`. The stream retains the archive until the stream closes. |

Entry paths use `/` and exclude empty segments, `.` and `..`. Each entry consists of independently compressed and checksummed 64 KiB chunks, so a range read touches only the chunks it needs. Version 1 uses a validated index at the end of the file. The archive can contain up to 16,384 entries and 1,048,576 chunks. Call `free` on archives, streams and returned collections when finished.

Pass a packed `array[byte]` containing exactly 32 bytes as `key` to create a protected archive. Opening it requires the same key. The directory and compressed chunks are encrypted and authenticated with XChaCha20-Poly1305. Authentication errors are reported before decompression of the affected data. [Monocypher authenticated encryption](https://monocypher.org/manual/aead)

### Virtual mounts

`archive.mount(archive, location, overlay = false)` mounts a finalized or opened archive and returns a numeric mount ID. `location` is a project-relative directory. `.` mounts at the project root. An isolated mount provides its own directory tree and hides host files within that directory. An overlay exposes its archive entries and falls through to lower layers for missing paths. More specific mount paths take precedence. At the same path, the newest overlay wins. An archived file also hides a lower directory at the same path.

`archive.unmount(id)` removes the mount. The virtual filesystem retains mounted archives independently of their original handles. Streams and nested archives already opened through a mount stay usable until they are closed. A VM supports up to 256 live mounts.

`fs.open`, `fs.read_text`, `fs.read_bytes`, `fs.exists`, `fs.info`, `fs.list`, `binary.load` and `archive.open` use the same virtual paths. `fs.list` merges visible child names in UTF-8 byte order. Archive entries and isolated namespaces are read-only. `fs.copy` can copy an archived file to a writable host path.

## Expansion packs

`import xpack`

| Function | Behavior |
| --- | --- |
| `xpack.inspect(path, key) -> dict` | Read an XPack's metadata through the VFS before mounting. Supply the 32-byte `key` when encrypted. |
| `xpack.mounted() -> array` | Return an owned snapshot of mounted pack metadata in mount order. |
| `xpack.mount(path, overlay = false, allow_scripts = false, key = omitted) -> int` | Mount an XPack from the VFS. Returns its mount ID. Checks the game identity and version, dependency versions, duplicate IDs, and mount conflicts. Supply `key` as an `array[byte]` of exactly 32 bytes for an encrypted pack. |
| `xpack.add_scene(mount, path, layer = 0, active = true, visible = true, input_enabled = true) -> scene_instance` | Add a compiled scene relative to the pack's script root. Script access requires `allow_scripts = true` at mount. The scene participates in the normal `scene` lifecycle and layer order. |
| `xpack.unmount(mount)` | Remove the asset mount and disable new scene loads from it. Remove dependent packs first. Use `scene.remove` for any active scenes you want to stop. |

An isolated mount shadows other files at its mount prefix. At a shared prefix,
an explicit overlay replaces matching assets and falls back to earlier mounts
for other paths. Overlay precedence follows the VFS rules in the archive
reference. Mounting at `.` requires `overlay = true`.

Metadata contains the pack's `id`, `name`, `version`, `author`,
`description`, target `game` and `game_version` range, `mount` path, and a
`dependencies` dictionary of package IDs to version ranges. `has_scripts`
reports the presence of a compiled program. Mounted snapshots also report
the `mount_id` and whether `scripts_allowed` was requested. Inspection
opens and validates the archive directory and manifest. Mounting checks the
running game, dependencies and conflicts before it exposes content to the VFS.

Unmounting a pack leaves files and resources you already opened usable. Existing
instances and callbacks keep their compiled code through VM shutdown. A scene
created by expansion code resolves `scene.add` paths within its pack. A later
mount of the same expansion receives a fresh code namespace and module state.
Remove a scene before unmounting if its later callbacks need to open new assets.

Code in an expansion uses the game's VM and has full access to its native
libraries. Enable scripts for packs you trust. See the [XPack build reference](publishing.md#build-an-expansion).

## Dates

`import date`

| Function | Behavior |
| --- | --- |
| `now(zone = "local")` | Reads the wall clock. |
| `from_timestamp(timestamp, zone = "utc")`, `timestamp(value)` | Convert between dates and signed Unix seconds. |
| `create(year, month, day, hour = 0, minute = 0, second = 0, zone = "utc")` | Constructs a Gregorian date and validates each component. |
| `parse(text, format = "YYYY-MM-DD", zone = "utc")` | Parses the supplied format. Unspecified calendar fields start at January 1, 1970 and unspecified time fields start at midnight. |
| `format(value, format = "YYYY-MM-DD")` | Formats a date using the supplied pattern. |
| `timezone(value, zone)` | Displays the same instant in a different time zone. |
| `add(value, seconds = 0, days = 0, months = 0, years = 0)` | Applies calendar month and year changes, clamps to the last day of a shorter month, then adds calendar days and elapsed seconds. |
| `diff(value, other)` | Returns `value` minus `other` in elapsed seconds. |
| `is_leap_year(year)`, `days_in_month(year, month)` | Query the Gregorian calendar. |

Dates are inline values, and equality compares instants. The readable properties are `year`, `month`, `day`, `hour`, `minute`, `second`, `offset_seconds` and `timestamp`. Formats recognize `YYYY`, `MM`, `MMMM`, `DD`, `HH`, `mm`, `ss` and `ZZ`. `MMMM` uses English month names. `ZZ` formats the signed offset and parses a signed offset or `Z`.

Use `utc`, `local` or a signed offset such as `+05:30` as a zone. UTC and fixed offsets support calendar years 1 through 9999. Local conversions use the host's time-zone rules and supported date range. A time repeated during a daylight-saving transition resolves to the earlier instant. A skipped time raises an error. Local calendar addition follows the same rules, and its elapsed duration can differ from 24 hours. Game time and virtual time do not change the wall clock.

## System

`import system`

| Function | Behavior |
| --- | --- |
| `platform()`, `architecture()` | Return typed identifiers. Platforms are `system.platform.LINUX`, `WINDOWS`, `MACOS`, `WEB`, and `UNKNOWN`. Architectures are `system.architecture.X64`, `ARM64`, `X86`, `ARM32`, `RISCV64`, `WASM32`, `WASM64`, and `UNKNOWN`. |
| `has_feature(tag)` | Tests a case-sensitive feature tag without allocating. Missing tags return `false`. |
| `features()` | Returns an owned string array with the OS tag first, followed by the build profile's custom tags. Changes to the returned array leave the active tags intact. |
| `cpu_count()` | Returns the number of logical processors reported by the host. |
| `memory()` | Returns an owned dictionary with `total` and `available` physical memory in bytes. |
| `language()` | Returns the preferred host language tag, or `und` when no language is selected. |
| `arguments()` | Returns an owned array of script arguments. Use `blit entry.bl -- argument ...`. |
| `start_instance(arguments)` | Starts one managed child instance of the same source entry or packaged game on a real clock. Pass an array of up to 64 strings. Arguments are passed directly, not through a shell. |
| `instance_status()` | Returns the child exit status once and clears its slot, or nil when there is no completed child. |
| `stop_instance()` | Stops and releases the managed child. The parent also stops it when its VM shuts down. |
| `battery()` | Returns an owned dictionary containing `percent` and `charging`, or nil when the host has no readable battery. |
| `get_clipboard()`, `set_clipboard(text)` | Read and write Unicode text through the desktop session. A Linux Wayland or X11 window uses SDL's clipboard. Without a window, Linux uses `wl-clipboard` or `xclip`. |
| `open_url(url)`, `open_folder(path)` | Send an absolute URL or an existing host directory to the desktop handler. |
| `exit(code = 0)` | Ends execution, runs pending defers, and returns a process status in `0..255`. A cleanup error yields a failure status. |

Desktop operations report errors when a required service is unavailable.

Configure feature tags in the game's publishing profile.
[Publishing profiles](publishing.md#publishing-profiles)

### Native dialogs

| Function | Result |
| --- | --- |
| `await system.open_file(title = "Open file", location = "", filter = "", pattern = "*")` | Selected host path or nil on cancellation. |
| `await system.save_file(title = "Save file", location = "", filter = "", pattern = "*")` | Chosen destination path or nil on cancellation. Selecting a path leaves the filesystem untouched. |
| `await system.choose_folder(title = "Choose folder", location = "")` | Selected host directory or nil on cancellation. |
| `await system.message(message, title = "Message")` | True when acknowledged, or nil if the desktop reports a dismissal. |
| `await system.confirm(message, title = "Confirm")` | True for Yes, false for No, and nil for Cancel. |

Dialogs suspend the calling coroutine and keep other work running on real
time, even when scaled game time is paused. A separate native dialog host
handles the desktop interaction, so dialogs can open without a Blit window
or GPU device. Exiting the program cancels pending dialog hosts. Dialogs
require a desktop service and a real clock. A missing service raises an error.

Give a nonempty filter label to enable filtering. Patterns contain
semicolon-delimited extensions such as `"png;jpg"`, or `"*"` for all files.
Location is a host path. For file dialogs, a trailing directory separator
selects a starting directory. For folder dialogs, location identifies the
starting directory. The desktop controls which options it honors.
[SDL native file dialogs](https://wiki.libsdl.org/SDL3/SDL_ShowFileDialogWithProperties)

## Tests

`import test`

`test.run(name, callback)` registers a Blit function with no parameters or result. Run it with `blit test`. A directory is searched recursively for `*.test.bl` files. You can also select an individual `.bl` file. `--filter TEXT` selects a substring of the test name, and `--root PROJECT` sets the import root.

Discovery runs module setup without invoking test callbacks. Each selected test gets a fresh VM and reruns module setup. The scheduler uses virtual time and the default random stream starts at seed zero. A thrown error, a failed assertion or an unreleased allocation fails the test. The runner reports source diagnostics, measured monotonic duration and allocation leaks, and continues with other cases. `--json` writes test results and captured output as JSON for CI.

```blit
import test

test.run("integer arithmetic", fn() -> void
    assert(17 % 5 == 2)
end)
```

## Time

`import time`

`await time.wait(seconds, unscaled = false)` suspends for the supplied nonnegative duration on the scaled game clock. Pass `unscaled = true` to use the monotonic scheduler clock. A zero wait yields even while the game clock is paused. `await time.frame` or `await time.frame()` waits one unscaled headless frame, about 1/60 second. Both operations return no value.

`elapsed()` and `unscaled_elapsed()` return seconds since VM startup. `delta()` and `unscaled_delta()` return the seconds advanced during the latest scheduler turn. `ticks()` counts those turns, and `fps()` returns the reciprocal of the most recent positive unscaled delta. All three frame measurements start at zero. `set_scale(scale)` changes the rate of the scaled clock, including pending scaled waits. `scale()` returns that rate. A rate of zero pauses the scaled clock. The headless scheduler reports an error when pending work has no reachable deadline or signal source.

`timer(seconds, repeat = false, unscaled = false)` creates an owned, stopped timer. `start(timer, seconds)` starts or restarts a timer and can replace its duration. `stop(timer)` cancels the current wait. `repeat(timer, enabled)` changes whether the next completion restarts the timer. A repeating timer needs a positive duration.

Timers expose `duration`, `running`, `repeat`, `unscaled`, and the borrowed `finished` signal. Await the signal or connect a function to it. Repeating timers deliver at most one completion per scheduler turn and skip missed intervals. A headless program can keep the scheduler running by awaiting a timer. Call `free(timer)` to release it and invalidate its completion signal.
