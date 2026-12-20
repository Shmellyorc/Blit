## Entry lifecycle

### Trace startup and shutdown

Save this first example as `main.bl` and run `blit main.bl`. The first line runs as soon as the file loads. Blit calls `enter` next. Since the program never opens a window or starts background work, Blit goes straight to `exit`. You should see three lines in that order.

```blit
print("load")

fn enter()
    print("enter")
end

fn exit()
    print("exit")
end
```

### Animate a marker

Replace the first example with this one. Watch the dot move across the window. When it reaches the right edge, it jumps back to the left.

Blit calls `update` before drawing. At 60 frames per second, `dt` is about 1/60 of a second. Multiplying it by 60 moves the dot about one pixel that frame. At half the frame rate it moves about two pixels per frame, so the speed stays the same.

```blit
import window
import draw

window.create(320, 180, "Running")
x := 0.0

fn update(dt : float)
    x += 60 * dt
    if x > 320 then x = 0 end
end

fn draw()
    draw.clear(#101113)
    draw.circle(vec2(x, 90), 8, #ff6237)
end
```

### Run a manual loop

Use a manual loop if you want to choose exactly when the game reads input and presents a frame. Leave out the frame callbacks. Here the loop reads events, clears the window, draws a square and shows the result. Closing the window ends the loop.

```blit
import window
import draw

window.create(320, 180, "Manual")
for window.poll() then
    draw.clear(#101113)
    draw.rect(rect(20, 30, 40, 40), #1488ff)
    window.present()
end
```

## Switch statements

### Group matching cases

A comma lets two tiles share a branch. Change `tile` to 4 to try the fallback.

```blit
tile := 2
switch tile
    case 1, 2 then print("grass")
    case 3 then print("stone")
    else print("water")
end
```

### Choose a menu action

Use a typed state when a raw number would be hard to read.

```blit
mode := enum { MENU PLAY }
state := mode.MENU
switch state
    case mode.MENU then print("Start")
    case mode.PLAY then print("Resume")
end
```

## Programs and bindings

### Update a counter

Use `:=` to introduce a binding and `=` to replace its value. The last line prints 15.

```blit
const bonus := 5
score := 0
score = 10
score += bonus
print(score)
```

## Types and numbers

### Divide a stack

Division keeps the fractional part. The remainder tells you how many items are left after making full pairs.

```blit
coins : int = 7
print(coins / 2)  // 3.5
print(coins % 2)  // 1
```

### Store a color channel

A byte holds values from 0 through 255. Clamp a wider calculation before storing it.

```blit
import math

light := 220 + 60
red : byte = math.clamp(light, 0, 255)
print(red)
```

## Types and numbers / Game values

### Move a copy

Changing a vector component on the copy leaves the spawn point intact.

```blit
spawn := vec2(20, 12)
player := spawn
player.x += 4
print(spawn.x, player.x)  // 20 and 24
```

### Place a hitbox

Moving a rectangle changes its position without changing its width.

```blit
box := rect(10, 8, 24, 16)
box.position.x += 5
print(box.position, box.size)
```

## Expressions and evaluation

### Group a calculation

Compare a bonus on each coin with a bonus on the whole score.

```blit
coins := 3
print(10 + coins * 2)    // 16
print((10 + coins) * 2)  // 26
```

### Guard a division

When the first condition is false, `and` skips the division. Try setting `rounds` to 2.

```blit
rounds := 0
score := 50
if rounds > 0 and score / rounds >= 20 then
    print("Qualified")
else
    print("Keep playing")
end
```

### Check a flag

Bit 2 represents a collected key. Set the bit and test it independently of the other flags.

```blit
const key := 1 << 2
flags := 1
flags = flags | key
print((flags & key) != 0)  // true
```

## Types and numbers / Arrays and ownership

### Borrow a row

The row and `board[0]` refer to the same array. Editing the row changes the board, so this prints `7`. Free the board once when you finish using both.

```blit
board := [[0, 0], [0, 0]]
row := board[0]
row[1] = 7
print(board[0][1])
free(board)
```

### Count entries in a temporary array

`count()` reads the array length and releases the temporary before returning. An array assigned to a variable keeps its owner and can be used again after `count()`.

```blit
print(count([4, 8, 12]))
```

### Create and fill arrays

## Types and numbers / Dictionaries

### Supply a missing score

Give a new player a default score of zero. The first lookup returns `0`, then the second returns `50`.

```blit
scores : dict[string, int] = {}
print(get(scores, "Ada", 0))
scores["Ada"] = 50
print(scores["Ada"])
free(scores)
```

### Mix fields and keys

A bare identifier gives the field a string name. A quoted key preserves
spaces. This untyped dictionary also combines a number, a Boolean, `nil`
and two enum values. The enum types distinguish their keys even though both
members have value 7.

```blit
terrain := enum { Dirt = 7 }
ore := enum { Copper = 7 }
labels := {
    title := "Materials"
    "Iron Ore" := "Crafting"
    0 := "Unsorted"
    true := "Visible"
    nil := "Unassigned"
    terrain.Dirt := "Soft"
    ore.Copper := "Metal"
}
assert(labels.title == "Materials")
assert(labels["Iron Ore"] == "Crafting" and labels[0] == "Unsorted")
assert(labels[true] == "Visible" and labels[nil] == "Unassigned")
assert(labels[terrain.Dirt] == "Soft" and labels[ore.Copper] == "Metal")
free(labels)
```

### Share fields between named dictionaries

Use `using` to include fields without making the two types interchangeable.
Each player gets its own inventory, even though they share a field declaration.

```blit
equipment_data := dict {
    inventory : array[string] = []
}
player_data := dict {
    using equipment_data
    speed := 80
}
first := player_data { speed = 90 }
second := player_data()
add(first.inventory, "lantern")
assert(first.speed == 90 and count(second.inventory) == 0)
free(first)
free(second)
```

### Constrain keys and values

This dictionary uses quoted strings for material names. The other dictionary
uses Boolean keys for two states. Bracket assignment updates an existing
entry when its key is already present.

```blit
costs : dict[string, int] = { "Copper" := 10, "Gold" := 20, "Iron Ore" := 30 }
states : dict[bool, string] = { true := "Enabled", false := "Disabled" }
costs["Iron Ore"] = 25
assert(costs["Iron Ore"] == 25 and states[false] == "Disabled")
free(costs)
free(states)
```

### Evaluate a computed key

The parentheses make `(current)` read the variable. The bare key `current`
uses the spelling of the identifier, so both keys can appear in the same
dictionary.

```blit
current := -1.5
labels := { current := "field name", (current) := "value", current + 2 := "next" }
assert(labels["current"] == "field name" and labels[-1.5] == "value")
assert(labels[0.5] == "next")
free(labels)
```

### Look up imported enum members

Use `ores.bl` from the Imports and exports chapter. The dictionary
accepts that module's enum members as keys. The same imported type is used
when looking up or changing a texture region.

```blit
import "./ores" as ores

textures : dict[ores.ore_type, rect] = {
    ores.ore_type.Copper := rect(0, 0, 12, 12)
    ores.ore_type.Gold := rect(12, 0, 12, 12)
}
selected := ores.ore_type.Copper
assert(textures[selected] == rect(0, 0, 12, 12))
textures[selected] = rect(24, 0, 12, 12)
assert(textures[ores.ore_type.Copper] == rect(24, 0, 12, 12))
free(textures)
```

## Types and numbers / Named dictionaries

### Set a default per instance

Each hero gets a separate bag. Adding a key to one bag leaves the other empty.

```blit
hero := dict { bag : array[string] }
a := hero()
b := hero()
add(a.bag, "key")
print(count(a.bag), count(b.bag))
free(a)
free(b)
```

### Override selected fields

## Types and numbers / Enums

### Choose a state

A paused game skips the update. Change `PAUSED` to `PLAYING` to see the other branch.

```blit
mode := enum { PLAYING, PAUSED }
current := mode.PAUSED
if current == mode.PLAYING then
    print("Update")
else
    print("Show menu")
end
```

### Start with the first declared member

Both the variable and the dictionary field start as `ore_type.Dirt`. Dirt
was declared first, even though Stone has the lower value.

```blit
ore_type := enum { Dirt = 43 Stone = 0 }
ore := dict { type : ore_type }
default_type : ore_type
sample : ore
assert(default_type == ore_type.Dirt and sample.type == ore_type.Dirt)
free(sample)
```

## Functions and control flow

### Sum selected items

Skip empty slots with `continue`. The loop adds 3 and 5, so the function returns 8.

```blit
fn total(items : array[int]) -> int
    sum := 0
    for item in items then
        if item == 0 then continue end
        sum += item
    end
    return sum
end

bag : array[int] = [3, 0, 5]
print(total(bag))
free(bag)
```

### Remember a value

The returned function keeps its own counter. These calls print 1 and 2.

```blit
fn counter() -> fn
    value := 0
    fn next() -> int
        value += 1
        return value
    end
    return next
end

advance := counter()
print(advance())
print(advance())
```

### Call with a named argument

## Errors / Deferred cleanup

### Release on an early return

The deferred block prints `Leaving` before the caller prints `10`. The array is released on both return paths.

```blit
fn first_score()
    scores := [10, 20]
    defer free(scores)
    defer then print("Leaving") end
    if count(scores) > 0 then return scores[0] end
    return 0
end

print(first_score())
```

### Register cleanup in reverse order

## Errors / Cooperative execution

### Wait for a result

The first message appears immediately. The next line waits for `bonus` and prints `25`.

```blit
import time

fn bonus() -> int
    await time.wait(0.1)
    return 5
end

print("Scoring")
extra := await bonus()
print(20 + extra)
```

### Store a delayed score

## Errors / Signals

### Listen once

Both calls emit the signal, but the listener disconnects after the first call. You should see just `Level 2`.

```blit
signal level_up(level : int)

fn announce(level : int)
    print("Level {level}")
end

level_up.connect(announce)
level_up.emit(2)
level_up.disconnect(announce)
level_up.emit(3)
```

### Send a damage value

## Imports and exports / Private names and constants

Save this as `bonus.bl` next to `score.bl` and run `blit bonus.bl`. Read the constant, change the multiplier and ask the module to collect a single coin. It prints `10` and then `30`.

```blit bonus.bl
import "./score" as points

print(points.coin_value)
points.multiplier = 3
print(points.collect(1))
```
