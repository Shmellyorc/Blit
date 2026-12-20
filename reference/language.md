# Blit language reference

## Entry lifecycle

After dependencies and entry top-level statements, Blit calls the entry module's
`enter()` if declared. Ordinary imports complete their top-level statements.
They may declare and export functions named `enter`, `fixed_update`, `update`,
`draw` and `exit` with ordinary function signatures. Call these functions with
the import alias, for example `player.update(actor, dt)`. Each scene uses the
callbacks declared by its scene module and runs them with its instance state.
An entry that imports `draw` can also declare `fn draw()`. A qualified name such
as `draw.clear` uses the import.

If a window is open after startup and the entry declares any of
`fixed_update(dt)`, `update(dt)` or `draw()`, Blit polls events, services timers
and pending coroutines, runs zero or more fixed updates, runs one update and one
draw, and presents the frame. Each named callback is optional. The fixed step
is 1/60 of a scaled second. A frame catches up with at most eight fixed steps.
The update receives scaled elapsed seconds since the previous frame. The
unscaled frame time is available through `time.unscaled_delta()`.

Each callback returns void. Entry `enter()` may await. Per-frame callbacks can
launch independent coroutines. A coroutine awaiting `time.frame()` during the
automatic loop resumes in the next frame's scheduler pass, before update.
Closing the window or calling `system.exit` ends the automatic loop. Pending
coroutines unwind and execute their defers before the optional synchronous
`exit()` callback runs. Fatal failures and forced debugger termination unwind
defers and skip the entry and scene exit callbacks.

For a manual loop, omit the per-frame callbacks and drive `window.poll()` and
`window.present()` yourself. If startup leaves no window open, Blit completes
pending headless coroutines and exits. `blit test` runs the registered test
callbacks and keeps window creation disabled.

This reference covers implemented Blit syntax, types, control flow and memory behavior.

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

Run a `.bl` file with `blit path/to/file.bl`. An entry file executes its top-level statements in order after its dependencies. A function declaration makes its name available throughout the file. Variable initializers execute in their written order, and using a variable before initialization is an error.

Spaces, tabs and line breaks are interchangeable between tokens. `//` starts a comment through the end of a line. Identifiers begin with an ASCII letter or underscore, followed by ASCII letters, digits or underscores. Prefer lowercase snake_case. Files use UTF-8.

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
a public method. Give the method an explicit result type, such as `void`,
and choose a receiver name as you would for an ordinary function parameter.
To update older source, move each receiver group before `fn` when you
next rebuild the game. Existing compiled games still run.

```blit
export player := dict { health : int = 100 }

(unit : player) fn apply_damage(amount : int) -> void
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

### Game values

`vec2(x, y)` has writable `x` and `y` coordinates. Add or subtract two vectors, negate a vector, multiply it by a scalar on either side, or divide it by a scalar. Vector methods are `length()`, `normalized()`, `angle()`, `dot(other)`, and `rotated(angle)`. Angles use degrees. The zero vector normalizes to itself and has angle zero.

`rect(x, y, width, height)` has writable components and `position` and `size` vector views. Dimensions must be nonnegative. `color(r, g, b, a)` accepts integer channels in `0..255`, with an optional alpha defaulting to 255. `#rrggbb` and `#rrggbbaa` are equivalent hexadecimal literals. The channels `r`, `g`, `b`, and `a` are writable.

`ninepatch(source, borders, mode, edges, center)` stores geometry and fill settings inline. The source and border rectangles use unsigned whole pixels in `0..65535`. The source must be nonempty, and the used borders must fit its dimensions. Pass patches by value, store them in collections, and compare or update their five fields without managing an image handle. A default-initialized patch has a one-pixel source at the origin and zero borders.

| Value | Methods |
| --- | --- |
| `vec2` | `length_squared()`, `distance(other)`, `distance_squared(other)`, `direction_to(other)`, `angle_to(other)`, `lerp(target, amount)`, `move_toward(target, delta)`, `cross(other)`, `reflect(normal)` |
| `rect` | `center()`, `contains(point)`, `intersects(other)`, `intersection(other)`, `merge(other)`, `grow(amount)` |
| `color` | `lerp(target, amount)`, `to_hsv()`, `lighten(amount)`, `darken(amount)` |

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

Arrays use zero-based indexing. Their lengths grow with `add` and shrink with `remove`. A literal without a specific element type infers the common type of its elements. Empty or mixed literals infer `array[any]`. A literal in a typed binding, argument or return context uses the expected element type. Assigning or adding elements must satisfy the array’s element type. `array[byte](length)`, `array[short](length)`, `array[int](length)` and `array[float](length)` allocate zero-initialized packed numeric arrays.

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

Named owning arrays require explicit `free`. Inserting an unowned array normally transfers ownership to the receiving array. Existing owners and cycle prevention can make an entry borrow instead. Pass `adopt = false` or a third positional `false` to `add` to insert an explicit borrow. An array can have one collection owner. Freeing or clearing a collection destroys its owned children and releases its borrowed entries.

Removing an owned entry returns responsibility for the detached array. Removing a borrow leaves the original owner responsible. Access by index, aliases made from another binding, and ordinary function parameters yield borrows. A function can return responsibility for an array it allocated or detached. An owning binding releases its previous array on reassignment. A replacement that depends on an array it would destroy raises an error. Uncaught errors release abandoned frame-local roots. Remaining root allocations produce source-located warnings at shutdown. Stale references and attempts to free borrowed references raise errors.

Some built-in functions accept temporary arrays or dictionaries, such as
`count([1, 2, 3])` and `animation.add(hero, "walk", [0, 1])`. Blit releases
these caller-owned temporaries after the call reads their contents. The
library reference identifies the supported parameters. For these calls,
a collection held by an owning binding or borrowed from another owner
keeps its original lifetime. Array `contains` and dictionary `contains`
and `keys` also release a temporary they are called directly on. Keep an
owner alive when using operations that can return borrowed children,
such as `get`, array `slice` and dictionary `values`.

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

Dictionary literals and bracket notation accept strings, numbers, booleans,
enum values and `nil` as keys. The expression before `:=` supplies the key.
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
even if their names and numbers coincide. When a key is computed at runtime,
an unsupported key or a duplicate raises a runtime error.

Ordinary literal fields retain their declared or inferred value types. A field added later to an ordinary dictionary accepts values of any type. A field explicitly declared as `any` can change type. Dictionary entries use the same allocation ownership rules as array elements. Dictionary loops use insertion order. Two bindings receive the key and value.

Use `data.keys()` or `data.values()` to obtain an owned array in dictionary
order. The values array borrows any managed entries. Use `data.contains(key)`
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
order. Duplicate numeric values remain represented in both arrays. `values()`
contains typed enum members. Use `enum_type.contains(value)` to check a member
name, exact numeric value, or member of that enum. Standard library enum types
provide the same methods.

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

Functions support recursion and can be passed as values. Anonymous functions use `fn(...) ... end`. Local named functions can refer to their own name. Closures share captured bindings, so changes through one closure are visible to the other closures that capture the same binding. Captured collections are borrowed and remain subject to the original allocation’s lifetime. An assignment that would create a cycle among automatically managed closure references raises an error. An untyped parameter accepts any value. An omitted return annotation permits a value or a bare return. Explicit value returns must satisfy the annotated type on every reachable return path. A bare return ends at the next statement boundary. If the next token sequence can be a return expression, it is parsed as that expression.

Positional arguments precede named arguments. Named arguments match parameter names regardless of order. A supplied argument can fill a parameter only once. The source order determines evaluation order for both argument forms.

```blit
for i in 5 then print(i) end               // 0, 1, 2, 3, 4
for i in 2..10 step 2 then print(i) end     // 2, 4, 6, 8
for i in reverse 10 step 2 then print(i) end // 9, 7, 5, 3, 1
for health > 0 then health -= 1 end
for then break end
```

Bounds and step evaluate once in source order. Bounds must be exact signed integers. Ranges include the lower bound and exclude the upper bound. A reversed range starts at the exclusive upper bound minus one, then moves toward the lower bound. Ranges with a lower bound at or above the upper bound are empty. The step must be a positive signed integer. Range bindings are read-only within their loop body. `break` exits the innermost loop, and `continue` advances it.

Use `for value in items then` for array values, or `for index, value in items then` for the current index and value. Iteration bindings are read-only and hold borrowed references. The pass visits entries present when it starts. Removing entries adjusts active iterators, and additions are visible on a subsequent pass. The reported index is the current array position, so removal can cause that index to appear again. Clearing an array ends its current passes. Freeing a collection with an active iterator, including one on an owned descendant, raises an error.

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

Defers run on lexical scope exit in reverse registration order. They run on return, break, continue, uncaught or caught errors, and cancellation. A deferred call evaluates and captures its callable and arguments at registration. A deferred block evaluates its body at cleanup and sees the current bindings. Deferred code cannot suspend. If cleanup raises an error, the remaining cleanup still runs and the first error is propagated.

### Cooperative execution

```blit
import time

fn delayed_score() -> number
    await time.wait(0.1)
    return 10
end

score := await delayed_score()
```

A plain call executes immediately until it returns or first suspends. A suspended plain call continues as a background coroutine. Use an awaited call to retrieve a value from a function that suspends. Trying to use the pending result of a plain call raises an error. Booleans awaited as conditions are reevaluated on subsequent scheduler ticks. Use an explicit comparison for a condition that calls a function, such as `await (ready() == true)`.

The headless scheduler uses a monotonic clock and a nominal 60 Hz frame interval. `--virtual-time` advances the same scheduling rules without sleeping. An uncaught coroutine failure cancels other pending work and runs its defers.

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
