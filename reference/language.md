# Blit language reference

## Entry lifecycle

Before `main.bl` can use a sprite module, Blit runs the module's
top-level code and calls its optional `enter()`. Then it does the
same for `main.bl`. A module's `enter()` takes no arguments and
returns `void`.

A scene can be the first to import a module. Blit initializes the module
then, and keeps its state when the scene closes. A second scene can
use that same module without initializing it again.

This ordering gives you a place to load common assets. A sprite sheet owned
by the sprite module can be ready by the time the entry creates its actors.
If the entry loads the sheet instead, have the sprite module expose a function
for building animations. The entry can call it after the load, when the
image exists.

A game with an open window and any of the three entry frame callbacks gets an
automatic loop. Blit polls events, services timers and resumes ready coroutines
before calling the functions you supplied.

1. `fixed_update(delta)` advances the simulation in 1/60-second steps on the
   scaled game clock. Depending on how much time has passed, a frame can
   have no fixed steps or up to eight catch-up steps.
2. `update(delta)` runs once for that frame. Its argument is elapsed scaled
   seconds. Use `time.unscaled_delta()` for work such as a pause menu animation
   that should keep moving while game time is paused.
3. `draw()` sees the updated state. Blit presents the frame after it returns.

Write the timing parameter as `delta : number` in both update callbacks.
In a frame update, multiplying a speed by `delta` gives the distance to
move this frame. In a fixed update, the same calculation uses the fixed
simulation step.

Entry callbacks return `void`. The entry's `enter()` can wait with `await`.
Frame callbacks can start separate coroutines. During the automatic loop,
`await time.frame()` resumes before the next frame update.

The entry and each scene have their own frame callbacks. An imported
helper can also export a function called `update`. Call that one
yourself, as in `player.update(actor, delta)`. The helper can choose its
parameters and return type. An imported `enter` or `exit` also works
as an ordinary function if its signature differs from the module
callback. See [Layered scenes](library.md#layered-scenes) for scene
callbacks and state.

The entry file can import `draw` and define `fn draw()` in the same
file. Inside the callback, a call to `draw.clear()` uses the import.

Closing the window or calling `system.exit` ends the frame loop. Blit
unwinds deferred work in pending coroutines before calling the entry's
optional, synchronous `exit()`. Scenes also clean up before the shared
modules. An abrupt stop, such as a fatal error or forced debugger stop,
runs defers but skips the entry and scene exit callbacks.

Modules exit in reverse initialization order, so a module can still use
its dependencies during cleanup. Blit calls only the `exit() -> void`
callbacks of initialized modules, before it shuts down runtime services
and reports outstanding allocations. If a module's `enter()` fails, its
`exit()` can clean up partial work. Module callbacks are synchronous.
Use an ordinary function for loading that needs to wait. Explicitly calling
a completed stage again has no effect. Calling a module's `exit()` early
can release assets its dependents still use.

An entry with no frame callbacks can drive its own loop with `window.poll()`
and `window.present()`. If startup leaves no window open, Blit finishes
pending coroutines and exits. `blit test` runs registered tests with window
creation disabled.

## Switch statements

`switch` evaluates its selector once. A `case` compares one or more
comma-separated values using `==`. Comparisons run in written order until
one matches. A matching body runs once, in its own lexical scope. The optional
`else` body runs when none matches.

```blit
fn tile_material(tile : number) -> string
    switch tile
        case 1, 2, 3 then return "dirt"
        case 4, 5 then return "stone"
        else return "empty"
    end
end
```

Selectors and cases support numbers, strings, booleans and enum values. Case
values must be compatible with the selector's type. Enum values must belong
to the same enum. The compiler rejects duplicate constant values, including
equal integer and decimal values. A dynamic value outside the supported types
raises an error. `break` and `continue` continue to target
the enclosing loop. Returning or throwing unwinds the case's defers just as
it would from an `if` branch.

## Programs and bindings

Run a file with `blit path/to/file.bl`. Once the files it imports have
finished loading, Blit runs the statements outside functions in order.
You can call a function before its definition appears in the file. A
variable needs a value before you read it, so the order of assignments
matters.

Use spaces, tabs or line breaks to separate words. Blit ignores everything
from `//` to the end of that line. Save your files as UTF-8.

Start a name with an ASCII letter or underscore. The rest can include
digits too. Lowercase names such as `player_speed` are common in Blit.

### Typed defaults

A binding or dictionary field with an explicit type can omit its initializer.
Numeric types start at zero, `bool` starts at `false`, `string` starts at `""`,
and `any` and `nil` start at `nil`. Vectors and rectangles have zero components.
Colors default to transparent black. Arrays and dictionaries start as empty,
owned collections of the declared type. An enum-typed binding or field
defaults to its [first declared member](#enums). Functions, dates and native resources
require an explicit initializer.

```blit
player_data := dict {
    position : vec2
    health : number = 100
    inventory : array[string]
}

player : player_data
add(player.inventory, "key")
free(player)
```

A binding of a named dictionary type uses that type's declared defaults.
Each construction evaluates its defaults independently, so empty collections
and owned collection literals are fresh. Defaults that reference existing
values follow the ordinary ownership rules. Use the named dictionary
constructor to override fields. A field that would
recursively construct another instance of its own type, directly or through
other implicit defaults, is rejected. Use an empty collection or an `any`
field for a recursive link.

### Named dictionary factories

Use `fn type_name.factory_name(...)` at module scope to associate a function
with a named dictionary declared in the same module. Call it through the type
name. Parameter checking, named arguments, return values, and ownership follow
the ordinary function rules. The function receives only the declared arguments.

```blit
player_data := dict {
    position : vec2
}

fn player_data.at(x : number, y : number) -> player_data
    return player_data { position = vec2(x, y) }
end

player := player_data.at(y = 135, x = 240)
free(player)
```

Export both the type and factory to call it as `module.type_name.factory_name(...)`
from another module. Factories can share a name with ordinary module functions
or with factories on other types. A factory can be passed as a `fn` value.

### Named dictionary receiver methods

Declare a receiver method at module scope in the module that declares its
named dictionary. Put the parenthesized receiver before `fn` and keep
`fn` followed by the method name. Add `export` before the receiver for
a public method. Choose a receiver name as you would for an ordinary
function parameter. Return annotations are optional, as in ordinary functions.
To update older source, move each receiver group before `fn` when you
next rebuild the game. Existing compiled games still run.

```blit
export player := dict {
    health : int = 100
}

(unit : player) fn apply_damage(amount : int)
    unit.health -= amount
end

export (unit : player) fn damage(amount : int) -> int
    unit.apply_damage(amount)
    return unit.health
end

hero := player()
assert(hero.damage(5) == 95)
free(hero)
```

In a call like `actor.take_damage(3)`, Blit supplies `actor` as the
receiver. The method uses the original dictionary, so a health assignment
updates the same object even if it is inside an array. This is a borrow.
A deferred call or coroutine that uses the receiver still needs its owner
to keep it live until the work finishes.

A mixed collection can give you an `any` value. In Beacon Crossing,
players, guards and signs all share a registry. They can respond to
`unit.update(delta)` in different ways because the runtime selects the
method from the actual named dictionary type. A statically known receiver
can be checked at compile time. An incorrect call through a dynamic value
is reported when it runs.

Export both the type and a method if another module needs to call it.
A dynamic call observes the same visibility. Dictionary operations such
as `contains` still look at stored fields, so name the method separately
from the fields. A `using` declaration includes fields from another type.
Methods for the new type are declared separately.

A receiver's `enter() -> void` and `exit() -> void` run once for the
instance. With direct construction, `enter()` runs after the fields are
initialized. When a factory returns a collection, Blit waits until the
factory's assignments and defers are finished. The same rule applies to
ordinary functions, nested factory calls and an instance owned by the
returned collection.

Handing the owning value to a longer-lived binding or collection completes
construction too. Set everything that `enter()` depends on before handing
the instance over. For a pickup, that might be its sprite and the location
where the room placed it.

```blit
food := dict {
    ready : bool = false
}

(self : food) fn enter()
    assert(self.ready)
end

(self : food) fn exit()
    print("Food removed")
end

fn food.create() -> food
    item := food()
    item.ready = true
    return item
end

entities := [food.create(), food.create()]
collected := remove(entities, 0)
free(collected)
free(entities)
```

When the final owner frees an entered instance, Blit calls `exit()` while
its fields and owned resources are still available. An actor can use
`exit()` to disconnect a signal listener before Blit frees the actor's
inventory and other owned data. The same sequence runs when freeing or
clearing a collection that owns several actors. All the callbacks in the
released tree can still use its owned resources while cleanup runs.

Moving an owning entry to another collection leaves its current lifecycle
in place. Borrowing it leaves responsibility with its owner. Copying a
named dictionary creates a separate instance lifecycle. With a shallow
copy, borrowed children still follow their original owners.

Callbacks run synchronously. They can disconnect signals and clear
borrowed or scalar fields on their own receiver. They cannot suspend,
launch a suspending function, destroy their receiver recursively or
reenter its lifecycle. An instance freed before construction finishes
has no exit callback. If `enter()` fails, `exit()` can undo partial
work and the original error is preserved. If cleanup fails, Blit still
releases the owned tree.

Code that explicitly calls a legacy lifecycle stage can do so once at
the appropriate point. Calling an already completed stage again has no
effect. Calling `enter()` after `exit()`, or `exit()` before construction
completes, is an error. An ordinary receiver's `update()` and `draw()`
are methods your game calls from its own loops.

### Strings

Double-quoted strings are immutable and managed automatically. Write an expression in braces to interpolate its value. Expressions and calls run from left to right. Interpolated strings can contain calls with string arguments or other interpolations. Escape literal braces, quotes and backslashes with a backslash. The `\n`, `\r`, and `\t` escapes insert newline, carriage return and tab.

```blit
name := "森"
print("Player: {name}")
print("First character: {name[0]}")
```

Use `+` to concatenate two strings and `+=` to append to a mutable
binding or collection entry. With two numbers these operators add, and
with two `vec2` values they add components. If either operand is a string,
both must be strings. Blit reports a known mismatch at the operator
(`BL2001`). A mismatch discovered at run time, for example through an
`any` parameter, raises `BL5001`. Use interpolation to include a number
or another value in the text.

```blit
first := "Hello"
second := "World"
message := first + " " + second
saved := message
score := 42
message += " · Score {score}"
assert(saved == "Hello World")
assert(message == "Hello World · Score 42")
```

Chained additions group from the left. Blit evaluates operands from left
to right. For `items[index()] += suffix()`, Blit calls `index()` once,
reads the entry, then calls `suffix()` and stores the combined string
in that entry.
Parentheses can group a subexpression, as in `first + (" " + second)`.
An empty string contributes no characters. Concatenation preserves the
original Unicode sequence without normalization.

The result is an ordinary string. You can return it or store it in an
array or dictionary without calling `free`. Earlier values keep their
original contents. Appending to a growing string can reuse spare storage.
Growing beyond that space or extending an older prefix can require copying
the accumulated text. When the pieces are already in an array, `text.join`
can combine them with a separator in one call.

Strings use zero-based Unicode code-point indexing and return a one-code-point string. `count` also counts code points. A combined glyph can span multiple code points. An index must be a nonnegative exact integer below the count.

```blit
health := 100
health -= 25
limit : byte = 255
const max_health : number = 100
message : any = "ready"
message = nil
```

`:=` declares a binding with an inferred type. An explicit declaration uses `: type = value`. Plain and compound assignments require an existing mutable binding. A block introduces a scope. Declarations can shadow an outer binding, and duplicate declarations in a scope are errors. Inferred bindings whose initializers have dynamic types take the actual type of their initial value.

## Types and numbers

| Type | Meaning |
| --- | --- |
| `number` | General numeric type, also inferred from numeric values |
| `byte` | Unsigned integer from 0 through 255 |
| `short` | Unsigned integer from 0 through 65535 |
| `int` | Signed 64-bit integer |
| `float` | IEEE 754 binary64 |
| `bool` | `true` and `false` |
| `string` | Immutable UTF-8 text |
| `vec2`, `rect`, `color`, `ninepatch` | Inline game values |
| `random_generator` | Explicitly managed independent pseudo-random stream |
| `file`, `file_mode` | An explicitly managed file stream and the typed mode used to open it |
| `archive` | An explicitly managed asset archive |
| `date` | Inline wall-clock date and time with a display offset |
| `timer` | An explicitly managed timer and its borrowed completion signal |
| `array`, `array[element]` | Mutable ordered collection, optionally constrained to an element type |
| `dict`, `dict[key, value]` | Mutable dictionary, optionally constrained to key and value types |
| Enum names | Distinct types for named integer constants |
| `fn` | Callable function value |
| `any` | Binding that can hold values of different types over time |
| `nil` | The value `nil` |
| `void` | Function result with no value |

General `number` integers use byte, short or signed 64-bit representations as appropriate. Arithmetic promotes automatically. Decimal literals use binary64, including scientific notation such as `1.25e-2`. A positive literal larger than `9223372036854775807` is invalid. The decimal digits `9223372036854775808` may directly follow unary minus to form the minimum signed integer.

Integer arithmetic checks overflow. `/` produces a binary64 quotient and rejects a zero divisor. `math.div` truncates integer division toward zero. `%` accepts exact integers and yields a remainder with the sign of the dividend, including zero for the minimum signed integer modulo `-1`. Bitwise operations use signed 64-bit two’s-complement words. Shift counts are in 0 through 63. Left shift discards bits beyond the word width and right shift propagates the sign bit.

An integer destination requires an integral value within its range. A binary64 destination accepts an integer only when conversion preserves it exactly. Floating arithmetic also requires exact conversion of integer operands, then uses binary64 rounding for its result. Tiny decimal literals that would round to zero fail, and finite subnormal literals are accepted. Arithmetic that yields infinity or NaN fails. Mixed integer and float comparisons use the actual stored values and preserve distinctions above the binary64 exact integer range.

The `to` argument of [`convert()`](library.md#core) accepts a built-in
scalar type name, a string or an enum type. A type name in this position
does not create a value you can store or pass to other functions.
Existing variables and enum declarations keep their meaning.

```blit
health := convert("75", int)
speed := convert("2.5", number)
label := convert(health, to = string)
assert(health == 75 and speed == 2.5 and label == "75")
```

### Game values

`vec2(x, y)` has writable `x` and `y` coordinates. `vec2(x)` sets both coordinates to `x`. Add or subtract two vectors, negate a vector, multiply it by a scalar on either side, or divide it by a scalar. Vector methods are `length()`, `normalized()`, `angle()`, `dot(other)`, and `rotated(angle)`. Angles use degrees. The zero vector normalizes to itself and has angle zero.

Construct a rectangle with `rect(x, y, width, height)` or `rect(position, size)`.
The two-vector form takes `x` and `y` from `position` and `width` and `height`
from `size`. Both forms require nonnegative dimensions. Rectangles have
writable components and `position` and `size` vector views. The read-only
edges `left`, `right`, `top` and `bottom` evaluate to `x`, `x + width`, `y`
and `y + height`.

```blit
position := vec2(-8, 12)
size := vec2(32, 16)
assert(rect(position, size) == rect(-8, 12, 32, 16))
```

`color(r, g, b, a = 255)` accepts whole-number channels in `0..255`.
Use `color(128)` for opaque gray or `color(128, 200)` for the same gray
with alpha 200. The four channel names are available for named RGB(A) calls. `#rrggbb` and `#rrggbbaa` are equivalent hexadecimal literals. The channels `r`, `g`, `b`, and `a` are writable.

| Type | Immutable constants |
| --- | --- |
| `vec2` | `UP` (0, −1), `DOWN` (0, 1), `LEFT` (−1, 0), `RIGHT` (1, 0), `ZERO` (0, 0), `ONE` (1, 1) |
| `rect` | `EMPTY` is `rect(0, 0, 0, 0)` |
| `color` | `WHITE` `#ffffffff`, `BLACK` `#000000ff`, `TRANSPARENT` `#00000000`, `RED` `#ff0000ff`, `GREEN` `#00ff00ff`, `BLUE` `#0000ffff`, `YELLOW` `#ffff00ff`, `CYAN` `#00ffffff`, `MAGENTA` `#ff00ffff`, `GRAY` `#808080ff` |

Use the type name to access a constant, for example `vec2.UP`.
A variable initialized from a constant holds an independent copy of that value.

`ninepatch(source, borders, mode, edges, center)` stores geometry and fill settings inline. The source and border rectangles use unsigned whole pixels in `0..65535`. The source must be nonempty, and the used borders must fit its dimensions. Pass patches by value, store them in collections, and compare or update their five fields without managing an image handle. A default-initialized patch has a one-pixel source at the origin and zero borders.

| Value | Methods |
| --- | --- |
| `vec2` | `length_squared()`, `distance(other)`, `distance_squared(other)`, `direction_to(other)`, `angle_to(other)`, `lerp(target, amount)`, `move_toward(target, delta)`, `cross(other)`, `reflect(normal)` |
| `vec2` | `abs()`, `floor(digits = 0)`, `ceil(digits = 0)`, `round(digits = 0)`, `trunc(digits = 0)`, `perpendicular()` |
| `rect` | `center()`, `contains(point)`, `intersects(other)`, `intersection(other)`, `merge(other)`, `grow(amount)` |
| `color` | `lerp(target, amount)`, `to_hsv()`, `lighten(amount)`, `darken(amount)`, `invert()`, `with_alpha(alpha)` |

The vector numeric methods work component by component. The rounding methods
accept the same whole-number precision from 0 through 15 as the scalar
[math functions](library.md#math). `perpendicular()` returns `vec2(-y, x)`.
`invert()` inverts the RGB channels and keeps alpha. `with_alpha(alpha)`
replaces alpha and keeps RGB. These methods return new values. Their static
forms take the value as the first argument.

```blit
position := vec2(12.34567, 98.76543)
assert(position.round(2) == vec2(12.35, 98.77))
assert(vec2.round(position, 2) == position.round(2))
assert(vec2.UP.perpendicular() == vec2.RIGHT)
assert(color.invert(color.RED).with_alpha(128) == #00ffff80)
```


Call the same methods on the type name by passing the value first, for
example `vec2.dot(a, b)`, `rect.contains(bounds, point)`, or
`color.lighten(tint, 0.25)`. BlitLS suggests these names after `vec2.`,
`rect.`, and `color.`. The color type also has the `color.from_hsv`
constructor.

`direction_to` returns the unit vector toward another position. `angle_to`
returns the signed clockwise angle from one direction vector to another,
in degrees. Coincident positions and zero directions produce zero. Use a
nonzero normal with `reflect`. Rectangle queries include boundary contact.
`intersection` returns `nil` for a disjoint rectangle and can return zero
width or height for boundary contact. `grow` expands each edge by the given
amount. Negative amounts shrink the rectangle.

`to_hsv()` returns an owned dictionary with `hue` in degrees, `saturation`
and `value` in `0..1`, and `alpha` in `0..255`. Pass those components to
`color.from_hsv(hue, saturation, value, alpha = 255)` to construct a color.
`lighten` and `darken` accept an amount in `0..1` and preserve alpha.

All three types copy on assignment. A member assignment on a mutable binding or collection entry updates the containing value. For example, `actor.bounds.position.x += 1` writes a new rectangle to `actor.bounds`.

### Storing a value method

Leave off the parentheses to save a method as a `fn`. Blit captures the
receiver's value at that moment. The callback keeps working after the
variable changes or goes out of scope. This works when the receiver's
type is known to be `string`, `vec2`, `rect`, `color` or an enum value.

```blit
fn gate_check(number : int) -> fn
    ticket := "Gate {number}"
    return ticket.equals
end

admit := gate_check(7)
assert(admit("gate 7", ignore_case = true))
assert(not admit("Gate 8"))

zone := rect(0, 0, 64, 32)
inside_start := zone.contains
zone.x = 100
assert(inside_start(point = vec2(8, 8)))
assert(not zone.contains(vec2(8, 8)))
```

Pass only the method's ordinary arguments. Defaults and named arguments
work as in a direct call. A saved string method keeps its text alive until
the last copy of the callback is released. No `free()` is needed for the
callback. The usual result ownership still applies. For example, store
the dictionary returned by a saved `to_hsv` and call `free()` on it when done.

```blit
tint := #00ffff80
inspect := tint.to_hsv
channels := inspect()
assert(channels.hue == 180 and channels.alpha == 128)
free(channels)
```

If a statement discards the result of `tint.to_hsv()` or
`color.to_hsv(tint)`, Blit runs the call and releases the fresh dictionary.
This also works through a saved method, a function alias, `await`, `defer`
or a signal listener whose return value is ignored. BL2004 warns when the
compiler recognizes the discarded call. The runtime checks the actual
built-in, so a function you write with the same name keeps its usual
ownership rules.

A parameter typed `fn` can call a saved method. APIs that specifically
require a Blit function, such as collection predicates, still need a
function wrapper. A named dictionary method still borrows its receiver.

### Arrays and ownership

A level can use one array for item names, another for tile rows, and a packed
byte array for pixels. The map owns the rows created inside its array literal.
Freeing the map releases the rows. The inventory and pixel buffer have their
own owners.

```blit
inventory : array[string] = []
add(inventory, "Key")

tiles : array[array[number]] = [[1, 1], [1, 0]]
tiles[1][1] = 2

sprite_pixels := array[byte](32)
sprite_pixels[3] = 255

free(sprite_pixels)
free(tiles)
free(inventory)
```

An array starts at index zero. The element type determines what you can
add or assign later. If Blit can infer a type from a literal, it uses it.
An empty literal or a mix of unrelated values usually gives
`array[any]`. A variable, parameter or return annotation can specify a
more precise type. For numeric data, `array[byte](length)`,
`array[short](length)`, `array[int](length)` and `array[float](length)`
create packed arrays filled with zeroes.

`add(items, value, index = i)` inserts before the stated index. Using the
length as the index appends. While a loop is running, an insertion
before its next position is skipped. An insertion inside its unvisited
range is visited. Appending falls outside the current iteration.

`reverse()` changes the array in place and `contains()` tests ordinary
equality. A `slice(start, length)` has its own outer array and the same
element type. Its managed entries are borrows. Both arguments are
nonnegative exact integers, and the slice can end at the array's length.
Shrinking with `resize()` releases the removed owned entries. Growing uses
element defaults. Use `add` with explicit values for types such as named
dictionaries and enums that need initialization here.

`sort()` changes the order in place and preserves relative order among
equal elements. Strings sort by Unicode code-point order. To sort other
values, give it a synchronous comparison that returns `true` when the
first argument strictly precedes the second. Keep the comparison
consistent even if it reads outside data. The array and its owned
values are protected from mutation during comparisons. If a
comparison fails, the original order is preserved.

**Who frees the child?** When a parent array adopts an owned row, the
parent takes responsibility for the row. Clearing or freeing the parent
then releases its owned rows. There is only one owner of a child.
Adding a borrow never upgrades it to an owner. When a second collection
already owns the child or adoption would create an ownership cycle, the
new entry is a borrow. Use `adopt = false`, or `false` as the third
argument to `add`, when you intend to keep the existing owner.

Reading by index gives you a borrow of a managed entry, as does copying
a managed reference to another binding. When you remove an owned entry,
responsibility moves to the result. You can free it or give it to a new
owner. Removing a borrowed entry leaves its original owner responsible.

Think of a helper that looks through a room's inventory. Its parameter
borrows the array. Returning that same parameter, even in a new
dictionary, leaves the room responsible for freeing it. A helper can
return an owner when it creates a collection or removes an owned entry.

When you pass a fresh allocation to an ordinary borrowing parameter,
give it a name at the call site so you can still free it after the call.
An anonymous owning argument can leave no owner you can reach.
`BL5002` points to the lost allocation and the borrowed argument.
A factory that needs an owned child can create it itself, or the
caller can attach it through the owning reference after the call.

Reassigning an owning binding releases its previous array. Blit rejects
a replacement that depends on an object that cleanup would free. Freeing
a borrow or using a resource after it was released also raises an error.
On an uncaught error, Blit cleans up abandoned local allocations. At
shutdown, allocation warnings point to remaining top-level owners.

Some built-ins finish reading an anonymous array before returning.
For example, `count([1, 2, 3])` returns a number, and
`animation.add(hero, "walk", [0, 1])` reads the frames into the clip.
Blit releases those anonymous input arrays after use. Direct array and
dictionary `contains` calls also release a temporary receiver. Dictionary
`keys` keeps the receiver alive with the result when a key depends on it.
The library lists the supported inputs. Named
owners and borrows keep their usual lifetimes.

An operation that can return a borrowed child needs a live parent.
This includes `get`, array `slice` and dictionary `values`. Keep the
owner while reading the result. A loop can hold a temporary parent
for you when the lookup is part of its source expression.

A direct lookup can also borrow from a fresh temporary. Here the
triangle belongs to the dictionary returned by `hitbox()`. Blit releases
both collections after the point test.

```blit
import geometry

fn hitbox()
    return { vertices := [vec2.ZERO, vec2(10, 0), vec2(0, 10)] }
end

print(geometry.point_in_polygon(vec2(2, 2), hitbox().vertices))
```

The point test can finish using the vertices before the call returns.
For supported synchronous inputs, such as polygon vertices, palette
colors and light blockers, Blit keeps the temporary parent alive through
the call and then releases it with its owned contents. This also works
with nested indices, fields and aliases of the same built-in. Named
owners and existing borrows keep their normal lifetimes. For transfer
functions that accept several data formats, this cleanup covers packed
bytes.

Use a named parent when a later call needs the child again, when an
ordinary function borrows it, or when a lookup helper can hand back a
borrow. A deferred use also needs a live parent. A variable holding only
the selected child is still a borrow.

Some built-ins also release unused results. A fresh byte array dropped
as a statement is freed even if the call was made through an alias,
`await` or `defer`. The call still runs and can fail. `BL2004` warns
when the compiler can identify a discarded result. Stream reads can
skip data deliberately and stay silent. See
[Binary primitives](library.md#binary-primitives) for the covered
operations. If you use the result, it follows ordinary ownership.

### Dictionaries

```blit
player := {
    name := "James"
    health : byte = 100
    inventory : array[string] = []
}
player.health -= 10
player["active"] = true

scores : dict[string, number] = { first := 10, second := 20 }
scores.third = 30
free(scores)
free(player)
```

**Any valid Blit runtime value can be a dictionary key or value.** An
untyped dictionary can mix types in both positions. In `dict[K, V]`, every
key must satisfy `K` and every stored value must satisfy `V`. Either
position accepts any Blit value type, including a named dictionary type.
Use `any` for an unrestricted position, a specific enum name for members
of that enum, or `enum` for members of any enum. A `void` call produces
no value.

```blit
collision : dict[vec2, bool] = {}
collision[vec2(4, 2)] = true
assert(collision[vec2(4, 2)])
assert(collision[vec2(2, 4)] == nil)
free(collision)

positions := dict[vec2, string] {}
states := dict[enum, array] {}
free(states)
free(positions)
```

Keys compare as they do with `==`. Equal keys have equal hashes. A hash
collision still requires an equality check. A fresh vector with the same
coordinates addresses the same entry. Rectangles, colors and other value
types also compare by value. Arrays, dictionaries, named instances and
resource handles compare by identity. Mutating an object keeps its key
stable. Two arrays with identical contents are distinct keys. Functions
use their callable identity, including the receiver for a bound method.
Each closure has its own identity.

The expression before `:=` supplies the key.
A bare identifier such as `health` keeps its meaning as the literal string
`"health"`. A quoted string can contain spaces or other characters. A
parenthesized variable such as `(health)` uses the variable's value. Other
expressions, including qualified enum members, evaluate normally.

Use a typed dictionary to constrain its keys and values. Separate entries
with commas or whitespace. Use a comma before a key on the same line when it
could continue the previous value. Use a comma before a multiline key
expression if the expression could also continue the previous value.

```blit
values : dict[number, string] = {
    0 := "Zero"
    1 := "One"
    -1 := "Negative"
    1.5 := "Fractional"
}
assert(values[1.0] == "One")
values[-1] = "Below zero"
assert(values[-1] == "Below zero")
free(values)
```

```blit
ore_type := enum {
    Dirt = 43
    Copper = 2
    Gold = - 8
}
ore_textures : dict[ore_type, rect] = {
    ore_type.Dirt := rect(0, 0, 12, 12)
    ore_type.Copper := rect(12, 0, 12, 12)
    ore_type.Gold := rect(24, 0, 12, 12)
}
selected := convert("Copper", ore_type)
region := ore_textures[selected]
assert(region == rect(12, 0, 12, 12))
free(ore_textures)
```

Dot access looks up a string key. Brackets evaluate the key expression when
reading or assigning an entry. Reading a missing key returns `nil`. Assignment
adds a missing key, and removal returns the detached entry or `nil`. See
[imported enum keys](#import-an-enum-type) for a dictionary whose enum type
comes from another module.

Literal keys must be unique. For example, `1` and `1.0` are the same key,
as are `health` and `"health"`. Two members of the same enum with the same
numeric value count as one key. Members of different enums are distinct keys,
even if their names and numbers coincide. A duplicate computed at runtime
raises an error in a literal. Bracket assignment updates an existing entry.

Ordinary literal fields retain their declared or inferred value types. A field added later to an ordinary dictionary accepts values of any type. A field explicitly declared as `any` can change type. Dictionary entries use the same allocation ownership rules as array elements. Dictionary loops use insertion order. Two bindings receive the key and value.

Use `data.keys()` or `data.values()` to obtain an owned array in dictionary
order. Both arrays borrow managed entries. Keep the owners alive as
described in [dictionary key lifetimes](library.md#dictionary-key-lifetimes).
Use `data.contains(key)`
to check whether the key is present, including when its value is `nil`.
An existing field with a method's name takes precedence in a direct dot call.
Plain dot reads and bracket access continue to look up fields.

### Named dictionaries

```blit
player_data := dict {
    name := ""
    health : byte = 100
    inventory : array[string] = []
}
first := player_data()
second := player_data { name = "James", health = 80 }
free(first)
free(second)
```

Declare named dictionaries at module scope. Each declaration defines a distinct type with fixed identifier fields and field types. Construction evaluates supplied field expressions in their written order and evaluates omitted defaults in declaration order in the defining module. Every invocation independently evaluates its defaults. The resulting dictionary owns eligible allocations stored in its fields. A typed array can constrain its entries to one named dictionary type.

Use `using` inside a named dictionary declaration to include the fields of
another named dictionary. Each inclusion inserts the fields, in order, at its
position in the declaration. You can include multiple dictionaries, including
an exported type such as `shared.transform_data` from an imported module.
Inclusions can nest, but cycles and duplicate field names are errors.

```blit
transform_data := dict {
    pos : vec2
    scale := vec2(1, 1)
}
player_data := dict {
    using transform_data
    speed := 80
}
player := player_data { pos = vec2(100, 100) }
free(player)
```

An included field keeps its type and default initializer from the original
declaration. Defaults still run for each instance in their original module
context, so a default that creates a collection makes a new collection for
each instance. You can override any included default in the constructor.
Only fields are included: the new dictionary is a distinct type and does not
acquire the other type's factories or become interchangeable with it.

Reading an unknown field raises an error. Use `get(record, key, fallback)` to
supply a value for an absent field.

Arrays of named dictionaries containing fixed-size scalar fields store owned record fields in contiguous rows. Access by index or iteration borrows the record. Insertion moves owned fields into a row while retaining the record’s identity. A borrowed entry continues to refer to the original record. An array can grow or shift rows without changing which live record a borrow refers to. Removing an owned packed entry detaches the record into independent storage and returns ownership. Replacing or freeing an owned entry invalidates aliases to it.

### Enums

```blit
enemy_state := enum {
    IDLE = 20
    CHASE_PLAYER = 10
    DEAD
}
state : enemy_state
assert(state == enemy_state.IDLE)
assert(enemy_state.DEAD == enemy_state.DEAD)
assert(convert(enemy_state.DEAD, "int") == 11)
```

Declare enums at module scope. Member values start at zero and increment after each member. An explicit signed 64-bit integer sets that member’s value and restarts the sequence. Members from the same enum with the same integer value are equal. An enum value belongs to its declaring enum and requires explicit conversion for numeric arithmetic. The value is stored directly and needs no allocation or cleanup.

Put `export` before the enum declaration to make its type visible to importers. Use the qualified type name in annotations and the qualified member name in expressions.

When a typed binding or dictionary field omits its initializer, Blit uses
the first member in declaration order, regardless of its numeric value.
This also applies to imported enums and standard library enum types, which
use the order returned by `names()`. Explicit initializers and constructor
overrides keep their supplied values. An empty enum is a valid type, but
omitting its initializer is a compile-time error because it has no member
to use as a default.

Printing and string interpolation show the enum name and member, such as
`enemy_state.DEAD`. Standard library enums include their library and group,
such as `physics.body.DYNAMIC`. If multiple members share a value, display
uses the first declared member. Explicit conversion retains the numeric
representation.

`member.name()` returns the same unqualified member name used for display.
An enum type exposes `names()` and `values()` as owned arrays in declaration
order. Duplicate numeric values remain represented in both arrays.
Blit infers `array[string]` for `names()` and an array of the specific enum
for `values()`, even for empty enums. Enums with identical names and numbers
remain distinct types. Use `enum_type.contains(value)` to check a member
name, exact numeric value, or member of that enum. Standard library enum types
provide the same methods.

Each list belongs to the caller. Keep it while you need it and free it afterward.

```blit
route := enum {
    Coast
    Hills
    Summit
}
labels := route.names()
choices := route.values()
matches := labels[1].equals
read_name := choices[1].name
free(choices)
free(labels)
assert(matches(read_name()))
```

In Blit 0.4, indexing or iterating over either inferred list keeps its
element type. After `free(choices)`, assigning `choices = []` creates
another `array[route]`. Earlier versions could reject the empty list at
runtime. Free the new list after use.

This also changes when Blit reports a type mismatch. For example, assigning
a number to `labels[0]` now gives BL2001 at compile time, before a
surrounding `try` can run. For code that intentionally handles the error at
runtime, declare `labels : array = route.names()`. Indexing this generic
array gives a statically unknown item. The underlying list still checks
writes against its string element type.

When a statement discards the result of an enum type’s `names()` or
`values()`, Blit still runs the call and releases the fresh array. This
also applies to deferred calls. BL2004 warns about identifiable discarded
results. Using the array in another expression still counts as using the
result. A member’s `name()` continues to return a string.

Use a qualified enum member such as `ore_type.Copper` as a
[dictionary literal key](#dictionaries). The dictionary retains the member's
enum type and numeric value.

Pass the enum type to [`convert()`](library.md#core) when a member name or
numeric value comes from data. The resulting value has that enum's type.
Member names are case-sensitive and numbers must be whole signed 64-bit
values declared by that enum. Invalid literals and other expressions the
compiler can evaluate produce a compile-time error. Invalid runtime
inputs raise a runtime error.

```blit
ore_type := enum {
    Dirt = 43
    Copper = 2
    Gold = - 8
    Stone = 0
}
by_name := convert("Copper", ore_type)
by_value := convert(-8, ore_type)
assert(by_name == ore_type.Copper and by_value == ore_type.Gold)
```

## Expressions and evaluation

Precedence from strongest to weakest is shown below. Binary operators at the same level associate left to right.

| Operators | Meaning |
| --- | --- |
| `f(...)`, `module.member`, `value[index]` | Calls, module members and indexing |
| `+`, `-`, `not`, `~` | Prefix sign, boolean negation, bitwise complement |
| `*`, `/`, `%` | Multiplication, fractional division, remainder |
| `+`, `-` | Addition or string concatenation, subtraction |
| `<<`, `>>` | Shift |
| `&` | Bitwise and |
| `^` | Bitwise xor |
| `|` | Bitwise or |
| `<`, `<=`, `>`, `>=` | Numeric comparisons |
| `==`, `!=` | Equality and inequality |
| `and` | Short-circuit boolean and |
| `or` | Short-circuit boolean or |

Operands and call arguments execute left to right. The callable is evaluated before its arguments. Boolean operators and branch conditions require boolean values. Equality compares strings by content, functions by identity, numeric values by magnitude and other scalar values by type and value. Arithmetic and bitwise operators have corresponding compound assignments, such as `+=` and `<<=`. A compound assignment reads the current value before evaluating the right operand.

## Functions and control flow

```blit
fn damage(health : number, amount : number) -> number
    if amount <= 0 then
        return health
    else if amount > health then
        return 0
    else
        return health - amount
    end
end

print(damage(100, amount = 12))
```

The call above prints `88`. The first argument sets `health` and the
second names `amount` explicitly. Put positional arguments first. Named
arguments can follow in any order, but each parameter gets one value.
Blit evaluates arguments in the order you write them.

Write `else if` on one line to continue a conditional with a shared `end`.
An `if` that starts on a new line in an `else` body has its own `end`.

A parameter without a type accepts any value. If you declare a return
type such as `number`, every path that returns a result must match that
type. Without a return annotation, you can return a value or use `return`
by itself. Blit reads what follows `return` as an expression if it can,
even across a line break.

Functions can call themselves, including named functions inside other
functions. You can pass a function as a value or write an anonymous one
with `fn(...) ... end`.

If two functions use the same variable from an outer scope, they see
each other’s changes. Keep any arrays or dictionaries they borrow alive
for as long as those functions need them. Blit rejects assignments that
would create a cycle between automatically managed closures.

### Default function parameters

Write `= expression` after a parameter to give it a default. All required
parameters come first. Omit the trailing arguments to use their defaults,
or name a later argument to supply it while skipping an earlier one.

```blit
fn spawn(position : vec2, health : number = 100, speed : number = 50) -> void
    print(position, health, speed)
end

spawn(vec2(10, 20))
spawn(vec2(10, 20), 200)
spawn(vec2(10, 20), speed = 80)
spawn(vec2(10, 20), health = 200, speed = 80)
```

Defaults are evaluated when the call happens. Blit first evaluates the
arguments you wrote, in the order you wrote them. It then evaluates the
missing defaults in parameter order, once each, before entering the
function. A supplied argument skips its default. A default can refer to
an earlier parameter or something in the function's declaration scope.
Its own parameter and later parameters are unavailable at that point.

The rule is the same for a module export, a stored function and a receiver
method. Blit binds the receiver first, so `heal()` can set a default from
the current health of that actor. The same type and conversion rules apply
to defaults and explicit arguments. Missing required arguments, unknown
names, duplicate assignments to one parameter and wrong types are errors.

Compiled programs keep these defaults. The VM evaluates them before the
body, even when the body can use MIR or generated C. Falling back to
bytecode leaves those argument values in place.

```blit
export player_data := dict {
    health : number
}

export (self : player_data) fn heal(amount : number = 10,
    limit : number = self.health + amount) -> void
    if self.health + amount <= limit then self.health += amount
    else self.health = limit end
end

player := player_data(health = 30)
player.heal()
heal_player := player.heal
heal_player(limit = 45)
print(player.health)
free(player)
```

Explicit managed arguments are borrowed as usual. An array or dictionary
created by a default is fresh for that invocation. A default that reads
an existing collection borrows it. The call releases default-created
resources it still owns after its deferred cleanup, including on failure.
Returning an owning value or adopting it into another owner transfers
ownership as usual. A closure can borrow a default-created collection
while the call is active, including across suspension. To use the closure
after the call, transfer the collection to an explicit owner that lives
as long as the closure needs it.

```blit
fn build_reader(values : array[int] = [4, 7]) -> dict
    read := fn(index : int = 0) -> int return values[index] end
    return { values := values, read := read }
end

reader := build_reader()
print(reader.read(), reader.read(index = 1))
free(reader)
```

### Loops

```blit
for i in 5 then print(i) end // 0, 1, 2, 3, 4
for i in 2 .. 10 step 2 then print(i) end // 2, 4, 6, 8
for i in reverse 10 step 2 then print(i) end // 9, 7, 5, 3, 1
for health > 0 then health -= 1 end
for then break end
```

Bounds and step evaluate once in source order. Bounds must be exact signed integers. Ranges include the lower bound and exclude the upper bound. A reversed range starts at the exclusive upper bound minus one, then moves toward the lower bound. Ranges with a lower bound at or above the upper bound are empty. The step must be a positive signed integer. Range bindings are read-only within their loop body. `break` exits the innermost loop, and `continue` advances it.

Use `for value in items then` for array values, or `for index, value in items then` for the current index and value. A dictionary loop with one binding yields values. A loop with two bindings yields the key and value together. Put `reverse` after `in` to traverse an array from its last position or a dictionary in reverse insertion order. The same syntax works with the arrays returned by `.keys()` and `.values()`.

```blit
items := ["first", "last"]
for index, value in reverse items then print(index, value) end
free(items)

scenes := { title := 1, level := 2 }
for key, value in reverse scenes then print(key, value) end
for key in reverse scenes.keys() then print(key) end
free(scenes)
```

Iteration bindings are read-only and hold borrowed references. The pass visits entries present when it starts. Removing entries adjusts active iterators, and additions are visible on a subsequent pass. The reported index is the current array position, so removal can cause that index to appear again. Clearing an array ends its current passes. Freeing a collection with an active iterator, including one on an owned descendant, raises an error.

Blit evaluates the loop source once. Forward and reverse loops release a
temporary collection when the loop finishes, including on `break` or
`return`. This covers literals and owned results such as `inventory.keys()`.
A named source or a borrowed source keeps its existing owner.

This also covers temporary arrays and dictionaries used in the source
through indexing, field access, direct method calls and direct calls to
`get`. For example, in `for n in [[1, 2], [3]][0]` the outer array owns
the row. It stays alive through the loop, including across `await`.
A temporary fallback passed to `get` is evaluated even on a hit and
cleaned up as well. Ordinary function arguments still borrow. Keep a
named owner when calling through a function variable such as `lookup := get`.
The rule applies to a single loop source, not to explicit range bounds.

```blit
inventory := { wood := 4, stone := 2 }
for key in inventory.keys() then print(key, inventory[key]) end
free(inventory)
```

A temporary literal follows the usual ownership rules. For example,
`[sprite]` can take ownership of a sprite you own. If the sprite must
survive the loop, put a borrowed reference in the array or iterate over
a named collection that you keep alive. Copy a borrowed record with
`copy(item, deep = true)` to keep its owned data after the loop.

An active iterator over a child keeps the owning tree alive until that
iterator closes or the child is detached. This also applies to abandoned
owners during error cleanup. A borrowed argument alone does not extend
the lifetime. Await work that still needs the source, or pass an
independent copy with a clear owner.

### Regions

Use `region "name" then` and `endregion` to group related code. Regions can nest.
Put them around complete imports, declarations, functions or statements at file
level or in a statement block, including a switch case body. An empty region is
valid. Write the region name as an ordinary quoted string on the opening line.

```blit
region "Player" then
    fn move_player(steps : int) -> int
        region "Movement" then
            distance := steps * 2
        endregion
        return distance
    end
endregion

print(move_player(4))
```

The enclosing block still controls visibility and cleanup. In the example,
`distance` remains available after `endregion`. Regions preserve declaration
and execution order and have no runtime cost. Put each marker on its own line
to let the editor fold the region.

## Errors

```blit
try
    throw "could not load level"
catch message
    print(message)
end
```

`throw` requires a string. `catch` binds the raised message as a string and can also catch ordinary runtime errors such as division by zero. Exiting a protected block on error closes active iterators and releases its abandoned owning allocations. Uncaught errors stop the script with source locations and a stack trace.

### Deferred cleanup

```blit
fn process() -> void
    data := [1, 2, 3]
    defer free(data)
    defer then
        print("processed", count(data))
    end
end
```

Defers run in reverse order when you leave the surrounding block. Here,
Blit prints the count while `data` is still available, then frees the array.
Cleanup also runs on `return`, `break`, `continue`, cancellation and errors,
whether you catch the error or let it stop the program.

A deferred call saves the function and its arguments when you register
it. A deferred block reads variables when cleanup runs. Neither can pause
to wait for something. If a cleanup step fails, Blit runs the remaining
steps and reports the first error.

### Cooperative execution

```blit
import time

fn delayed_score() -> number
    await time.wait(0.1)
    return 10
end

score := await delayed_score()
```

Use `await` here because you need the score. The function waits a tenth
of a second and then gives you `10`. Other work can run in the meantime.

Without `await`, a call runs until it returns or first pauses. If it pauses,
it continues in the background. Reading a result that hasn’t arrived yet
raises an error.

With a timeline, `tween.play(line)` starts playback and returns immediately.
Use `reason := await tween.play(line)` to wait for that run and read its
`tween.state` result. This changes the earlier behavior where adding `await`
to this call continued immediately. Remove `await` to keep that timing.

You can also wait for a condition. Blit checks it again on subsequent
scheduler ticks. If the condition calls a function, write the comparison
explicitly, as in `await (ready() == true)`.

Without a window, Blit uses a monotonic clock and aims for 60 ticks per
second. The `--virtual-time` option advances time under the same rules
without sleeping. An uncaught error in a coroutine cancels the other
pending work and runs its deferred cleanup.

### Signals

```blit
signal damaged(amount : number)

fn show_damage(value : number)
    print("Damage: {value}")
end

damaged.connect(show_damage)
damaged.emit(10)
damaged.disconnect(show_damage)
```

Imagine an enemy emits damage and two systems respond. The listeners
receive the values in the order declared by the signal, even if the
emitter uses named arguments. Managed values are borrowed. Listeners run
in registration order. Disconnecting one can cancel its turn during the
current emission. A listener connected during that emission waits for a
later one.

A connection belongs to the host or scene that called `connect`.
Connecting the same callable again in that context has no effect.
Disconnect it from that same context. When a listener is bound to another
scene, both scenes must be active for it to receive an event, and removing
either one ends the connection. The signal keeps the callable available.
A captured resource still depends on its own owner.

Use `await damaged` when a coroutine only needs to know that an event
happened. It resumes with no result. To use the amount, handle it in a
listener. Destroying a signal while a coroutine is waiting raises a
runtime error in that coroutine.

A module declaration lives until shutdown. Give a local signal an owner
or free it when finished. Each named dictionary instance gets a separate
signal for a signal field, which makes it possible for two doors to have
different listeners. Freeing the owning instance disconnects its signal
and invalidates it. A deep copy gets an independent signal with the
same signature and an empty listener list.

## Imports and exports

Use `export` to make a declaration available to other files. Use `import` to
load a module and access its exports by name. Both belong at the top level
of a file, outside functions and control flow.

### Export a function and values

Create `score.bl`. Put `export` directly before each declaration you want
other files to use. Declarations are private by default.

```blit score.bl
export const coin_value := 10
export multiplier := 1
total := 0

export fn collect(coins : int) -> int
    total += coins * coin_value * multiplier
    return total
end
```

- `export const` lets other files read `coin_value`. They cannot reassign it.
- `export multiplier := 1` creates a variable that other files can read and change.
- `export fn` lets other files call `collect`. The function can update `total`
  even though that variable is private to `score.bl`.

### Use the exports

Save `main.bl` beside `score.bl`. The alias `points` is the name this file
uses for the module. Write `points.member` to access an export.

```blit main.bl
import "./score" as points

print(points.coin_value)
print(points.collect(2))
points.multiplier = 2
print(points.collect(1))
```

Run `blit main.bl` from that directory. You should see three lines of output.

```text
10
20
40
```

Each coin starts out worth 10 points. The first two coins bring the total
to 20. Doubling the multiplier makes the next coin worth 20 more, so the
same module now holds 40 points.

### Private names and constants

- Reading `points.total` gives `BL3001` because `total` is private. Use the
  value returned by `points.collect` to display the new score.
- Assigning `points.coin_value = 20` gives `BL2002` because `coin_value`
  is a constant. Change `points.multiplier` to adjust the reward during play.

### Import an enum type

Save the exported type in `ores.bl`. Use the module alias to refer to it
from another file.

```blit ores.bl
export ore_type := enum {
    Dirt = 43
    Copper = 2
    Gold = - 8
}
```

Save `survey.bl` beside it. Use the type in annotations and
`convert()`, then use its members as dictionary keys.

```blit survey.bl
import "./ores" as ores

fallback : ores.ore_type
selected := convert("Copper", ores.ore_type)
assert(fallback == ores.ore_type.Dirt and selected == ores.ore_type.Copper)

prices : dict[ores.ore_type, int] = {
    ores.ore_type.Dirt := 1
    ores.ore_type.Copper := 4
}
assert(prices[fallback] == 1 and prices[selected] == 4)
free(prices)
```

### Import paths and aliases

Omit `as points` to use the filename as the alias. For example,
`import "./score"` lets you call `score.collect(2)`. The `.bl` suffix is optional.

The following imports assume that `enemy.bl` is beside the importing file
and `world/map.bl` is under the project root.

```blit
import math
import "./enemy"
import "/world/map" as world_map
```

- `import math` selects the standard math module.
- `import "./enemy"` resolves the quoted path relative to the importing file.
- `import "/world/map" as world_map` starts at the project root and gives
  the module the alias `world_map`.

A bare project import looks beside the current file and at the project root.
If those locations contain different matches, use a quoted path to choose one.

The project root defaults to the entry file’s directory. Pass `--root PROJECT`
for entry files in subdirectories. Blit resolves canonical paths and runs
each dependency once, even when imported under different aliases. It rejects
import cycles and imports outside the project root.
