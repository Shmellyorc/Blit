# Blit language reference

## Entry lifecycle

Blit initializes imported modules in dependency order. For each module it
runs the statements outside functions, followed by a zero-argument `enter()`
returning `void`, if defined. Next it runs the entry file's top-level
statements, then calls the entry file's `enter()`, if defined. Modules first
imported by a scene initialize when that dependency is needed, and retain
their state across scene removals and additions.

This order matters for game assets. Suppose `enter()` loads your sprite
sheet. An imported file that builds an animation at the top of the file
will try to read that sheet too early. Put that work in a function and
call it once the sheet has loaded.

Imported files can export ordinary functions called `fixed_update`, `update`
and `draw`, with their own parameters and result types. Functions named
`enter` or `exit` with other signatures are ordinary functions too. Call
these through the import name, as in `player.update(actor, dt)`. Each scene
runs its own callbacks with its own state. You can import `draw` and still write
`fn draw()` in the entry file. The name `draw.clear` uses the import.

If a window is open after startup, defining any of the three frame callbacks
starts the game loop. Each frame, Blit checks for events, runs timers and
resumes waiting coroutines. Then it calls whichever functions you defined
in this order.

1. `fixed_update(dt)` runs once per fixed step. Each step covers 1/60 of a
   second on the scaled game clock. A frame can have no steps or up to
   eight if the game needs to catch up.
2. `update(dt)` runs once. Use `dt` for the scaled seconds since the last
   frame, or `time.unscaled_delta()` for elapsed time without scaling.
3. `draw()` runs once. Blit then presents the frame.

Entry callbacks return `void`. You can use `await` in `enter()` and start
independent coroutines from frame callbacks. During the automatic loop,
`await time.frame()` resumes on the next frame before the update.

Closing the window or calling `system.exit` ends the loop. Blit runs
deferred cleanup for pending coroutines before it calls your optional
`exit()` function. Keep `exit()` synchronous. A fatal error or forced
debugger stop still runs deferred cleanup but skips entry and scene exit
callbacks.

After scenes and the entry finish cleanup, imported modules' zero-argument
`exit()` functions returning `void` run in reverse initialization order.
This happens before runtime services shut down and before memory diagnostics.
Only initialized modules participate. A failed module `enter()` invokes its
`exit()` for partial cleanup. Module callbacks are synchronous. Use ordinary
functions for asynchronous loading or developer-controlled operations. Prior
explicit calls to a completed module `enter()` or `exit()` have no effect.
An explicit module `exit()` ends its lifecycle early, so leave shared resource
cleanup to automatic shutdown to keep dependents safe.

To run your own loop, leave out the frame callbacks and call `window.poll()`
and `window.present()` yourself. With no window open after startup, Blit
finishes pending coroutines and exits. When you run `blit test`, Blit runs
the registered tests with window creation disabled.

Texture fonts detect their glyph cells when the font loads. An image or
`.texturefont` loaded during initialization can be reused by later draw callbacks.
Each cell is an independently enclosed rectangle, so the sheet can place
tall glyphs alongside stacked short glyphs. The [font reference](library.md#fonts-and-text)
describes the separator, character order and valid padding.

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
player_data := dict { position : vec2 }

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
export player := dict { health : int = 100 }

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

Call a receiver method through an instance and supply the arguments after
the receiver. The method borrows that dictionary for the call. Mutations
update the original instance, including when it is stored in a packed array,
and the owner remains responsible for releasing it. Deferred calls and
coroutines require the receiver to remain live until their work finishes.

Export both the named dictionary and its public methods to make them
available to another module. The defining module can call its private
methods. Calls through a dynamic value enforce the same visibility.

When a mixed collection yields an `any` value, a call resolves the method
using the instance's actual named dictionary type. Each type can implement
the same method names with its own behavior. A missing method or wrong
argument raises a compile-time diagnostic for a known receiver and a runtime
diagnostic for a dynamic receiver. Dictionary key operations such as
`contains` inspect the stored fields. Give a receiver method a name
distinct from the record's fields.

`using` inserts fields into the named dictionary. Declare its methods
separately. The Beacon Crossing example in `examples/grid_entities` uses
one registry and dispatches `unit.update(delta)` and `unit.draw()` for
players, walkers, guards and signs.

Zero-argument receiver methods named `enter()` and `exit()` returning `void`
are instance lifecycle callbacks. Direct construction enters when the named
dictionary's fields are initialized. In a function returning a collection,
Blit waits for construction to finish, including assignments and deferred
work before return. This covers ordinary functions, named factories, nested
factory calls and an owned instance returned as part of a collection.
Publishing the owning value into a longer-lived binding or collection also
completes construction. Finish initializing an instance before publishing it.

```blit
food := dict { ready : bool = false }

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

Freeing a record calls its `exit()` before releasing the record and its owned
resources. Freeing or clearing an owning collection runs cleanup for its
owned instances, including nested collections. All callbacks in that released
tree can still access its owned resources during cleanup. Removing or moving
an owned instance preserves its lifecycle. Borrows never acquire a lifecycle
of their own. A copied named dictionary has a new lifecycle, while a shallow
copy's borrowed children keep their existing lifetimes.

Callbacks run synchronously. A lifecycle callback cannot await, launch a
suspending function, recursively destroy its own instance or reenter its
lifecycle. It may disconnect signals, clear borrowed or scalar fields on its
own receiver and perform ordinary synchronous work. The released tree's owned
resources remain attached throughout cleanup.
An instance freed before construction completes has no exit callback. If
`enter()` fails, `exit()` can undo partial work, and the original error is
preserved. An error in cleanup still lets the runtime release the owned tree.
Legacy explicit calls are permitted once per stage. An explicit `enter()` on
an already entered instance or `exit()` on an already exited instance does
nothing. Calling `enter()` after `exit()` or `exit()` before construction
completes is an error. Automatic lifecycle handling never schedules receiver
`update()` or `draw()`; call those methods in your game's own update and draw
loops. A bound receiver method, such as `food_item.on_move`, can be connected
to a signal. Disconnect it in `exit()` if the signal outlives the instance.

### Strings

Double-quoted strings are immutable and managed automatically. Write an expression in braces to interpolate its value. Expressions and calls run from left to right. Interpolated strings can contain calls with string arguments or other interpolations. Escape literal braces, quotes and backslashes with a backslash. The `\n`, `\r`, and `\t` escapes insert newline, carriage return and tab.

```blit
name := "森"
print("Player: {name}")
print("First character: {name[0]}")
```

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

```blit
numbers := [1, 2, 3]
names : array[string] = []
grid : array[array[number]] = [[1, 2], [3, 4]]
pixels := array[byte](32)
pixels[0] = 255
add(names, "Blit")
free(numbers)
free(names)
free(grid)
free(pixels)
```

The first item in an array is at index 0. Use `add` to grow it and `remove`
to take an item out.

Blit looks at the items in an array literal to work out the element type.
An empty array or a mix of unrelated types gives you `array[any]`.
If a variable, parameter or return type specifies the element type, Blit
uses that type instead. New items and replacements must match it.

For a block of numbers, `array[byte](length)`, `array[short](length)`,
`array[int](length)` and `array[float](length)` give you packed arrays
filled with zeroes.

`add(items, value, index = i)` inserts before index `i` and shifts the existing
elements. An index equal to the length appends. During iteration, additions
before the next position are skipped and additions inside the unvisited range
are visited. Appending is outside the current iteration.

`items.reverse()` reverses the array in place. `items.contains(value)` uses
ordinary equality. `items.slice(start, length)` returns an owned array of the
same type with borrowed references to any managed entries. Both arguments
must be nonnegative exact integers. The end may reach the array length.
`items.resize(size)` releases removed entries and grows arrays using their
element defaults. Use `add` to supply explicit values for named dictionaries,
enums, and other elements that require initialization.

`items.sort()` stably orders numbers or strings in place. Strings sort by
Unicode code-point order. To sort other values, pass a synchronous comparator
that returns `true` when its first argument strictly precedes its second.
The comparator must define a consistent strict order. Changes to external data
used for comparisons can affect that order. During comparison, the array and
its owned values are protected from mutation. If comparison fails, the array
keeps its original order.

When you own an array, call `free()` when you finish with it. If you add
a newly created array to another array, the outer array normally takes
care of it. Clearing or freeing the outer array also frees the children
it owns.

Only an owning reference can transfer ownership to a collection. A borrowed
reference stays borrowed, even when no collection currently owns the resource.
Only one collection can own a child. If another collection already owns it or
taking it would create a cycle, the new entry borrows it instead.
Use `add` with `adopt = false`, or pass `false` as the third argument,
to borrow deliberately. Clearing the array leaves borrowed children alive.

If you remove an owned child, you now need to free it or give it to
another owner. Removing a borrowed child leaves that job with its owner.
Reading by index, assigning an array to a second name or passing it as
an ordinary argument also gives you a borrowed reference. A function
can give you ownership of an array it creates or detaches.

An ordinary function parameter always borrows its argument. Returning the
parameter directly or putting it in a returned dictionary preserves that
borrow. Keep the owner accessible at the call site, particularly for a new
allocation. Passing an anonymous owning allocation to a borrowed parameter
can leave you with no owner to free; BL5002 identifies the allocation and
the borrowed argument. Construct owned children inside a factory or attach
them to the returned collection at the owning call site.

Reassigning a variable that owns an array frees the previous array. Blit
rejects a replacement that depends on something it would free. You’ll
also get an error if you free a borrowed value or use a value after
its owner has freed it.

On an uncaught error, Blit cleans up abandoned local allocations in the
functions it leaves. At shutdown, warnings point to the source lines
where any remaining top-level allocations were made.

Some built-in functions accept temporary arrays or dictionaries, such as
`count([1, 2, 3])` and `animation.add(hero, "walk", [0, 1])`. Blit releases
these caller-owned temporaries after the call reads their contents. The
library reference identifies the supported parameters. For these calls,
a collection held by an owning binding or borrowed from another owner
keeps its original lifetime. Array and dictionary `contains` also release
a temporary receiver. Dictionary `keys` can do this when none of the
returned keys depend on that receiver. Keep an
owner alive when using operations that can return borrowed children,
such as `get`, array `slice` and dictionary `values`. A loop can keep these
owners alive for you when the lookup is part of its source expression.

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

For supported synchronous inputs such as polygon vertices, palette
colors and light blockers, Blit keeps the parent array or dictionary
alive through the call. It then releases the temporary and the values it
owns. This works with nested indices, field lookups and aliases of the
same built-in. Named owners and borrowed inputs keep their lifetimes.
For transfers that accept several data formats, this cleanup applies only
to packed bytes.

Keep a named parent when reusing a child, passing it to a function you
write, deferring the call or using a lookup helper that may return a
borrow. Keep that parent alive until the last use of the child and free
the parent once. Storing an indexed child alone does not transfer ownership.

When a built-in returns a fresh byte array and you discard the result as
a statement, Blit releases those bytes. This also applies through a function
alias, `await` or `defer`. The call still runs and can fail. BL2004 warns
about known calls whose output goes unused. Stream reads can intentionally
skip data, so they stay silent. See [Binary primitives](library.md#binary-primitives)
for the covered operations. Keep the normal ownership rules for results
you use and for functions you write.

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
ore_type := enum { Dirt = 43 Copper = 2 Gold = -8 }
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

Export a type with `export enemy_state := enum { ... }`. When it is imported, use its qualified type name in annotations and its qualified member name in expressions.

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
route := enum { Coast Hills Summit }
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
ore_type := enum { Dirt = 43 Copper = 2 Gold = -8 Stone = 0 }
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
| `+`, `-` | Addition, subtraction |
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

Blit evaluates the written arguments in call order, then evaluates each
omitted default once in parameter order before running the body. Supplying
an argument skips its default entirely. A default can use earlier parameters
and names from the function's declaration scope. A self-reference or a
reference to a later parameter is an error. Defaults follow the same type
and numeric conversion rules as supplied arguments. A missing required
argument, an unknown argument name, a duplicate argument, or a value of
the wrong type is an error.

Source-free builds keep defaults in the compiled program. The VM evaluates
omitted defaults before the function body runs. MIR and generated C can
execute eligible bodies with either supplied or omitted arguments. If the
body falls back to bytecode, the defaults are not evaluated again.

The same rules apply across modules, through function values, and to
receiver methods. A receiver is bound before defaults are evaluated, so a
default can read its fields.

```blit
export player_data := dict { health : number }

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
    return {values := values, read := read}
end

reader := build_reader()
print(reader.read(), reader.read(index = 1))
free(reader)
```

### Loops

```blit
for i in 5 then print(i) end               // 0, 1, 2, 3, 4
for i in 2..10 step 2 then print(i) end     // 2, 4, 6, 8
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

A signal accepts typed positional or named arguments. Listeners receive arguments in the declaration’s parameter order, and managed arguments are borrowed. Connections are kept in registration order. Disconnecting a listener prevents its pending invocation in a dispatch. A listener connected during dispatch participates in a later emission.

Connections are scoped to the host or the scene that calls `connect`. Repeating
`connect` with the same callable in that context has no effect. Use `disconnect`
in that same context. If a listener is bound to another scene, both scenes must
be active for the connection to receive an emission. Removing either scene
disconnects it. The connection keeps the callback alive.
Captured allocations retain their original owners and are checked when used.

`await damaged` resumes after an emission and yields no value. If an awaited signal is destroyed, the coroutine receives a runtime error. Module declarations are released at shutdown. Local signals follow explicit allocation ownership, so free a local signal or give it an owner. Declaring a signal as a named dictionary field creates an independent signal for each dictionary instance. Freeing the owner disconnects listeners and invalidates the signal. Deep copies create independent signals with the same signatures and empty listener lists.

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
export ore_type := enum { Dirt = 43 Copper = 2 Gold = -8 }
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
