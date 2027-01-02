# Blit library reference

## Resource conventions

Loading a sprite gives your game a handle to the image. That handle is
how you draw, inspect or edit the image later. The label on a constructor
often tells you what it does. `create` usually allocates, `load` reads an
asset, and `open` begins using a file, archive or connection. Some
constructors are named for what they make, such as `physics.world`,
`pathfinding.grid` and `animation.instance`. ENet uses the two roles
`net.server` and `net.client`.

A creator usually gives the caller an owned handle. A query can have a
different contract. For example, a physics cast gives you an owned
dictionary describing the hit. The body in that dictionary is a borrow.
Freeing the result releases the dictionary while the body continues
to live in its world. For an inspection call such as `fs.info` or
`net.stats`, you own the snapshot. Methods that operate on a resource
generally take the resource as their first argument.

A room's actors can borrow images from a shared module. Putting the
image borrow in an actor dictionary keeps the same owner, so freeing
an actor leaves the module's image live. If the room puts an owned
image in the dictionary, the dictionary can take over responsibility
for it. A named dictionary's `exit()` runs while its owned resources
are still available. Release shared handles in the module’s zero-argument
`exit()` after its dependents finish.
Independent loads get their own handles even when the asset cache
shares data under those handles.

Treat a miss as part of the API. `fs.info` can return `nil` when a file
is absent, and `physics.raycast` can return `nil` when a ray crosses only
empty space. A move request such as `window.set_monitor` returns a
boolean to tell you whether it took effect. A bad argument or expired
handle raises an error that code can handle with `try` and `catch`.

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
| `draw.rounded_rect(bounds : rect, color : color, radius : float, filled = true, thickness = 1) -> void` | Draws rounded corners with an optional inward outline. |
| `draw.triangle(a : vec2, b : vec2, c : vec2, color : color, filled = true, thickness = 1) -> void` | Draws a filled triangle or an inward outline. Collinear points have no area. |
| `draw.polygon(points : array[vec2], color : color, filled = true, thickness = 1) -> void` | Draws a filled or outlined simple polygon. The closing edge is implicit. |
| `draw.circle(center : vec2, radius : float, color : color, filled = true, thickness = 1) -> void` | Draws a filled circle or an inward outline. Zero radius has no area. |
| `draw.blit(source, position : vec2 or rect, region : rect, scale = vec2(1, 1), rotation = 0, origin = vec2(0, 0), tint = #ffffffff) -> void` | Draws an image, canvas or the current frame of an animation instance. Pass a position for the source's natural size or a destination rectangle to size it directly. Omit `region` to sample the entire source. The active drawing target selects nearest or linear sampling. |
| `draw.target(target) -> void` | Selects a canvas as the drawing target. Pass nil to draw to the logical window surface. |

The radius for `draw.rounded_rect` is nonnegative and clamps to half
the shorter side. A zero radius draws the same shape as `draw.rect`.
An outline stays inside the bounds. It fills the rounded rectangle once
its thickness reaches half the shorter side.

For `draw.circle`, camera zoom and the pixel density of the current target
together determine magnification. Filled circles and outlines use more
vertices when magnified and keep their original detail when reduced.
The limit is 512 straight segments, so very large circles can still show
flat edges. The outline extends inward and fills the disk if its thickness
reaches the radius.

For `draw.blit`, a destination rectangle maps the selected source region
to the rectangle's width and height before applying explicit `scale`.
Without an origin or rotation, its `x` and `y` are the top-left position
and either zero dimension produces no draw. The `origin` is measured in
source pixels relative to the region, or in logical units for a canvas.
That pivot maps to the destination position and is also the center of
clockwise `rotation`. Negative explicit scale mirrors around the pivot.

Give `draw.polygon` 3 through 128 vertices in clockwise or counterclockwise
order. A repeated closing point or extra points along a straight edge are
fine. The call reads the vertex array and leaves its ownership with the caller.

The outline follows the center of each edge. It uses miters and bevels at
sharp or crowded corners, and can overlap where edges run close together.
Points must be finite and within ±1 billion logical pixels. The contour
must have area and cannot contain holes, multiple contours, folded edges or
repeated interior vertices. Nonadjacent edges must neither touch nor cross.
An invalid outline raises a runtime error before any drawing takes place.

Coordinates, radii and stroke widths use logical pixels. On a 320×180
logical surface backed by 1280×720 drawable pixels, a shift of 0.25 logical
pixels moves one physical pixel. Canvases follow window density by default.
Line width and outline thickness must be positive.

Primitives composite in call order with source-over blending. Pass colors
as straight RGBA. The GPU blends premultiplied color, so reading back a
very transparent pixel as straight bytes can round its channels. A sprite
uploads on its first draw and again after pixel edits. An earlier queued
draw keeps the pixels it used, and linear filtering stays within the
chosen source region.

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
explicitly sets another filter. The window uses this policy when sampling
images, animations or canvases. Offscreen targets inherit the same policy
unless their filter is explicitly selected. Pointer conversion and viewport
bounds depend on geometry.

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

Create a transparent render target with
`canvas.create(width : int, height : int, resolution = canvas.resolution.WINDOW_DENSITY, filter) -> canvas`.

| Function | Behavior |
| --- | --- |
| `canvas.size(canvas) -> vec2` | Returns the declared logical width and height. |
| `canvas.pixel_size(canvas) -> vec2` | Returns the current backing width and height in raster pixels. |
| `canvas.resize(canvas, width : int, height : int) -> void` | Changes the declared size and clears the resized surface and its clips. |
| `canvas.set_filter(canvas, filter) -> void` | Selects `window.filter.NEAREST` or `window.filter.LINEAR`. Omit the filter to inherit the window setting again. |
| `canvas.to_image(canvas) -> image` | Synchronizes queued drawing and returns an owned straight RGBA image at backing resolution. |

A canvas has drawing coordinates and an underlying raster. With
`canvas.resolution.WINDOW_DENSITY`, a 320 by 180 canvas at four times
drawable density has 1280 by 720 backing pixels. Camera positions and
composition still use the original 320 by 180 coordinate space. Blit
follows the window's density on each axis and rounds the backing size
to whole pixels. When density changes, it preserves the image and
rasterizes the clips again.

A canvas created before a window starts at 1× and picks up the
window's density when it opens. It keeps its last density if the window
closes. Choose `canvas.resolution.FIXED` when the declared size also needs
to be the exact raster size, such as a pixel test or a texture export.

A canvas with no filter of its own follows the window setting. Set a
filter independently at creation or with `canvas.set_filter`. The
surface receiving a draw controls the ordinary sampling, including when
it samples a completed canvas. Effects that work in source pixels,
scalable fonts and displacement maps use their own sampling requirements.

A typical composition switches to the canvas with `draw.target(canvas)`,
draws one layer and returns to the window with `draw.target(nil)` before
drawing the canvas. A canvas can work without an open window if a GPU
renderer is available. You own it, and freeing the active canvas also
restores the window target.

A window screenshot samples the raster at the centers of logical
viewport pixels. A thin line can land on different sides of those
sample points at different densities. For an exact pixel grid, read
a fixed-size canvas with `canvas.to_image()`. Parts of an extremely
cropped window viewport outside the retained raster read as transparent.
Save an owned screenshot with `image.save(snapshot, "screenshot.png")`
and free it afterward. `system.notify(until_focused = false) -> void`
requests window attention where supported.

## Cameras

`import camera`

`camera.create(position = vec2(0, 0), zoom = 1, rotation = 0, offset =
vec2(0, 0), pixel_snap = false, smoothing = 0) -> camera` creates an owned
camera. Use `draw.camera(camera)` to select it for subsequent drawing.
The selection borrows the camera and stays active across `draw.target`
changes. Call `draw.camera(nil)` before compositing a world canvas in logical
screen coordinates. Freeing the camera restores screen-space drawing on the
next draw call.

With pixel snapping off, drawing and coordinate conversions subtract the
bounded camera focus before rotation and zoom. The inverse adds the focus
back last. This keeps small screen offsets visible far from the world origin.
Pixels on sampling boundaries can differ from earlier versions. Precision
lost in the original world coordinates cannot be recovered.

| Function | Behavior |
| --- | --- |
| `camera.position(camera) -> vec2`, `camera.offset(camera) -> vec2`, `camera.zoom(camera) -> float`, `camera.rotation(camera) -> float` | Query the smoothed world focus, screen offset, zoom and rotation in degrees. |
| `camera.set_position(camera, position : vec2) -> void`, `camera.set_offset(camera, offset : vec2) -> void` | Set the camera focus immediately or move its center by logical screen pixels. |
| `camera.set_zoom(camera, zoom : float) -> void`, `camera.set_rotation(camera, degrees : float) -> void` | Set world scale or camera rotation. Positive rotation rotates the view counterclockwise. |
| `camera.set_bounds(camera, bounds, size : vec2) -> void` | Constrains the centered, rotated view to a world rectangle before applying screen offset and shake. A view larger than the bounds is centered on that axis. Pass nil or omit the bounds to clear them. The optional size sets the logical view dimensions used for follow. |
| `camera.bounds(camera)` | Returns the configured world rectangle or nil when the camera has no bounds. |
| `camera.visible_bounds(camera, size : vec2) -> rect` | Returns the axis-aligned rectangle enclosing the four visible world corners. Omit `size` to use the current drawing target. Includes zoom, rotation, offset, shake and pixel snapping. |
| `camera.set_pixel_snap(camera, enabled : bool) -> void` | Rounds the final screen translation to the nearest logical pixel. Exact half ties go right or down, so −0.5 becomes 0 and 0.5 becomes 1. |
| `camera.set_smoothing(camera, rate : float) -> void`, `camera.follow(camera, position : vec2, deadzone : vec2) -> void` | Set the exponential follow rate in inverse seconds and update the desired world focus. A rate of zero moves immediately. |
| `camera.shake(camera, strength : float, seconds : float, frequency = 18) -> void` | Starts a decaying shake in logical pixels with frequency in cycles per second. |
| `camera.update(camera, seconds : float) -> void` | Advances follow and shake in a manual loop. The automatic loop advances all live cameras by scaled frame time before update. |
| `camera.world_to_screen(camera, position : vec2, size : vec2) -> vec2`, `camera.screen_to_world(camera, position : vec2, size : vec2) -> vec2` | Convert between world and logical screen coordinates. Omit the size to use the current drawing target. |
| `camera.mouse(camera) -> vec2` | Converts the native mouse position through the logical window viewport and the given camera to world coordinates. |

Call `camera.follow` with the player's world position each time it moves.
The optional `deadzone` gives the full width and height of a rectangle
centered on the current focus, in logical screen pixels. Each dimension
must be between zero and 1,000,000,000. Omit it or pass `vec2.ZERO` to
track the point directly. A zero on just one axis tracks that axis directly.

Blit uses the current zoom and rotation before applying offset, shake or
pixel snapping. Each call sets the nearest focus that puts the point
inside the rectangle. Returning inside cancels any remaining pan.
Blit stores the resulting target. Call again after changing zoom or
rotation. Smoothing and map bounds can keep the player outside the
rectangle. Choose a zone smaller than the view and allow room for the sprite.

For split screens, pass `size = canvas.size(pane)` with the world rectangle.
The camera copies the dimensions and uses them to constrain its position
during setters, automatic updates and manual updates. Both components must
be positive and at most 1,000,000,000. Supplying a size requires a rectangle.
Call `set_bounds` again after a resize. Omit the size to resume using the
active target when updating.

Drawing still uses the destination's own size. Coordinate conversions and
`visible_bounds` use their explicit size or the active target. With smoothing
off, each destination can constrain the original target independently.
Pass the pane size to conversions made while a different target is active.

A bounded camera first clamps its desired focus to the area the view can
show. It then applies the same frame-rate-independent smooth follow used
for an unbounded camera. A change to the view size, zoom or map bounds
projects the stored focus into the new allowed area. Offset, shake and
pixel snapping affect the rendered view after this constraint.

The transform depends on the current logical destination size. The same
camera can draw into two differently sized targets. For a conversion with
no active target, pass an explicit size.

Zoom ranges from 0.000001 through 1,000,000. Smoothing, shake strength and
shake duration range from 0 through 1,000,000. Shake frequency must be
positive and can be at most 1,000.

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
| `font.load(path : string, index = 0) -> font` | Loads an OpenType, TrueType, FreeType-supported bitmap face or `.texturefont` resource. The zero-based index selects a face from a collection and must be zero for a texture font. Decode errors identify the failed file. |
| `font.create(path : string, chars : string, spacing = 1, line_spacing = 2) -> font` | Loads an image sheet as a texture font. Decode errors identify the sheet. Negative spacing and line spacing tighten glyph and line placement, with advances of at least one source pixel. |
| `font.from_image(image : image, chars : string, spacing = 1, line_spacing = 2) -> font` | Builds a texture font from an existing image. Both spacing values may be negative, within -1024..1024 source pixels. |
| `font.texture_cells(image : image) -> array` | Returns the detected glyph rectangles in separator-sheet order using the same validation as the texture font loader. |
| `font.copy(font) -> font` | Returns an independent font handle with the same fallbacks. |
| `font.add_fallback(font, fallback) -> void` | Appends a fallback face. The font retains that face. A font can hold up to eight fallbacks. |
| `font.has_glyph(font, character : string) -> bool` | Checks the primary face and its fallbacks for one Unicode scalar. |
| `font.metrics(font, size = 0) -> dict` | Returns the primary face's `ascent`, `descent` and `line_height` in an owned dictionary. Size zero uses the face's default measurement size. |
| `font.measure(text, bounds : vec2 or rect, font = nil, size = 0, align = font.align.TOP_LEFT, spacing = 0, line_spacing = 0, direction = font.direction.AUTO) -> vec2` | Returns the longest laid-out line width and the full text block height in logical pixels. Measurement needs no window or GPU. |

`draw.text(text, bounds : vec2 or rect, color = #ffffffff, font = nil, size = 0,
align = font.align.TOP_LEFT, spacing = 0, line_spacing = 0, direction = font.direction.AUTO, outline = 0,
outline_color = #000000ff, shadow = vec2(0, 0), shadow_color = #0000009f,
visible, sdf = false)` draws using the same layout as `font.measure`.

| Vertical placement | Left | Center | Right |
| --- | --- | --- | --- |
| Top | `TOP_LEFT` | `TOP_CENTER` | `TOP_RIGHT` |
| Center | `CENTER_LEFT` | `CENTER` | `CENTER_RIGHT` |
| Bottom | `BOTTOM_LEFT` | `BOTTOM_CENTER` | `BOTTOM_RIGHT` |

With a `rect`, the width sets where text wraps. Each line aligns
horizontally and the whole block aligns vertically. With a `vec2`,
explicit line breaks still apply and the supplied point anchors the
chosen alignment. For example, `TOP_RIGHT` puts the right edge of every
line at the point's x coordinate and the top of the block at its y
coordinate. `CENTER` centers each line and puts the vertical center of
the block at the point.

For color emoji, add a font with embedded PNG glyphs as a fallback.
For joined emoji, skin tones and emoji presentation selectors, Blit
looks for one color face that covers the sequence. The face must also
support the full combination for it to form a single glyph. Plain symbols
use the usual font order. White text preserves the original colors.
Other text colors tint them. For fixed-size color fonts, Blit scales the
embedded bitmap and its position relative to the baseline together.
The primary face still sets the line height.

Use the measured size to decide whether a label fits before you choose
where to draw it. Spacing between characters and lines contributes to
that size. Outlines, shadows and unused space inside the rectangle do
not. If measured height exceeds the rectangle, top-aligned text extends
downward, bottom-aligned text extends upward, and centered text
extends on both sides. Use `blit.push_rect` and `blit.pop_clip` if the
panel must hide that overflow. Its width and height must be nonnegative.

A character the player sees can contain more than one Unicode code
point, such as a letter and a combining accent. Blit keeps that
grapheme on the same line even across different fonts. One grapheme can
be wider than a narrow panel, so check the measured width as well.
Kerning and joining forms apply separately to each line. A ligature
can separate if the text wraps between its letters.

For paragraph direction use `font.direction.AUTO`, `font.direction.LTR` or
`font.direction.RTL`. Size zero uses 16 pixels for scalable faces and the
native cell height for texture fonts. The font size is independent of the
available area. Wrapping and spacing use logical pixels. `sdf` uses FreeType
signed distance fields for scalable glyphs.

Texture font outlines use hard pixel edges with nearest filtering and
smooth coverage with linear filtering. Scalable font outlines remain
smooth. Shadows on texture fonts and color glyphs use the RGB channels
of `shadow_color`. The alpha of each glyph pixel multiplies the shadow
alpha. Texture font shadows follow the destination's sampling filter.

A paragraph can be one string, or a list mixing strings with dictionaries
that have `text` and an optional `color`. HarfBuzz shapes each font and
script run, and SheenBidi orders the directional runs. Measurement and
drawing use the same line breaks and source positions.

When dialogue appears a little at a time, give the draw call the entire
paragraph and a nonnegative `visible` count. The count follows Unicode
code points in source order, across all colors and fonts. A grapheme
appears only once its last code point is reached, and ligatures appear
together. The whole paragraph determines alignment and wrapping even
when most of it is still hidden, so the lines stay in place as it appears.
Omit `visible` to show all the text.

Each hard break starts a new line and consumes one reveal step. Blit
recognizes LF, CR, CRLF and the Unicode line and paragraph separators
(U+2028 and U+2029). Blit 0.4 also recognizes U+001C through U+001E and
U+0085 (next line). Earlier versions could draw these four characters
inline or fail to lay out the line. Consecutive breaks preserve empty lines.

For an unscaled, axis-aligned glyph with nearest sampling, a position exactly
halfway between raster pixels rounds to the higher coordinate. This keeps
each row and column intact without changing the measured advance.

For a bottom-aligned texture font, Blit 0.4 positions lines upward from
the bottom of the rectangle or the supplied point. A trailing break
leaves an empty row there. Fractional spacing is preserved until drawing.
Earlier versions could move a line by one pixel near a rounding boundary
when the text wrapped or the number of lines changed.

For a texture font, the exact RGBA value of pixel `(0, 0)` defines the
separator. Use it for the entire outside border. At load time, Blit uses a
scanline flood fill to find groups of non-separator pixels connected by
shared edges. Each group must fill a rectangle. The cells can have different
widths, heights and positions. Corners may touch because the pixels share
no edge.

Fill padding and gaps between strokes with an RGBA value that differs from
the separator. Transparent pixels can fill part or all of a cell. For example,
an opaque magenta separator and a transparent magenta blank glyph differ in
alpha and are treated separately.

Supply one unique printable Unicode scalar per cell. Blit assigns characters
from top to bottom through groups of consecutive occupied rows. Within each
group, cells with a full separator column between their horizontal extents
keep left-to-right order, even when the left cell starts lower. If any
extents overlap or touch, Blit sorts that group by each cell's top edge, then
its left edge. The tallest group sets the native font size. Each glyph keeps
its vertical offset within its group and uses nearest-neighbor sampling when
scaled.

In this sheet, `.` is the separator and the cells map to `ABC`. The tall cell
can span the rows of both shorter cells.

```text
........
.AA.BBB.
.AA.BBB.
.AA.....
.AA.CCC.
.AA.CCC.
........
```

Include U+0020 in the string and its corresponding cell in the sheet to give
space an advance. A space paints no pixels and advances by its authored cell
width plus the same `spacing` as the other glyphs. Its cell can be empty with
an opaque background or fully transparent. A font without a space cell can
use a fallback font for spaces. With no matching fallback, an absent space
has zero intrinsic advance. Every cell counts toward the character order.
Loading fails for a broken outside border, an empty sheet, a connected region
with a hole or a nonrectangular outline, or a mismatched character count.
Edge-adjacent areas without a separator form one cell if their union is a
rectangle.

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

Use the standalone [Texture Font Editor](fontedit.md) to create a reusable texture font resource.
Texture-font glyphs are drawn at whole-pixel positions to keep nearest-filtered
glyphs crisp when alignment places text between pixels. This affects drawing
only. Font size, measurement and alignment still use logical coordinates.

A `.texturefont` resource is a UTF-8 JSON object containing a PNG source path relative
to the definition, the complete `characters` string, `spacing` and `line_spacing`.
Load it with `font.load`. Publishing includes the referenced PNG automatically.

## Clips and masks

`import blit`

Each render target has its own clip stack. Drawing uses the combined coverage
of the stack. Geometry uses target-local logical coordinates and stays fixed
when the camera moves. Clearing a target clears every pixel and preserves the
stack. Drawable density changes re-rasterize the logical clips. An explicit canvas size change resets its clip stack.

| Function | Behavior |
| --- | --- |
| `blit.push_rect(bounds, feather = 0, subtract = false)` | Intersects the active clip with a rectangle. |
| `blit.push_circle(center, radius, feather = 0, subtract = false)` | Intersects with a circle. |
| `blit.push_polygon(points, feather = 0, subtract = false)` | Intersects with a polygon of 3 through 512 `vec2` points. The even-odd fill rule supports concave polygons. The clip snapshots the points. Blit releases a temporary array after the call. You can change or free a named array immediately. |
| `blit.push_mask(source, position, scale = vec2(1, 1), rotation = 0, mode = blit.mask_mode.ALPHA, opacity = 1, key = #ffffffff, subtract = false)` | Intersects with a snapshot of an image or canvas. Position anchors the source's top-left corner and rotation turns clockwise in degrees around that anchor. Scale can reflect either axis. |
| `blit.pop_clip()` | Removes the top layer and restores the previous coverage. An empty stack raises an error. |
| `blit.clear_clips()` | Removes all layers from the active target. |

Positive feather widths soften geometry on both sides of the boundary, in
logical pixels. Set `subtract` to remove the specified coverage from the
previous layer. Use `blit.mask_mode.ALPHA` for fractional alpha,
`blit.mask_mode.INVERSE` for one minus alpha, `blit.mask_mode.STENCIL` for an
alpha threshold of 0.5, and `blit.mask_mode.COLOR` for exact RGBA matches to
`key`. Color masks sample the nearest pixel. Other modes
sample using the active target filter. Set opacity to a value from zero through
one to scale coverage. Canvas snapshots include all drawing submitted before
the push. Both kinds of snapshot survive changes to or release of the source.

For a panel with nested clips, push its enclosing rectangle first.
Blit uses the overlapping bounds to reduce mask calculations and uploads.
For a feathered rectangle, Blit calculates the soft edges separately. The
solid center keeps the parent clip’s opacity, even under another soft edge.
A subtractive clip on its own can cover the whole target. Inside a spotlight
it only needs to affect the spotlight. The GPU texture still has the target's
dimensions, and a mask source still needs its own snapshot.

## Palette operations

`import blit`

| Function | Behavior |
| --- | --- |
| `blit.palette(image, limit = 256) -> array[color]` | Extracts unique RGBA colors in first-seen row order. The limit may be 1 through 65,536. An image exceeding the limit raises an error. |
| `blit.palette_replace(image, from, to, preserve_alpha = false) -> image` | Returns a new image with one color replaced. By default all four channels must match. |
| `blit.palette_swap(image, from, to, preserve_alpha = false) -> image` | Performs simultaneous, index-paired substitutions from two equal-length color arrays. Each source color must be unique. |
| `blit.palette_cycle(image, colors, steps = 1) -> image` | Shifts each named color through the array with wraparound. Positive steps move toward later entries. Negative steps move toward earlier entries. |
| `blit.palette_lerp(first, second, amount) -> array[color]` | Interpolates corresponding straight RGBA components. Both palettes must have the same length. Amount ranges from zero through one. |
| `blit.quantize(image, palette, dither = false) -> image` | Maps pixels to the nearest palette entries by premultiplied RGBA distance. Give an explicit color array or an integer maximum to build a palette from a weighted median cut. Optional 4×4 ordered dithering perturbs RGB before matching. |

For `palette_replace` and `palette_swap`, set `preserve_alpha = true` to
recolor antialiased edges. Both palette colors contribute only RGB.
Blit matches those three channels exactly and keeps the original pixel's
alpha. Fully transparent pixels keep their hidden RGB too. Source colors
with the same RGB are duplicates in this mode, even if their alpha differs.
With the default `false`, matches include alpha and the replacement changes
all four channels. `image.replace_color` and `palette_cycle` always match RGBA.

Transform palettes contain 1 through 256 colors. Each transform returns an
owned result. With an integer limit, quantization preserves exact input colors
when they already fit. Explicit palette ties select the earliest entry.

`palette_swap`, `palette_cycle`, `palette_lerp` and `quantize` read the color
arrays during the call. You can pass an inline list or a freshly returned
palette directly. Blit releases these temporary arrays after use. Named
palettes stay with their owners, and borrowed palettes remain borrowed.
Free each result when you finish with it. Reuse a recolored sprite sheet
across frames when its colors stay the same.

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
on the GPU to sample the destination in order. In 0.4, overlapping color
blends on Direct3D 12 retain contributions previously lost along odd
pixel boundaries of a clip. [Compositing and Blending](https://www.w3.org/TR/compositing-1/#blending)

## Texture mapping

These `blit` functions draw on the active target with its camera, clip and
blend mode. Sources can be images, canvases or animation instances. An
instance supplies its current frame, including when used as a displacement
map or lightmap. The destination selects the texture filter. An active drawing target
cannot also be a source. Source slices keep their own sampling boundaries.
Repeating regions can sample an existing unrotated atlas placement. Mapping operations that require a dedicated source texture use one automatically.

Nearest filtering selects the pixel inside the current frame before
applying the sheet or atlas offset. Identical frames keep the same
appearance as an animation advances. At an exact pixel boundary, Blit
0.4 can pick a different neighbor than earlier builds, including in
`draw.blit` and `blit.normal`. Fractional positions and scales still
move the quad continuously. Linear filtering is unchanged.

Blit packs small sprites and slices into shared textures called atlases.
Both sampling modes share the same atlas placement. If a slice fits inside a region already in the atlas, Blit can use
that region too. Each draw samples only the pixels you asked for.

Large images and images you edit often get their own textures. Blit adds
atlas pages as needed, up to the device’s texture limits. When you free a
sprite, Blit waits for the GPU to finish any draws that use it. It then
reclaims space in small batches.

| Function | Behavior |
| --- | --- |
| `blit.gradient(bounds, first, second, start = vec2(0, 0), finish = vec2(1, 0))` | Draws a linear gradient between two RGBA colors. Endpoints use normalized positions in the rectangle. |
| `blit.repeat(source, bounds, scale = vec2(1, 1), offset = vec2(0, 0))` | Tiles the source at its original size multiplied by scale. Any finite offset wraps in image pixels or logical canvas units. Each scale component must have an absolute value from 0.000001 through 1000000. Linear filtering wraps at tile seams. |
| `blit.ninepatch(source, bounds, left, top, right, bottom)` | Stretches the center and edges around fixed borders measured in source pixels. Borders shrink proportionally when the destination is too small. |
| `blit.patch(source, patch, bounds, tint = #ffffffff, origin = vec2(0, 0), rotation = 0)` | Draws a `ninepatch`. Origin is in destination pixels and rotation is in clockwise degrees. Eligible images and animation frames use the sprite atlas. |
| `blit.wave(source, bounds, amplitude = vec2(0, 2), wavelength = 32, phase = 0)` | Offsets source pixels along each axis with a sine wave of the opposite destination axis. Amplitude uses source pixels, wavelength uses destination pixels and phase uses turns. |
| `blit.ripple(source, bounds, center, radius, amplitude = 3, wavelength = 16, width = 32)` | Fits an image, canvas or current animation frame to the bounds and bends it in a circular band. Center uses the same coordinates as the bounds. Increase radius to move the ring outward. All distances use logical destination units. Amplitude controls displacement and reversing its sign reverses the bend. Wavelength sets crest spacing. The bend fades at the center and at half the width on either side of the radius. Sampling stops at the source edges. |
| `blit.distort(source, bounds, strength)` | Applies radial distortion about the rectangle's center. The vector scales the strength along each axis. |
| `blit.displace(source, map, bounds, strength, map_linear = true)` | Uses the map's red and green channels to offset horizontal and vertical samples by up to the strength in source pixels. Map alpha scales the offset. |
| `blit.normal(source, position, region, scale = vec2(1, 1), rotation = 0, origin = vec2(0, 0))` | Draws a normal map with the same placement as `draw.blit`. Mirrors and rotates its surface directions into world space. Omit `region` for the full source. |
| `blit.sun(direction, elevation = 45, color = #ffffff, intensity = 1, normals)` | Covers the current target with directional light. Omit the normal canvas for a flat surface. Direction points toward the sun, clockwise in degrees from the right. |
| `blit.light(center, radius, color = #ffffff, intensity = 1, falloff = 2, direction = 0, spread = 360, softness = 0, normals, height, blockers, shadow_radius = 0, shadow_samples = 64)` | Draws a point light or cone with the current camera, clip and blend. Use `SCREEN` to accumulate colored lights over ambient light. |
| `blit.lightmap(source, map, bounds, strength = 1, map_linear = true)` | Lights the source without changing its alpha. Both inputs cover the same rectangle. The map uses bilinear filtering by default. Set `map_linear` to false for crisp edges. |
| `blit.mode7(source, bounds, origin, height, angle = 0, horizon = 0, focal = 0)` | Projects the repeating source onto a floor. Origin and height use source pixels, including physical canvas pixels. Finite origins wrap at the current frame dimensions before projection. Angle uses clockwise degrees and horizon is a fraction of the rectangle height. Focal length uses destination pixels and defaults to half its height. |
| `blit.quad(source, corners, tint = #ffffffff)` | Draws two affine-textured triangles through the four perimeter positions. Supply the top-left, top-right, bottom-right and bottom-left source correspondences in order. |
| `blit.perspective(source, corners, tint = #ffffffff)` | Draws a convex quad using projective interpolation. |
| `blit.mesh(source, positions, uv, tint = #ffffffff)` | Draws a triangle list of 3 through 32,766 paired positions and normalized UVs. |

`blit.quad`, `blit.perspective` and `blit.mesh` copy the vertex data
during the call. You can reuse or free named arrays immediately, even
before presenting. Blit releases temporary corner, position and UV
arrays passed directly to these calls. If you take the points from a
larger collection, keep that owner and free it yourself.

Blit can batch consecutive `blit.lightmap` calls or consecutive
`blit.displace` calls that reuse the same source and map with matching
filters and strength. Positions and destination sizes can vary. Keep
the drawing order your scene needs. Blit preserves that order and
finishes earlier reads before uploading edited pixels.

For `blit.displace`, both inputs fill `bounds`. With positive strength,
more red samples farther right and more green samples farther down.
Each channel ranges from the negative offset at zero to the positive
offset at 255. Map alpha scales both offsets. Use a transparent pixel
for exactly zero displacement. Opaque 127 and 128 fall just to either
side of neutral. Set `map_linear = false` to sample the nearest map
pixel. The active target’s filter still controls the source.

Out-of-range samples are transparent. With `ALPHA` blending, draw an
opaque source at the same bounds first to keep its edges filled.
To fade both draws together, use `ERASE` once on the completed canvas
and restore `ALPHA` before drawing on it again. Use a separate target
for the output. Sampling the active target as either input raises an error.

Inside the radius, light coverage is `intensity * (1 - distance / radius)^falloff`,
clamped to 0 through 1 after applying any beam taper. The color's alpha
scales that coverage. Falloff 0 gives a flat disc and 1 a linear fade.
Intensity and falloff each accept 0 through 64. The radius is in logical
units from 0 through 1,000,000. Each center coordinate must be within
±1,000,000,000. A zero radius, intensity or spread draws nothing.

Direction is any finite clockwise angle in degrees from the right. Spread
is the full beam angle from 0 through 360 degrees. Softness from 0 through
1 feathers the outer fraction of each half of the beam. A 360-degree light
ignores direction and softness. Pixels outside the disc or beam stay
untouched, even in `REPLACE` mode. Drawing a light creates no owned object.

Use `blockers` to cast shadows from solid shapes. Supply an array
in the same coordinates as the lamp. Each entry is a rectangle with
positive dimensions or an array of `vec2` points. Two distinct points
form a two-sided wall. Three through 128 points form a simple polygon
in either winding, including concave outlines. The last edge closes
automatically. Repeated vertices and self-intersections are errors.
All corners must lie within the drawing range of ±1,000,000,000.

For example, `blockers = [gate, rect(58, 18, 8, 6)]` combines a wall
called `gate` with a solid rectangle.

Each call borrows its geometry until it returns. You can edit or free
the array before presenting. Omit it or pass an empty array to leave
the light unobstructed. By default the lamp casts hard shadows. A point
on a wall or inside a solid, including its boundary, emits no light. An edge seen exactly end-on projects no
area. Pixels exactly on shadow edges follow the renderer's triangle
coverage rules. Shadowed pixels keep the previous drawing, including
light from other lamps. The cone's `softness` still controls the beam
edge. Blockers extend through any normal-map lighting height.

Set `shadow_radius` to the size of the emitting disc in logical units
from 0 through 1,000,000. A larger radius softens shadows more as they
extend away from the blocker. For example, try
`blit.light(lamp, 112, blockers = [gate], shadow_radius = 6)`.
Blit averages visibility from points across the disc, then draws the
centered light once with the current clip and blend. Points inside a
blocker contribute zero. Part of the disc can shine past a wall even
when the center is blocked. The light's reach, falloff, cone angle and
normal response still use the center.

`shadow_samples` accepts integers from 1 through 255 and defaults to 64.
A radius of zero or a single sample uses the center alone. Higher counts
smooth visible steps and help resolve thin gaps, but each sample repeats
the visibility calculation and fills part of the light. Very narrow gaps
can disappear between samples. Blit reuses a target-sized coverage texture
for soft shadows. Lights with soft shadows require separate drawing passes.

Blit 0.4 tests wall contact and places disc samples relative to the lamp.
Moving the camera, lamp and blockers together preserves narrow openings
when the coordinates still represent the same geometry. At high zoom in
large worlds, earlier versions could treat an open gap as contact or shift
a soft edge. A gap already rounded away in the supplied positions cannot
be recovered.

For large levels, pass nearby blockers, including offscreen shapes
between the lamp and the view. Merge adjacent solid tiles into longer
walls where possible. Each visibility sample can use up to 10,922
triangles after clipping. Exceeding this raises a geometry error before
the light changes the target.

Both lights accept an optional `normals` canvas. It covers the entire
target using the target's filter. Use the same camera for drawing the
normals and the lights. The sun's elevation ranges from 0 degrees on the
horizon to 90 directly overhead. Its intensity range is 0 through 64.
For point lights and cones, `height` requires a normal canvas and sets
the distance above the surface in logical units. It defaults to half the
radius and must be positive and at most 1,000,000. The footprint on
the layer still uses the specified radius.

For projected sunlight, draw the sun on a separate transparent canvas,
then use `ERASE` to cut out the shadows with `blit.quad`. Screen the result
over ambient light and lamps. A sprite outside the view can still cast a
shadow into it. For a reusable soft silhouette, average several projections
with fixed feet and different top corners. Use a fractional clip with
`REPLACE` so transparent samples also contribute to the average.

A normal canvas tells a light which way each surface faces. Its RGB
channels encode the world-space components, with 128 neutral. Red
points right, green down and blue toward the viewer. Use `#8080ff`
for a surface facing the viewer. The exact neutral vector
`#808080` also falls back to flat, but linear filtering can mix it
with neighboring directions and very low premultiplied alpha can round
distinct directions to the same bytes. Use `#8080ff` for flat
filtered edges.

`blit.normal` borrows an image, canvas or animation instance. It
normalizes each vector, reflects it for negative scale and rotates
it for the sprite angle. Stretching changes the footprint while
keeping its surface directions. Rotating the camera moves the image
without rotating those world-space directions.

A light is strongest on a surface facing it. Blit uses the positive
part of the dot product between the normal and the direction to the
light. It clamps that amount before applying normal opacity and
light alpha. A fully transparent normal pixel receives no light.
Keep the input sources alive for the pass and sample from a
different surface than the active target.

A lightmap multiplies the source RGB by the map's premultiplied RGB. White
preserves the source colors. Black or transparent pixels provide no light.
A half-transparent white light provides half brightness. The source keeps
its own coverage before the current clip and blend are applied. This lets
you light a transparent layer without filling its holes. The strength must
be between 0 (original colors) and 1 (fully lit by the map). Both inputs
are borrowed and neither may be the active target, even at zero strength.

Samples outside a deformation's source are transparent. The floor projection
is transparent at and above its horizon. Texture mapping draws consume the
source as it exists when the draw is recorded. Submitted draws keep their
sources alive through GPU execution.

Import `patch` for `patch.mode.NINE`, `HORIZONTAL`, and `VERTICAL`, and for `patch.fill.STRETCH`, `TILE`, and `NONE`. The global `ninepatch` constructor defaults to `NINE` with both fills set to `STRETCH`. Its `source` rectangle selects image pixels or canvas logical coordinates. Its `borders` rectangle stores left, top, right, and bottom widths in that order. Three-patch modes ignore the perpendicular borders and stretch the two caps across that axis. `edges` configures the four edge strips of a nine-patch. `center` configures the middle in all modes. Tiling uses source-pixel dimensions along the tiled axes and crops the final partial tile. Omitted regions submit no geometry. If the destination is too small, borders shrink by one common factor. One draw can submit up to 65,536 tiles.

## Image effects

Like texture mappings, these `blit` operations draw to the selected target and
accept images, canvases and animation instances. Bounds define the source's displayed
rectangle. Source-pixel effects use the backing texture's raster coordinates even when the destination scales it.

| Function | Behavior |
| --- | --- |
| `blit.pixelate(source, bounds, block = vec2(2, 2))` | Samples the center of each source-pixel block. |
| `blit.dissolve(source, bounds, amount, seed = 0, edge = 0, edge_color = #ffcc66)` | Uses stable seeded thresholds per source pixel. Amount zero draws every pixel and one dissolves every pixel. Edge width and color optionally tint the remaining border. |
| `blit.dither(source, bounds, levels = 2, strength = 1)` | Quantizes each RGB channel to 2 through 256 levels with 4×4 ordered dithering. Strength ranges from zero through one. |
| `blit.grade(source, bounds, brightness = 1, contrast = 1, saturation = 1, hue = 0, mask = #ffffffff, sepia = 0, temperature = 0)` | Grades a sprite or canvas in one draw. Brightness, contrast and saturation accept 0 through 64. Hue takes any finite angle in degrees. Sepia ranges from 0 to 1 and temperature from −1 to 1. |
| `blit.brightness(source, bounds, amount)`, `blit.contrast(source, bounds, amount)`, `blit.saturation(source, bounds, amount)` | Multiply brightness, contrast about midpoint gray, or saturation relative to luminance. One preserves the original setting. Allowed multipliers range from zero through 64. |
| `blit.hue(source, bounds, degrees)` | Rotates RGB colors around the neutral gray axis and clamps the result into the color gamut. |
| `blit.channel_mask(source, bounds, mask)` | Multiplies each RGBA channel by its corresponding normalized value in the mask color. |
| `blit.outline(source, bounds, color, radius = 1, inner = false)` | Draws an inner or outer alpha contour with a circular kernel of 1 through 12 source pixels. Draw the original source separately when you also want its fill. |
| `blit.blur(source, bounds, radius = 3)` | Applies a separable Gaussian blur to premultiplied pixels, with a source-pixel radius of 0 through 32. The draw includes the blur outside the original bounds. |
| `blit.glow(source, bounds, radius = 4, intensity = 1, threshold = 0, softness = 0)` | Draws only the blurred light from a borrowed image, canvas or animator. Uses the current blend mode and the same padded bounds and radius limits as blur. |
| `blit.shadow(source, bounds, offset = vec2(3, 3), radius = 3, color = #00000080)` | Draws the blurred alpha as a colored shadow. Offset uses logical pixels. |
| `blit.trail(retention = 0.85)` | Multiplies all premultiplied pixels in the target by the retention factor. Draw new pixels after fading the previous frame. The active clip limits the fade. |

`blit.grade` applies brightness, contrast, saturation, hue, sepia and temperature
in that order to straight RGB. Use `saturation = 0` for grayscale. Sepia mixes
the current color with a brown photographic tone. At 1, the red, green and
blue outputs use RGB weights (0.393, 0.769, 0.189), (0.349, 0.686, 0.168)
and (0.272, 0.534, 0.131) respectively.

Temperature is an artistic adjustment. At 1 it increases red by 25% and
reduces blue by 25%. At −1 it does the reverse. Green stays unchanged.
Intermediate values scale the adjustment linearly. Both new controls default
to 0 and preserve source alpha. Blit clamps RGB once, then multiplies by
the RGBA mask. Only the mask's alpha changes opacity. Out-of-range or
nonfinite settings raise an error.
Named argument order does not affect the result. Separate canvas passes can
produce different colors because each pass clips and rounds its output.

Consecutive sprite draws with the same grade and source dimensions can
share a graphics batch. Each sprite keeps its own transparency and place
in the draw order. Grading a canvas after drawing overlapping sprites can
produce a different color because the sprites have already blended.
Keep the drawing order your scene needs.

The source is borrowed and stays unchanged. To grade a whole scene, draw it
to a canvas, switch targets, then grade the canvas. Draw the HUD afterward
to preserve its colors. Sampling the active target raises an error.

For bloom, draw the original scene first and use `blit.blend(blit.blend_mode.SCREEN)`
or `ADD` for the glow. Restore the previous blend mode before drawing the HUD.
For selective glow, pass just the lights on a transparent canvas. Radius zero
selects the bright pixels without spreading them. A radius of 4 with the
remaining defaults produces the same result as `blit.blur(source, bounds, 4)`.

`blit.glow` first selects which source pixels will spread their light.
It calculates straight RGB luminance with weights of 0.2126 red, 0.7152
green and 0.0722 blue. With zero softness, a pixel at or above the
threshold contributes its original color and coverage. Positive softness
ramps the contribution from zero at the threshold to full strength at
`threshold + softness`. If that sum exceeds 1, even white contributes
less than full strength. Both settings range from 0 through 1.

After two Gaussian passes, intensity scales the premultiplied color and
alpha by a factor from 0 through 64. Each channel clamps to 1. The
intermediate canvas uses 8-bit channels, so faint light can round to zero.
Invalid settings raise an error.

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

In 0.4, decode failures from `image.load`, `font.load` and `font.create` include the resolved
asset path, including the virtual path inside a mounted archive. Very long
paths show the end of the name. The decoder reason and runtime code
`BL5001` are unchanged. Update tests that compare the full string received
by `catch`. Decoding bytes with `image.decode` has no filename.

| Function | Behavior |
| --- | --- |
| `image.create(width : int, height : int, color = #00000000) -> image` | Creates an image filled with a color. |
| `image.load(path : string) -> image`, `image.decode(bytes : array[byte]) -> image` | Decode PNG, JPEG, BMP, WebP or SVG. Loading uses the project VFS and accepts files inside mounted archives. |
| `image.save(image, path : string, quality = 90, lossless = true) -> void`, `image.encode(image, format : image.format, quality = 90, lossless = true) -> array[byte]` | Encode using `image.format.PNG`, `image.format.JPEG`, `image.format.BMP` or `image.format.WEBP`. Saving selects the codec from the extension and replaces the file after successful encoding. Quality is 1 through 100 and applies to JPEG and WebP. The lossless option selects the WebP mode. JPEG stores opaque RGB. |
| `image.with_alpha(image, source) -> image` | Returns an independently editable image with the first image's stored RGB and the second image's alpha. Sizes must match. Neither input is modified. Free the result when finished. |
| `image.copy(image) -> image`, `image.size(image) -> vec2` | Create an independent editable handle or query its width and height. |
| `image.from_pixels(width : int, height : int, pixels : array[byte]) -> image`, `image.pixels(image) -> array[byte]` | Copy packed straight RGBA in top-to-bottom row order. The resulting image or byte array owns its data. |
| `image.get_pixel(image, x : int, y : int) -> color`, `image.set_pixel(image, x : int, y : int, color : color) -> void` | Read or write exactly one zero-based pixel. |
| `image.fill(image, color : color) -> void`, `image.flood_fill(image, x : int, y : int, color : color) -> int` | Fill the entire image or the four-connected region of exactly matching pixels. Flood fill returns the number of changed pixels. |
| `image.replace_color(image, from : color, to : color) -> int` | Replaces exact RGBA matches and returns the number changed. |
| `image.slice(image, bounds : rect) -> image`, `image.crop(image, bounds : rect) -> image` | Choose an integral pixel rectangle inside the image. Either method also accepts `image, x, y, width, height`. A slice shares pixels until an edit. A crop copies them immediately. Free either result when you finish with it. |
| `image.alpha_bounds(image) -> rect` | Returns the smallest image-local rectangle covering every pixel with nonzero alpha. A fully transparent image returns `rect(0, 0, 0, 0)`. |
| `image.resize(image, width : int, height : int, linear = false) -> image` | Returns a scaled image. The optional bilinear mode interpolates premultiplied colors before restoring straight RGBA. |
| `image.rotate(image, degrees : float, linear = false) -> image` | Returns a new image rotated clockwise around its center, expanding the dimensions to contain the result. Whole quarter turns preserve exact pixels. |
| `image.flip(image, horizontal = true, vertical = false) -> image` | Returns a horizontally or vertically reflected copy. |
| `image.palette(image, limit = 256) -> array[color]` | Returns distinct RGBA values in first-seen row order. Raises an error if the image has more colors than the requested limit. |

The maximum width or height is 16,384 pixels, with a maximum of 16,777,216
pixels per image and 128 MiB per encoded input or output. A VFS archive mount is
read-only. The caller owns every new image, palette and byte array. Collection
deep copies of owned images create independently editable image handles.

When you pass a freshly created image directly to `image.copy` or either
argument of `image.with_alpha`, Blit releases that temporary image after
reading its pixels. For example, `image.copy(image.load("badge.svg"))`
leaves only the copy for you to free. Named images, borrowed references and
images owned by a collection keep their existing owners. The result is
independent and must be freed. Other image operations still require explicit
cleanup of their inputs.

Blit 0.4 accepts Windows BMP files with a negative height (top-down rows)
in the same uncompressed and bitfield formats as bottom-up files.
`image.load`, `image.decode` and `resource.preload` all preserve the artwork's
orientation. Pixel `(0, 0)` is at the upper left either way. Earlier versions
could report a size-limit error for a valid top-down file. Incomplete BMP rows,
including missing padding, now fail instead of producing partial artwork.
BMP error messages can therefore differ from earlier versions.

SVG artwork is rasterized once per decoded asset into ordinary RGBA pixels.
The raster uses the document's intrinsic dimensions, rounded up to whole
pixels, with `viewBox` dimensions available when the size is omitted.
Basic shapes, paths, gradients, transforms and local references are suitable
for sprites. Convert text to paths before export and ship self-contained
artwork. SVG pixels work with the normal cache, atlas, drawing and
publishing paths. Use PNG, JPEG, BMP or WebP to save the raster.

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

With an automatic world, the solver steps at 60 Hz, after each
`fixed_update` and before the frame update and draw. A fixed callback
can set a force for that step. Drawing later sees the resulting
position. Omit the world argument when you want the VM's default world.

Use `physics.update` for headless simulation, or create a world with
`automatic = false` when the game needs to choose when it steps. Freeing
a body removes its shapes. Freeing a world stops its simulation and
invalidates operations on those bodies, although you can still free
the body handles you own.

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

`physics.add_polygon` and `physics.add_chain` copy the vertices into
the shape. Blit releases a temporary vertex array after the call.
You can edit or free a named array without changing the shape.

`physics.one_way(body, normal = vec2(0, -1), enabled = true)` makes a static
or kinematic body's solid shapes collide only on the specified local-facing
side. The normal rotates with the body. Approaching that side collides.
Moving through from the other side, or moving away faster than the contact
tolerance, passes through. Set `enabled = false` to restore ordinary contact.

### World queries

Each query takes the optional named arguments `world = nil`, `mask = -1`,
`sensors = false`, and `ignore = nil`. Use the mask to include only specified
collision layers. Set sensors to true to include sensor shapes, or supply a
body from the same world to ignore. Shapes with their own collision mask
set to zero are excluded even when their layer matches the query.

| Function | Geometry |
| --- | --- |
| `physics.overlap_point(point, …)` | All bodies whose filled shapes contain the world point, including their boundaries. Lines and chains have no filled area. |
| `physics.nearest(point, radius, …)` | The closest matching shape within a positive radius in pixels, including lines and chains. |
| `physics.raycast(start, finish, …)` | A segment connecting two world points. |
| `physics.cast_rect(bounds, motion, …)`, `physics.overlap_rect(bounds, …)` | An axis-aligned world rectangle. |
| `physics.cast_circle(center, radius, motion, …)`, `physics.overlap_circle(center, radius, …)` | A world circle. |
| `physics.cast_capsule(first, second, radius, motion, …)`, `physics.overlap_capsule(first, second, radius, …)` | A capsule joining two world points. |

Use a cast when you want to know how far a shape can move before it hits
something. The returned `fraction` is between zero and one along the
requested displacement. A hit gives you an owned dictionary with that
fraction, the world-space `point`, the `normal` and a borrowed `body`.
A miss returns `nil`. A cast that starts in contact can report a zero
normal, so check the normal before using it to reflect motion.

A cast from the end of a previous cast can see immediate contact even
when moving away, because Box2D applies a contact tolerance.
`physics.raycast`, `physics.cast_rect`, `physics.cast_circle` and
`physics.cast_capsule` default to `ignore_initial = false`. Setting
that argument to true skips all hits at fraction zero and finds the
nearest positive hit, including another shape of the same body. That
also skips an initial overlap when moving into a wall. Use an overlap
query first if you need to know whether your starting shape penetrates
anything.

An overlap query answers which bodies occupy an area now. It gives you
an owned array with one borrowed reference for each matching body.
Free the result when done and let the original owners manage the bodies.

`physics.nearest` checks how close you are to actual collision geometry,
including a shape's offset from its body. The owned hit gives you a
borrowed body, a world-space point and the distance in pixels. Inside a
shape, the point is your query position and the distance is zero. A
miss is `nil`. The radius includes the boundary and must be greater
than zero and at most 1,000,000,000.

Overlap results follow handle order. Nearest uses the same order to
break ties between bodies, then lowest X and Y on one body. Handle
order can change as bodies are replaced. Box2D's finite coordinate
precision can round nearly equal distances or subpixel gaps together
at large coordinates.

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

The overlay uses more vertices for larger projected curves, including
when you zoom in or draw to a denser canvas. Each capsule end uses 12 to
256 straight segments. Circles use up to 512. The caps limit drawing cost,
so extreme magnification can reveal flat edges. Only the debug drawing
uses these approximations. Collision detection and queries use the
original shapes.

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
| `audio.seek(voice, seconds)` | Queue a position from zero up to, but excluding, the sound length. The last request before mixing wins. |
| `audio.cursor(voice) -> float` | Read the voice’s position in source seconds, or its pending seek position while waiting for the mixer. |
| `audio.set_loop(voice, loop)` | Enable or disable looping. |
| `audio.fade(voice, volume, seconds)` | Ramps the fade gain to a factor from zero through one. Fade gain multiplies the voice volume. |
| `audio.crossfade(from, to, seconds)` | Ramps a playing voice out and an independent voice in on the same mixer clock. Starts the destination if paused and stops the source at the end. A zero duration changes over immediately. |
| `audio.finished(voice) -> signal` | Returns a borrowed signal while the voice exists. Store it in a variable before awaiting it. Listeners receive `audio.finish_reason.FINISHED`, `STOPPED` or `ERROR` on natural completion, stop or a stream read failure. |
| `audio.spatial(voice, position, near = 32, far = 512)`, `audio.listener(position)` | Position a voice and the listener in two dimensions. Distance attenuation is linear between the specified near and far distances. |
| `audio.render(frames) -> array[float]` | Renders 1 through 480,000 frames in offline mode. The owned array interleaves left and right samples. |

An offline render gives you interleaved stereo samples and moves the
mixer forward. To compare left and right for the same frame, read them
from one block. A second call renders a later block. Save the block if
you need more than one sample and free it after use.

A call such as `audio.render(800)` can advance the mixer as a statement
and release the discarded PCM. A direct read such as
`left := audio.render(800)[0]` takes the sample before releasing its
temporary block. The same rules apply through an alias of the built-in.

Pass world coordinates to both `audio.listener` and `audio.spatial`.
Moving the listener updates positioned voices, including paused voices.
Blit subtracts the listener position before converting to the mixer's
precision. The mixer uses that relative vector directly. Earlier versions
transformed it a second time, which could leave a voice audible at the
far boundary. Correcting this can slightly change stereo levels between
the boundaries. Fractions already lost in the supplied coordinates
cannot be restored.

The listener has a fixed orientation. Positive X is to the right.
For a rotating viewpoint, rotate each source offset into listener space
in the game and add it back to the listener position.

If valid `near` and `far` distances round to the same mixer value, Blit
keeps the closer endpoint there and moves the other to the adjacent
representable distance. Ties keep `near`. For example, `near = 10` and
`far = 10.0000001` become 10 and approximately 10.000000954. The rounded
distance can jump from full volume to silence in one step.

One sound can play several times at once. Think of a bell ringing before
its previous ring has faded. Each call gets an independent voice, with
its own position, pause state and volume. Free the source sound when you
will no longer start new plays. Existing voices keep using the source
they need, and Blit manages the decoded sample cache.

A paused voice still exists. When a voice ends or you stop it, its
handle expires. A future playback of the same bell has a different
handle. To wait for a specific bell, save
`done := audio.finished(voice)` while the voice is live. Then `await done`.
The call returns the signal immediately. Waiting on the returned signal
suspends the coroutine until the voice reports its outcome.

A listener can also respond without making the caller wait. It gets
`FINISHED` at the end, `STOPPED` after a stop, or `ERROR` if a streamed
read fails. The voice owns the signal.

Playback follows the audio clock. Pausing game time can freeze motion
and leave the music playing. Use `audio.pause(voice)` when the voice
should also stop advancing.

`audio.cursor(voice)` tracks consumption of the source frames, including
wraps and pitch changes. Decoder read-ahead alone leaves it in place.
For example, with half-speed playback a 44.1 kHz stream advances by
22,050 source frames in one second. Pitch changes keep the fractional
position between samples. Resampling and the device buffer can put the
sound heard at the speakers slightly behind the cursor.

The cursor can reach the sound length while the last interpolated
samples are still playing. Use the completion signal when timing the
next sound. A seek has to be strictly before the sound's end. On a
paused voice, the pending cursor shows the position you requested
and the mixer applies it on resume. With looping enabled, seeking to
or beyond the loop end goes to its beginning. Disable the loop to play
the remaining tail.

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

Use a bus for voices you want to control together. Music and effects
can have their own gains and effects, while the permanent `Master` bus
still controls their combined output. Each bus routes through a parent
on its way to `Master`. Blit rejects routes that loop back to the same
bus. A game can add up to 63 named buses, with names of up to 64 UTF-8
bytes. For offline audio, start with `audio.start(offline = true)` before
configuring the buses.

| Function | Behavior |
| --- | --- |
| `audio.bus_create(bus, parent = "Master")` | Creates a bus with unity gain. Names are unique. |
| `audio.bus_rename(bus, name)`, `audio.bus_route(bus, parent)` | Rename a bus or move its entire subtree to another parent. |
| `audio.bus_remove(bus)` | Remove a bus and route its active voices and child buses to its parent. `Master` cannot be removed, renamed, or rerouted. |
| `audio.bus_parent(bus)` | Returns the parent name or nil for `Master`. |
| `audio.route(voice, bus)`, `audio.voice_bus(voice)` | Reroute an active voice or return its current bus name. |
| `audio.bus_volume(bus, volume)`, `audio.bus_mute(bus, enabled)`, `audio.bus_solo(bus, enabled)` | Set gain from 0 through 16, mute a subtree, or solo a subtree. Multiple solos add their subtrees. An ancestor of a soloed bus passes its descendants while excluding its own voices. Mute takes precedence over solo. |

The mixer treats a nonfinite source sample as silence. If a voice or bus
would make a running channel sum infinite or NaN, the mixer keeps the
finite sum already mixed for that channel. A muted bus cannot pass an
invalid sample to its parent. An overflowing delay tap or filter state can
lose its tail, but other channels and independent effects keep playing.
Playback time and voice ownership are unchanged.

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
| `input.mouse_canceled() -> bool` | Reports that the current input sample canceled mouse interaction, such as when the window lost focus. Check it before committing a custom drag on release. Focus loss still produces the usual button release edges. |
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
controls time. Keyboard and mouse queries, action bindings and fixed-update
edge handling receive the replayed events. Live gameplay
input is suspended during playback. Window management remains active.

The packaged player accepts `--blit-record-input FILE` and
`--blit-replay-input FILE` before the game's arguments. Packaged replay
uses virtual time. A trace supports up to 16 MiB and 4,096 events per frame.
Gamepads, touch, file drops, network traffic and external state are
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
| `input.device()`, `input.device_gamepad()` | Report the latest meaningful input device as `input.device_type.KEYBOARD_MOUSE` or `input.device_type.GAMEPAD`, and its gamepad ID or nil. A gradual stick or trigger movement can switch prompts. Small fluctuations around a held position leave them unchanged. |
| `input.gamepad_rumble(gamepad, low, high, seconds = 0.2)` | Drives supported low- and high-frequency motors at strengths from 0 through 1. Zero seconds stops both motors. Positive durations up to 60 seconds round to the nearest millisecond, with a minimum of one millisecond. |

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
| `input.consume_press(action, seconds = 0, context = "gameplay", player = 0) -> bool` | Take the latest unconsumed press for this action, context and player if it is recent enough. An unbound action returns false. |
| `input.clear_press(action, context = "gameplay", player = 0)` | Discard this pending press, for example when restarting a level. |
| `input.action_vector(left, right, up, down, context = "gameplay", player = 0)` | Combines four action values into a movement vector of length at most one. |
| `input.context_enable(context, enabled)`, `input.context_enabled(context)` | Set or read whether a named context receives input. New contexts start enabled. Disabling a context releases its held actions. |

Player zero accepts any gamepad and the keyboard and mouse. Player one accepts
the keyboard and mouse plus gamepads assigned to player one. Other player
numbers use their assigned gamepads. Bind menu actions in their own context
and enable or disable `"gameplay"` as appropriate for a menu.

Check whether a move is possible before consuming it. For example, let the
player press jump up to 80 ms before landing.

```blit
import input

fn wants_jump(on_ground : bool) -> bool
    return on_ground and input.consume_press("jump", 0.08)
end

input.bind("jump", ["key:Space", "pad:south"])
```

A buffered jump is one request. A newer press replaces it, releasing
the key leaves it pending, and holding the key does not create another.
Once gameplay claims the request, other steps and scenes cannot claim it
again. A short time window that misses leaves it available to a caller
using a longer window. Ordinary pressed, held and released queries
still observe their own state.

With the default duration, the press is recent only for the current
input poll, including any catch-up steps within that frame. A positive
duration includes its deadline. Age advances at each poll in unscaled
seconds, even during a game pause. Replay uses the recorded intervals.
The value must be nonnegative and fit the nanosecond clock, with the
same [duration rounding](#time) used for timers. If the moment of
landing matters, a contact callback can test for the press before the
next fixed step.

Blit clears affected requests on focus loss, window close, context
disable, replacement of bindings and profile restore. Controller
disconnects, remaps and reassignments clear requests from that
controller. Mapping a control that is already held through Steam
Input updates the held state without making a new press.

A scene change alone keeps shared action state. If a menu should take
over the controls, turn off the gameplay context while it is open or
clear the specific requests that should stop at the boundary.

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
platform input method. Editors that call `input.text_start` can draw the provisional text from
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
| `animation.duration(source, clip) -> float` | Returns the sum of the clip's frame durations in seconds. Accepts a definition or instance. An empty clip has duration zero. Playback speed, looping and playback direction leave this duration unchanged. |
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
| `animation.size(instance) -> vec2` | Returns the selected frame's pixel dimensions, or `vec2.ZERO` when no frame is selected. |
| `animation.update(instance, seconds)` | Advance a manual instance. |
| `animation.event(instance)`, `animation.finished(instance)` | Return borrowed signals. An event listener receives `tag` and zero-based `frame`. A completion listener takes no arguments. Bind a signal to a variable to await its next emission. |

The clip stores its own frame locations and durations and retains each event
string. Pass arrays directly, as in `animation.add(hero, "walk", [0, 1], fps = 4)`.
Blit releases temporary arrays when the call finishes. You can reuse, edit or
free named arrays after the call without changing the clip.

An irregular frame rectangle uses sheet pixel coordinates and must fit
inside the image. Draw the current frame with `draw.blit(instance, position)`
or pass it to `blit.outline`, `blit.repeat` and the other texture effects.
Draw regions and origins use frame coordinates, and the renderer uses the
same automatic atlas for all frame shapes.

Progress uses frame durations and the current playback direction. A reverse
clip starts at progress 0 on its last source frame. A ping-pong sequence
includes the return leg, visiting each endpoint once in a loop. A
nonlooping ping-pong clip returns to its first frame before finishing. A
completed clip reports progress 1. After a seek to 1, the next positive
advance wraps a loop or completes a one-shot.

To change the frame order, get a `clip_info` snapshot, edit the
frame array, then pass it and the timing back to `set_clip`. You can
add, remove, reorder or duplicate frames using ordinary array
operations. Free your snapshot afterward. The definition retains
the frame image data with shared backing storage, and the edit
reaches every instance using that definition.

What happens to playback depends on how you edit the clip.
Replacing a selected clip restarts its frame position while keeping
a playing or paused instance in that state if its new clip has
frames. Renaming keeps progress and selection. Deleting a clip
stops its affected instances and selects `default` or the first
remaining clip. Deleting the last clip creates an empty `default`.
An empty clip stays stopped, reports frame `-1` and draws nothing.

A positive frame duration must be under one hour. An FPS choice
must convert to a positive, representable duration under that
limit. Each player still has its own speed. The single-sheet
particle API uses definitions made with `animation.create`.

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
| `await tween.value(target, to, seconds, ease = easing.curve.LINEAR, unscaled = false) -> tween.state` | Animates a writable number, `vec2` or color variable from its current value. Updates automatically. |
| `tween.property(target, key, to, seconds, ease = easing.curve.LINEAR, automatic = true, unscaled = false) -> tween` | Animates an existing dictionary or record field, or an array element. `key` is the dictionary key or array index. Curve members correspond to the direct `easing` functions, for example `easing.curve.IN_QUAD` and `easing.in_quad(amount)`. |
| `tween.callback(from, to, seconds, callback, ease = easing.curve.LINEAR, automatic = true, unscaled = false) -> tween` | Calls a synchronous function with one interpolated value and no return value. A callback can stop or release its own tween. |
| `tween.wait(seconds, automatic = true, unscaled = false) -> tween` | Inserts a delay. A duration of zero is instantaneous. |
| `tween.sequence(children, automatic = true, unscaled = false)`, `tween.parallel(children, automatic = true, unscaled = false)` | Copy child tracks into an owned timeline. The caller can free the child owners afterward. Parallel tracks cannot overlap on the same property. |
| `tween.play(tween)`, `tween.pause(tween)`, `tween.resume(tween)`, `tween.stop(tween)` | Start from the beginning, pause, continue, or stop at the current value. |
| `await tween.play(tween) -> tween.state` | Starts a new run and waits for its own result. A zero-duration run can finish immediately. |
| `tween.update(tween, seconds)` | Advances a manual timeline. |
| `tween.status(tween) -> tween.state`, `tween.is_playing(tween) -> bool` | Read the current state or test whether it is playing. The states are `IDLE`, `PLAYING`, `PAUSED`, `FINISHED`, `CANCELED` and `STOPPED`. |
| `tween.finished(tween) -> signal` | Returns a borrowed signal whose listeners receive `tween.state.FINISHED`, `CANCELED` or `STOPPED`. Store it in a variable before awaiting it. |

For `await tween.value(alpha, 255, 0.5)`, Blit reads `alpha` when it reaches
that argument and writes each sample back to the same variable. Arguments
are evaluated once in written order. Local, captured and module variables
work. Use a direct call with `await`. The call needs the variable's name, so
passing `tween.value` around as a function will fail. Import aliases work.
Use `tween.property` for fields or indexed values and `tween.callback` for a
custom setter. No tween handle needs freeing for `tween.value`.

The endpoint must fit the variable before playback starts. For example,
an `int` accepts `5.0` and rounds intermediate samples, while `5.5` fails.
With integer endpoints, Blit rounds each sample to the nearest integer
and rounds exact halves away from zero. Linear motion uses elapsed time
and duration directly. At 300 ms of a one-second fade from 0 to 255,
the sample is 77. Other curves use the result of the easing function.

Back and Elastic can go beyond either endpoint. A direct `byte` or `short`
track limits intermediate values to the variable's range. Integer samples
stay within the signed 64-bit range. Floating-point samples stop at the
largest finite magnitude if necessary. Each `vec2` component has its own
limit. The curve continues and the final sample uses the requested endpoint.

Each run writes independently. `FINISHED` describes the run you awaited.
Another active tween can change the same variable before your code resumes.
Await the first run before starting another writer if their order matters.

Passing a child array directly, as in `tween.sequence([pause, tween.wait(0.2)])`,
keeps the named tween `pause` with its owner. Blit releases the temporary
array and the anonymous wait after copying the tracks. If you store the array
in a variable first, the usual array ownership rules apply. Free that array
when you are done with its children. Free the resulting timeline separately.

If an option expression throws after the child array is built, Blit releases
the temporary and its anonymous tracks. Named children still in their
original variables remain available to the error handler. If the expression
reassigned a variable, the replacement stays in place.

When a timeline is a visual effect running alongside gameplay, call
`tween.play(line)` and keep going. If a scene change has to wait for
a fade, use `result := await tween.play(line)`. That expression waits
for this run, then gives you `tween.state.FINISHED`, `STOPPED` or
`CANCELED`. It is canceled if it is restarted, freed or loses its
target. A completion listener can replay the timeline while the
awaiting caller still receives the outcome of the original run.

The result comes from playback. Emitting the signal by hand does not
finish the run. A direct wait can resume in the same tick after the
synchronous listeners and before signal waiters. Free named timeline
handles yourself. An inline timeline passed directly to
`await tween.play(...)` is released when the wait ends.

Automatic timelines follow the scaled clock unless you select
`unscaled`. A scene pause suspends its waiting coroutine. If the
animation should freeze too, pause and resume the timeline in the
scene callbacks. A manual timeline needs another task to call
`tween.update` while the waiter is paused at `await`.

In a sequence, one track applies its end value before the next reads
its start value. A fresh sequence or parallel timeline built from the
tracks makes a separate playback. A collection that owns a tween
cannot be deep-copied.

## Tilemaps

`import tilemap`

Logical cell coordinates are integral and are shared by both projections.
`in_bounds`, `get`, `set`, `cell` and `solid` accept either one integral
`vec2` cell or separate `x` and `y` coordinates.
Orthogonal cells are axis-aligned, and isometric cells are diamonds whose
width and height are supplied at creation. `tile_to_world` gives an
orthogonal cell's upper-left corner or an isometric cell's top vertex.
Set `center` to get the cell center. Artwork aligns to a cell's bottom
edge, with horizontal centering in isometric maps. Orthogonal layers draw
rows top to bottom. Isometric layers draw back to front by increasing
`x + y`, then increasing `x`. Layers draw in index order, starting with
the earliest created layer until you change the order.

Omit `position` and `layer` for the original map-local coordinates. Supplying
a layer by index or exact name includes its current offset even if hidden.
Omitting it skips the offset, including that of layer zero. Unknown names
and invalid indices raise an error. The draw selector `-1` cannot identify
a single layer. Use `tilemap.layer` for name lookups. The existing
`tilemap.layer_index` alias requires no migration.

World conversions ignore the camera, parallax and individual artwork offsets.
Use `tilemap.pick` for a screen point under a camera. For example, if you draw
with `tilemap.draw(map, base)`, the following conversions locate the center
of the same cell on a shifted layer without allocating a layer record.

```blit
import tilemap

map := tilemap.create(8, 8, 16, 16)
base := vec2(32, 48)
tilemap.set_layer(map, "Ground", offset = vec2(4.5, -2))
cell := vec2(3, 2)
point := tilemap.tile_to_world(map, cell, center = true, position = base, layer = "Ground")
assert(point == vec2(92.5, 86))
assert(tilemap.world_to_tile(map, point, position = base, layer = 0) == cell)
free(map)
```

| Function | Behavior |
| --- | --- |
| `tilemap.create(width, height, tile_width, tile_height, projection = tilemap.projection.ORTHOGONAL, automatic = true, unscaled = false) -> tilemap` | Creates an owned orthogonal or `tilemap.projection.ISOMETRIC` map with an initial layer named Ground. Give two zero map dimensions for a sparse map with signed cell coordinates. |
| `tilemap.size(map)`, `tilemap.tile_size(map)`, `tilemap.in_bounds(map, x, y)` | Query map size in cells, cell size in pixels, and supported coordinates. |
| `tilemap.pixel_size(map)`, `tilemap.world_position(map)` | Query the level's pixel size and its authored placement in the world. |
| `tilemap.add_layer(map, name, opacity = 1, offset = vec2(0, 0), visible = true) -> int` | Returns a zero-based layer index. `offset` is in world pixels. |
| `tilemap.layer_count(map)`, `tilemap.layer_info(map, layer)` | Query the count or get an owned layer dictionary with its index, name, type, offset, opacity, tint, visibility and available editor metadata. |
| `tilemap.layer(map, name)` | Return the zero-based index for an exact, case-sensitive layer name, or nil for a missing name. If names repeat, the first layer in draw order matches. |
| `tilemap.set_layer(map, layer, visible, opacity, offset, tint)` | Changes only supplied options. Tint multiplies the layer artwork's RGBA channels and combines with opacity. |
| `tilemap.add_tileset(map, sheet, tile_width, tile_height, margin = 0, spacing = 0, offset = vec2(0, 0)) -> int` | Returns the first new tile ID. Omitted tile dimensions take the map's cell size. Complete sheet cells are assigned consecutively in row-major order. The map keeps the original sheet pixels after edits to or release of the source image. |
| `tilemap.set_normals(map, first_tile, sheet)` | Pair a tileset with a normal image. Pass the first ID from `tilemap.add_tileset` or the imported sheet's `first_tile`. Omit `sheet` to remove the pairing. |
| `tilemap.draw_normals(map, position = vec2(0, 0), layer = -1)` | Draw world-space surface directions for the same visible tiles and image layers as `tilemap.draw`. Uses the active target and camera. Excludes the level background. Updates `tilemap.drawn`. |
| `tilemap.set(map, x, y, tile, layer = 0, flip_x = false, flip_y = false, rotation = 0)` | Sets a cell. Tile zero erases it. Rotation is clockwise in multiples of 90 degrees, applied after flips. |
| `tilemap.from_gid(map, gid)` | Resolve a Tiled global tile ID to a Blit tile ID, even for unplaced images. Ignores the four high transform bits. Returns `0` for an empty tile and `nil` for an unknown ID. Requires an integer in 0..4294967295. |
| `tilemap.get(map, x, y, layer = 0)`, `tilemap.cell(map, x, y, layer = 0)` | Return a tile ID or an owned dictionary with `tile`, `flip_x`, `flip_y`, and `diagonal`. For the packed transform, transpose first, then flip the indicated output axes. |
| `tilemap.tile_to_world(map, tile, center = false, position = vec2(0, 0), layer)` | Convert a cell to world pixels. Add the map drawing position and, when supplied, the layer offset. |
| `tilemap.world_to_tile(map, world, position = vec2(0, 0), layer)` | Convert world pixels back to a cell using the same position and layer. This can return cells outside the map. |
| `tilemap.pick(map, screen, position = vec2(0, 0), camera, layer)` | Picks a cell from a logical screen position, accounting for the draw position and optional layer offset. An omitted camera uses the current draw camera. Pass `nil` for screen space. A camera uses the current target size. |
| `tilemap.draw(map, position = vec2(0, 0), layer = -1, background = false)`, `tilemap.drawn(map)` | Draw layers to the active window or canvas with culling and the current camera. Layer `-1` draws every visible layer. Pass `background = true` to draw the imported level background first. `drawn` counts the tile and image-layer sprites submitted by the most recent successful draw. |
| `tilemap.animate(map, tile, frames, durations)`, `tilemap.advance(map, seconds)` | Copies parallel arrays of frame tile IDs and positive durations in seconds. Both arrays may be temporaries. Animation repeats on the game clock. Manual maps start at time zero and advance explicitly. Automatic maps use scaled time unless `unscaled` is enabled. |
| `tilemap.frame_tile(map, tile) -> int` | Return the Blit tile ID shown by an animation, the original ID for a static tile or zero for an empty cell. No allocation or ownership transfer. |
| `tilemap.set_collision(map, tile, bounds = rect(0, 0, 1, 1))` | Defines a rectangle or polygon of `vec2` points in normalized logical cell coordinates. Pass `nil` to clear it. A temporary polygon array is released after the call. |
| `tilemap.solid(map, x, y, layer = -1)`, `tilemap.hit(map, world, layer = -1)` | Query whether a cell has a collision shape or whether a local world point intersects one. Point queries apply the cell transform and layer offset. Layer visibility and animation frames leave collision unchanged. |
| `tilemap.collision_shapes(map, layer, cells, position = vec2.ZERO) -> array` | Returns an owned array of world-space polygons, one array of `vec2` vertices per collision shape. Use a layer name, index or `-1` for all layers. |
| `tilemap.line_clear(map, start, finish, layer = -1) -> bool` | True when the closed segment misses all selected tile collision polygons. A touch, an overlap or a point inside a shape blocks sight. Returns a boolean without allocating a collection. |
| `tilemap.raycast(map, start, finish, layer = 0)` | Finds the first occupied cell in the selected layer, including corner and boundary contacts. Uses map-world coordinates with the layer offset. Returns an owned dictionary with `cell`, `tile`, `layer`, `position` and segment `fraction`, or `nil`. |
| `tilemap.properties(map, tile = 0, layer = -1)`, `tilemap.set_properties(map, properties, tile = 0, layer = -1)` | Read an owned dictionary snapshot or replace metadata. Use the defaults for map data, or select a tile or layer. Values must be JSON-compatible. The map copies the data and Blit releases a temporary properties dictionary after the call. |

A map can own up to 256 layers, 65,535 tile definitions, and 16,384
nonempty 32-by-32 chunks. Sparse coordinates range from −1,048,576 through
1,048,575 per axis. Finite maps are zero-based and support dimensions up
to 1,048,576 cells. Cell sizes range from 1 to 16,384 pixels. Invalid cell
edits, missing layers, invalid tile IDs, and invalid shapes raise errors.
Outside cells are empty for point and cell queries. A returned pick may be
outside the map. Free the map and any owned dictionaries with `free`.
Deep copies of owners containing a map are unsupported.

Functions with a `layer` argument accept a name or a zero-based index.
For example, `tilemap.get(map, 4, 2, layer = "Terrain")` reads a named layer.
A missing name raises an error when used in an operation. Resolve a name
once with `tilemap.layer` and reuse the index for repeated cell
queries. Drawing, collision and properties keep their numeric `-1`
conventions as listed above.

### Reading the visible tile

Use `tilemap.get` for the tile placed in a cell. Pass that ID to
`tilemap.frame_tile` to check the artwork currently shown. For example,
a lamp can accept a hit only while its bright frame is visible.

```blit
import image
import tilemap

map := tilemap.create(1, 1, 8, 8, automatic = false)
strip := image.create(16, 8, #304060)
for y in 8 then
    for x in 8 .. 16 then image.set_pixel(strip, x, y, #ffc555) end
end
off := tilemap.add_tileset(map, strip)
free(strip)
lit := off + 1
tilemap.animate(map, off, [off, lit], [0.25, 0.75])
tilemap.set(map, 0, 0, off)
tilemap.advance(map, 0.25)

placed := tilemap.get(map, 0, 0)
if tilemap.frame_tile(map, placed) == lit then
    print("Lamp is on")
end
free(map)
```

The same query works for a Tiled animation. Pass a Blit tile ID, using
`tilemap.from_gid` first if you have a Tiled global ID. An unknown Blit
tile ID raises an error. The result selects one frame just as drawing
does, even if that frame is itself an animated tile. The placed tile,
its properties and its collision shapes stay unchanged.

On automatic maps, the first successful query in a game tick uses the
most recent draw in that tick or samples the map clock if there was no
draw. Later queries, color draws and normal passes on that map share
the sample until the next tick. This also applies when you query a
static tile or zero. On manual maps, `tilemap.advance` takes effect
immediately. Replacing an animation updates the selection at the
current map time.

### Casting shadows from tile collision

Use `tilemap.collision_shapes` to capture the slopes and other solid shapes
in a rectangle of cells. Here two lights borrow the same polygons each
frame. The map supplies geometry and the game draws the walls itself.

```blit
import blit
import draw
import image
import tilemap
import window

window.create(640, 360, "Slope shadows", 160, 90)
map := tilemap.create(10, 5, 16, 16)
sheet := image.create(16, 16, #ffffff)
slope := tilemap.add_tileset(map, sheet)
free(sheet)
tilemap.set_collision(map, slope, [vec2.ZERO, vec2(1, 0), vec2(0, 1)])
tilemap.set(map, 4, 2, slope)
tilemap.set(map, 6, 1, slope, flip_x = true)

cells := rect(0, 0, 10, 5)
walls := tilemap.collision_shapes(map, "Ground", cells, position = vec2(0, 5))
for window.poll() then
    draw.clear(#121524)
    blit.blend(blit.blend_mode.SCREEN)
    blit.light(vec2(24, 56), 140, #ffa060, blockers = walls)
    blit.light(vec2(136, 12), 104, #50aaff, blockers = walls)
    blit.blend(blit.blend_mode.ALPHA)
    for polygon in walls then
        draw.polygon(polygon, #485268)
    end
    window.present()
end
free(walls)
free(map)
window.close()
```

Use whole cell coordinates and positive dimensions entirely inside the
map. Negative coordinates work on sparse maps. Include offscreen cells
that can cast shadows into view. A region without collision returns an
empty array. Invalid bounds, missing layers and polygons that cross
themselves or collapse in world coordinates raise errors.

Each polygon follows the cell flips, rotation, projection, layer offset
and supplied map position. Coordinates exclude the camera and visual
parallax. Like `tilemap.hit`, the query uses collision definitions even
on hidden layers. This includes Tiled tile collision polygons and LDtk
IntGrid cells. Select the companion layer such as `"Terrain [IntGrid]"`
when present. Decorative tiles without collision, visual overlays,
objects and generated physics bodies contribute no shapes. Adjacent
cells stay separate. A layer selection of `-1` includes overlapping
polygons from different layers.

Keep the snapshot in a variable to reuse it. Its vertices stay unchanged
after edits and even after `free(map)`. Capture again after relevant edits,
layer movement or a change to the map position. Free the outer array once
to release all its polygons.

If you only need one polygon and know the region has one, use a
[direct temporary lookup](language.md#arrays-and-ownership) such as
`draw.polygon(tilemap.collision_shapes(map, 0, cells)[0], color)`.
Blit releases that snapshot after drawing. For large maps, keep the
query local. Each layer can supply up to 1,048,576 occupied cells in a
query. Lights also apply their own geometry and coordinate limits.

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

Editing a tile changes what the renderer sees. It also replaces imported
artwork anchored in the edited cells if it overlaps. A navigation grid or
a group of collision shapes is a separate representation and can still
describe the previous wall. Use the dirty bounds to update local
navigation, then reset the bounds after the update succeeds. The bounding
rectangle can cover unchanged cells between edits. After a resize, it can
also extend beyond the new map. Rebuild the navigation grid if its
dimensions need to change.

Generated collision groups follow their layers through reordering.
Synchronize them after edits or resizing, and sync a removed layer to
clear its old bodies. This lets the game choose when the simulation should
start using the new geometry.

Clear operations visit allocated chunks and release those that become
empty. The renderer visits the visible chunk range and refreshes
occupancy in changed chunks as they appear. A tile edit can reuse the
tileset images without uploading a new full-map texture.

### Map imports

`tilemap.load(path, format = tilemap.format.AUTO, level = "", automatic = true, unscaled = false) -> tilemap`
loads an owned map through the project filesystem or a mounted archive.
Format detection recognizes LDtk projects and levels. Pass `tilemap.format.TILED`
or `tilemap.format.LDTK` to select the importer explicitly. Images and external files
resolve relative to the map, tileset, or project that references them.
The map retains its tileset pixels after the archive is unmounted.

In 0.4, caught and uncaught tilemap content errors name the file that supplied
the invalid data when known. For example, a bad external tileset names its
`.tsj` file, and invalid layers in an external LDtk level name the `.ldtkl`.
A bad inherited project setting still names the `.ldtk`. The same rule applies
to world entries and entity fields read later. Long paths may start with
`...` to keep the filename, JSON byte offset when present, and reason visible.
The runtime error code remains `BL5001`. Update any exact comparisons of
caught content messages to allow for the path. Argument errors such as an
unknown level keep their previous wording.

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

### Lighting tile layers

Pair a normal sheet with the original artwork using the same image
dimensions, margin, spacing and tile positions. As with `blit.normal`,
RGB encodes the surface direction and `#8080ff` is flat. The tile artwork
supplies coverage, even where the normal image is transparent. Layer tint
affects coverage through alpha only. Opacity and overlapping placements
follow the color pass. Unpaired tiles and image layers write flat normals
using their own artwork's coverage. Empty cells leave the target alone.

Choose the tile ID before attaching a normal image. For a sheet, use the
ID returned by `tilemap.add_tileset` or look it up in the map's tilesets.
`tilemap.info(map)` returns an owned snapshot, so keep it in a variable
and free it after reading the ID.

Each image in a Tiled image collection is a separate tile. Use
`tilemap.get` for an image already placed in the map. For an unplaced
one, add its zero-based local ID to the tileset's `first_gid` and call
`tilemap.from_gid`. Only Tiled defines positive global IDs. A gap returns
`nil`. The lookup stays within the map's imported tilesets and allocates
nothing.

The map snapshots the normal image. The original can be edited or freed
after you attach it. Replacing the pairing, clearing it or freeing the
map releases its snapshot. An interior tile of a sheet, a tile with no
artwork or a mismatched size raises an error and keeps the previous pairing.

Draw color and normals at the same position, layer selection, camera and
target size. Clear the normal canvas to opaque `#8080ff` to avoid masking
the light a second time. The normal pass tracks flips, rotation, parallax,
overlapping LDtk placements and the selected animation frame, including
frames from other sheets. Paired automatic maps sample animation once per
game frame. On a manual map, call `tilemap.advance` before both passes.
For static scenery, keep both canvases until the visible contents change.
Use separate canvases for layers that need independent lighting.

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
level using the editor pivot to align the pattern. Whole repeats on either
side of the pivot select the same source pixels. A transparent pixel in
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

### Sight lines through tiles

For a guard looking across a slope, test the shapes in the map directly.
Pass endpoints in map coordinates. If the map is drawn at `position`,
subtract that placement from both world points. The query applies layer
offsets, cell flips, rotations and isometric projection. Use a layer name,
a zero-based index or `-1` for all layers, including hidden ones.

```blit
fn can_see(map : tilemap, position : vec2, guard : vec2, player : vec2) -> bool
    return tilemap.line_clear(map, guard - position, player - position, layer = "Walls")
end
```

The test reads current tile definitions and placements, so edits take
effect immediately. Empty cells, decorations without collision and space
outside the map are clear. A segment with identical endpoints tests
that point, including shared edges and corners. A malformed polygon
encountered in a crossed cell can raise an error. Use finite endpoints
and keep rays within the grid traversal limits.

Use `tilemap.raycast` for the first occupied cell, `pathfinding.line_clear`
for navigation on a grid and `physics.raycast` for physics bodies, including
moving objects. A sight line ignores drawing order, parallax, physics
materials and objects outside the tile collision definitions.

### Generated physics collision

Use `tilemap.raycast` to find a placed tile, including a decoration
with no collision shape. Read `hit.cell` directly. Converting
`hit.position` back to a cell can select the other side of a boundary.
For a sight line past a slope or through an open door, cast against
the generated walls with `physics.raycast` in world coordinates.
Refresh the walls after editing the map.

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

The stream keeps a room while it is loaded. The room exposes its map,
a mutable `data` dictionary and its zero-based catalog index through
read-only fields. Put room-specific entities, physics, navigation
or images in `data` if they should go away when the player leaves.
Unloading releases the map and the dictionary with everything it
owns. Borrows from earlier snapshots become stale. Freeing a stream
unloads all its remaining rooms.

Keep the player, HUD, camera and other state that crosses the
boundary with their own owners. If a room owns a companion that should
come with the player, detach it with `remove` before unloading and
keep the returned owning value. A room-owned array can borrow a
persistent value with `adopt = false`. The game decides when the
new room needs to load and how to initialize it.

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
changes. Each query reads the current weights and obstacles. You can name
the destination in a call, as in `pathfinding.cost(grid, start, end = exit_cell)`.
The word `end` remains reserved outside argument labels.

| Function | Behavior |
| --- | --- |
| `pathfinding.grid(width, height, diagonals = false, corners = pathfinding.corners.STRICT) -> path_grid` | Creates an owned grid with zero-based coordinates and at most 4,194,304 cells. For a diagonal move, `STRICT` requires both adjacent side cells to be open, `ONE_OPEN` requires one open side and `ALLOW` permits the move regardless of the adjacent sides. |
| `pathfinding.size(grid)`, `pathfinding.origin(grid)`, `pathfinding.contains(grid, cell)` | Query dimensions, read the map cell corresponding to grid cell `(0, 0)`, and test whether a coordinate is an integral cell inside the grid. Grids created with `pathfinding.grid` have origin `(0, 0)`. |
| `pathfinding.block(grid, cell, blocked = true)`, `pathfinding.blocked(grid, cell)` | Set or query an obstacle. All cells are initially open. |
| `pathfinding.block_many(grid, cells, blocked = true)` | Set or clear obstacles in a cell array or an integral rectangle. Terrain weights are retained. |
| `pathfinding.set_weight(grid, cell, weight)`, `pathfinding.weight(grid, cell)` | Set or read a destination cell's terrain cost. Default 1. Valid weights run from 0.000001 through 1,000,000. |
| `pathfinding.set_weights(grid, cells, weights)` | Apply one weight to a cell array or integral rectangle. For a cell array, pass a parallel weight array to give each cell its own cost. Obstacles are retained. |
| `pathfinding.find(grid, start, end, smooth = false, radius = 0) -> array[vec2]` | Runs A* and returns an owned array. A route includes both endpoints. A blocked endpoint or unreachable destination gives an empty array. |
| `pathfinding.find_into(grid, start, end, output, smooth = false, radius = 0) -> bool` | Reuse an existing array of `vec2` or `any`. Replace its contents with the path and return `true`, or clear it and return `false` if no route exists. Invalid input leaves the output intact. |
| `pathfinding.next_step(grid, start, end, radius = 0)` | Return one adjacent `vec2` cell on a cheapest route, the same cell when already at an open destination, or `nil` for blocked endpoints or no route. The value needs no `free`. |
| `pathfinding.route(grid, start, end, radius = 0) -> array[vec2]` | Plan free movement between exact local positions. Returns an owned array of waypoints including both endpoints, or an empty array if no route is found. |
| `pathfinding.line_clear(grid, start, end, radius = 0) -> bool` | Check the entire straight path of a point or disc between two local positions, including both endpoints. |
| `pathfinding.cost(grid, start, end, radius = 0)` | Returns the total route cost, or `nil` if no route exists. |
| `pathfinding.reachable(grid, start, max_cost, radius = 0) -> array[vec2]` | Returns every cell within a finite, nonnegative movement budget, in ascending route cost. The start is included at zero cost when open. A blocked start gives an empty array. |

Cardinal moves cost the destination weight. Diagonal moves cost the
destination weight times √2. Starting in an open cell and routing to the
same cell costs zero. Cell arguments must be integral and in bounds except for
`contains`. The positions passed to `line_clear` and `route` may be fractional.
Each grid retains its search workspace between queries.
Free the returned path after use. Existing paths remain valid after grid
updates and after releasing the grid. Deep copies of owners containing
a path grid are unsupported.

For several walkers heading to one goal, ask for one step per walker.
The grid searches backwards from the goal, continuing only as far as
needed for each new start. Use local grid cells. On a regional tilemap
grid, subtract `pathfinding.origin(grid)` from a map cell before asking
and add it back to the returned cell.

```blit
import pathfinding

board := pathfinding.grid(8, 4)
cell := vec2(1, 2)
step_to := pathfinding.next_step(board, cell, end = vec2(7, 3))
if step_to != nil then cell = step_to end
free(board)
print(cell)
```

Group calls by goal and radius. Walkers can reuse clearance checks for
cells the search has already reached. On weighted terrain, `next_step`
still checks for cheaper routes before returning a step.

Repeating the same obstacle or weight
values keeps the saved search, including when you refresh a gate with
`tilemap.update_navigation`. Changing a cell's blocked state or movement
cost discards the search, even if a later edit restores the original value.
Changing the goal or radius or using the workspace for another search
also discards it.
For an isolated trip across open ground or frequently alternating goals,
`find_into` can be faster. Equal-cost paths can differ between the two
calls. Walkers do not reserve cells or avoid each other automatically.

Use positive integral rectangle extents for bulk edits. A rectangle must
fit inside the grid, and every coordinate and weight in a list is checked
before applying the edit. When a cell occurs several times in a weighted
batch, its last weight wins. Both `block_many` and `set_weights` accept
temporary cell arrays. A parallel array of weights may also be temporary.
The grid copies the values and you keep ownership of any named arrays.

Use `smooth = true` to get waypoints for continuous movement. Cardinal
and weighted routes combine consecutive steps in the same direction.
Unweighted diagonal routes also take visible shortcuts where the grid's
obstacles and corner rules permit them. Use the default for movement that
needs every visited grid cell. `pathfinding.cost` always reports the
weighted grid distance.

Smoothed shortcuts from `find` and `find_into` connect **cell centers**. Convert each waypoint with
`tilemap.tile_to_world` and pass `center = true`. For a point starting
off center, visit the first center before following the route and move
from the last center to the exact destination. Skipping the first center
can cut through a blocked neighbor. A character with a physical radius
also needs clearance around walls.

### Plan for character size

Pass the same `radius` in cells to `find`, `find_into`, `cost`, `reachable`
and `next_step`. A positive radius requires room for the entire disc along
each step and each smoothed shortcut. Touching a blocked square or the
outside boundary blocks movement. Even a grid that allows cutting corners
cannot squeeze a disc through a blocked corner. Zero keeps the grid's
original movement and corner rules. Negative or nonfinite radii raise errors.

```blit
import pathfinding as nav

board := nav.grid(7, 5)
nav.block_many(board, rect(3, 0, 1, 5))
nav.block(board, vec2(3, 2), false)
a := vec2(1, 2)
b := vec2(5, 2)
assert(nav.cost(board, a, b, radius = 0.3) == 4)
assert(nav.next_step(board, a, b, radius = 0.6) == nil)
nav.block_many(board, rect(3, 1, 1, 3), false)
route := nav.find(board, a, b, smooth = true, radius = 0.6)
assert(count(route) == 2)
free(route)
free(board)
```

Cells without enough space behave like blocked cells for that search,
including the start and destination. `blocked` still reports the underlying
terrain. Costs use the center cell's weight. A result of no route means
no legal path through cell centers. An off-center gap might still fit.
Check the connections to exact positions with `line_clear`. For square
16-pixel tiles, a 10-pixel radius is `10 / 16` cells.

### Plan from an exact position

Use `route` for click-to-move characters, boats and other actors that can
move in any direction. Supply both positions and the radius in local cell
units. Integers are cell centers. The first point is the start and the last
is the exact goal. Equal positions yield one point if the actor fits.
A blocked or out-of-bounds position gives an empty array. Free the array
even when it is empty. Changes to the grid leave the array intact.

```blit
import pathfinding as nav

board := nav.grid(7, 5)
nav.set_weight(board, vec2(3, 2), 10)
start := vec2(0.25, 2)
goal := vec2(5.75, 2)
assert(nav.line_clear(board, start, goal))
points := nav.route(board, start, goal)
assert(count(points) > 2)
print(points)
free(points)
free(board)
```

Whether you request grid cells or exact waypoints depends on how your
character moves. `find` obeys the grid's step and corner settings.
`route` can choose any direction, and every leg must clear the same
obstacle check as `line_clear`, including legs that lead in from the
exact endpoints.

The route checks a direct crossing first and also connects each endpoint
to visible centers in a three-by-three neighborhood around its nearest
center. A halfway tie uses the greater index. The search can take eight
directions between centers, then try shortcuts up to eight turns ahead.
With weights, it uses a shortcut only when it costs less than the part
it replaces. A winding passage without usable cell centers can still
be missed.

A leg's cost adds up the distance through each cell times that cell's
weight. A segment running along a boundary uses the greater index.
Radius changes clearance while the center still sets the cost.
`cost` reports the separate cell-based distance. This approach can
find a useful free-movement path without guaranteeing the shortest
curve through open space. Replan from the actor's current position
when the terrain changes.

### Check a straight move

Use `line_clear` to test a shortcut from the character's current position,
or pass the same position twice to check whether a character fits there.
Integer positions are cell centers. Cell `(0, 0)` extends from `-0.5` to
`0.5` on each axis. Measure the radius in cells. The default tests a point.

```blit
import pathfinding as nav

board := nav.grid(5, 3)
nav.block(board, vec2(2, 1))
a := vec2(0, 0.25)
b := vec2(4, 0.25)
assert(nav.line_clear(board, a, b))
assert(not nav.line_clear(board, a, b, radius = 0.25))
free(board)
```

Touching a blocked cell or the outer grid boundary returns `false`, as does
going outside the grid. Allow a small margin for rounding near contact.
Nonfinite positions and negative or nonfinite radii raise errors.
The check reads the latest grid obstacles without allocating a path or
discarding a shared search. It ignores weights, step directions and corner
rules. Keep following the planned route when those rules matter.

For square tiles on an orthogonal map starting at world zero, divide the
world position by the tile width, then subtract `vec2(0.5, 0.5)` and
`pathfinding.origin(grid)`. Divide a world radius by the same width.
On rectangular tiles a circle in grid coordinates becomes an ellipse in
world space. For partial tile shapes, use tile or physics collision queries.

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

Both navigation calls accept a temporary rules array. Blit releases it
and any entries it owns when the call finishes, including on failure.
For example, `tilemap.update_navigation(grid, map, [{ layer := 0, cost_field := "toll" }])`
reads the tolls once. To reuse rules or their child collections, keep the
array in a variable and free it after the last update.

`tilemap.update_navigation(grid, map, rules = nil, region = nil)` reapplies
the supplied rules or the default collision rule to an integral rectangle in
map coordinates. Omit `region` to refresh the full grid.
Cells in the refreshed area start open with weight 1 before applying the
rules. Cells outside the area retain their current values. An invalid rule
or property leaves the grid unchanged. You can still edit the generated
grid directly with the pathfinding edit functions.

When a shared tile definition changes, pass its positive Blit ID as the optional final argument
`tile`. For example, after changing the cost of a bridge, call
`tilemap.update_navigation(grid, map, rules, tile = bridge)`. Blit scans
the region for that placed ID on any layer in the rules, or all layers
with the default rules. Flips, rotation, drawing offsets and animation
frames do not affect the match. On LDtk IntGrid layers, use the ID returned
by `tilemap.get` rather than the authored IntGrid value.

Each matching cell starts open at weight 1 and receives **all** the rules
in order. Other cells keep their manual weights and obstacles. A scan with
no matches changes nothing. Zero and unknown IDs are errors. Omit `tile`
to refresh every cell in the region. A full refresh can be faster if nearly
every cell matches and there are no manual edits to preserve.

Changing a definition does not mark placements dirty. Conversely, when you
remove a tile, its old ID can no longer find that cell. For nearby edits, read `tilemap.dirty_region(map, layer)` and pass the
result as `region` only when it is non-nil. Reset the dirty region after a
successful update. For distant edits, refresh each affected rectangle
separately. One bounding rectangle also resets any custom weights and
obstacles between the edits. When a grid covers only part of a map,
restrict each update to the cells inside that grid.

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

The emitter holds the shared pixels or animation data it needs to
draw. Releasing the original owner or editing a separate copy of its
image leaves those visuals available. Style and curve changes take
effect on particles already alive.

A trail can appear on screen while its particle is offscreen.
`particles.drawn` counts particles submitted by the last draw.
It excludes trail segments, and a clip can hide a particle after
submission. For additive blending with an unrotated camera,
consecutive axis-aligned segments moving in the same direction can
share a draw. Turns, reversals and other particles still blend in
order. `runtime.stats()` can show the difference in draw and upload
counts.

Changing the trail settings resets its history at each particle's
current position. The trail interpolates positions between
simulation samples. With constant velocity, an elastic collision
can fold across any number of wall hits in one update. With
acceleration or damping, an axis that reaches 64 impacts rests
at the wall for the rest of that update.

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
| `vertex_uploads`, `texture_uploads`, `gpu_upload_bytes` | Vertex and texture upload counts and their combined payload bytes since measurement started. A vertex upload includes any shared triangle indices for that batch. The byte count includes the indices and excludes alignment padding. |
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
| Image | `size` in pixels, `backing_references` from live image handles and ready preload results |
| Canvas | `size` in logical pixels, `linear` effective filter flag |
| Font | `bitmap`, `default_size` in pixels, `fallback_count` |
| Sound | `duration` in seconds, `streaming`, `backing_references` from live handles, voices and ready preload results |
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
releases anonymous owning path arrays after reading them. If an entry isn’t
a path string, the error identifies the argument and its zero-based array
index, for example `sounds[1]`.

When several entries request the same image or the same sound from the
same source, Blit reads it once per batch. An image request and a sound
request are always separate. Each index gives you an independent handle.

Preloading prepares a particular file's contents. If the name matches a
previous request, Blit still checks what is in the file. The same name,
timestamp or size alone is insufficient. Unchanged pixels may reuse an
existing texture. Decoded samples can be reused while a handle, voice
or cached result holds them. A stream does not provide decoded samples
to reuse. Each voice still has its own playback settings.

Unused image backing can stay in the cache for up to 15 seconds after the
last handle is freed. A preload that verifies matching contents before
expiry or eviction can reuse that backing. Edited pixels stay separate
from the original file. A ready result can add a backing reference even
before you take it, so editing the live image can give that handle a
private copy. The waiting result keeps the original pixels.

Check a batch with `resource.info(batch)`. Its `completed` count includes
failures. Taking a result transfers an image or sound handle you own.
A pending slot gives `nil`. A failed or already taken slot raises an
error. A decode failure includes the type, index and path. Indices
include images first, so in a batch of two images and one sound, the
sound is at index 2. Catching a failed request leaves other results
available.

Freeing the batch cancels outstanding work and releases results you
did not take. A result you already took keeps its separate lifetime.
You can start a new batch immediately after freeing the previous one.

Cancellation is cooperative. For example, a canceled SVG preload can stop
between elements, between the fill and stroke of a shape, while drawing
bands of a complex path, or between groups of pixel rows. Parsing the
document, preparing a path or drawing one band can still delay the next
batch. A canceled load never publishes a partially drawn image.

Each running program can process one batch at a time. A batch can hold up to
256 requests and 256 MiB of prepared payload awaiting collection. Repeated
requests count separately toward 256. Their shared payload counts once
toward 256 MiB until you take the last copy. Virtual-time runs prepare
batches synchronously for repeatable test results.

```sh
blit --root . examples/preloading.bl -- tests/fixtures/audio/bands.flac
```

### Asset watches

During source development, `resource.watch(asset, path)` connects an
existing loose file to an image or decoded sound handle. Blit checks
up to 64 watches every quarter second of unscaled time. It compares size
and reported timestamps, so an edit that keeps the same size needs to
change a reported timestamp to be detected.

Blit decodes a changed file in the background and applies a successful
reload between frames. Every alias of the watched handle sees the
update. Image copies and slices keep their pixels. Other sound handles
and voices already playing keep their original audio. Streamed sounds
still use their normal streaming rules.

Blit can apply up to four small image edits together between frames. It
loads large images and sounds individually. Each watched handle has its
own reload count and error status. When a game preload interrupts a group,
Blit keeps completed results for the next file check and retries unfinished
edits individually. A newer save supersedes an older pending result.
Use the asset’s reload status to check for an update instead of counting
frames.

Game preloads take priority over development hot reload. You can submit
`resource.preload()` during a watched file update. The worker finishes any
active read before starting the game batch. Frequent batches can delay
hot reload. When the loader is available again, Blit checks the latest
edits for assets that are still watched. The limit of one running game
batch is unchanged.

On Windows, an open read can briefly prevent an editor from replacing
the file. If a save fails because the file is in use, retry the save
after the read finishes. An accepted game preload does not mean that
the previous file has already closed.

`resource.info(asset)` includes `reload_state`, `reloads` and
`reload_error` for a watched asset. In 0.4 the error string identifies the
watched file before the reason. A missing or invalid file leaves the
previous data usable. The next file change triggers another attempt. Use
`resource.unwatch(asset)` to remove a watch. Freeing the asset retires the
watch without keeping the asset alive. You can reuse its slot immediately,
even before the next poll. The limit applies to 64 live watches.
Manual graphical games service watches
after `window.present()`. Headless games can service them with `input.poll()`.

## Layered scenes

`import scene`

Each `scene.add` loads a project-relative `.bl` entry and creates an independent
instance of its top-level state. An ordinary module imported by several scene
instances initializes once per program run. Scene entry files can import
native libraries and ordinary project modules. An entry used as an ordinary
import has a separate ordinary module state.

| Function | Behavior |
| --- | --- |
| `scene.add(path, layer = 0, active = true, visible = true, input_enabled = true, data) -> scene_instance` | Queues an instance with optional startup data. A path containing `#` raises an error. Syntax, type and callback signature failures are reported from this call. |
| `scene.count() -> int` | Counts loaded instances, including multiple instances of one file. |
| `scene.list() -> array[string]` | Returns an owned snapshot of instance identifiers in layer order. Free the array when finished. |
| `scene.get(path : string) -> any` | Accepts an exact identifier from `scene.list()` or a unique file path. Returns the handle or `nil` if absent. An ambiguous file path raises an error. |
| `scene.replace(instance, path, layer, active, visible, input_enabled, data) -> scene_instance` | Queues a replacement with optional startup data. Omitted layer and flags inherit from the outgoing scene. A compile or startup validation failure leaves it in place. |
| `scene.configure(instance, layer, active, visible, input_enabled)` | Changes supplied settings. Layer changes take effect at the next callback boundary. |
| `scene.current() -> any`, `scene.alive(instance) -> bool` | Read the current scene's handle, or nil in the host. Test whether an instance is pending or live. |
| `scene.remove(instance) -> bool`, `scene.clear()` | Queue removal of one instance or every existing instance. Removal immediately stops further update and draw calls. It returns false for an already removed handle. |
| `scene.flush()` | Applies queued lifecycle changes from the host. From a scene callback, signal dispatch or detached coroutine, changes wait for the next safe host boundary. |
| `scene.fixed_update(delta)`, `scene.update(delta)`, `scene.draw()` | Drive the corresponding phases from the host's manual loop. Deltas are finite nonnegative seconds. The automatic loop drives scenes after the host callback for each phase. |

The path identifies the file, while the handle identifies one running
instance of that file. Use the handle returned by `scene.add` if the same
menu can open more than once. You can also retrieve a handle by passing
an identifier from `scene.list()` to `scene.get`. A plain filename must
match a single instance within the project or the calling pack. The lookup includes queued, inactive and invisible
instances. A queued removal leaves the lookup immediately. The manager
owns the result.

The runtime visits scenes in ascending layer order for each phase. If
two scenes share a layer, the one added first runs first. Scene
callbacks are `enter()` or `enter(data)`, `fixed_update(delta)`,
`update(delta)`, `draw()`, `pause()`, `resume()` and `exit()`. They return
`void` and run synchronously. They can start ordinary coroutines.

An inactive scene stops its updates, scene coroutines and subscriptions.
Visibility controls whether its draw callback runs, so an inactive
world can stay on screen while a pause menu is open. Input is separate
again. Disabling input masks events, actions, text and pointer reads
inside that scene. Configuring bindings and managing devices still
affects the program. Adding an overlay by itself leaves the world active.

A coroutine remembers the scene where it started, including when it
calls a function bound to another scene instance. Pausing a scene
involved in the work pauses the task. Removal cancels it and runs its
defers before `exit()`, so a loading task can release a pending batch
while the scene's own state is still available. Blit then disconnects
signals and releases owned scene globals, including receiver cleanup
on any named dictionaries they own. An outstanding iterator over a
borrowed scene collection can delay resource release until it closes.

Ordinary modules can be shared by several scenes, so their globals are
still available while another room opens. Each module's `exit()` runs
during application shutdown after scene and entry cleanup, in reverse
module initialization order. A scene callback or closure saved after
that scene is removed still carries its original instance identity.
Calling it raises a runtime error. In a source run Blit loads scene files
through the project filesystem and caches their compiled forms for the run.

### Inspect loaded scenes

Use `scene.get("scene/game.bl")` to look up a scene by its filename.
If several instances share the file, pass an entry from `scene.list()`
to the same function to select one of them.

Each entry in `scene.list()` combines the project-relative scene path with
`#` and 16 uppercase hexadecimal digits, for example
`scenes/game.bl#9E3779B97F4A7C15`. Every instance has a suffix, even when
only one instance uses the file. An XPack scene uses the path within its
pack. Pass the complete identifier to `scene.get`. The path must match
exactly. The hexadecimal digits can use either case. A missing, malformed
or stale identifier returns `nil`. Use a plain file path to load a scene.
`scene.add` rejects any `#` in the path, including a suffix from `scene.list()`.
A rejected call leaves the loaded scenes unchanged.

Run this host beside the `menu.bl` file from the first example. It closes
only the higher layer. The remaining menu is now unique by filename.

The count and list include queued additions, inactive scenes and invisible
scenes. They exclude the host and instances queued for removal. The list
uses ascending layer order and breaks ties by creation order. A layer change
can move an entry in the next snapshot. Its identifier stays the same.
Replacing a scene gives its replacement a fresh identifier, even when
loading the same file. Identifiers are valid only within one game run.

```blit
import scene

scene.add("menu.bl", layer = 10)
scene.add("menu.bl", layer = 20)
scene.flush()

menus := scene.list()
defer free(menus)
top := scene.get(menus[1])
if top != nil then
    scene.remove(top)
end
assert(scene.count() == 1)
assert(scene.get("menu.bl") == scene.get(menus[0]))
scene.flush()
```

An earlier snapshot keeps its original strings when scenes change.
Editing or freeing the array leaves the scenes alone. Use
`scene.get` to check a saved selection before acting on it.
`scene.remove` still takes a handle. A file path passed to `scene.get`
must identify a unique instance.

### Hand off a preload between scenes

Picture a transition curtain hiding a room swap. The new room wants to
preload its art as soon as it enters, but the old room may still own a
batch. Blit has one game preload at a time. Queuing both scenes together
can start a lower incoming layer before it cancels the outgoing room's
task. A removed handle already looks dead at that point, even though
cleanup is pending.

Give the old room's loading task the batch and register
`defer free(batch)` right after creating it. That releases the loader on
completion, failure or cancellation. Images and sounds the task has
already taken have separate owners. Leaving batch cleanup to `exit()`
can be too late when an iterator still holds on to an old scene collection.

Have the foreground host call `scene.remove(old)` and `scene.flush()`
first. This cancels the old task and runs its defers. Then queue the new
scene with `scene.add` and flush again. The new batch can be accepted
while the worker finishes canceling the old work. Leave other preload
producers idle and reveal the room when its new batch is ready.

A transition coroutine can ask for the swap in the host's next
`update()`. A flush from a scene callback, a signal dispatch or a detached
task leaves changes queued until a safe host boundary. The separate
flushes remove the old room before the new one is validated. Have a
fallback if the next scene path, startup data or `enter()` can fail.
Flush removal of a failed instance before retrying. See
[Island Ferry](../examples/ferry/main.bl) for the full handoff.

### Startup data

Give a scene startup data when it needs something from the caller to
get started, such as which rooms a transition will open. Declare one
`enter` parameter and pass `data` to `scene.add`, `scene.replace` or
`xpack.add_scene`. The parameter may have a type and a default. A
scene with a zero-argument `enter()` takes no startup data. A required
parameter needs a matching value.

Replacement checks the new scene and copies its data before retiring
the outgoing instance. It does not inherit the outgoing startup data.
If activation later fails in an initializer or `enter`, Blit does not
restore the old instance. This lets the caller distinguish an invalid
request from a scene that failed while starting.

```blit startup-host.bl
import scene

paths := ["scenes/game.bl", "scenes/hud.bl"]
scene.add("scenes/transition.bl", layer = 100, data = paths)
free(paths)
scene.flush()
```

In `scenes/transition.bl`, keep the owned array in a scene variable if later
callbacks need it. Assign it directly in `enter` before calling a helper
such as `set_scenes(items)`. A helper receives a borrow. Assigning that
borrow to another variable does not transfer ownership, so only free
the copy through the owning variable.

```blit transition.bl
items : any = nil

fn enter(paths : array[string])
    items = paths
end

fn exit()
    free(items)
end
```

In the host example, the array belongs to the host. Queuing the scene
takes a snapshot, which is why the host can free its array before
`scene.flush()`. Each new instance gets a deep copy of the collection.
Owned descendants become separate values, and aliases inside the tree
refer to their corresponding copies. A borrow to a managed value
outside the tree is rejected. Numbers and strings pass as values.

An inline argument such as
`scene.add("shop.bl", data = { stock := inventory })` also gives the
scene its own copy of the startup collection. Blit releases the
temporary container and preserves the host's live `inventory` and its
aliases, including when the call fails. A literal assigned to a
variable uses the ordinary collection ownership rules.

If a deferred scene call selects its data from a temporary container,
the selection and the snapshot happen at different times. In
`defer scene.add("shop.bl", data = [{ stock := inventory }][0])`,
Blit evaluates the index when registering the defer and keeps the
parent alive until the call runs. The snapshot can therefore include
a change to `inventory` made before that later call.

An awaited call keeps the temporary alive while a later argument is
suspended for the same reason. Failure or cancellation releases the
temporary. Keep the original owner alive until the operation finishes.
When two pending calls need the same child, give each its own copy.
A borrow from one pending container into another fails validation.

This last pattern needs a rebuilt program and its matching player.
The compiler marks the temporary-lifetime protection in the bytecode,
including potential scene calls through a function value. Older
players reject marked images with `BL4002`. A known `scene.replace` or
`xpack.add_scene` call with `data` also needs a
[version 7 player](publishing.md#compiled-programs), even as a direct call.
New players can load compatible older images.

A pending instance already has its data by the time it enters. This
includes a scene queued inactive. Removing a pending scene releases
the copy. If a path appears only as a string in startup data, include
the corresponding compiled scene using the rules for dynamic paths
in [publishing](publishing.md#build-a-game).

### Methods and closures in startup data

Copying a dictionary can give the scene its own score record while a
callback inside it still updates the host. A stored method keeps the
receiver it had when it was bound. A closure keeps its original
captures. Keep those original owners alive until the last call. A call
through a released receiver raises a stale-reference error.

The [round example](../examples/scene_callbacks/main.bl) makes the
difference visible. Run `blit examples/scene_callbacks/main.bl` from
the source tree. The round captures a starting score of 10. The host
changes its own score to 20 before the round enters. The round's
`options.award_host(5)` takes the host to 25, while
`options.score.award(2)` takes the round's own score to 12.

The replacement takes its snapshot when the host is at 25. It follows
the same two paths, ending at 27 in the round and 30 in the host.

### Canvas transitions

`scene.transition(from, to, progress, style = scene.transition_type.CROSSFADE, bounds, direction = scene.direction.LEFT, fade_color = #000000ff, block_size = 24, seed = 0, linear, effect)`
composes two canvases onto the current drawing surface. Progress ranges from
zero to one. Omit bounds to cover the target. Use `scene.transition_type`
members `CROSSFADE`, `FADE`, `CIRCLE`, `WIPE`, `SLIDE`, `PIXELATE` or
`DISSOLVE`. Wipe and slide accept `scene.direction.LEFT`, `RIGHT`, `UP` or
`DOWN`. Fade passes
through the supplied color. Pixelate uses a maximum block size in target
pixels, and dissolve is repeatable for the same seed and bounds.

Inputs use premultiplied alpha. Omit the filter override to use the active target's sampling policy. Built-in transitions use screen coordinates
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
| `tcp.send(socket, data)` | Accepts a string or packed byte array of at most 1 MiB per call. Returns the byte count, which can be zero or shorter than the payload. |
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

### Retrying a partial TCP send

Keep a named buffer when you need to retry a transfer. A TCP send can
accept part of a packet or return zero. Remember the number of bytes
accepted and retry only the remaining suffix on a later update. This
helper sends at most 1 MiB and leaves the caller's packet intact.

```blit
import tcp

fn send_more(connection : socket_handle, packet : array[byte], sent : int) -> int
    if sent == count(packet) then return sent end
    length := count(packet) - sent
    if sent == 0 and length <= 1048576 then return tcp.send(connection, packet) end
    if length > 1048576 then length = 1048576 end
    tail := packet.slice(sent, length)
    defer free(tail)
    return sent + tcp.send(connection, tail)
end
```

Start with `sent = 0` and keep the returned offset. Free the packet when
all bytes have been accepted or you abandon the send. For a rejected UDP
datagram or WebSocket message, retry the whole message if still needed.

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
| `convert(value, to : scalar type)` | Converts a value to `bool`, `string`, `number`, `byte`, `short`, `int` or `float`. |
| `convert(value, to : string)` | Accepts the same target names as strings, including names chosen at runtime. |
| `convert(value, to : enum type) -> enum` | Converts an exact member name or a declared numeric value and returns a value of the target enum type. |
| `clear(collection) -> void` | Removes all entries, destroys owned children and retains capacity. |
| `free(collection) -> void` | Destroys an owning collection reference and its owned descendants. |

```blit
assert(2 + 2 == 4)
assert(true, message = "expected the flag to be set")
assert(get("Blit", 4, "?") == "?")
print("score", 10)
```

Use `convert("42", int)` or `convert(to = int, value = "42")` to read a
whole number from text. Conversion leaves the input unchanged and returns
a scalar that needs no `free`. A variable in scope named `int` takes
precedence. Use `"int"` to request the built-in conversion in that scope.
Unsupported built-in targets such as `vec2` produce a compile error. Invalid
input, overflow and unsupported target strings raise runtime errors.

Use a type such as `ore_type` or `ores.ore_type` as the enum conversion target.
The value can be a case-sensitive declared name or an exact whole number
within the signed 64-bit range. An integral float such as `2.0` is accepted
when the enum declares that value. Unknown names, fractional or out-of-range
numbers, undeclared numbers and other input types are errors. An invalid
constant is diagnosed during compilation. A failed conversion of a runtime
value raises an error that `try` and `catch` can handle.
[Enum examples](language.md#enums)

### Dictionary key lifetimes

[Dictionary literals](language.md#dictionaries), bracket access, `get`,
`set`, `contains` and `remove` use the same key rules. Any valid runtime
value can serve as a key or a stored value. A `dict[K, V]` enforces both
declared types. An untyped dictionary can hold unrelated types together.
Format rules such as JSON's string object names apply only to that format.

Equal values have equal hashes. Lookup checks equality even when hashes
match. For example, `get(textures, ore_type.Copper)` and
`textures[ore_type.Copper]` both include the declaring enum in the key.
Mutable objects use stable identity for equality and hashing, so changing
an array or an instance's fields cannot move its entry.

```blit
path := [1, 2]
marks := {}
marks[path] = vec2(3, 4)
path[0] = 9
assert(marks[path] == vec2(3, 4))
free(marks)
free(path)
```

Using a named allocation as a key borrows it. Keep its owner alive until
you remove the key or finish with the dictionary. A freed handle is stale,
and a new allocation cannot inherit its entry. An anonymous owning key
created directly for insertion belongs to the dictionary. Removing its
entry, clearing the dictionary or freeing it releases that key. Values
retain the usual collection ownership rules. A deep copy redirects keys
within the copied ownership tree and preserves external references.

### Collection display and copying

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

Use a shallow copy when you need a separate list or dictionary but want
its entries to keep referring to the same managed values. For example,
sorting a shallow copy of a room's registry changes the order of the
copy while each actor remains owned by the room.

A deep copy gives you new versions of the resources owned inside the
collection, if those resources support copying. Blit redirects
internal borrows to their counterparts in the copy. Two entries that
pointed to the same owned record still point to the same record as each
other in the new tree. A borrow outside that tree still points to the
original resource. Creating the copy raises an error if it encounters
a stale reference.

An owning collection runs the `exit()` callbacks of its owned named dictionary
instances before releasing their resources, including on replacement and
`clear`. Removing an owned entry returns ownership without running `exit()`.
Adding that owning value to another collection keeps the same instance alive.
A new named dictionary made by `copy` has its own `enter()` and `exit()`.

Dictionary `keys()` and `values()` return owned arrays in storage order.
Both borrow managed entries. A direct `keys()` call on a temporary
dictionary keeps that dictionary alive with the returned array if any key
refers to it or one of its owned descendants. Otherwise the call releases
the temporary immediately. Keep the array alive while using those keys.
Direct `contains()` calls release anonymous owning arrays and dictionaries
after the lookup. Dictionary `contains(key)` checks presence
even when the stored value is `nil`. These methods are available in direct
dot calls when the dictionary has no field with that method's name.

In a loop source, Blit keeps temporary owners of borrowed entries alive
through the loop. This covers direct `get` calls, including temporary
fallbacks, and chained calls such as `rewards().values().slice(0, 2)`.
If you store the result for later, keep the original collection alive
until you finish using its entries.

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
| `math.floor(value, digits = 0)` | Rounds toward negative infinity. |
| `math.ceil(value, digits = 0)` | Rounds toward positive infinity. |
| `math.round(value, digits = 0)` | Rounds to the nearest value at the requested precision, with ties away from zero. |
| `math.trunc(value, digits = 0)` | Rounds toward zero. |
| `sqrt(value)`, `pow(base, exponent)`, `exp(value)` | Compute square roots, powers, and the natural exponential. Invalid real domains and nonfinite results raise errors. |
| `log(value)`, `log2(value)`, `log10(value)` | Compute logarithms of positive inputs in bases e, 2, or 10. |
| `approximately(left, right, epsilon = 1e-9)` | Compare the absolute difference to the tolerance scaled by the greater of 1 and the operands' magnitudes. A zero tolerance uses exact float equality. |
| `deg_to_rad(angle)`, `rad_to_deg(angle)` | Convert between degrees and radians. |
| `lerp_angle(start, finish, amount)`, `move_toward_angle(value, target, delta)` | Follow the shortest arc in degrees. A half-turn follows the negative direction. The result remains relative to the starting angle and can lie outside `[0, 360)`. |

Rounding accepts whole-number `digits` from 0 through 15. Omitting it
rounds to whole units. Integer arguments retain their exact values.
For floating-point inputs the result is a binary64 approximation of the
rounded decimal value. A decimal boundary uses its nearest binary64
representation. When the decimal step is smaller than the available
binary64 spacing, a sufficiently large value is returned unchanged.

Operations that use binary64 require exact conversion of integer arguments and reject nonfinite results.
`math.PI`, `math.TAU` and `math.E` are binary64 constants.

```blit
import math
assert(math.div(-10, 4) == -2)
assert(math.round(1004.23543, 2) == 1004.24)
assert(math.floor(-1004.23543, 2) == -1004.24)
assert(math.trunc(-1004.23543, 2) == -1004.23)
```

## Text

`import text`

The language provides [string concatenation](language.md#strings) with
`+` and `+=` without an import. Use `text.join` to combine an array of
strings with a separator.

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

Both polygon queries borrow named arrays and release temporary vertex
arrays on return. For example, you can pass an inline triangle to
`geometry.polygons_intersect` alongside a named outline.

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

### Noise textures

`noise.texture(width, height, scale = vec2(32, 32), kind = noise.kind.PERLIN, seed = 0, octaves = 4, lacunarity = 2, gain = 0.5, low = #000000, high = #ffffff, offset = vec2(0, 0), seamless = false) -> image`

Create an owned, editable image. Free it when finished. The image size limits
and fractal sampling limits above apply. Each scale component is a positive
finite number of pixels per noise unit. Offset components are finite pixel
distances, added before dividing by scale. Pixel `(x, y)` samples
`noise.fractal((x + offset.x) / scale.x, (y + offset.y) / scale.y, ...)`.
Cellular noise already lies between zero and one. Other kinds use
`(sample + 1) / 2`. This weight blends the straight RGBA components of
`low` and `high` with `color.lerp`.

With `seamless = true`, coordinates wrap at the width and height. Four
translated fields blend smoothly across the tile, which can soften contrast.
The first and last pixels are neighbors. To animate a looping pattern,
generate the image once and scroll it with `blit.repeat`. Generation is
synchronous and costs more with large images, extra octaves and wrapping.

To animate a surface that changes shape, scroll an opaque grayscale
tile and a translucent one at different speeds onto the same canvas.
Use a second canvas for color. Under `blit.blend_mode.SCREEN`, draw the
grayscale canvas several times with `blit.grade`, changing brightness,
contrast and the color mask for each band. Restore `ALPHA` afterward.
Apply any overall fade once to the finished color canvas.

```blit
import noise

stone := noise.texture(64, 64, vec2(12, 12), kind = noise.kind.CELLULAR,
    octaves = 1, low = #dad1c5, high = #493942, seamless = true)
free(stone)
```

### Sample a texture without creating it

`noise.texture_weight(position : vec2, width : int, height : int,
scale = vec2(32, 32), kind = noise.kind.PERLIN, seed = 0, octaves = 4,
lacunarity = 2, gain = 0.5, offset = vec2.ZERO, seamless = false) -> number`

Returns the blend weight from 0 to 1 that `noise.texture` uses before it
mixes colors and rounds the channels to bytes. This call allocates no image
and returns a number you can use directly. Use the same dimensions, scale,
basis, seed, octave settings, offset and seamless setting as the texture.
At an integer pixel, `color.lerp(low, high, weight)` gives the stored color.
At a fractional position Blit samples the continuous field directly.
Near a seam, both calls clamp tiny rounding errors to the 0 to 1 range.

* Use finite pixel coordinates. With the default settings, both components
  must be at least zero, with `x < width` and `y < height`. Positions outside
  these bounds raise an error even if the offset would move them inside.
* With `seamless = true`, positions repeat every width and height, including
  negative positions. For a width of 64, x = -0.25 selects 63.75 and x = 64
  selects 0. Blit then applies the offset and blends the same four fields
  as the generated image.
* Both calls accept dimensions from 1 to 16,384 and at most 16,777,216 pixels
  in total. The same scale and fractal limits apply. The offset can move
  the sampled field in either direction.

Use the weight for game rules that need more precision than a color channel.
For example, this crystal lies just to the left of the repeated tile.

```blit
import math
import noise

weight := noise.texture_weight(vec2(-0.25, 5), 64, 32,
    kind = noise.kind.CELLULAR, seed = 17, seamless = true)
print(math.round((1 - weight) * 10))
```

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

Joining or normalizing a path works on its text. It can describe a file
that has yet to be created, and it does not follow symbolic links. Blit
uses `/` for the normalized separator. Upward segments such as `..`
stay in a relative path when needed. With an absolute root, traversal
stops at that root. On Windows, use an absolute drive path such as
`C:/file` or a relative path such as `file`. A drive-relative path
such as `C:file` is invalid.

## Files and streams

`import fs`

Filesystem paths use `path.resolve` rules. Relative paths are rooted at the project directory. Absolute paths and parent segments can address files the host process has access to. I/O is synchronous.

**File diagnostics in 0.4.** When file contents are invalid, the caught message
and the uncaught error identify the failing file. This includes `archive.open`,
`xpack.mount`, `xpack.inspect`, Workshop pack loading, `binary.load`,
`binary.load_checked`, `input.load_bindings` and `locale.load`. Archive
reads and streams identify the member. A path inside a mount uses the virtual
filename. Very long paths can start with `...` so the filename and reason fit.

Exact message comparisons may need updating. For example, a damaged save can
now report `binary.load '/games/flight/slot.bls' at byte 0: invalid native save signature`.
The error code, reason and byte offset are unchanged. Argument errors,
pack compatibility checks and in-memory operations such as `binary.decode`
keep their existing wording. Missing input profiles still return `false`.

When diagnosing startup failures, check the indicated replay file, compiled
program, package or archive member. Long scene paths may also start with
`...` so the source location and compiler error stay visible.

| Function | Behavior |
| --- | --- |
| `read_text(path)` | Reads and validates UTF-8. Preserves line endings and embedded zero bytes. |
| `write_text(path, text)`, `append_text(path, text)` | Write UTF-8 bytes. Write truncates first. Append preserves existing contents. |
| `read_bytes(path)` | Returns an owned packed `array[byte]`. |
| `write_bytes(path, bytes)`, `append_bytes(path, bytes)` | Write a packed `array[byte]` unchanged. Write truncates first. Append preserves existing contents. |
| `replace_text(path, text)` | Stage UTF-8 text, preserving line endings and embedded zeros, then replace or create the file. |
| `replace_bytes(path, bytes)` | Stage a packed `array[byte]` unchanged, then replace or create the file. |
| `exists(path)` | Returns false for a missing path. |
| `info(path)` | Returns an owned dictionary with `kind`, `size` in bytes and `modified` in Unix seconds, or nil for a missing path. Kinds are `fs.kind.FILE`, `DIRECTORY` and `OTHER`. |
| `list(path)` | Returns an owned `array[string]` of names in UTF-8 byte order. |
| `mkdir(path, parents = false)` | Creates a directory. Pass `parents = true` to create missing parents. An existing directory is accepted. |
| `remove(path)` | Removes a file or empty directory. |
| `copy(from, to)` | Stages a copy of a regular file in the destination directory and replaces the destination after the copy succeeds. Errors identify the failed source or destination. |
| `move(from, to)` | Renames through the host filesystem and replaces an existing file where the host supports that rename. Host rename errors show both paths. |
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

A stream has a current byte position. Reading returns an owned packed
array and advances by the number of bytes read. A read at the end of
the file can return fewer bytes than requested. Omit the size to read
the rest of the stream. Each read is limited to 256 MiB. A write takes
packed bytes and returns how many bytes it wrote. `flush(file)`
reports errors in pending writes.

`tell(file)` reads the current position. The call
`seek(file, offset, origin = fs.origin.START)` takes a signed byte offset
from the start by default. Use `CURRENT` or `END` from
the same enum to make that offset relative to where you are or to the
end of the stream. An `APPEND_READ` file starts reading at offset zero.
Writes in either append mode still go to the end.

You own the stream and the arrays it returns separately. Freeing the
stream closes it and invalidates its borrows. A shallow collection
copy can still borrow an open file from its owner. A deep copy
rejects an owned open file.

A failed direct write with `fs.write_text` or `fs.write_bytes` can leave an empty or partial file. Keep named bytes if you need to retry and check the file position before resuming a stream.

If a save slot already contains a file you want to keep on an ordinary
write error, use `fs.replace_text` or `fs.replace_bytes`. Like
`binary.save`, they write a temporary file in the destination directory
and finish it before replacing the requested name. That requires room
for the new file alongside the old one, and permission to create and
replace files in that directory. Empty content intentionally produces
a zero-length file.

A write, close or replacement error raises a catchable error and
Blit tries to remove the temporary file. You still own a named input
array. Passing an anonymous owning byte array consumes the temporary
after the call. A successful call returns no value.

Use a directory whose other writers you trust. The same replacement
rules apply to `binary.save`, checked saves, `fs.copy` destinations
and completed archives.

- A new file receives normal creation permissions. If another writer creates that name first, the call fails.
- Existing regular files retain their access restrictions. Linux preserves the owner, group, mode and POSIX access ACL. Windows verifies the owner, group, discretionary access list and integrity label. A lock, read-only attribute or inability to preserve access can prevent replacement. Linux rejects world-writable directories without the sticky bit. Windows rejects public write grants to Everyone or anonymous users on the destination directory. These checks cannot establish that every other writer is trusted.
- Blit rejects a symbolic link or Windows reparse point at the destination. Replacing a hard link changes only the requested name. Other links and open readers of the old file retain the old contents.
- Blit checks the original file identity and access metadata again before replacement. An external writer with directory access can still race the final check. Coordinate writers to the same name.
- Replacement protects against ordinary write errors. It does not force the file and directory to stable storage. A crash can leave temporary data and a power loss can lose changes.

On Linux, `userdata` uses `XDG_DATA_HOME` or `~/.local/share`. On macOS it uses `~/Library/Application Support`. On Windows it uses `LOCALAPPDATA`. File operations report synchronous errors through the normal Blit runtime error mechanism.

In browser packages, `fs.userdata("hero")` returns a directory inside the current project's browser save storage. IDs are case-sensitive and separate. Use the returned path instead of constructing the directory name. Keep the project ID and the site's origin stable to find prior saves. Existing relative files stay in their original locations. The browser copies changes to IndexedDB asynchronously. A successful filesystem call only confirms the write to the virtual filesystem. See [browser publishing](publishing.md) for storage warnings and shutdown behavior.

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

A packed array can be a short-lived input to the next operation.
When you pass it directly to a binary read or write, compression,
a file write, a checked buffer write, `archive.add`, `image.decode`,
`image.from_pixels` or `audio.decode`, the built-in releases that
temporary after using it. A returned collection or resource has its
own lifetime. Keep a named array if you need the original input later.

Sending a packed byte payload through `net.send`, `tcp.send`,
`udp.send`, `ws.send`, `steam.cloud_write` or the `body` of `http.start`
also reads or copies the bytes before returning. The temporary can
be freed even when a send is partial or a message is rejected. Store
the bytes first for retry code. Named buffers and borrows keep their
owners, as do the JSON collections, headers and RPC argument lists
used by other parts of these APIs.

```blit
import binary
import compress

player := { score := 17 }
packed := compress.encode(binary.encode(player))
restored := binary.decode(compress.decode(packed))
assert(restored.score == player.score)
free(restored)
free(packed)
free(player)
```

A standalone call still runs even when you ignore its result. Blit releases
the fresh byte array returned by any of the following calls if the statement
discards it.

- `binary.create`, `binary.encode`, `compress.encode` and `compress.decode`
- `buffer.raw()` and `buffer.read_bytes(offset)` on checked binary buffers
- `fs.read_bytes`, `archive.read`, `image.encode`, `image.pixels` and `steam.cloud_read`
- `fs.read` and `tcp.receive`

The compiler warns with BL2004 when it recognizes a discarded result in
the first three groups. Stream reads can advance a file cursor or consume
incoming data, so the last group stays silent. A call through a variable
can still release unused bytes when the target is known only at runtime.
Errors still reach your handler. A stored result remains yours to free.

Use `binary.save` to write a file. To keep a snapshot in memory, store the
result of `binary.encode`.

```blit
import binary

snapshot := binary.encode(17)
assert(binary.decode(snapshot) == 17)
free(snapshot)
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
`binary.decode(bytes, plain_dicts = false)` reads that representation. `binary.save(path, value,
compress = false)` writes it through private staging in the destination directory and replaces the
destination after a successful write. `binary.load(path, plain_dicts = false)`
reads it. Free a
loaded collection when its owner finishes with it. With `compress = true`, the
writer retains Zstandard compression when the complete stored file is smaller.

You can group existing owners into a temporary snapshot. Blit writes the
complete graph before releasing the temporary arrays and dictionaries. A
named owner still in its original binding regains ownership of its entire
subtree, including after a failed save. Keep an explicit owner for any
collection you want to use later.

```blit
import binary

inventory := ["rope", "torch"]
packet := binary.encode({ level := 3, bag := inventory })
add(inventory, "map")
loaded := binary.decode(packet)
assert(count(loaded.bag) == 2 and count(inventory) == 3)
free(loaded)
free(packet)
free(inventory)
```

A named snapshot follows the usual adoption rules. Free that snapshot
yourself. A borrowed field must refer to an object owned within the same
save graph. For example, a helper can save a collection parameter directly.
Wrapping that borrowed parameter as the only field of a new dictionary
would leave its owner outside the graph. Use a deep copy if the helper
needs an independent snapshot. A deferred save reads the captured objects
when the call runs.

The native save format begins with `BLITSAVE` and a little-endian version word.
Current SDKs write version 2 and read versions 1 and 2. Version 2 uses compact counts,
adaptive integer encodings and binary32 for decimals that round-trip exactly.
Typed boolean and numeric arrays can use packed representations.

Both versions preserve scalar numeric representations, UTF-8 strings, vectors,
rectangles, colors, enums, typed arrays, dictionaries and named dictionary
definitions. Version 2 also supports native `ninepatch` values and collections
that declare the type. Version 2 also records generic `enum` constraints
and collection keys within the saved ownership tree. Earlier SDKs may
reject saves using these features.
Nominal identities use the defining module's project-relative
path and declaration name. A named dictionary loads against its current field
names, order and types, using the saved values in place of its defaults.

For a game update that changes or removes a named dictionary, use
`binary.load(path, plain_dicts = true)` or
`binary.decode(bytes, plain_dicts = true)`. Every saved named dictionary
becomes an ordinary `dict[string, any]`, including those inside typed
collections. For example, `array[player]` becomes `array[dict[string, any]]`.
No dictionary initializers or lifecycle callbacks run in this mode.
Saved fields retain their value types. Enums still require matching
declarations and valid values. Ownership and shared references are preserved.

Check the game's own version and field values before constructing the
current state. Copy any children you need to keep before freeing the
loaded root. Write the upgraded state to a separate slot and use ordinary
loading for that slot.

The save contains the root and its owned descendants. Borrowed references to
objects inside that tree preserve shared identity and cycles. A borrow outside
that tree raises an error. Functions and active native resources cannot appear
in a save. Loads check lengths, tags, collection and ownership references,
schemas and the size limit. Saves are limited to 64 MiB decoded, 262,144
collections, 1,048,576 collection entries, and 4,096 entries in any dictionary.
Unknown format versions are errors. Ordinary loads also reject missing or
incompatible named dictionary definitions.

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
| `xpack.add_scene(mount, path, layer = 0, active = true, visible = true, input_enabled = true, data) -> scene_instance` | Add a compiled scene relative to the pack's script root. Optional [startup data](#startup-data) follows the same rules as `scene.add`. Script access requires `allow_scripts = true` at mount. The scene participates in the normal `scene` lifecycle and layer order. |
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

The game clock converts durations in seconds to whole nanoseconds.
If a whole nanosecond count converts back to the supplied seconds,
Blit uses that count. Otherwise it rounds a fractional nanosecond up.
Very long durations are limited by floating-point precision. Beyond
about 97 days adjacent nanoseconds can have the same value in seconds.

In 0.4 a rounding correction can shift a deadline by one nanosecond.
For example, `0.067` now gives exactly 67,000,000 nanoseconds. A
67 ms frame followed by a 33 ms frame repeats at 100 ms, just as
it does in Tiled. The same conversion applies to waits, timers,
input windows, sprite and tile animations, tweens and RPC timeouts.
A deadline can still fall between updates.

```blit
import time

pulse := time.timer(0.067)
assert(pulse.duration == 0.067)
time.start(pulse)
await pulse.finished
free(pulse)
```

`await time.wait(seconds, unscaled = false)` suspends for the supplied nonnegative duration on the scaled game clock. Pass `unscaled = true` to use the monotonic scheduler clock. A zero wait yields even while the game clock is paused. `await time.frame` or `await time.frame()` waits one unscaled headless frame, about 1/60 second. Both operations return no value.

`elapsed()` and `unscaled_elapsed()` return seconds since VM startup. `delta()` and `unscaled_delta()` return the seconds advanced during the latest scheduler turn. `ticks()` counts those turns, and `fps()` returns the reciprocal of the most recent positive unscaled delta. All three frame measurements start at zero. `set_scale(scale)` changes the rate of the scaled clock, including pending scaled waits. `scale()` returns that rate. A rate of zero pauses the scaled clock. The headless scheduler reports an error when pending work has no reachable deadline or signal source.

`timer(seconds, repeat = false, unscaled = false)` creates an owned, stopped timer. `start(timer, seconds)` starts or restarts a timer and can replace its duration. `stop(timer)` cancels the current wait. `repeat(timer, enabled)` changes whether the next completion restarts the timer. A repeating timer needs a positive duration.

Timers expose `duration`, `running`, `repeat`, `unscaled`, and the borrowed `finished` signal. Await the signal or connect a function to it. Repeating timers deliver at most one completion per scheduler turn and skip missed intervals. A headless program can keep the scheduler running by awaiting a timer. Call `free(timer)` to release it and invalidate its completion signal.
