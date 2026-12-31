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

Blit calls `update` before drawing. At 60 frames per second, `delta` is about 1/60 of a second. Multiplying it by 60 moves the dot about one pixel that frame. At half the frame rate it moves about two pixels per frame, so the speed stays the same.

```blit
import window
import draw

window.create(320, 180, "Running")
x := 0.0

fn update(delta : number)
    x += 60 * delta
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
mode := enum {
    MENU
    PLAY
}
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

## Programs and bindings / Strings

### Match a menu command

Use case-insensitive equality for typed commands while retaining the original
label for display. Strings are immutable. Indexing reads a Unicode code point,
so check the length before taking the first character.

```blit
command := "Play"
if command.equals("play", ignore_case = true) then
    print("Starting")
end
name := "森"
if count(name) > 0 then
    print("Player: {name[0]}")
end
```

## Types and numbers

### Divide a stack

Division keeps the fractional part. The remainder tells you how many items are left after making full pairs.

```blit
coins : int = 7
print(coins / 2) // 3.5
print(coins % 2) // 1
```

### Read a level setting

Use `convert` to turn a text setting into a number. A byte keeps the number
of lives in the range 0 to 255. Handle invalid input before updating the game.

```blit
fn read_lives(setting : string) -> byte
    try
        return convert(setting, byte)
    catch message
        return 3
    end
end

assert(read_lives("5") == 5)
assert(read_lives("300") == 3)
assert(read_lives("many") == 3)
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
print(spawn.x, player.x) // 20 and 24
```

### Place a hitbox

Moving a rectangle changes its position without changing its width.

```blit
box := rect(10, 8, 24, 16)
box.position.x += 5
print(box.position, box.size)
```

### Move toward a target

Move by at most five pixels toward a destination each update. The vector
method stops at the target instead of overshooting, and the original value
can be retained as the spawn point.

```blit
position := vec2(0, 0)
goal := vec2(3, 4)
position = position.move_toward(goal, 2)
assert(position.distance(goal) > 0)
position = position.move_toward(goal, 5)
assert(position == goal)
```

### Tint a damaged actor

Interpolate from the normal color to a warning color as damage increases.
The amount runs from zero to one. Color values copy on assignment, so the
normal tint remains available for the next frame.

```blit
normal := #40a0ff
warning := #ff4040
tint := normal.lerp(warning, 0.5)
assert(normal == #40a0ff)
print(tint.r, tint.g, tint.b)
```

### Adjust a palette's brightness

Construct a hue in degrees, then darken it for the selected item's shadow.
If a color picker needs its components, free the dictionary returned by
`to_hsv()` when finished.

```blit
accent := color.from_hsv(210, 0.5, 1)
shadow := accent.darken(0.25)
components := accent.to_hsv()
print(components.hue, shadow.b)
free(components)
```

## Expressions and evaluation

### Group a calculation

Compare a bonus on each coin with a bonus on the whole score.

```blit
coins := 3
print(10 + coins * 2) // 16
print((10 + coins) * 2) // 26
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
print((flags & key) != 0) // true
```

## Types and numbers / Arrays and ownership

### Borrow a row

Think of ownership as responsibility for releasing an allocation. The board
owns both rows. Reading `board[0]` gives you a way to reach the first row,
so changing it through `row` changes the board and prints `7`.

That access is a *borrow*. Giving it a second variable name neither copies
the row nor extends its lifetime. Freeing the board releases both rows
and makes `row` stale. The same distinction applies to many library
handles. Check a function's return contract to see whether you own the
result or are borrowing from another object.

```blit
board := [[0, 0], [0, 0]]
row := board[0]
row[1] = 7
print(board[0][1])
free(board)
```

### Keep a copy after its source goes away

A shallow copy owns a new outer collection. The two arrays in the example
below share access to the same row. A deep copy also copies owned
descendants, so its row can survive the original board.

Deep copying takes more work and keeps borrows to objects outside the
original ownership tree. It also requires every owned resource in the
tree to support copying. For a room registry that borrows a shared
sprite, keep the sprite's module alive even if you deep-copy the registry.

```blit
board := [[7, 0]]
shallow := copy(board)
saved := copy(board, deep = true)
shallow[0][0] = 4
assert(board[0][0] == 4)
assert(saved[0][0] == 7)
free(shallow)
free(board)
assert(saved[0][0] == 7)
free(saved)
```

### Count entries in a temporary array

A built-in such as `count()` can read a temporary array and then release it.
This works because the result is a number independent of the array.
A call that may return a borrowed child needs a live owner. Ordinary
function parameters borrow, so keep a named owner when passing an
allocation to a function you write.

```blit
print(count([4, 8, 12]))
```

### Sort a leaderboard

Sort scores in place, then reverse their order so the highest score is
first. A slice is a separate owned array. Here it contains numbers, so
releasing the original scores does not affect the top three.

```blit
scores := [20, 50, 10, 30]
scores.sort()
scores.reverse ()
leaders := scores.slice(0, 3)
free(scores)
assert(leaders[0] == 50)
print(leaders)
free(leaders)
```

### Create and fill arrays

### Keep ownership at the call site

A function can build a wrapper for an existing array without taking it
over. The `items` parameter is a borrow, so returning a dictionary that
contains it leaves ownership at the call site. Freeing the wrapper
leaves the array alive.

When the caller places its owning reference in `bag`, the bag takes
responsibility for releasing the array. Removing that owned entry
moves responsibility to `detached`. The original name can still refer
to the array while it lives. Free the array through its current owner.

```blit
fn inspect(items : array) -> dict
    return { items := items }
end

items := [1, 2, 3]
view := inspect(items)
free(view)
assert(items[0] == 1)
bag := [items]
detached := remove(bag, 0)
free(bag)
free(detached)
```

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

### List collected materials

Build a row for each material in insertion order. The loop releases the
temporary keys array when it finishes. The inventory remains available
until you free it. If you bind the keys to a name first, free that array
yourself when you finish using it.

```blit
inventory := { wood := 4, stone := 2 }
if inventory.contains("wood") then
    print(inventory.wood)
end
for name in inventory.keys() then
    print(name, inventory[name])
end
free(inventory)
```

Forward and reverse loops both clean up temporary sources on early exit.
A literal such as `[sprite]` can take ownership of its entries. Use a
borrowed reference for a sprite you need to keep.

### Read a temporary reward table

Use a direct `get` call to select a row. The table owns the row, so Blit
keeps the table alive while the loop reads it. When the loop finishes,
Blit releases the table and the temporary fallback, even on a hit.

```blit
fn rewards() -> dict
    return { cave := [3, 5], tower := [7] }
end

coins := 0
for amount in get(rewards(), "cave", [1]) then
    coins += amount
end
assert(coins == 8)
```

You can also use `rewards().cave`, `rewards()["cave"]` or a chain such
as `rewards().values().slice(0, 1)` directly in the loop. To keep a row
afterward, give the table a name and free it after the last use of the
row, or keep a deep copy. Use a named table for an indirect call through
a variable such as `lookup := get`.

### Mix fields and keys

A bare identifier gives the field a string name. A quoted key preserves
spaces. This untyped dictionary also combines a number, a Boolean, `nil`
and two enum values. The enum types distinguish their keys even though both
members have value 7.

```blit
terrain := enum {
    Dirt = 7
}
ore := enum {
    Copper = 7
}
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
hero := dict {
    bag : array[string]
}
a := hero()
b := hero()
add(a.bag, "key")
print(count(a.bag), count(b.bag))
free(a)
free(b)
```

### Override selected fields

### Free an entity and its owned children

A factory is useful when an instance needs work after its fields first
exist. Blit waits until the factory finishes construction, so `enter()`
can already see the health and inventory. Creating an instance directly
from its type runs `enter()` when those fields have been initialized.

On destruction, Blit runs `exit()` while the receiver and its owned
inventory are still live. That is when a receiver can disconnect a
listener from a longer-lived signal. The owning array then releases
the instances and their inventories. Moving an instance to a new
owner keeps the same lifecycle.

```blit
actor := dict {
    health : int
    inventory : array[string]
}

(self : actor) fn enter()
    assert(self.health == 100)
end

(self : actor) fn exit()
    print(count(self.inventory))
end

fn spawn() -> actor
    item := actor()
    item.health = 100
    add(item.inventory, "key")
    return item
end

actors := [spawn(), spawn()]
free(actors)
```

## Types and numbers / Enums

### Choose a state

A paused game skips the update. Change `PAUSED` to `PLAYING` to see the other branch.

```blit
mode := enum {
    PLAYING
    PAUSED
}
current := mode.PAUSED
if current == mode.PLAYING then
    print("Update")
else
    print("Show menu")
end
```

### Keep a menu choice

`names()` returns an `array[string]`. Here `values()` returns an
`array[route]`. You can save a method from either list item and call it
after freeing both lists. The methods below remember the selected label
and route.

```blit
route := enum {
    Coast
    Hills
    Summit
}
labels := route.names()
choices := route.values()
matches := labels[1].equals
selection := choices[1].name
free(labels)
free(choices)
assert(matches("Hills") and selection() == "Hills")
```

Standard library enums work the same way. Blit 0.4 catches incompatible
writes to inferred lists at compile time. An explicit `array` declaration
keeps the item type dynamic and leaves the element check to the running game.

### Start with the first declared member

Both the variable and the dictionary field start as `ore_type.Dirt`. Dirt
was declared first, even though Stone has the lower value.

```blit
ore_type := enum {
    Dirt = 43
    Stone = 0
}
ore := dict {
    type : ore_type
}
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

A closure keeps access to a binding from its enclosing function. The
two calls to `advance` share one captured `value`, so they print 1 and 2.
Calling `counter()` again creates a separate binding for the new closure.

This keeps small pieces of callback state together. If the captured
value is a borrow of a collection or native resource, keep its owner
alive separately. A stored callback can outlive the resource it refers to.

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

A named argument can skip an earlier parameter with a default. Here the
first call uses both defaults, and the second leaves `health` at 100 while
setting `speed` to 80.

```blit
fn spawn(position : vec2, health : number = 100, speed : number = 50) -> void
    print(position, health, speed)
end

spawn(vec2(10, 20))
spawn(vec2(10, 20), speed = 80)
```

## Functions and control flow / Regions

### Group related code

In a file that holds the HUD, a region can keep its constants and drawing
helpers together. A nested region can fold the body of a calculation.
The compiler treats the enclosed statements as part of the surrounding
block, so the constant and function are visible later in the file and
the local `remaining` remains visible below the inner marker.

A region can wrap complete statements in a switch case body.
The case label, dictionary field and enum member each belong to
a different part of the grammar. Place the markers around the enclosing
declaration to fold those together.

```blit
region "HUD" then
    max_energy := 8

    fn energy_fraction(spent : number) -> number
        region "Charge" then
            remaining := max_energy - spent
        endregion
        return remaining / max_energy
    end
endregion

assert(energy_fraction(2) == 0.75)
```

Put each marker on its own line to fold the region in VS Code or VSCodium.
See [Editor integration](/tools/editors/) for the snippet and folding workflow.

## Errors / Deferred cleanup

### Release on an early return

The `return` expression reads the score first. Before the caller receives
that number, the function leaves its block, prints `Leaving` and frees
the array. Both branches share the same cleanup.

Defers run in reverse registration order so a later step can still use
something an earlier one owns. A deferred call saves its arguments when
registered. A deferred block reads variables when it runs. If you
reassign a resource while working, that difference can change which
handle a cleanup step sees.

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

A call that reaches `await time.wait` suspends its coroutine. The
scheduler can keep updating frames, timers or other coroutines during
that wait. Awaiting the call suspends the caller as well, so it can
use the result on the next line.

A call without `await` continues in the background if it suspends.
Use that form when the caller has independent work and has no immediate
need for the result. Give any resources the coroutine borrows an owner
that will outlive the work, or await it before freeing them.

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

A typed signal lets a combat system notify several listeners without making
them responsible for the attack. Connect before emitting, and disconnect
when a listener is no longer part of the game.

```blit
signal damaged(amount : int)

fn show_damage(amount : int)
    print("Damage: {amount}")
end

damaged.connect(show_damage)
damaged.emit(10)
damaged.disconnect(show_damage)
```

### Signal declarations and lifetime

## Imports and exports / Private names and constants

Save this as `bonus.bl` next to `score.bl` and run `blit bonus.bl`. Read the constant, change the multiplier and ask the module to collect a single coin. It prints `10` and then `30`.

```blit bonus.bl
import "./score" as points

print(points.coin_value)
points.multiplier = 3
print(points.collect(1))
```
