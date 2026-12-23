## Migrating to Blit 0.3.0 / Source and package compatibility

If you called a variable `switch`, give it a descriptive name such as `lever`. You can now use `switch` to branch on it.

```blit
lever := 1
switch lever
    case 1 then print("Gate open")
    else print("Gate shut")
end
```

## Migrating to Blit 0.3.0 / Typed defaults

Create two separate players. Only the first one collects a coin, so this prints `1 0`.

```blit
player := dict { coins : int }
first : player
second : player
first.coins += 1
print(first.coins, second.coins)
free(first)
free(second)
```

## Migrating to Blit 0.3.0 / Lifecycle and shutdown

Run this entry without a window. Blit calls `exit` on normal shutdown, so the scores array gets released.

```blit
scores : array[int] = []

fn enter()
    add(scores, 100)
end

fn exit()
    print(scores[0])
    free(scores)
end
```

### Move an owned child after a helper call

If an old helper returned a dictionary containing a borrowed parameter,
release the original owner yourself or attach it to the result at the call
site. Here the result takes ownership after the helper returns.

```blit
fn describe(data : array) -> dict
    return {size := count(data)}
end

data := [10, 20]
record := describe(data)
record.data = data
free(record)
```

## Migrating to Blit 0.3.0 / Native execution

Compare the output of a script under automatic execution and the interpreter. Then package the same project for the VM.

```sh
blit main.bl
blit --no-jit main.bl
blit build --backend vm
```

## Migrating to Blit 0.3.0 / Graphics enum options

Encode a solid blue square as PNG data, then check the encoded byte count.

```blit
import image

tile := image.create(8, 8, #1488ff)
png := image.encode(tile, image.format.PNG)
print(count(png))
free(png)
free(tile)
```

## Migrating to Blit 0.3.0 / Audio enum options

Set a low-pass filter with a 500 Hz cutoff. Offline mixing lets you test this without a playback device.

```blit
import audio

audio.start(offline = true)
audio.bus_filter("Master", audio.filter.LOWPASS, 500)
samples := audio.render(32)
print(count(samples))
free(samples)
```

## Migrating to Blit 0.3.0 / Input enum options

Choose a button label for the last active device.

```blit
import input

if input.device() == input.device_type.GAMEPAD then
    print("Press A")
else
    print("Press Space")
end
```

## Migrating to Blit 0.3.0 / Animation and tween enum options

Advance a quadratic tween to its midpoint. It should still be running with `x` at `20`.

```blit
import tween
import easing

item := { x := 0.0 }
move := tween.property(item, "x", 80.0, 1,
    ease = easing.curve.IN_QUAD, automatic = false)
tween.play(move)
tween.update(move, 0.5)
print(item.x, tween.status(move))
free(move)
free(item)
```

## Migrating to Blit 0.3.0 / Map and pathfinding enum options

Create an isometric map with tiles twice as wide as they are high.

```blit
import tilemap

world := tilemap.create(8, 8, 32, 16,
    projection = tilemap.projection.ISOMETRIC)
free(world)
```

## Migrating to Blit 0.3.0 / Particle enum options

Emit four round particles from a circular region. The emission shape controls where they start, while the primitive controls how they look.

```blit
import particles

sparks := particles.create(16)
particles.shape(sparks, particles.shape_type.CIRCLE, 8)
particles.style(sparks, particles.primitive.CIRCLE)
particles.burst(sparks, 4)
print(particles.count(sparks))
free(sparks)
```

## Migrating to Blit 0.3.0 / UI alignment and themes

Give the column a theme, stretch it horizontally and center it vertically.

```blit
import ui

panel := ui.vbox()
theme := ui.theme_create()
ui.set_theme(panel, theme)
ui.style(panel, horizontal = ui.align.STRETCH,
    vertical = ui.align.CENTER)
free(panel)
free(theme)
```

## Migrating to Blit 0.3.0 / Scene transition options

Preview a rightward wipe at the halfway point. Changing `0.5` to `1.0` shows the entire second canvas.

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
    scene.transition(a, b, 0.5,
        style = scene.transition_type.WIPE,
        direction = scene.direction.RIGHT)
end

fn exit()
    free(a)
    free(b)
end
```

## Migrating to Blit 0.3.0 / Localization plural forms

Check both English forms with one loop.

```blit
import locale

for n in 1..3 then
    if locale.plural(n, "en") == locale.plural_form.ONE then
        print(n, "coin")
    else
        print(n, "coins")
    end
end
```

## Migrating to Blit 0.3.0 / Networking options and states

Inspect the connection before polling either endpoint. The peer starts in the connecting state.

```blit
import net

host := net.server(peers = 1)
client := net.client()
peer := net.connect(client, "127.0.0.1", net.port(host))
status := net.stats(peer)
print(status.state == net.state.CONNECTING)
free(status)
free(client)
free(host)
```

## Migrating to Blit 0.3.0 / File kinds and seek origins

Save this as `main.bl`. Inspect the entry to distinguish a regular file from a directory.

```blit
import fs

entry := fs.info("main.bl")
print(entry.kind == fs.kind.FILE)
free(entry)
```

## Migrating to Blit 0.3.0 / Binary byte order

Read the same two bytes both ways in a raw buffer. A checked buffer rejects a mismatched byte order. The big-endian read returns `1` and the default little-endian read returns `256`.

```blit
import binary

bytes := binary.create(2)
binary.write_u16(bytes, 0, 1, binary.endian.BIG)
print(binary.read_u16(bytes, 0, binary.endian.BIG))
print(binary.read_u16(bytes, 0))
free(bytes)
```

## Migrating to Blit 0.3.0 / Compression and archive formats

Encode with an explicit format. Let the decoder recognize the header and confirm that all 64 bytes came back.

```blit
import binary
import compress

raw := binary.create(64)
data := compress.encode(raw, compress.format.GZIP)
copy := compress.decode(data, compress.format.AUTO)
print(count(copy))
free(copy)
free(data)
free(raw)
```

## Migrating to Blit 0.3.0 / Fractal noise

Sample the same point with the default Perlin generator and a simplex generator. Compare the two heights.

```blit
import noise

print(noise.fractal(0.25, 0.75))
print(noise.fractal(0.25, 0.75,
    kind = noise.kind.SIMPLEX))
```
