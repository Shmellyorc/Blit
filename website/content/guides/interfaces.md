## Fonts and text

### Measure a label

Compare two sizes before reserving space on a button. This works without opening a window.

```blit
import font

print(font.measure("Play", vec2(0, 0), size = 16))
print(font.measure("Play", vec2(0, 0), size = 32))
```

### Check character coverage

Test the embedded font before adding a fallback. A handle from `font.default()` belongs to you.

```blit
import font

face := font.default()
print(font.has_glyph(face, "A"))
print(font.has_glyph(face, "ß"))
free(face)
```

To include color symbols, add a fallback with embedded PNG glyphs.
Use white for the text color to preserve the original colors. A font
can cover each character separately and still lack a joined symbol.
Test the whole label with the same font list you will use in the game.

### Add color symbols to a label

Supply the path to an emoji font bundled with your game. The label font
retains the fallback, so you can free the temporary handle right away.
Keep the returned font for drawing and free it when the menu closes.

```blit
import font

fn label_font(path : string) -> font
    icons := font.load(path)
    defer free(icons)
    label := font.default()
    font.add_fallback(label, icons)
    return label
end
```

### Load a texture font

Load a saved `.texturefont` with `font.load()` and pass the resulting font to
`font.measure()` or `draw.text()`. The PNG uses the RGBA value at `(0, 0)`
as its separator. Enclose each rectangle independently. A tall glyph can
sit beside two stacked glyphs, and transparent padding works when its RGBA
value differs from the separator. Check the detected character order and
sample text in the [Texture Font Editor](/tools/texture-font-editor/).

### Size a dialogue box to its text

Measure with the intended inner width. Use the returned height plus padding
to draw the background, then pass the inner bounds and the same text options
to `paint.text`.

```blit
import draw as paint
import font
import window

window.create(320, 180, "Dialogue")
message := "Follow the river to the old bridge. The path continues on the far bank."
offer := rect(24, 92, 272, 0)
measured := font.measure(message, offer, size = 12, line_spacing = 2)
content := rect(offer.x, offer.y, offer.width, measured.y)

fn draw()
    paint.clear(#101113)
    paint.rect(rect(content.x - 8, content.y - 8, content.width + 16, content.height + 16), #29364e)
    paint.text(message, content, #f5edcf, size = 12, line_spacing = 2)
end
```

### Reveal dialogue without moving the text

Pass the whole message every frame and increase `visible` as time passes.
Blit wraps the complete message once per draw, so words stay on their final
lines. Tap Space to finish the line immediately.

```blit
import draw as paint
import input
import window

window.create(320, 180, "Message")
message := "Meet me at the café by the old bridge. Bring the map."
shown := 0
wait := 0.0

fn update(delta : number)
    if shown >= count(message) then return end
    if input.key_pressed("Space") then shown = count(message) end
    wait += delta
    for wait >= 0.04 and shown < count(message) then
        shown += 1
        wait -= 0.04
    end
end

fn draw()
    paint.clear(#101113)
    paint.text(message, rect(24, 92, 272, 72), #f5edcf, size = 14, visible = shown)
end
```

The last letter of “café” here uses an `e` followed by a combining accent.
Both appear together when the count reaches the accent. The count advances
in source order across all colors and fonts. Each hard break uses
one step, including a Windows CRLF pair. Blit also accepts CR, LF, U+2028
and U+2029. In 0.4, imported dialogue containing U+001C through U+001E
or U+0085 starts a new line at each of these characters. Two consecutive
breaks leave a blank line.

### Wrap a sign to a measured width

A game sign needs just enough room for its longest word. Use the same
size and spacing for measurement and drawing. The short word moves onto
the next line. A letter and its combining accent stay together even if
the available width is smaller than the letter.

```blit
import draw as paint
import font
import window

window.create(240, 120, "Station")
word := font.measure("Café", vec2.ZERO, size = 24, spacing = 0.3)
box := rect(24, 20, word.x, 2 * word.y)
assert(font.measure("Café 12", box, size = 24, spacing = 0.3) == vec2(word.x, box.height))

fn draw()
    paint.clear(#121a22)
    paint.text("Café 12", box, #ffcd70, size = 24, spacing = 0.3)
end
```

### Center a button label

Use the button rectangle as the text area. `font.align.CENTER` centers
each line horizontally and places the block in the middle vertically.

For a scrolling message in a texture font, use `font.align.BOTTOM_LEFT`
to keep the last line anchored as new lines wrap above it. Keep fractional
line spacing. Blit measures the full block and positions each row from
the bottom before snapping to the pixel grid with nearest filtering.

```blit
import draw as paint
import font
import window

window.create(320, 180, "Button")
button := rect(100, 68, 120, 44)

fn draw()
    paint.clear(#101113)
    paint.rect(button, #3956a4)
    paint.text("Play", button, #ffffff, size = 16, align = font.align.CENTER)
end
```

## Layered scenes

### Give a scene its own file

Save this first block as `menu.bl` beside `main.bl`. In `enter()`, the
menu can get its own instance with `scene.current()`. The handle belongs
to the scene manager, so the menu can use it without taking on cleanup.

```blit menu.bl
import scene

fn enter()
    menu := scene.current()
    assert(menu != nil and scene.alive(menu))
    print("Open menu")
end

fn exit()
    print("Close menu")
end
```

### Find and close a unique menu

Run this file with `blit main.bl`. The host can find an instance by path
with `scene.get` when the path is unique. Use `scene.alive` to check a
handle you already hold, such as a menu another part of the game may
have closed. The host is outside the menu, so `scene.current()` is
`nil` here.

```blit main.bl
import scene

assert(scene.current() == nil)
menu := scene.add("menu.bl", layer = 10)
scene.flush()
assert(scene.get("menu.bl") == menu)

if scene.alive(menu) then
    scene.remove(menu)
end
scene.flush()
assert(not scene.alive(menu))
```

### Inspect and close two menus

Run this host beside `menu.bl`. Opening the file twice gives you two
independent menus. A plain `scene.get("menu.bl")` would be ambiguous.
Instead, take a snapshot with `scene.list()`. Each string identifies one
instance, so you can remove the first menu while you still have the second
one in the list.

```blit close-menus.bl
import scene

scene.add("menu.bl", layer = 10)
scene.add("menu.bl", layer = 20)
scene.flush()
assert(scene.count() == 2)

scenes := scene.list()
defer free(scenes)

for path in scenes then
    menu := scene.get(path)
    if menu != nil then
        scene.remove(menu)
    end
end

assert(scene.count() == 0)
assert(count(scenes) == 2)
scene.flush()
```

The list follows layer order, then creation order. A value such as
`menu.bl#9E3779B97F4A7C15` includes the full filename followed by a
hexadecimal identifier. Pass the whole string to `scene.get()`. It returns
`nil` if that instance has gone away. To load another copy, call
`scene.add("menu.bl")`. A `#` anywhere in the path raises an error.

### Keep gameplay on screen while a menu takes input

Give the world a lower layer than the menu. Setting `input_enabled` to
false masks input and action queries within the world. The world still draws and updates. Use `active = false` if the
world should also stop updating, or `visible = false` to hide its draw layer.

Save the next block as `world.bl` beside the `menu.bl` shown above.

```blit world.bl
fn update(delta : number)
    print("World tick")
end
```

### Open and close the overlay

This host opens the menu, drives one world update and restores world input
when the menu closes. In a game with the automatic lifecycle, the runtime
drives scene updates and draws for you.

```blit layered-menu.bl
import scene

world := scene.add("world.bl", layer = 0)
menu := scene.add("menu.bl", layer = 10)
scene.configure(world, input_enabled = false)
scene.flush()
scene.update(0.016)

scene.remove(menu)
scene.configure(world, input_enabled = true)
scene.flush()

before := scene.list()
defer free(before)
next_world := scene.replace(world, "world.bl")
scene.flush()
assert(scene.get(before[0]) == nil)
assert(scene.get("world.bl") == next_world)
scene.remove(next_world)
scene.flush()
```

The host starts a fresh world from the same file. The previous identifier
expires at replacement, while the filename now finds the new world.
Other layers can stay in place. To animate the change,
render the old and new views to separate canvases and composite them with
`scene.transition`, as shown below.

### Give a scene its startup data

A new scene often needs a level choice, an inventory or a transition
route. Startup data gives the instance its own copy at the moment it is
queued. The host can keep changing the selection while the pending
scene uses the values it received. This same boundary applies to
`scene.add`, `scene.replace` and `xpack.add_scene`.

Collection data is copied with its owned descendants. Aliases within
that tree still refer to the same copied objects. A borrow to a managed
object outside the tree is rejected, because the new scene would have
to depend on a lifetime it does not control. See the
[startup data reference](/docs/next/interfaces/layered-scenes/#startup-data)
for deferred calls and temporary arguments.

The new scene receives the copy in `enter(data)`. If later callbacks
need it, assign it directly to an owning scene variable in `enter`.
A helper can read it, but the helper's parameter is a borrow. The
owning variable is the one to release in `exit`.

A method value or closure inside the copied data behaves like the same
callback elsewhere. Its original receiver or captured values still
matter. In [Host and round scores](/examples/scene-callbacks-main/),
`options.score.award(2)` updates the round's copied score, while
`options.award_host(5)` uses the receiver it was originally bound to.
The replacement scene begins with a fresh snapshot at 25 points.

### Cross between levels that preload assets

Download [Island Ferry](/examples/ferry-main/), unpack it and run
`blit main.bl` in the project directory. Press Space to
travel between Sunrise Point and Lantern Bay. Press Escape to quit.
The example moves the island to a lower layer, the same layer and a
higher layer on successive crossings.

The curtain keeps a copy of the route after the host frees its array.
It awaits a fade to full opacity, then asks the host to swap islands.
The foreground host calls `scene.remove(island)` and `scene.flush()`
before calling `scene.add` and flushing again. Putting both scenes in one
flush could start the lower layer's preload first. Calling `scene.flush()`
inside the curtain task would leave the changes queued.

Each island's loading task uses `defer free(batch)` so cancellation gives
the loader back even if a reader keeps the island alive until a later
`exit`. The island separately owns the image it takes from the batch.
Once the host has handled the request and the new island has an image
or a fallback message, the curtain awaits the fade back out. No timing
estimate is needed. Virtual time prepares batches synchronously, so also
test the transition with the real clock.

## Layered scenes / Canvas transitions

### Preview a wipe

Run this block on its own. Change the progress from 0.5 to 0.8 to reveal more
of the second canvas. Drawing the wipe leaves the loaded scenes unchanged.
Once a transition finishes, the host can call `scene.remove(instance)` on
the outgoing scene and release any canvases it owns.

```blit
import window
import draw
import canvas
import scene

window.create(320, 180, "Wipe")
a := canvas.create(320, 180)
b := canvas.create(320, 180)
draw.target(a)
draw.clear(#1488ff)
draw.target(b)
draw.clear(#ff6237)
draw.target(nil)

fn draw()
    draw.clear(#101113)
    scene.transition(a, b, 0.5,
        style = scene.transition_type.WIPE)
end

fn exit()
    free(a)
    free(b)
end
```

## Localization

### Choose a plural form

Compare the English categories for one item and several items. This works without a translation file.

```blit
import locale

print(locale.plural(1, language = "en"))
print(locale.plural(3, language = "en"))
```

### Insert a player name

Save the JSON catalog below as `en.json` beside your script. This prints `Welcome, Ada.`

```blit
import locale

locale.load("en.json")
locale.use("en")
values := { player := "Ada" }
print(locale.text("greeting", values))
free(values)
```

### Count crates

Use the same `en.json`. Passing a count selects the message form and fills the count placeholder.

```blit
import locale

locale.load("en.json")
locale.use("en")
print(locale.text("crates", count = 1))
print(locale.text("crates", count = 4))
```

## Text

### Clean a player name

Trim outside whitespace before converting to uppercase.

```blit
import text

name := text.trim("  scout  ")
print(text.upper(name))
```

### Edit a menu list

Split the labels into an owned array and join them again with a different separator.

```blit
import text

items := text.split("Play,Options,Quit", ",")
print(text.join(items, " / "))
free(items)
```
