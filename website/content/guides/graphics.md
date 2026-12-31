## Window and drawing surface

### Draw the first frame

Run this as `main.bl`. Blit clears the surface and draws the marker each frame until you close the window.

```blit
import window
import draw

window.create(320, 180, "Marker")

fn draw()
    draw.clear(#101113)
    draw.circle(vec2(160, 90), 12, #ff6237)
end
```

### Scale pixel art

The window is twice the width and height of the logical surface. Draw using the smaller coordinate system.

```blit
import window
import draw

window.create(640, 360, "Pixel art", 320, 180)
fn draw()
    draw.clear(#101113)
    draw.rect(rect(0, 0, 16, 16), #1488ff)
end
```

### Draw a rounded panel

Use the same bounds for the fill and outline. The outline stays inside
the rectangle, and the radius automatically fits its shorter side.

```blit
import draw as paint
import window

window.create(320, 180, "Rounded panel", hidden = true)
panel := rect(32, 24, 120, 48)
paint.clear(color.BLACK)
paint.rounded_rect(panel, color(48), radius = 6)
paint.rounded_rect(panel, color.WHITE.with_alpha(160), radius = 6, filled = false, thickness = 2)
window.close()
```

### Keep an orbit round while zooming

A radius of six world units becomes 96 pixels at 16× zoom on a fixed
canvas. The outline scales too. Here its thickness becomes two pixels.

```blit
import camera
import draw as paint
import window

window.create(256, 256, "Orbit")
focus := vec2(0, 0)
lens := camera.create(focus, zoom = 16)

fn draw()
    paint.clear(#061629)
    paint.camera(lens)
    paint.circle(focus, 1, #ffbf50)
    paint.circle(focus, 6, #41ffdc, filled = false, thickness = 0.125)
    paint.camera(nil)
end

fn exit()
    free(lens)
end
```

Zoom and canvas density both affect circle detail. Magnification can
increase the vertex count for disks and rings. Zooming out preserves
the original level of detail. At most 512 straight segments form the
edge, so extreme enlargements can still reveal the corners.

### Draw a custom polygon

The outline and fill use the same concave contour. The final edge runs
from the last point back to the first.

```blit
import draw
import window

window.create(320, 180, "Arrow")
arrow := [vec2(62, 78), vec2(130, 78), vec2(130, 55), vec2(170, 90),
    vec2(130, 125), vec2(130, 102), vec2(62, 102)]

fn draw()
    draw.clear(#101113)
    draw.polygon(arrow, #348467)
    draw.polygon(arrow, #acd9bb, filled = false, thickness = 2)
end

fn exit()
    free(arrow)
end
```

## Window and drawing surface / Window modes

### Check the current mode

Request a regular window, check the result, then close it.

```blit
import window

window.create(320, 180, "Modes")
ok := window.set_mode(window.mode.WINDOWED)
print(ok, window.get_mode())
window.close()
```

## Window and drawing surface / Window events and close requests

### Watch for resizes

Drag a window edge to print the new size. Release each event batch before polling again.

```blit
import window

window.create(320, 180, "Resize me")
for window.poll() then
    events := window.events()
    for event in events then
        if event.kind == window.event_kind.RESIZED then
            print(event.size)
        end
    end
    free(events)
    window.present()
end
```

## Monitors

### Find the primary display

Handle a missing primary monitor before asking for its size.

```blit
import monitor

id := monitor.primary()
if id != nil then print(monitor.size(id)) end
```

### List available screens

Use the IDs returned by the system. The array belongs to the caller.

```blit
import monitor

ids := monitor.list()
for id in ids then
    print(monitor.name(id), monitor.scale(id))
end
free(ids)
```

## Monitors / Monitor events

### Refresh the display list

Poll once and print the number of pending changes. An unchanged desktop can return zero.

```blit
import monitor

monitor.poll()
changes := monitor.events()
print(count(changes))
free(changes)
```

## Canvases

### Resize a surface

Resizing clears the old contents. Query the new size before redrawing.

```blit
import canvas

layer := canvas.create(64, 64)
canvas.resize(layer, 128, 64)
print(canvas.size(layer))
free(layer)
```

### Draw a badge once

The badge needs a small pass of its own. Drawing into a canvas stores the result, so later frames can draw it as one source. The canvas is separate from the window surface, even when both use the same logical coordinates.

Restore the window target before sampling the badge. A position draws it at its original size, and a destination rectangle scales it. Both draws reuse the same offscreen surface.

```blit
import window
import draw
import canvas

window.create(320, 180, "Badge")
badge := canvas.create(32, 32)
draw.target(badge)
draw.circle(vec2(16, 16), 13, #ff6237)
draw.target(nil)

fn draw()
    draw.clear(#101113)
    draw.blit(badge, vec2(30, 20))
    draw.blit(badge, rect(90, 20, 64, 64))
end

fn exit()
    free(badge)
end
```

### Compare logical and backing sizes

A canvas uses the window density by default. In a 1280×720 drawable with a
320×180 logical viewport, the first canvas has a 1280×720 backing texture.
The second stays at 320×180 for pixel-based rendering. Both use 320×180
drawing coordinates.

```blit
import canvas
import window

window.create(1280, 720, "Canvas density", 320, 180, window.scale.STRETCH)
layer := canvas.create(320, 180)
pixel_layer := canvas.create(320, 180, canvas.resolution.FIXED, window.filter.NEAREST)
print(canvas.size(layer), canvas.pixel_size(layer))
print(canvas.size(pixel_layer), canvas.pixel_size(pixel_layer))
free(pixel_layer)
free(layer)
window.close()
```

### Read a pixel back

Take a CPU snapshot of the blue surface. Release the snapshot and the original separately.

```blit
import canvas
import draw
import image

layer := canvas.create(8, 8, canvas.resolution.FIXED)
draw.target(layer)
draw.clear(#1488ff)
draw.target(nil)
copy_out := canvas.to_image(layer)
print(image.get_pixel(copy_out, 0, 0))
free(copy_out)
free(layer)
```

## Cameras

### Center the player

A world point at the camera position maps to the middle of the view.

```blit
import camera

player := vec2(400, 300)
view := camera.create(player)
size := vec2(320, 180)
print(camera.world_to_screen(view, player, size))
free(view)
```

### Track a distant sprite

With snapping off, Blit subtracts the camera focus before rotating and
zooming. A nearby sprite keeps the same screen position when you move
the sprite and the camera together. Use the dimensions of the pane you
are drawing into when converting outside a draw call.

```blit
import camera

origin := vec2(900000000, -450000000)
size := vec2(96, 56)
view := camera.create(origin, zoom = 1.2, offset = vec2(0.25, 0))
marker := origin + vec2(10, 0)
screen := camera.world_to_screen(view, marker, size)
print(screen)
assert(camera.screen_to_world(view, screen, size) == marker)
free(view)
```

The marker appears at (60.25, 28). A pixel exactly on a texture boundary
can change from older builds. At large coordinates a very small movement
can already be lost when the game adds it to the position. The camera
cannot restore that part of the input.

### Pan by one pixel

Pixel snapping rounds the camera translation in logical screen units.
An exact half pixel goes toward the right or bottom, even when the
translation is negative. This keeps a one-pixel pan from skipping the
center of the screen.

```blit
import camera

view := camera.create(pixel_snap = true)
size := vec2(100, 60)
marker := vec2(50, 30)
for tick in 4 then
    camera.set_position(view, vec2(48.5 + tick, 30))
    print(camera.world_to_screen(view, marker, size).x)
end
free(view)
```

The marker visits columns 52, 51, 50 and 49. Older versions chose 49
at the third step because they rounded −0.5 to −1. Only exact negative
half ties change. Leave snapping off for continuous subpixel movement.

### Convert a click to world space

At double zoom, moving 20 screen pixels right moves 10 world units right.

```blit
import camera

view := camera.create(vec2(0, 0), zoom = 2)
size := vec2(320, 180)
click := vec2(180, 90)
print(camera.screen_to_world(view, click, size))
free(view)
```

### Ease up to the map edge

Set map boundaries in world coordinates. The camera eases toward the
nearest allowed center. Query the configured bounds and the actual view
separately. The automatic window loop advances the camera each frame.
This offscreen example advances it explicitly.

```blit
import camera
import canvas
import draw

surface := canvas.create(160, 90, canvas.resolution.FIXED)
draw.target(surface)
view := camera.create(vec2(160, 90), smoothing = 8)
camera.set_bounds(view, rect(0, 0, 640, 480))
camera.follow(view, vec2(800, 90))
camera.update(view, 0.25)
print(camera.bounds(view), camera.visible_bounds(view))
free(view)
free(surface)
```

### Keep the camera still during short jumps

Give the player room to move before the camera follows. A 48 by 32
dead zone allows 24 logical pixels to either side of the focus and 16
above or below it. At the default zoom, a 12-unit hop stays inside.

```blit
import camera

view := camera.create(vec2(160, 90))
zone := vec2(48, 32)

camera.follow(view, vec2(172, 78), deadzone = zone)
assert(camera.position(view) == vec2(160, 90))

camera.follow(view, vec2(204, 72), deadzone = zone)
assert(camera.position(view) == vec2(180, 88))
print(camera.position(view))
free(view)
```

On the second call the player is 44 pixels right and 18 pixels up from
the original focus. The camera moves 20 pixels right and 2 up, just
enough to put the player on the top right corner of the zone.

Pass the zone on each follow call. Use `vec2(0, 32)` to follow horizontal
motion immediately while ignoring small hops. Omit the zone to follow
both axes directly. Smoothing still applies, so after a teleport use
`camera.set_position(view, player)` to jump straight to the player.

### Reach the edge in split screen

A 320-pixel window can show two 160-pixel views side by side. If the
camera follows using the full window width, it can stop 80 pixels too
early. Give each camera its pane's logical size when setting the map bounds.

```blit
import camera
import canvas
import draw

pane := canvas.create(160, 180, canvas.resolution.FIXED)
view := camera.create(vec2(320, 90), smoothing = 12)
road := rect(0, 0, 640, 180)
camera.set_bounds(view, road, size = canvas.size(pane))
camera.follow(view, vec2(632, 90))

// Advance one second in this manual example.
camera.update(view, 1)
draw.target(pane)
draw.camera(view)
draw.clear(#17243a)
draw.rect(rect(624, 82, 16, 16), #f4b45e)
print(camera.visible_bounds(view))
draw.camera(nil)
draw.target(nil)
free(view)
free(pane)
```

The right edge of this view approaches world X = 640. In the automatic
loop, call `camera.follow` as the player moves and let Blit advance the
camera. Each camera stores a copy of the size. After resizing a pane, call
`camera.set_bounds(view, road, size = canvas.size(pane))` again. Use
`camera.set_bounds(view, road)` to restore automatic sizing.

When drawing to a different target, pass the pane size to
`camera.world_to_screen` or `camera.screen_to_world` for that pane.
For a click in the right pane, subtract its screen origin first.

Smoothing can take several frames to catch up when a pane shrinks. If the
player would disappear, call `camera.set_position(view, player)` after
setting the new bounds. This moves the focus immediately. Continue using
`camera.follow` on subsequent frames.

### Keep the HUD still

Reset the camera before drawing the label. Change the camera position to move the dot independently.

```blit
import window
import draw
import camera

window.create(320, 180, "HUD")
view := camera.create(vec2(40, 0))

fn draw()
    draw.clear(#101113)
    draw.camera(view)
    draw.circle(vec2(40, 0), 8, #ff6237)
    draw.camera(nil)
    draw.text("Score 10", vec2(8, 8))
end

fn exit()
    free(view)
end
```

## Clips and masks

### Crop a health bar

This bar separates artwork from the amount currently visible. A clip changes which pixels reach the destination, so the filled part always uses the same source design. The clip affects later draws until it is popped.

The clip limits the long rectangle to 90 visible pixels. Pop it before drawing the border.

```blit
import window
import draw
import blit

window.create(320, 180, "Health")

fn draw()
    draw.clear(#101113)
    bar := rect(20, 20, 150, 16)
    blit.push_rect(rect(20, 20, 90, 16))
    draw.rect(bar, #ff6237)
    blit.pop_clip()
    draw.rect(bar, #ffffff, filled = false)
end
```

### Feather a circular edge

Increase the feather width to soften the edge of the blue disc.

```blit
import window
import draw
import blit

window.create(320, 180, "Spotlight")

fn draw()
    draw.clear(#101113)
    blit.push_circle(vec2(160, 90), 64, feather = 8)
    draw.rect(rect(0, 0, 320, 180), #1488ff)
    blit.pop_clip()
end
```

### Cut a post out of a moving spotlight

Push the circle first to limit the work of the subtractive clip to the
spotlight. The first pop restores the circle so the post catches a thin
highlight. The second pop lets you draw the entire outline.

```blit
import blit
import draw
import math
import window

window.create(320, 180, "Night crossing")
seconds := 0.0

fn update(delta : number)
    seconds += delta
end

fn draw()
    draw.clear(#142039)
    beam := vec2(160 + 104 * math.sin(seconds * 60), 90)
    blit.push_circle(beam, 42, feather = 12)
    blit.push_rect(rect(152, 28, 16, 124), subtract = true)
    blit.gradient(rect(0, 0, 320, 180), #ffffbd, #ee914b, finish = vec2(0, 1))
    blit.pop_clip()
    draw.rect(rect(152, 28, 3, 124), #f3c899)
    blit.pop_clip()
    draw.rect(rect(152, 28, 16, 124), #8190a4, filled = false)
end
```

### Sweep a triangular beam

Move the two lower corners of a triangle to sweep a searchlight across
a crate. Pop the clip before drawing the lamp and the floor so both stay
visible throughout the sweep.

```blit
import blit
import draw
import math
import window

window.create(320, 180, "Watchtower")
seconds := 0.0

fn update(delta : number)
    seconds += delta
end

fn draw()
    draw.clear(#0e1934)
    x := 160 + 85 * math.sin(seconds * 60)
    blit.push_polygon([vec2(160, 26), vec2(x + 50, 154), vec2(x - 50, 154)])
    blit.gradient(rect(0, 26, 320, 128), #fff0ad, #796147, finish = vec2(0, 1))
    draw.rect(rect(148, 130, 24, 24), #ed7239)
    blit.pop_clip()
    draw.circle(vec2(160, 26), 8, #fffbd2)
    draw.rect(rect(0, 154, 320, 26), #223555)
end
```

The clip keeps a snapshot of its points. Blit releases the inline array
after each call. If you keep the points in a named array, you can edit
or free it as soon as you push the clip. Push a new clip to use the
changed points.

### Use an image as a mask

Only the opaque left half of the mask reveals the orange rectangle.

```blit
import window
import draw
import blit
import image

window.create(320, 180, "Mask")
mask := image.create(2, 1, #00000000)
image.set_pixel(mask, 0, 0, #ffffff)

fn draw()
    draw.clear(#101113)
    blit.push_mask(mask, vec2(60, 40), scale = vec2(100, 100))
    draw.rect(rect(60, 40, 200, 100), #ff6237)
    blit.pop_clip()
end

fn exit()
    free(mask)
end
```

## Palette operations

### Count distinct colors

One changed pixel gives this otherwise solid image two colors.

```blit
import image
import blit

tile := image.create(4, 4, #1488ff)
image.set_pixel(tile, 0, 0, #ffffff)
colors := blit.palette(tile)
print(count(colors))
free(colors)
free(tile)
```

### Recolor one team

Replacement returns a new image. The pixel in the original stays blue.

```blit
import image
import blit

blue := image.create(8, 8, #1488ff)
red := blit.palette_replace(blue, #1488ff, #ff6237)
print(image.get_pixel(red, 0, 0))
free(red)
free(blue)
```

### Fade a palette

Sample the midpoint between black and white. All three arrays have independent lifetimes.

```blit
import blit

night := [#000000]
day := [#ffffff]
dawn := blit.palette_lerp(night, day, 0.5)
print(dawn[0])
free(dawn)
free(day)
free(night)
```

### Prepare team sprites

Build a new sheet once for each team and reuse it across animation frames.
Here the hull, its translucent edge and the darker trim change together.
The edge has the same RGB as the hull but only half the opacity.
Use `preserve_alpha = true` so one hull color covers both pixels.
Blit reads the two inline lists
and releases them after the swap. You own both images.

```blit
import blit
import image

sheet := image.create(16, 16, #ec3a66)
image.set_pixel(sheet, 4, 6, #a12351)
image.set_pixel(sheet, 0, 6, #ec3a6680)
gold := blit.palette_swap(sheet, [#ec3a66, #a12351], [#ffe14e, #de7926],
    preserve_alpha = true)
assert(image.get_pixel(gold, 0, 6) == #ffe14e80)
assert(image.get_pixel(gold, 4, 6) == #de7926)
assert(image.get_pixel(sheet, 4, 6) == #a12351)
free(gold)
free(sheet)
```

This option ignores alpha in both lists. Fully transparent pixels stay
untouched. Include each source RGB only once. Leave the option off to
replace a specific opacity or change alpha. The same option works for
a single color with `blit.palette_replace`.

You can also pass the result of `blit.palette_lerp` directly as the
destination palette. If several sheets use the same colors, store that
palette in a variable and free it after the last swap.

## Blend modes

### Add colored light

Red and blue overlap to produce magenta. Restore alpha blending for later draws.

```blit
import window
import draw
import blit

window.create(320, 180, "Light")

fn draw()
    draw.clear(#101113)
    blit.blend(blit.blend_mode.ADD)
    draw.circle(vec2(120, 90), 55, #ff0000)
    draw.circle(vec2(190, 90), 55, #0000ff)
    blit.blend(blit.blend_mode.ALPHA)
end
```

### Darken a region

Multiply a gray rectangle over a bright circle to shade its right half.

```blit
import window
import draw
import blit

window.create(320, 180, "Shade")

fn draw()
    draw.clear(#101113)
    draw.circle(vec2(160, 90), 64, #1488ff)
    blit.blend(blit.blend_mode.MULTIPLY)
    draw.rect(rect(160, 0, 160, 180), #777777)
    blit.blend(blit.blend_mode.ALPHA)
end
```

### Tint with alpha

The final two hex digits set opacity. The translucent blue circle lets the orange show through.

```blit
import window
import draw
import blit

window.create(320, 180, "Tint")

fn draw()
    draw.clear(#101113)
    blit.blend(blit.blend_mode.ALPHA)
    draw.circle(vec2(120, 90), 55, #ff6237)
    draw.circle(vec2(190, 90), 55, #1488ff80)
end
```

## Texture mapping

### Draw independent sprites

Blit automatically packs eligible small images into shared atlas textures.
Load or create sprites individually, then draw them in the order you want.
Large or frequently updated images use dedicated textures. You can inspect
atlas activity with `runtime.stats()`.

This example draws two original sprites with ordinary blitting into an
offscreen canvas. Each image remains a separate owned resource.

```blit
import canvas
import draw
import image
import runtime

runtime.measure()
target := canvas.create(64, 32)
first := image.create(16, 16, #ff912d)
second := image.create(16, 16, #1488ff)
draw.target(target)
draw.clear(#101625)
draw.blit(first, vec2(8, 8))
draw.blit(second, vec2(32, 8))
draw.target(nil)

free(first)
free(second)
free(target)
runtime.measure(enabled = false)
```

When an image is released, Blit waits for outstanding GPU draws before it
reclaims the atlas region. Use [runtime statistics](/docs/next/tools/runtime-statistics/)
to inspect atlas occupancy and resource use in a running game.

### Repeat a stripe

The two source pixels become alternating eight-pixel stripes across the panel. The
offset moves through the source before scaling. Move by one source pixel
to exchange the stripes or by two to return to the starting pattern.

```blit
import window
import draw
import image
import blit

window.create(320, 180, "Repeat")
tile := image.create(2, 1, #1488ff)
image.set_pixel(tile, 0, 0, #ffe9c8)
scroll := 0.0

fn update(delta : number)
    scroll += 1.5 * delta
end

fn draw()
    draw.clear(#101113)
    panel := rect(20, 20, 280, 140)
    blit.repeat(tile, panel, scale = vec2(8, 8), offset = vec2(scroll, 0))
end

fn exit()
    free(tile)
end
```

Both offset coordinates accept any finite value, including negative and
fractional positions. Each axis wraps at the size of the image, slice or
current animation frame. Canvas offsets use logical units at every pixel
density. For a 17-pixel strip, offsets of `0.125`, `17.125` and
`-835583.875` show the same part of the pattern. The scale sets how
large each repetition appears on screen.

Blit wraps the supplied numbers before converting them for drawing. This
can correct pixels near sampling boundaries in existing games. The former
one-million-unit offset limit is gone. If a very large number has already
lost its fractional part, wrapping cannot recover it. For indefinite
scrolling, keep a separate small phase with `math.wrap` when necessary.

### Drive across a repeating floor

Use `blit.mode7` to project a pattern into the distance. This track scrolls
backward under the viewer. The two bright columns near the top of each tile
make a dashed center line.

```blit
import window
import image
import blit
import draw

window.create(320, 180, "Night drive")
road := image.create(32, 24, #243254)
for y in 10 then
    image.set_pixel(road, 15, y, #ffda75)
    image.set_pixel(road, 16, y, #ffda75)
end
distance := 0.0

fn update(delta : number)
    distance += 18 * delta
end

fn draw()
    draw.clear(#121836)
    blit.mode7(road, rect(0, 0, 320, 180), vec2(16, distance), height = 8, horizon = 0.35)
end

fn exit()
    free(road)
end
```

The floor repeats every 32 source pixels across and 24 along the road.
The camera height uses those same units. A canvas with a logical width
of 32 and a backing width of 64 repeats every **64** pixels here.
Use `canvas.pixel_size` for Mode 7 and `canvas.size` for `blit.repeat`.

Both axes accept any finite origin, including negative and fractional
positions. Blit wraps the origin before reducing its precision for drawing.
This removes the old one-million-pixel limit. Sampling at a boundary can
change by a pixel, including in repeating LDtk backgrounds on opposite
sides of the pivot. A fraction already lost in a large input number cannot
be recovered. Keep a small running phase when accumulating very long trips.

### Bend a pattern

Vary the phase to shift the wave. The source is a row of alternating pixels.

```blit
import window
import draw
import image
import blit

window.create(320, 180, "Wave")
tile := image.create(16, 1, #ff6237)
for i in 0 .. 16 step 2 then
    image.set_pixel(tile, i, 0, #ffe9c8)
end

fn draw()
    draw.clear(#101113)
    area := rect(20, 20, 280, 140)
    blit.wave(tile, area, vec2(10, 0), 48)
end

fn exit()
    free(tile)
end
```

### Send a ripple across a pond

Draw the bottom of the pond once. Increase the radius in `update` to
send a ring out from the impact. The ripples bend the lines on the
bottom while the float, drawn last, stays sharp.

```blit
import blit
import canvas
import draw
import window

window.create(320, 180, "Pond")
pond := canvas.create(320, 180, canvas.resolution.FIXED)
impact := vec2(114, 76)
radius := 0.0

draw.target(pond)
draw.clear(#155067)
for i in 20 then
    for j in 12 then
        draw.rect(rect(i * 16, j * 16, 15, 15), #389899)
    end
end
draw.target(nil)

fn update(delta : number)
    radius += 96 * delta
    if radius > 272 then radius = 0 end
end

fn draw()
    blit.ripple(pond, rect(0, 0, 320, 180), impact, radius,
        amplitude = 4, wavelength = 18, width = 48)
    draw.circle(impact, 5, #fc683b)
    draw.circle(impact, 2, #fff5db)
end

fn exit()
    free(pond)
end
```

Use the same coordinates for `impact` and the destination rectangle.
Moving the rectangle leaves the impact in place. Add the rectangle's
origin to a local impact point if the ring should move with it.

For two splashes, draw the first ripple to a second canvas, switch back
to the window and draw the next ripple using that canvas as the source.
Each pass bends the previous result, so changing the order can change
where the rings cross. Reuse both canvases across frames. Sampling the
active drawing target raises an error.

### Animate the water below a boat

Watch the coins and columns bend as the boat rides the waves. The sky
and sails stay sharp because only the underwater scenery goes through
`blit.displace`.

Build the seabed and two seamless noise images once. Each frame, slide
the images in different directions across a small canvas. The red
channel controls horizontal motion and green controls vertical motion.
`SCREEN` combines them without losing either channel.

```blit
import blit
import canvas
import draw
import math
import noise
import window

window.create(960, 540, "Sunken ruins", 320, 180, filter = window.filter.NEAREST)
bounds := rect(0, 0, 320, 180)
bed := canvas.create(320, 180, canvas.resolution.FIXED)
water := canvas.create(320, 180, canvas.resolution.FIXED)
field := canvas.create(80, 45, canvas.resolution.FIXED, window.filter.LINEAR)
horizontal := noise.texture(80, 45, vec2(9, 3), noise.kind.SIMPLEX,
    seed = 37, high = #ff0000, seamless = true)
vertical := noise.texture(80, 45, vec2(7, 5), noise.kind.SIMPLEX,
    seed = 81, high = #00ff00, seamless = true)
phase := 0.0

draw.target(bed)
blit.gradient(bounds, #51efdb, #102852, vec2(0, 0.35), vec2(0, 1))
for i in 8 then
    x := i * 44
    y := 94 + (i * 37) % 46
    draw.triangle(vec2(x, 65), vec2(x + 25, 65), vec2(x - 42, 170), #fffbc62a)
    draw.rect(rect(x, y, 13, 90), #15456b)
    draw.rect(rect(x + 2, y, 3, 90), #297395)
    draw.rect(rect(x - 3, y, 19, 6), #11385e)
    draw.rect(rect(x - 3, y, 19, 2), #88e6cb)
    draw.circle(vec2(x + 6, y - 10), 4, #ffc049)
end
draw.target(nil)

fn update(delta : number)
    phase += delta / 10
    phase -= math.floor(phase)
end

fn surface(x : number) -> number
    return 68 + math.round(3 * math.sin(x * 5 + phase * 720))
end

fn draw()
    draw.target(field)
    area := rect(0, 0, 80, 45)
    blit.repeat(horizontal, area, offset = vec2(80 * phase, 0))
    blit.blend(blit.blend_mode.SCREEN)
    blit.repeat(vertical, area, offset = vec2(0, -45 * phase))
    blit.blend(blit.blend_mode.ALPHA)

    draw.target(water)
    draw.blit(bed, vec2.ZERO)
    blit.displace(bed, field, bounds, vec2(8, 4))
    blit.blend(blit.blend_mode.ERASE)
    for x in 0 .. 320 step 4 then
        draw.rect(rect(x, 0, 4, surface(x)), #ffffff)
    end
    blit.blend(blit.blend_mode.ALPHA)

    draw.target(nil)
    blit.gradient(bounds, #c35482, #ffca77, vec2.ZERO, vec2(0, 0.4))
    draw.circle(vec2(230, 52), 23, #fff4bc)
    for i in 6 then
        x := i * 49
        draw.triangle(vec2(x - 60, 76), vec2(x, 42 + i * 19 % 24), vec2(x + 48, 76), #ae5173)
    end
    draw.blit(water, vec2.ZERO)
    for x in 0 .. 320 step 4 then
        draw.rect(rect(x, surface(x), 4, 1), #caffee)
    end
    y := surface(104)
    draw.triangle(vec2(104, y - 30), vec2(104, y - 5), vec2(85, y - 5), #fff6de)
    draw.triangle(vec2(107, y - 21), vec2(107, y - 5), vec2(120, y - 5), #ed5246)
    draw.rounded_rect(rect(82, y - 3, 40, 7), #2b2246, 3)
end

fn exit()
    free(horizontal)
    free(vertical)
    free(field)
    free(water)
    free(bed)
end
```

Try changing `vec2(8, 4)` to `vec2(12, 0)` to bend the columns sideways
only. The two numbers limit the offset in **source pixels**. The map
covers the entire destination even though it is a quarter of the width
and height. Linear filtering on `field` smooths the scrolling tiles.
The default `map_linear = true` smooths the map when it is enlarged.

The order of the draws matters.

1. Draw the opaque seabed underneath the displaced view. It fills any
   gaps where a sample falls outside the image and covers the previous
   frame. For a translucent bed, clear the layer first and avoid drawing
   translucent objects twice.
2. Erase the dry part of the finished layer. The strips and the bright
   waterline use the same coordinates. If the water fills a resizable
   panel, draw the strips at the panel’s size. Scaling a smaller mask
   can move the edge or soften it.
3. Restore `ALPHA` before leaving each canvas. Each target remembers its
   own blend mode. Draw the water once over the sky, then add the boat.

For a soft edge, use a partly transparent eraser along the waterline.
Erasing half of the finished layer leaves half coverage. Clipping each
of two overlapping opaque draws to half coverage leaves three quarters
where they overlap.

### Bend a translucent sprite

Drawing the original sprite under its displaced copy makes overlapping
pixels more opaque. It also fills holes in the sprite. Draw it once and
fade the displacement map to transparent near the edges instead.

Here a red map shifts sampling one source pixel to the right. The last
map pixel is transparent, so the final sample stays in place. The gap
moves left and still shows the background.

```blit
import blit
import image
import canvas
import draw
import window

sprite := image.create(4, 1, #ee553380)
image.set_pixel(sprite, 2, 0, #00000000)
field := image.create(4, 1, #ff0000)
image.set_pixel(field, 3, 0, #00000000)
target := canvas.create(4, 1, canvas.resolution.FIXED, window.filter.NEAREST)
draw.target(target)
draw.clear(#00000000)
blit.displace(sprite, field, rect(0, 0, 4, 1), vec2(1, 0), map_linear = false)
draw.target(nil)
free(field)
free(sprite)
pixels := canvas.to_image(target)
assert(image.get_pixel(pixels, 0, 0).a == 128)
assert(image.get_pixel(pixels, 1, 0).a == 0)
assert(image.get_pixel(pixels, 2, 0).a == 128)
assert(image.get_pixel(pixels, 3, 0).a == 128)
free(pixels)
free(target)
```

For larger offsets, widen the transparent border to cover the maximum
shift in source pixels. If the map has a different resolution, scale the
border to match. Add a gradual fade inside that border for a smoother bend.

### Draw a tiled panel

Select a region of the source image and keep the corners at their original size. The edge tiles stop at the border of the next corner. The center stays transparent.

```blit
import blit
import canvas
import draw
import image
import patch

sheet := image.create(8, 8, #68a4e8)
frame := ninepatch(rect(1, 1, 6, 6), rect(1, 1, 1, 1),
    edges = patch.fill.TILE, center = patch.fill.NONE)

target := canvas.create(18, 12)
draw.target(target)
blit.patch(sheet, frame, rect(0, 0, 18, 12))

pixels := canvas.to_image(target)
assert(image.get_pixel(pixels, 0, 0) == #68a4e8)
assert(image.get_pixel(pixels, 4, 4) == #00000000)
free(pixels)
free(target)
free(sheet)
```

## Image effects

### Outline the current animation frame

Pass the animator directly to the effect. The outline and the normal
draw use the same current frame and destination rectangle.

```blit
import animation
import blit
import canvas
import draw
import image

tile := image.create(12, 12, #1488ff)
clip := animation.create(tile, 12, 12)
free(tile)
animation.add(clip, "idle", [0])
actor := animation.instance(clip)
animation.play(actor, "idle")
surface := canvas.create(64, 64, canvas.resolution.FIXED)
draw.target(surface)
bounds := rect(vec2(12, 12), vec2(36, 36))
blit.outline(actor, bounds, color.WHITE)
draw.blit(actor, bounds)
free(surface)
free(actor)
free(clip)
```

### Grade the world and keep the HUD in color

A separate world surface gives the grade a specific input. It can change the map and sprites together while the HUD is drawn afterward on the main surface with its own colors.

Draw the world into a canvas, switch to the window and apply the color
adjustments in one draw. Here the world fades to gray when the player
runs out of oxygen. Drawing the warning light last keeps it red.

```blit
import blit
import canvas
import draw
import math
import window

window.create(320, 180, "Oxygen warning")
world := canvas.create(320, 180, canvas.resolution.FIXED)
air := 1.0

fn update(delta : number)
    air = math.max(0, air - delta / 5)
end

fn draw()
    draw.target(world)
    draw.clear(#197eba)
    draw.circle(vec2(160, 90), 24, #ffd052)
    draw.target(nil)
    blit.grade(world, rect(0, 0, 320, 180), saturation = air, brightness = 0.6 + air * 0.4)
    draw.circle(vec2(12, 12), 5, #ff3322)
end

fn exit()
    free(world)
end
```

The call borrows the canvas, so you can reuse it next frame. Always switch
targets before sampling it. You can also pass an image or animator to
grade a single sprite. The controls run in a fixed order. Brightness,
contrast, saturation, hue, sepia and temperature share one clamp before
the RGBA mask. This lets bright areas retain detail that separate passes
would lose.

### Fade into a memory

Hold Space to fade a moving harbor into a sepia photograph. Release it
to bring back the changing light. The red recording dot stays the same
color because it is drawn after the grade.

```blit
import blit
import canvas
import draw
import input
import math
import window

window.create(320, 180, "Harbor memories")
view := rect(0, 0, 320, 180)
harbor := canvas.create(320, 180, canvas.resolution.FIXED)
clock := 0.0
memory := 0.0

fn update(delta : number)
    clock += delta
    if input.key_down("Space") then
        memory = math.min(1, memory + 2 * delta)
    else
        memory = math.max(0, memory - 2 * delta)
    end
end

fn draw()
    warmth := math.sin(clock * 0.5)
    draw.target(harbor)
    blit.gradient(view, #466792, #ffd599, vec2.ZERO, vec2(0, 0.65))
    draw.circle(vec2(220, 87), 22, #ffeeba)
    draw.rect(rect(0, 111, 320, 69), #407c91)
    for i in 10 then
        x := 201 + 6 * math.sin(clock * 2 + i)
        draw.rect(rect(x + i, 114 + i * 6, 38 - i * 3, 2), #ffd599aa)
    end
    draw.rect(rect(60, 72, 17, 47), #273453)
    draw.rect(rect(57, 69, 23, 5), #192742)
    draw.rect(rect(64, 78, 9, 7), #ffe29b)
    draw.target(nil)
    blit.grade(harbor, view, sepia = memory, temperature = warmth * (1 - memory))
    draw.circle(vec2(12, 12), 4, #ff4254)
end

fn exit()
    free(harbor)
end
```

`sepia` runs from 0 for the original colors to 1 for full sepia.
`temperature` runs from −1 for cool light to 1 for warm light. At full
warmth, red rises by 25% and blue falls by 25%. Cooling reverses the
change. Both settings default to zero and leave transparency intact.

The factor `1 - memory` fades the temperature adjustment out as the
memory takes over. Leave it out to let the light change even in the
photograph. Both effects share one draw and need no extra canvas.

### Animate a lava river

Treat shades of gray as temperatures. Draw a dark crust first, then
light up the cracks in red, orange and pale yellow. All three colors
come from the same small canvas, so the highlights follow the flow.

Run this example to watch a cable car cross the caldera. To reuse just
the river, keep the two noise images, the `heat` and `lava` canvases,
`update` and `melt`. Draw the lava and its glow over your own background.

```blit
import blit
import canvas
import draw
import math
import noise
import window

window.create(960, 540, "Caldera line", 320, 180, filter = window.filter.NEAREST)
tile := rect(0, 0, 160, 48)
river := rect(0, 92, 320, 96)
heat := canvas.create(160, 48, canvas.resolution.FIXED, window.filter.LINEAR)
lava := canvas.create(160, 48, canvas.resolution.FIXED)
plates := noise.texture(160, 48, vec2(24, 12), noise.kind.CELLULAR,
    seed = 17, octaves = 2, seamless = true)
eddies := noise.texture(80, 48, vec2(12, 6), noise.kind.SIMPLEX,
    seed = 23, low = #00000066, high = #ffffff66, seamless = true)
phase := 0.0

sky := canvas.create(320, 92, canvas.resolution.FIXED)
rim := canvas.create(320, 64, canvas.resolution.FIXED)

draw.target(sky)
blit.gradient(rect(0, 0, 320, 92), #311856, #ff8056, finish = vec2(0, 1))
draw.circle(vec2(224, 51), 27, #ffda88)
for i in 6 then
    draw.rect(rect(175 + i * 41 % 74, 43 + 6 * i, 56, 1 + i % 3), #fe836bbb)
end
for i in 11 then
    x := i * 32
    peak := vec2(x, 38 + i * 17 % 42)
    draw.triangle(vec2(x - 68, 94), peak, vec2(x + 56, 94), #b94354)
    draw.triangle(vec2(x - 68, 94), peak, vec2(x - 16, 94), #852951)
end
for i in 33 then
    y := 66 + i * 17 % 19 + 7 * math.sin(i * 81)
    draw.rect(rect(i * 10, y, 10, 38), #492040)
    draw.rect(rect(i * 10, y, 3, 38), #722348)
end
blit.gradient(rect(0, 68, 320, 24), #ff472400, #ff5212cc, finish = vec2(0, 1))

draw.target(rim)
draw.clear(#00000000)
for i in 22 then
    x := i * 15
    top := math.round(6 + i * 17 % 21 + 43 * math.sin(i * 8))
    draw.rect(rect(x, top, 15, 71), #190e2b)
    draw.rect(rect(x + 11, top, 4, 71), #2e1230)
    draw.rect(rect(x, top, 15, 2), #fe5934)
end
draw.target(nil)

fn update(delta : number)
    phase += delta / 12
    phase -= math.floor(phase)
end

fn melt()
    // The opaque layer replaces the entire previous frame.
    draw.target(heat)
    blit.repeat(plates, tile, offset = vec2(-160 * phase, 0))
    blit.repeat(eddies, tile, offset = vec2(80 * phase, 48 * phase))

    // Each tint starts to appear at a different heat level.
    draw.target(lava)
    draw.clear(#2e1632)
    blit.blend(blit.blend_mode.SCREEN)
    blit.grade(heat, tile, brightness = 1.31, contrast = 19, mask = #f32604)
    blit.grade(heat, tile, brightness = 1.10, contrast = 13, mask = #ff9d0d)
    blit.grade(heat, tile, brightness = 1.02, contrast = 15, mask = #fff599)
    blit.blend(blit.blend_mode.ALPHA)
    draw.target(nil)
end

fn draw()
    melt()
    draw.blit(sky, vec2.ZERO)
    draw.blit(lava, vec2(0, 92), scale = vec2(2, 2))
    blit.blend(blit.blend_mode.SCREEN)
    blit.glow(lava, river, radius = 7, intensity = 1.1, threshold = 0.45, softness = 0.28)
    blit.blend(blit.blend_mode.ALPHA)

    for i in 32 then
        rise := phase * 3 + i / 32.0
        age := rise - math.floor(rise)
        spark := color.lerp(#ffeb84, #ff783800, age)
        y := 123 - 82 * age
        draw.rect(rect(i * 67 % 320 + 5 * math.sin(phase * 720 + i * 47), y, 1, 2), spark)
    end
    draw.line(vec2(0, 3), vec2(320, 43), #170f2d)
    draw.line(vec2(0, 7), vec2(320, 47), #170f2d, 2)
    x := math.round(160 - 127 * math.cos(phase * 360))
    y := math.round(7 + x / 8)
    draw.rect(rect(x - 4, y - 3, 8, 5), #170f2d)
    draw.line(vec2(x, y), vec2(x, y + 13), #170f2d, 2)
    draw.rounded_rect(rect(x - 14, y + 10, 28, 19), #170f2d, 4)
    draw.rect(rect(x - 15, y + 11, 30, 2), #f84d38)
    for i in 3 then draw.rect(rect(x - 11 + 8 * i, y + 13, 6, 7), #8cffee) end
    draw.rect(rect(x - 12, y + 24, 24, 2), #f84d38)
    draw.blit(rim, vec2(0, 116))
end

fn exit()
    free(plates)
    free(eddies)
    free(heat)
    free(lava)
    free(sky)
    free(rim)
end
```

**Motion.** The opaque cellular texture supplies the large plates.
The second texture is 40% opaque and moves diagonally against the
current. This changes the shape of the cracks as they travel. The
offsets cover whole tiles in 12 seconds. Wrapping the phase before
multiplying by the tile size keeps the offsets small. Both textures,
the sky and the foreground rocks are made once. The lava is drawn
at twice its original size, so each source pixel covers two rows and
two columns. The bottom eight rows extend past the window. This keeps
the pixel art aligned without stretching the last few rows.

**Color.** Each `blit.grade` reads the original heat. A higher
`brightness` brings that tint into darker areas. A higher `contrast`
sharpens the boundary. Try increasing the last brightness from
`1.02` to `1.12` for wider yellow seams. With `SCREEN`, the black
parts of each pass leave the earlier colors visible. With `ALPHA`,
the last opaque pass would cover them.

**Coverage.** For a river with holes or a fading surface, shape or
fade the finished lava once. Drawing a translucent source three
times builds up opacity. Apply glow to the shaped surface and draw
foreground objects afterward to keep their edges sharp. Use the
river’s shape in your game logic for collision checks. Reading the
glow back from the screen would include light outside the river.

### Cast a shadow from a fence

A light's blockers describe geometry from the light's point of view. The light pass converts those blockers into shadowed pixels. Keep light and blocker coordinates in the same space so the shadow moves with the fence.

A pair of points blocks light from either side. This fence leaves gaps
above and below it. A small box casts a separate shadow beside the gap.
Once the light has been drawn, you can free the points.

```blit
import blit
import draw
import window

window.create(160, 90, "Gate")
gate := [vec2(72, 32), vec2(72, 58)]
draw.clear(#102030)
blit.light(vec2(40, 45), 112, #ffc364, blockers = [gate, rect(58, 18, 8, 6)])
free(gate)
window.present()
```

### Check a shadow at a fixed resolution

A lamp at (24, 48) shines toward a wall. The wall blocks the light at the
second test point. The red channel reads 255 in front of the wall and
0 behind it.

```blit
import blit
import canvas
import draw
import image

field := canvas.create(144, 96, canvas.resolution.FIXED)
draw.target(field)
draw.clear(#000000)
blit.light(vec2(24, 48), 128, falloff = 0,
    blockers = [rect(64, 32, 8, 32)], shadow_radius = 4, shadow_samples = 8)
draw.target(nil)

snapshot := canvas.to_image(field)
print(image.get_pixel(snapshot, 40, 48).r)
print(image.get_pixel(snapshot, 96, 48).r)
free(snapshot)
free(field)
```

`system.screenshot()` returns an image at the logical window size. If the window
renders a 144×96 scene at 960×640, each logical pixel spans about 6.67
raster pixels along each axis. A screenshot samples that finer grid.
Near a shadow edge, the selected pixel can change when the window
resizes. A fixed canvas keeps the sampling grid at 144×96. Exact edge
ties can still vary across graphics drivers.

Reading an image back waits for queued drawing and copies pixels to the
CPU. Use this check when testing a scene. For a guard deciding whether
it can see the player every frame, test the line of sight against the
game’s obstacles.

### Sweep a searchlight across a pier

Draw the pier once. Each frame, fill a second canvas with the ambient
color and draw two lights onto it. A post blocks the searchlight while
the pool of light from the lamp behind it stays visible.

```blit
import blit
import canvas
import draw
import math
import window

window.create(320, 180, "Night watch")
world := canvas.create(320, 180, canvas.resolution.FIXED)
lights := canvas.create(320, 180, canvas.resolution.FIXED)
posts := [rect(144, 80, 8, 20)]
seconds := 0.0

draw.target(world)
draw.clear(#4a9fc2)
for i in 32 then
    draw.rect(rect(i * 10, 44, 9, 92), #eac595)
end
draw.rect(posts[0], #644639)
draw.circle(vec2(224, 102), 4, #fff4ce)
draw.target(nil)

fn update(delta : number)
    seconds += delta
end

fn draw()
    draw.target(lights)
    draw.clear(#253159)
    blit.blend(blit.blend_mode.SCREEN)
    blit.light(vec2(224, 102), 68, #ff983f, intensity = 1.5)
    lamp := vec2(40, 90 + 24 * math.sin(seconds))
    blit.light(lamp, 272, #cbfaff, falloff = 1, spread = 60,
        softness = 0.35, blockers = posts, shadow_radius = 6)
    draw.circle(lamp, 6, #ffffff)
    blit.blend(blit.blend_mode.ALPHA)
    draw.target(nil)
    draw.camera(nil)
    blit.lightmap(world, lights, rect(0, 0, 320, 180))
    draw.circle(vec2(12, 12), 4, #ff3322)
end

fn exit()
    free(posts)
    free(lights)
    free(world)
end
```

As the searchlight moves, its shadow swings behind the post. Only the
searchlight receives `posts`, so the warm lamp still lights the pier there.
The searchlight has a six-unit lens radius. Its shadow is sharp near
the post and spreads into a softer edge across the planks. Set
`shadow_radius = 0` for a sharp shadow all the way across the pier.
The `softness` setting controls the outer edge of the beam independently.

For an animated effect, try `shadow_radius = 6 + 4 * math.sin(seconds)`.
The circle of light keeps its reach as the shadow changes. Blit checks
64 points across the lens by default. Try `shadow_samples = 16` for
small lamps, or 128 for a close view of a slatted fence. More samples
cost more drawing time. With too few, the shadow can show steps and a
thin opening may let no light through.

Pass blockers in the same world coordinates as the light. Draw the world
and lights through the same camera, then reset it for the composite and
draw the HUD afterward. A screen clip still uses target coordinates.
Keep offscreen blockers if they stand between the lamp and the camera's
view. A hard light goes dark on contact. A soft light can still shine
from the uncovered part of the lens.

For a moving searchlight, keep the post and lamp positions at full
precision. Blit calculates the gaps and lens samples relative to the lamp.
Rounding world coordinates to whole units first can close a narrow gap
before Blit draws it.

Each light borrows the array for the call. You can move a post by changing
its rectangle before the next draw. For a thin fence, use an entry with
two distinct points, such as `[vec2(144, 80), vec2(144, 100)]`. For an
irregular building, use 3 to 128 points along its outline. Blit joins the
last point to the first. Avoid crossing edges or repeating a vertex.

Reuse both canvases. When lighting several copies of a sprite, draw
them together if the scene order allows it. With the same source, map,
filter settings and strength, Blit can batch consecutive calls to
`blit.lightmap`. The same applies to repeated `blit.displace` calls.
You can vary position and size within the batch.

For a level with baked lighting, draw its lightmap
over the ambient color before adding moving lights. Group hard lights that
share a clip under `SCREEN` so they can draw in one batch. Blit computes
each soft light's shadow separately and blends that light once. Group
draws by canvas when switching between large targets. Blit can reuse a
second shadow texture up to 4 MiB, enough for a 1024 by 1024 canvas.

### Light a rotating sprite

This example builds a small metal plate from a color image and a matching
normal map. The four bevels face different directions. As the plate turns,
a low sun catches its edges and a blue lamp sweeps past it.

```blit
import blit
import canvas
import draw
import image
import math
import window

window.create(320, 180, "Turning metal")
world := canvas.create(320, 180, canvas.resolution.FIXED)
normals := canvas.create(320, 180, canvas.resolution.FIXED)
lights := canvas.create(320, 180, canvas.resolution.FIXED)
plate := image.create(72, 44, #cfdeec)
relief := image.create(72, 44, #8080ff)
for y in 44 then
    for x in 72 then
        if x < 5 then
            image.set_pixel(relief, x, y, #2680da)
        else if x >= 67 then
            image.set_pixel(relief, x, y, #da80da)
        else if y < 5 then
            image.set_pixel(relief, x, y, #8026da)
        else if y >= 39 then
            image.set_pixel(relief, x, y, #80dada)
        end
    end
end

seconds := 0.0
center := vec2(160, 90)
pivot := vec2(36, 22)

fn update(delta : number)
    seconds += delta
end

fn draw()
    angle := seconds * 36
    lamp := center + vec2(75 * math.cos(seconds), 55 * math.sin(seconds))
    draw.target(world)
    draw.clear(#41516c)
    draw.blit(plate, center, rotation = angle, origin = pivot)
    draw.target(normals)
    draw.clear(#8080ff)
    blit.normal(relief, center, rotation = angle, origin = pivot)
    draw.target(lights)
    draw.clear(#242949)
    blit.blend(blit.blend_mode.SCREEN)
    blit.sun(225, elevation = 18, color = #ffbf75, normals = normals)
    blit.light(lamp, 124, #61dcff, intensity = 2, normals = normals, height = 32)
    blit.blend(blit.blend_mode.ALPHA)
    draw.target(nil)
    blit.lightmap(world, lights, rect(0, 0, 320, 180))
    draw.circle(lamp, 3, #ceffff)
end

fn exit()
    free(relief)
    free(plate)
    free(lights)
    free(normals)
    free(world)
end
```

With nearest filtering, Blit chooses the pixel inside the current frame
before applying its offset on the sheet. In 0.4 a sample exactly between
two pixels may choose a different neighbor than before. Keep moving
sprites at fractional positions. Rounding their positions is unnecessary.

For your own artwork, load a matching normal image and use the same
region, scale, origin and rotation for both draws. A negative scale
reflects the normal along with the artwork. Red points right, green down
and blue toward you. Flip the green channel when exporting artwork that
uses upward green. A sun at 0 degrees sits to the right. The direction
of a cone instead describes where its beam shines.

If your normal sheet has opaque padding, copy the artwork’s alpha once
before creating the animation. Otherwise that padding can cover the
surface directions of sprites behind it. Here the two pixels stand in
for an antialiased edge and a transparent gap.

```blit
import image

paint := image.create(2, 1, #cfdeec80)
image.set_pixel(paint, 1, 0, #00000000)
matched := image.with_alpha(image.create(2, 1, #da80da), paint)
assert(image.get_pixel(matched, 0, 0) == #da80da80)
assert(image.get_pixel(matched, 1, 0) == #da80da00)
free(matched)
free(paint)
```

Blit releases the temporary sheet created inside `image.with_alpha` once
the call finishes. This applies to either input and to the input of
`image.copy`. You still own the named sheet `paint` and the result `matched`.
Both sheets must have matching dimensions. The result preserves the first
sheet’s RGB, including colors under zero alpha.
It cannot recover color lost in an earlier canvas readback. If the
lighting uses its own mask, pass that sheet directly to `blit.normal`.

Start the normal canvas with opaque flat `#8080ff` for a solid world.
Use the same blue for flat areas of a normal sheet, especially with
linear filtering. Blit treats an exact neutral gray (`#808080`) as flat
at any opacity. Rounding at low alpha or interpolating adjacent pixels
can make weak directions indistinguishable. The blue channel in
`#8080ff` gives the surface a clear direction toward the viewer.

Transparent normal pixels mask out light. Painting the same translucent
edge over transparent black in both canvases can dim it twice. For glass
or fog over a textured wall, light the wall first and composite the
translucent layer separately. An opaque normal canvas can be baked once
for static scenery. Keep it aligned with the light target as the camera
moves and draw the final composite with the camera reset.

### Cast sunlight through a gate

Use the gate sprite itself as the shadow shape. Draw the sun on a
transparent canvas. Then erase the gate's silhouette from that canvas,
keeping the bottom corners fixed at the feet of the posts. The opening
between them lets the sun through. The blue lamp and the ambient light
live on a separate canvas, so they still reach the shaded stones.

```blit
import blit
import canvas
import draw
import math
import window

window.create(320, 180, "The sundial court")
floor := canvas.create(320, 180, canvas.resolution.FIXED)
sun := canvas.create(320, 180, canvas.resolution.FIXED)
lights := canvas.create(320, 180, canvas.resolution.FIXED)
gate := canvas.create(48, 48, canvas.resolution.FIXED)
seconds := 0.0

draw.target(floor)
draw.clear(#ad8067)
for y in 12 then
    for x in 16 then
        draw.rect(rect(x * 20, y * 15, 19, 14), #ffdfa3)
    end
end
draw.target(gate)
draw.clear(#00000000)
draw.rect(rect(4, 8, 8, 40), #b6563c)
draw.rect(rect(36, 8, 8, 40), #b6563c)
draw.rect(rect(0, 0, 48, 10), #f29950)
draw.rect(rect(0, 0, 48, 3), #ffe38c)
draw.target(nil)

fn update(delta : number)
    seconds += delta
end

fn draw()
    phase := 18 * seconds
    direction := 270 + 55 * math.sin(phase)
    elevation := 24 + 32 * math.cos(phase) * math.cos(phase)
    length := 48 / math.tan(elevation)
    shift := vec2(-math.cos(direction), -math.sin(direction)) * length

    draw.target(sun)
    draw.clear(#00000000)
    blit.sun(direction, elevation, #ffde8c, intensity = 1.3)
    blit.blend(blit.blend_mode.ERASE)
    for i in 3 then
        left := vec2(64 + 72 * i, 64)
        right := left + vec2(48, 0)
        blit.quad(gate, [left + shift, right + shift, right, left])
    end
    blit.blend(blit.blend_mode.ALPHA)

    draw.target(lights)
    draw.clear(#49395d)
    blit.blend(blit.blend_mode.SCREEN)
    blit.light(vec2(160, 110), 44, #72e8ff)
    draw.blit(sun, vec2(0, 0))
    blit.blend(blit.blend_mode.ALPHA)

    draw.target(nil)
    blit.lightmap(floor, lights, rect(0, 0, 320, 180))
    for i in 3 then
        draw.blit(gate, vec2(64 + 72 * i, 16))
    end
end

fn exit()
    free(gate)
    free(lights)
    free(sun)
    free(floor)
end
```

The sun direction points toward the light. Project the top edge in the
opposite direction by the gate height divided by the tangent of the
elevation. Blit uses degrees. This example keeps the sun above the
horizon and behind the gates. For a full day cycle, skip the projection
at the horizon, directly overhead or when the shadow lies edge-on.
For a moving camera, draw the ground, shadow corners and lamp in the
same view. Reset the camera for the full-canvas draws.

`blit.quad` copies the corners and releases the inline array. For a large
grove, reuse a four-point array and change the corners for each tree.
Free it when the scene exits. Restore the blend mode on each canvas
before switching targets, since canvases remember their own settings.

### Soften the crowns of tree shadows

In this orchard, the contact shadow under a trunk stays narrow while
the leaves cast a softer shadow farther away. All the trees share one
silhouette. Prepare it once and reuse it as the sun moves.

The example makes a small canvas with room on both sides of the tree.
Each pass slides the top edge one pixel farther right while keeping
the roots fixed. The first pass fills the result. The second replaces
half of it, the third replaces a third, and so on. A white mask with
a changing opacity gives each pass its share. Use `REPLACE` for this
step so the transparent parts of each pass count toward the average.
Ordinary alpha blending would leave the earlier leaves behind.

```blit
import blit
import canvas
import draw
import image
import math
import window

fn bake_shadow(art : canvas, spread : int) -> canvas
    size := canvas.size(art)
    w := convert(size.x, int) + 2 * spread
    h := convert(size.y, int)
    layer := canvas.create(w, h, canvas.resolution.FIXED, window.filter.LINEAR)
    shade := canvas.create(w, h, canvas.resolution.FIXED, window.filter.NEAREST)
    white := image.create(1, 1, #ffffff)
    foot := vec2(spread, h)
    draw.target(shade)
    blit.blend(blit.blend_mode.REPLACE)
    for i in 2 * spread + 1 then
        top := vec2(i, 0)
        draw.target(layer)
        draw.clear(#00000000)
        blit.quad(art, [top, top + vec2(size.x, 0), foot + vec2(size.x, 0), foot], #000000)

        draw.target(shade)
        blit.push_mask(white, vec2.ZERO, scale = vec2(w, h), opacity = 1.0 / (i + 1))
        draw.blit(layer, vec2.ZERO)
        blit.pop_clip()
    end
    blit.blend(blit.blend_mode.ALPHA)
    draw.target(nil)
    free(white)
    free(layer)
    return shade
end

window.create(960, 540, "Orange grove", 320, 180)
tree := canvas.create(48, 60, canvas.resolution.FIXED)
ground := canvas.create(320, 180, canvas.resolution.FIXED)
sun := canvas.create(320, 180, canvas.resolution.FIXED, window.filter.LINEAR)
lights := canvas.create(320, 180, canvas.resolution.FIXED)
spread := 7
seconds := 0.0
corners := [vec2.ZERO, vec2.ZERO, vec2.ZERO, vec2.ZERO]

draw.target(tree)
draw.clear(#00000000)
draw.rect(rect(21, 35, 6, 25), #713747)
draw.rect(rect(22, 35, 2, 25), #bc6342)
draw.circle(vec2(24, 24), 23, #154740)
draw.circle(vec2(22, 20), 20, #22714c)
draw.circle(vec2(17, 15), 12, #53a74e)
for i in 7 then
    fruit := vec2(24 + 15 * math.cos(137 * i), 23 + 13 * math.sin(137 * i))
    draw.circle(fruit + vec2(1, 2), 3, #13463a)
    draw.line(fruit, fruit + vec2(4, -5), #a9dc58, 2)
    draw.circle(fruit, 3, #ff8328)
    draw.pixel(fruit - vec2(1, 1), #ffed97)
end
shade := bake_shadow(tree, spread)
width := vec2(canvas.size(shade).x, 0)

draw.target(ground)
draw.clear(#679747)
for i in 280 then
    draw.rect(rect((i * 73) % 320, (i * i + 31 * i) % 179, 3, 1), #a5c959)
end
draw.rect(rect(0, 54, 320, 110), #604f39)
draw.rect(rect(0, 56, 320, 106), #b87f59)
for y in 6 then
    for x in 13 then
        draw.rounded_rect(rect(26 * x - 13 * (y % 2), 58 + 17 * y, 25, 16), #ffe3a3, 2)
    end
end
draw.target(nil)

fn update(delta : number)
    seconds += delta
end

fn draw()
    direction := 270 + 50 * math.sin(18 * seconds)
    reach := 60 / math.tan(34)
    shift := vec2(-math.cos(direction), -math.sin(direction)) * reach

    draw.target(sun)
    draw.clear(#00000000)
    blit.sun(direction, 34, #ffdc91, intensity = 1.7)
    blit.blend(blit.blend_mode.ERASE)
    for x in -1 .. 5 then
        left := vec2(14 + x * 81 - spread, 68)
        corners[0] = left + shift
        corners[1] = left + width + shift
        corners[2] = left + width
        corners[3] = left
        blit.quad(shade, corners)
    end
    blit.blend(blit.blend_mode.ALPHA)

    draw.target(lights)
    draw.clear(#534879)
    blit.blend(blit.blend_mode.SCREEN)
    draw.blit(sun, vec2.ZERO)
    blit.blend(blit.blend_mode.ALPHA)

    draw.target(nil)
    blit.lightmap(ground, lights, rect(0, 0, 320, 180))
    for x in 4 then
        draw.blit(tree, vec2(14 + x * 81, 8))
    end
end

fn exit()
    free(corners)
    free(lights)
    free(sun)
    free(ground)
    free(shade)
    free(tree)
end
```

Try `spread = 0` for a hard edge, then `spread = 4` or `7`. The value
is the sideways travel of the top edge in pixels on either side of
center. Use a nonnegative integer. A spread of seven takes 15 passes
at startup. Large spreads cost more and can show rounding bands.
The helper borrows the artwork, returns a canvas you own and leaves
the window selected. Rebuild the shadow when the silhouette or spread
changes. Changing the sun direction only moves the projected corners.

Subtract the padding from the left corner and use the full padded width
for the right corner. Choose linear filtering on the sun canvas to
smooth the moving edges. Four trees are visible, but two more beyond
the left and right edges can still shade the path. Cull a tree only
when both it and its projected shadow miss the view.

**When shadows overlap.** Erasing separate soft silhouettes can make
the overlap too dark. For a fixed row of connected branches, draw the
whole row to one transparent canvas and prepare its shadow together.
For moving objects that often overlap, average complete views instead.

1. For each offset, clear a spare light canvas to **opaque black**.
   Draw the sun, then draw all the silhouettes in black with normal
   alpha blending. Use the same offset for each tree of the same height.
2. Draw the whole spare canvas onto an average canvas with ordinary
   alpha blending. Start at full opacity and use half, a third, a
   quarter and so on. Keep the order fixed to avoid rounding flicker.
3. Screen the average over ambient light and lamps once. Black leaves
   those lights untouched.

The live version draws the scene's shadows several times per frame.
Start with a few offsets. For a nearby point light, use the built-in
`shadow_radius` and `shadow_samples` on `blit.light` instead.

### Light a transparent layer

A lightmap describes how much red, green and blue light reaches each part
of a sprite or layer. This example draws a white cloud through a cool to
warm gradient. The sky shows through the empty pixels. The same call can
use a saved lighting image or a canvas you update each frame.

```blit
import blit
import canvas
import draw
import window

window.create(320, 180, "Evening light")
cloud := canvas.create(160, 90, canvas.resolution.FIXED)
sky_light := canvas.create(32, 18, canvas.resolution.FIXED)
draw.target(cloud)
draw.clear(#00000000)
draw.circle(vec2(62, 45), 20, #ffffff)
draw.circle(vec2(89, 39), 26, #ffffff)
draw.target(sky_light)
blit.gradient(rect(0, 0, 32, 18), #4060dd, #ffb853)
draw.target(nil)

fn draw()
    draw.clear(#263354)
    blit.lightmap(cloud, sky_light, rect(0, 0, 320, 180))
end

fn exit()
    free(sky_light)
    free(cloud)
end
```

Both inputs stretch to the destination rectangle. Use `map_linear = false`
to keep sharp light boundaries or reduce `strength` toward 0 to fade back
to the original colors. A black or transparent map darkens the source to
black. The source keeps its own alpha. Switch targets before sampling a
canvas and reuse it until you finish drawing with it. Switching targets
keeps your camera selected. If the world and lights were already drawn
with a camera, use `draw.camera(nil)` before combining them on screen.

### Make a beacon glow

Draw the scene once, then draw its bright pixels over it with a wide,
faint glow and a tighter pulse. The white beacon lights up, while the dark
sky falls below the threshold. The red HUD dot is drawn last.

```blit
import blit
import canvas
import draw
import math
import window

window.create(320, 180, "Harbor beacon")
world := canvas.create(320, 180, canvas.resolution.FIXED)
bounds := rect(0, 0, 320, 180)
seconds := 0.0

fn update(delta : number)
    seconds += delta
end

fn draw()
    draw.target(world)
    draw.clear(#101932)
    draw.rect(rect(155, 82, 10, 98), #53628c)
    draw.circle(vec2(160, 80), 6, #fff4ce)
    draw.target(nil)
    draw.blit(world, bounds)
    blit.blend(blit.blend_mode.SCREEN)
    blit.glow(world, bounds, 16, intensity = 0.7, threshold = 0.6, softness = 0.2)
    pulse := 1.0 + 0.5 * math.sin(seconds * 3)
    blit.glow(world, bounds, 6, intensity = pulse, threshold = 0.6)
    blit.blend(blit.blend_mode.ALPHA)
    draw.circle(vec2(12, 12), 4, #ff3322)
end

fn exit()
    free(world)
end
```

The effect borrows the source and draws only the glow. Switch away from
the source canvas before sampling it. For a single pickup, use its image
or animator. For several neon signs, paint just the signs onto a transparent
canvas and call `blit.glow(signs, bounds)` with the default threshold of 0.
This also works for deep blue lights that a luminance threshold would miss.

The threshold tests color before blur, independently of opacity. A softness
of 0.2 above a threshold of 0.6 lets a pixel at 0.7 contribute half its
usual light. Intensity scales the result after blur. Adjusting intensity
keeps the same intermediate canvas size. For wide halos, use a smaller
fixed canvas and stretch the result over the scene. `SCREEN` brightens the
scene without a backdrop copy. `ADD` uses the existing additive blend and
can reach full brightness sooner.

### Choose which colors feed the bloom

Press Space to switch the glow source. The skyline stays dim in both
modes. When the glow samples the original scene, the moon and windows
shine. When it samples the darker copy, everything falls below the
threshold. The moving light has its own glow in both modes.

```blit
import blit
import canvas
import draw
import input
import math
import window

window.create(480, 270, "Dusk patrol")
world := canvas.create(480, 270, canvas.resolution.FIXED)
dusk := canvas.create(480, 270, canvas.resolution.FIXED)
spark := canvas.create(20, 20, canvas.resolution.FIXED)
view := rect(0, 0, 480, 270)
seconds := 0.0
use_dusk := false

draw.target(spark)
draw.clear(#00000000)
draw.circle(vec2(10, 10), 8, #28ffc4)
draw.circle(vec2(10, 10), 4, #ffffff)
draw.target(nil)

draw.target(world)
blit.gradient(view, #263676, #ff8268, finish = vec2(0, 0.7))
for i in 36 then
    draw.pixel(vec2((i * 137 + i * i * 5) % 480, (i * 71) % 85), #acc9fc)
end
draw.circle(vec2(348, 100), 34, #fff4a2)
for i in 20 then
    y := 115 + (i * 31) % 43
    draw.rect(rect(i * 24, y, 24, 270 - y), #623f75)
end
for i in 10 then
    roof := 129 + (i * 47) % 58
    draw.rect(rect(i * 48, roof, 46, 270 - roof), #152655)
    for j in 3 then
        x := i * 48 + 8 + j * 12
        draw.rect(rect(x, roof + 10, 6, 10), #ffcc74)
        draw.rect(rect(x, roof + 28, 6, 10), #5766ac)
    end
end

draw.target(dusk)
blit.grade(world, view, brightness = 0.45, saturation = 0.6)
draw.target(nil)

fn update(delta : number)
    seconds += delta
    if input.key_pressed("Space") then use_dusk = not use_dusk end
end

fn draw()
    draw.blit(dusk, view)
    blit.blend(blit.blend_mode.SCREEN)
    if use_dusk then
        blit.glow(dusk, view, 16, threshold = 0.7)
    else
        blit.glow(world, view, 16, threshold = 0.7)
    end

    pulse := math.sin(seconds * 3)
    orb := rect(180 + 50 * math.sin(seconds), 58 + 6 * pulse, 20, 20)
    blit.glow(spark, orb, 8, intensity = 1.5 + pulse)
    blit.blend(blit.blend_mode.ALPHA)
    draw.blit(spark, orb)
    draw.rect(rect(0, 224, 480, 46), #101835)
    draw.text("Space changes the bloom source", vec2(16, 238), #ffffff)
end

fn exit()
    free(spark)
    free(dusk)
    free(world)
end
```

Each effect reads the source you pass in. Drawing a grade to the screen
doesn't change the pixels in `world`. To feed the grade into another
effect, draw it into `dusk` and switch targets before reading `dusk`.
Sampling the active target raises an error.

The skyline is still, so the example builds both versions once. For a
moving scene, redraw the world and its graded copy in `draw()`. The
small transparent canvas lets the moving light pulse independently.
Restore alpha blending before drawing the sharp center and the HUD.
Free all three canvases when the scene exits.

### Shift the hue

Turn a red swatch green by rotating its hue by 120 degrees.

```blit
import window
import draw
import blit
import image

window.create(320, 180, "Shift the hue")
sprite := image.create(32, 18, #ff0000)

fn draw()
    draw.clear(#101113)
    area := rect(64, 36, 192, 108)
    blit.hue(sprite, area, 120)
end

fn exit()
    free(sprite)
end
```

### Remove color

A saturation of zero produces a gray swatch.

```blit
import window
import draw
import blit
import image

window.create(320, 180, "Remove color")
sprite := image.create(32, 18, #ff0000)

fn draw()
    draw.clear(#101113)
    area := rect(64, 36, 192, 108)
    blit.saturation(sprite, area, 0)
end

fn exit()
    free(sprite)
end
```

### Reveal part of a sprite

Lower the amount toward zero to bring back the missing pixels. The fixed seed keeps the pattern stable.

```blit
import window
import draw
import blit
import image

window.create(320, 180, "Reveal part of a sprite")
sprite := image.create(32, 18, #ff0000)

fn draw()
    draw.clear(#101113)
    area := rect(64, 36, 192, 108)
    blit.dissolve(sprite, area, 0.5, seed = 7)
end

fn exit()
    free(sprite)
end
```

## CPU images

### Paint a pixel

Coordinates start at zero. Change the bottom-right pixel of a two-by-two icon.

```blit
import image

icon := image.create(2, 2, #101113)
image.set_pixel(icon, 1, 1, #ff6237)
print(image.get_pixel(icon, 1, 1))
free(icon)
```

### Crop a tile

Extract a 16-pixel square from the right side of a 32-pixel sheet.

```blit
import image

sheet := image.create(32, 16, #1488ff)
tile := image.crop(sheet, rect(16, 0, 16, 16))
free(sheet)
print(image.size(tile))
free(tile)
```

### Find the opaque artwork in an SVG

The SVG loads as an ordinary image. `image.alpha_bounds` encloses every
pixel with nonzero alpha, so space around the mark stays outside the bounds.

```blit
import fs
import image

fs.write_text("badge.svg", "<svg viewBox='0 0 16 16'><rect x='3' y='4' width='10' height='8' fill='#1488ff'/></svg>")
badge := image.load("badge.svg")
print(image.size(badge), image.alpha_bounds(badge))
free(badge)
```

### Save and reload

Run in a scratch project. This writes `badge.png` and reads it back.

```blit
import image

badge := image.create(12, 12, #ff6237)
image.save(badge, "badge.png")
free(badge)
saved := image.load("badge.png")
print(image.size(saved))
free(saved)
```

## Sprite animation

### Slice a two-frame sheet

The sheet holds two 16-pixel cells. Pass the frame array directly to `animation.add()`. Blit releases the temporary array after the clip has read it.

```blit
import image
import animation

sheet := image.create(32, 16, #1488ff)
hero := animation.create(sheet, 16, 16)
free(sheet)
animation.add(hero, "walk", [0, 1], fps = 4)
print(animation.has_clip(hero, "walk"))
free(hero)
```

### Step to the next frame

The first duration sets the time spent on frame 0. Stepping a quarter second moves to frame 1 and emits its `step` event.

```blit
import image
import animation

sheet := image.create(32, 16, #1488ff)
hero := animation.create(sheet, 16, 16)
free(sheet)
animation.add(hero, "walk", [0, 1], durations = [0.25, 0.5], events = [nil, "step"])
fn on_frame(tag : string, frame : int)
    print(tag, frame)
end
actor := animation.instance(hero, automatic = false)
animation.event(actor).connect(on_frame)
animation.play(actor, "walk")
animation.update(actor, 0.25)
print(animation.size(actor), animation.duration(hero, "walk"))
free(actor)
free(hero)
```

### Pause one actor

Two actors can share the walk clip. The clip keeps its own frame data, so free the named `cells` array when you finish using it. Pausing the first actor leaves the second playing.

```blit
import image
import animation

sheet := image.create(32, 16, #1488ff)
hero := animation.create(sheet, 16, 16)
free(sheet)
cells := [0, 1]
animation.add(hero, "walk", cells, fps = 4)
free(cells)
a := animation.instance(hero)
b := animation.instance(hero)
animation.play(a, "walk")
animation.play(b, "walk")
animation.pause(a)
print(animation.is_paused(a), animation.is_playing(b))
free(a)
free(b)
free(hero)
```

## Tween timelines

### Fade to black and back

Animate an ordinary variable directly. A drawing function can read `alpha`
on each frame to tint a black overlay. Swap the scene while the overlay
is opaque. Here the print marks that point.

```blit
import tween
import easing

alpha := 0
await tween.value(alpha, 255, 0.5)
print("Change scene", alpha)
await tween.value(alpha, 0, 0.5, ease = easing.curve.OUT_QUAD)
print("Visible again", alpha)
```

The call waits for the fade and cleans up its own timeline. Use
`unscaled = true` for a menu that should keep fading when game time
is paused. For a handle you can pause or stop, create a track as below.

### Move halfway

With automatic updates off, a half-second step advances this one-second track to 50.

```blit
import tween

item := { x := 0.0 }
move := tween.property(item, "x", 100.0, 1,
    automatic = false)
tween.play(move)
tween.update(move, 0.5)
print(item.x)
free(move)
free(item)
```

### Fade in a score bonus

Use integer endpoints for a score and an opacity that advance together.
At 30 percent the ideal samples are 121.5 points and 76.5 opacity. Blit
rounds both up here. A negative halfway value such as −1.5 rounds to −2.

```blit
import tween

hud := { alpha := 0, points := 120 }
reward := tween.parallel([
        tween.property(hud, "alpha", 255, 1),
        tween.property(hud, "points", 125, 1)
    ], automatic = false)
tween.play(reward)
tween.update(reward, 0.3)
assert(hud.alpha == 77 and hud.points == 122)
tween.update(reward, 0.7)
assert(hud.alpha == 255 and hud.points == 125)
free(reward)
free(hud)
```

For a smooth position, use floating-point endpoints or a `vec2`. Curves
such as Back and Elastic can move past the destination and return. Blit
limits each sample to the range its type can store. If two animations
write the same value, either can overwrite the other's last sample.
Await the first animation before starting the next one, or use a
sequence. A timer with the same duration only tells you how much time
has passed.

### Ease into a slide

A quadratic ease-in covers a quarter of the distance by halfway. Compare the result with the linear track above.

```blit
import tween
import easing

item := { x := 0.0 }
move := tween.property(item, "x", 100.0, 1,
    ease = easing.curve.IN_QUAD, automatic = false)
tween.play(move)
tween.update(move, 0.5)
print(item.x)
free(move)
free(item)
```

### Wait before moving

The first quarter second goes to the delay. The next quarter moves the item 20 units.
The timeline copies the tracks. Blit releases the inline array and both
anonymous tweens. You still own the timeline and its target.

```blit
import tween

item := { x := 0.0 }
line := tween.sequence([
        tween.wait(0.25),
        tween.property(item, "x", 80.0, 1)
    ], automatic = false)
tween.play(line)
tween.update(line, 0.5)
print(item.x)
free(line)
free(item)
```

### Fade a panel before showing a score

Start the fade and wait for its result. Show the score only if the fade
finishes. Blit releases the inline timeline when the wait ends. The panel
is still yours to free.

```blit
import tween
import easing

panel := { alpha := 0 }
reason := await tween.play(tween.property(panel, "alpha", 255, 0.5,
        ease = easing.curve.OUT_QUAD))
if reason == tween.state.FINISHED then
    print("Score", 1200, panel.alpha)
end
free(panel)
```

For a reusable timeline, keep its handle and call `free` when you are done.
Stopping a run returns `tween.state.STOPPED`. Restarting it before it finishes
returns `tween.state.CANCELED` to the earlier caller.

### Follow a moving target at a fixed speed

For continuous movement, multiply speed per second by the frame duration.
Both forms stop at the target, even if the last step would go past it.

```blit
import math

step_seconds := 0.1
speed := 20.0
height := math.move_toward(0, 5, speed * step_seconds)
position := vec2(0, 0).move_toward(vec2(3, 4), speed * step_seconds)
print(height, position)
```

## Particles

### Limit a burst

The emitter only has room for eight particles. The return value tells you how many actually spawned.

```blit
import particles

sparks := particles.create(8)
print(particles.burst(sparks, 20))
free(sparks)
```

### Expire particles manually

Give every spark the same lifetime. After a full second the pool is empty.

```blit
import particles

sparks := particles.create(16, automatic = false)
particles.motion(sparks, lifetime = vec2(1, 1))
particles.burst(sparks, 4)
particles.update(sparks, 1.0)
print(particles.count(sparks))
free(sparks)
```

### Draw a fountain

Start an automatically updated emitter at the center of the window. Close the window to release it.

```blit
import window
import draw
import particles

window.create(320, 180, "Fountain")
sparks := particles.create(128, vec2(160, 90))
particles.rate(sparks, 40)
particles.motion(sparks, direction = -90, spread = 40,
    speed = vec2(35, 85))
particles.start(sparks)

fn draw()
    draw.clear(#101113)
    particles.draw(sparks)
end

fn exit()
    free(sparks)
end
```
