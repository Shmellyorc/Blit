## Fonts and text

### Measure a label

Compare two sizes before reserving space on a button. This works without opening a window.

```blit
import font

print(font.measure("Play", size = 16))
print(font.measure("Play", size = 32))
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

### Center a title

Measure and draw with the same size. Subtract half the measured width from the screen center.

```blit
import window
import draw
import font

window.create(320, 180, "Title")
size := font.measure("Ready", size = 28)

fn draw()
    draw.clear(#101113)
    x := 160 - size.x / 2
    draw.text("Ready", vec2(x, 60), #ffe9c8, size = 28)
end
```

## Layered scenes

### Give a scene its own file

Save this first block as `menu.bl` beside `main.bl`. The layer prints a message when it enters or leaves the stack.

```blit menu.bl
fn enter()
    print("Open menu")
end

fn exit()
    print("Close menu")
end
```

### Find and close a unique menu

Run this file with `blit main.bl`. Use `scene.get` when a screen has a single instance and you want to find it from another part of the game. The handle belongs to the scene manager.

```blit main.bl
import scene

scene.add("menu.bl", layer = 10)
scene.flush()
menu := scene.get("menu.bl")
if menu != nil then
    scene.remove(menu)
end
scene.flush()
```

### Keep gameplay on screen while a menu takes input

Give the world a lower layer than the menu. Setting `input_enabled` to
false masks input and action queries within the world. The world still draws and updates. Use `active = false` if the
world should also stop updating, or `visible = false` to hide its draw layer.

Save the next block as `world.bl` beside the `menu.bl` shown above.

```blit world.bl
fn update(delta : number) -> void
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
scene.remove(world)
scene.flush()
```

When moving between levels, use `scene.replace` to replace a single world
instance. HUD and overlay layers can stay in place. To animate the change,
render the old and new views to separate canvases and composite them with
`scene.transition`, as shown below.

## Layered scenes / Canvas transitions

### Preview a wipe

Run this block on its own. Change the progress from 0.5 to 0.8 to reveal more of the second canvas.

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
