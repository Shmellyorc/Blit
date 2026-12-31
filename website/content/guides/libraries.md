## Core

### Read a missing value

Supply a fallback to `get` when a new player has no entry for a setting.

```blit
settings := { music := true }
print(get(settings, "volume", 80))
free(settings)
```

### Remove a collected item

Removing index zero returns the first item. The next item moves into its place.

```blit
bag := ["key", "map"]
print(remove(bag, 0))
print(bag[0])
free(bag)
```

## Math

### Cap health after healing

Keep the result between zero and the maximum. This prints 100.

```blit
import math

health := 85
print(math.clamp(health + 30, 0, 100))
```

### Slide between two points

An amount of 0.25 moves a quarter of the way from 20 to 100, giving 40.

```blit
import math

print(math.lerp(20, 100, 0.25))
```

### Wrap a menu selection

Advance past the final slot of a four-item menu. The next index is zero.

```blit
import math

index := 3
print(math.wrap(index + 1, 0, 4))
```

### Round decimal measurements

Pass the number of decimal places you need for a speed, time or position.
Precision ranges from 0 through 15. It defaults to zero.

```blit
import math

assert(math.round(1004.23543, 2) == 1004.24)
assert(math.floor(-1004.23543, 2) == -1004.24)
assert(math.trunc(-1004.23543, 2) == -1004.23)
assert(vec2(12.34567, 98.76543).round(2) == vec2(12.35, 98.77))
```

## Random

### Reproduce a roll

Both bounds are inclusive. Resetting the seed reproduces the first roll.

```blit
import random

random.seed(42)
roll := random.int(1, 6)
random.seed(42)
assert(roll == random.int(1, 6))
print(roll)
```

### Pick a reward

Use the result while the source list is alive.

```blit
import random

rewards := ["coin", "gem", "heart"]
print(random.choose(rewards))
free(rewards)
```

### Isolate level generation

Independent generators with the same seed produce matching sequences, even if the global stream advances.

```blit
import random

a := random.create(84)
b := random.create(84)
random.int(1, 10)
print(a.int(1, 6), b.int(1, 6))
free(a)
free(b)
```

## Noise

### Sample a ridge

Use fractional steps to get a changing height profile between integer lattice points.

```blit
import noise

for x in 6 then
    print(noise.perlin(x * 0.15, 0.5))
end
```

### Rebuild the same terrain

Reuse the seed and coordinates to reproduce a sample. Change the seed to generate a different map.

```blit
import noise

height := noise.value(0.3, 0.7, 42)
assert(height == noise.value(0.3, 0.7, 42))
print(height, noise.value(0.3, 0.7, 43))
```

### Add smaller details

Compare one octave with four. The additional layers sample progressively higher frequencies.

```blit
import noise

for n in 1 .. 5 then
    print(noise.fractal(0.3, 0.7,
            kind = noise.kind.SIMPLEX, octaves = n))
end
```

### Drift fog across the hills

Generate a small tile once. Use a longer horizontal scale to stretch
the mist sideways. The two colors differ in opacity, so gaps reveal
the hills. Linear filtering smooths the moving tile at fractional
offsets and wraps across its edges.

```blit
import blit
import draw
import noise
import window

window.create(320, 180, "Drift", filter = window.filter.LINEAR)
mist := noise.texture(128, 64, scale = vec2(36, 9),
    kind = noise.kind.SIMPLEX, seed = 42, seamless = true,
    low = #dcefff00, high = #dcefffee)
drift := 0.0

fn update(delta : number)
    drift += 7 * delta
    if drift >= 128 then drift -= 128 end
end

fn draw()
    draw.clear(#fca67e)
    draw.circle(vec2(228, 55), 27, #fff3cd)
    draw.circle(vec2(40, 200), 118, #695c86)
    draw.circle(vec2(262, 230), 136, #444d73)
    blit.repeat(mist, rect(0, 0, 320, 180), scale = vec2(2, 2),
        offset = vec2(drift, 0))
    draw.circle(vec2(100, 282), 151, #192e4a)
end

fn exit()
    free(mist)
end
```

The scroll offset is in source pixels. One period is 128 pixels even
when the tile is drawn at twice its size. Use a second tile with a
different seed and scroll speed for a nearer bank of fog.

For adjacent terrain chunks, leave `seamless` off and set the generator's
`offset` to each chunk's top-left pixel in the world. Keep the seed and
scale fixed. Each chunk then samples its part of the same field.
Use positive scale components. A zero scale raises an error.

### Find ore in a rock texture

A cellular sample measures the distance to the nearest feature point.
Make the rock gold near those points and dark farther away. A game can
use the same distance to score a dig before rounding the color to bytes.

```blit
import image
import noise

scale := vec2(12, 8)
origin := vec2(96, -32)
rock := noise.texture(96, 64, scale, noise.kind.CELLULAR, seed = 17,
    octaves = 1, low = #ffda80, high = #16123b, offset = origin)
position := vec2(16, 5) + origin
distance := noise.cellular(position.x / scale.x, position.y / scale.y, 17)
assert(image.get_pixel(rock, 16, 5) == color.lerp(#ffda80, #16123b, distance))
print(distance)
free(rock)
```

Here the dig is at pixel (16, 5) inside the chunk. Add the chunk origin
before dividing by the scale. This single sample matches the image because
it has one octave and no seamless blending. For several octaves, use
`noise.fractal` with the same settings. A seamless texture blends four
translated samples, so wrapping the coordinates alone gives different values.

### Score crystals on a repeating map

Use `noise.texture_weight` for the exact value that drives the rock color.
A dig at x = -80 falls on pixel 16 of the preceding 96-pixel tile. Both
positions give the same reward even with a fractional offset. Keep the
settings together so generation and scoring stay in sync.

```blit
import image
import math
import noise

scale := vec2(10.25, 8.75)
origin := vec2(-64.25, 45.75)
rock := noise.texture(96, 70, scale, noise.kind.CELLULAR, seed = -460,
    octaves = 1, low = #ffda80, high = #16123b, offset = origin, seamless = true)
value := noise.texture_weight(vec2(-80, 5), 96, 70, scale, noise.kind.CELLULAR,
    seed = -460, octaves = 1, offset = origin, seamless = true)
assert(image.get_pixel(rock, 16, 5) == color.lerp(#ffda80, #16123b, value))
print(math.round((1 - value) * 10))
free(rock)
```

The query also works before you create the image. Fractional positions sample
the field between pixels. Leave `seamless` off for a single chunk and keep
positions inside it. Use `offset` to place the chunk in the world.

## Easing

### Compare the halfway point

At 50 percent of the duration the three curves have covered 25, 50 and 75 percent of the distance.

```blit
import easing

print(easing.in_quad(0.5))
print(easing.linear(0.5))
print(easing.out_quad(0.5))
```

### Slide a panel

Convert eased progress to a pixel position. The last sample reaches x = 0.

```blit
import easing
import math

for frame in 5 then
    t := frame / 4
    x := math.lerp(-160, 0, easing.out_cubic(t))
    print(x)
end
```

### Check the endpoints

Out-of-range input clamps to the endpoints. The bounce curve still changes direction in between.

```blit
import easing

print(easing.out_bounce(-1))
print(easing.out_bounce(0.6))
print(easing.out_bounce(2))
```

## Dates

### Format a save date

Parse the stored ISO date and display the month as a word.

```blit
import date

saved := date.parse("2024-02-29")
print(date.format(saved, "MMMM DD, YYYY"))
```

### Advance one month

January 31 lands on the last day of February. In 2024 that is February 29.

```blit
import date

start := date.create(2024, 1, 31)
print(date.format(date.add(start, months = 1)))
```

### Display a local offset

Changing the offset changes the clock display while preserving the timestamp.

```blit
import date

epoch := date.from_timestamp(0)
local := date.timezone(epoch, "+05:30")
print(date.format(local, "HH:mm ZZ"))
print(date.timestamp(local))
```

## System

### Identify the host

Use the platform and architecture values in a support report.

```blit
import system

print(system.platform(), system.architecture())
print(system.cpu_count())
```

### Pass a level name

Run `blit main.bl -- forest` to select a level. Without arguments this uses `tutorial`.

```blit
import system

args := system.arguments()
if count(args) > 0 then
    print(args[0])
else
    print("tutorial")
end
free(args)
```

### Check a build tag

A publishing profile can add the `demo` tag. A normal development run uses the full-game branch.

```blit
import system

if system.has_feature("demo") then
    print("First level only")
else
    print("All levels")
end
```

## System / Native dialogs

### Handle cancellation

Pass a selected path or nil into a helper. Calling it with nil exercises cancellation without opening a dialog. In a desktop game, pass the result of `await system.open_file()`.

```blit
fn selected(path : any)
    if path == nil then print("Cancelled")
    else print(path) end
end
selected(nil)
selected("level.json")
```

## Time

### Pause for a moment

The second message appears after the delay. Use `blit --virtual-time main.bl` for a quick headless run.

```blit
import time

print("Ready")
await time.wait(0.1)
print("Go")
```

### Wait for a timer

Start the timer before awaiting its completion signal. Release the timer after the wait.

```blit
import time

clock := time.timer(0.1)
time.start(clock)
await clock.finished
print("Turn over")
free(clock)
```

### Restart a cooldown

Create a stopped timer for an ability cooldown. Starting an already running
timer replaces its deadline. Check its running state to decide whether the
ability is ready, then await the borrowed completion signal. Free the timer
when its owning ability is removed.

```blit
import time

cooldown := time.timer(0.2)
assert(not cooldown.running)
time.start(cooldown)
assert(cooldown.running)
time.start(cooldown, 0.05)
await cooldown.finished
assert(not cooldown.running)
free(cooldown)
```

### Keep menus responsive

An unscaled delay still finishes when game time is paused. Restore the scale before continuing.

```blit
import time

time.set_scale(0)
await time.wait(0.05, unscaled = true)
print(time.scale())
time.set_scale(1)
```
