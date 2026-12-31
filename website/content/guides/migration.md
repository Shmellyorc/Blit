## Migrating Blit projects / Moving from Blit 0.3.1 to 0.4.0

### Match the editor and compiler

Keep a copy of the stable editor tools with the stable SDK. A region is
part of Blit source in 0.4.0. Use the matching compiler and BlitLS on
a file that uses one, and install the compatible extension if you want
the official snippets and editor folding.

Try a [nested region](/docs/next/language/functions-and-control-flow/#regions)
and the [call completion and import examples](/docs/next/tools/language-server/#complete-a-function-call)
in a small script before changing your project settings. The compiler
checks source syntax. Completing a function with editable argument fields
or applying a Quick Fix is an editor operation.

## Migrating Blit projects / Source and package compatibility

If you called a variable `switch`, give it a descriptive name such as `lever`. You can now use `switch` to branch on it.

```blit
lever := 1
switch lever
    case 1 then print("Gate open")
    else print("Gate shut")
end
```

## Migrating Blit projects / Typed defaults

Create two separate players. Only the first one collects a coin, so this prints `1 0`.

```blit
player := dict {
    coins : int
}
first : player
second : player
first.coins += 1
print(first.coins, second.coins)
free(first)
free(second)
```

## Migrating Blit projects / Lifecycle and shutdown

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
    return { size := count(data) }
end

data := [10, 20]
record := describe(data)
record.data = data
free(record)
```

## Migrating Blit projects / Native execution

Compare the output of a script under automatic execution and the interpreter. Then package the same project for the VM.

```sh
blit main.bl
blit --no-jit main.bl
blit build --backend vm
```

## Migrating Blit projects / Graphics enum options

Encode a solid blue square as PNG data, then check the encoded byte count.

```blit
import image

tile := image.create(8, 8, #1488ff)
png := image.encode(tile, image.format.PNG)
print(count(png))
free(png)
free(tile)
```

## Migrating Blit projects / Audio enum options

Set a low-pass filter with a 500 Hz cutoff. Offline mixing lets you test this without a playback device.

```blit
import audio

audio.start(offline = true)
audio.bus_filter("Master", audio.filter.LOWPASS, 500)
samples := audio.render(32)
print(count(samples))
free(samples)
```

## Migrating Blit projects / Input enum options

Choose a button label for the last active device.

```blit
import input

if input.device() == input.device_type.GAMEPAD then
    print("Press A")
else
    print("Press Space")
end
```

## Migrating Blit projects / Animation and tween enum options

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

## Migrating Blit projects / Map and pathfinding enum options

Create an isometric map with tiles twice as wide as they are high.

```blit
import tilemap

world := tilemap.create(8, 8, 32, 16,
    projection = tilemap.projection.ISOMETRIC)
free(world)
```

## Migrating Blit projects / Particle enum options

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

## Migrating Blit projects / Scene transition options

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

## Migrating Blit projects / Localization plural forms

Check both English forms with one loop.

```blit
import locale

for n in 1 .. 3 then
    if locale.plural(n, "en") == locale.plural_form.ONE then
        print(n, "coin")
    else
        print(n, "coins")
    end
end
```

## Migrating Blit projects / Networking options and states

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

## Migrating Blit projects / File kinds and seek origins

Save this as `main.bl`. Inspect the entry to distinguish a regular file from a directory.

```blit
import fs

entry := fs.info("main.bl")
print(entry.kind == fs.kind.FILE)
free(entry)
```

## Migrating Blit projects / Binary byte order

Read the same two bytes both ways in a raw buffer. A checked buffer rejects a mismatched byte order. The big-endian read returns `1` and the default little-endian read returns `256`.

```blit
import binary

bytes := binary.create(2)
binary.write_u16(bytes, 0, 1, binary.endian.BIG)
print(binary.read_u16(bytes, 0, binary.endian.BIG))
print(binary.read_u16(bytes, 0))
free(bytes)
```

## Migrating Blit projects / Compression and archive formats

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

## Migrating Blit projects / Fractal noise

Sample the same point with the default Perlin generator and a simplex generator. Compare the two heights.

```blit
import noise

print(noise.fractal(0.25, 0.75))
print(noise.fractal(0.25, 0.75,
        kind = noise.kind.SIMPLEX))
```
