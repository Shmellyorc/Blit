# Migrating Blit projects

## Moving from Blit 0.3.1 to 0.4.0

Keep the stable 0.3.1 SDK alongside the 0.4.0 development SDK. Point your
[editor](editors.md) and terminal at the same development SDK. Run
`blit --check main.bl` on your entry file before rebuilding the game.

### Check enum lists

If your game catches a failed write to a list from `names()` or `values()`,
check whether the compiler now reports `BL2001` before the game starts.
Blit and BlitLS infer `array[string]` for names and an array of the specific
enum for values. An empty list assigned back to the same variable keeps
that element type. An explicit `array` declaration keeps the previous
generic behavior. Free each list when you finish with it.
[Types and numbers](language.md#types-and-numbers)

### Pass data to the next scene

You can now give `scene.add`, `scene.replace` and `xpack.add_scene` a
`data` argument. The new scene receives a snapshot. If you store a bound
method in the data, it still calls the original receiver. To change the
copy, call the method on the copied dictionary inside the scene.
[Layered scenes](library.md#layered-scenes)

### Compare a saved frame

Check a scene with distant lights and narrow gaps between shadows.
Lighting now uses local coordinates to preserve the gaps as the camera
moves. Check bottom-aligned texture fonts with fractional line spacing
too. A line can move by a pixel. In imported dialogue, U+001C, U+001D,
U+001E and U+0085 each start a new line and take one reveal step.
[Texture mapping](library.md#texture-mapping) · [Fonts and text](library.md#fonts-and-text)

When you pass a fresh anonymous image straight to `image.copy` or
`image.with_alpha`, Blit releases the temporary input after the call.
Keep freeing named inputs and the returned images yourself.
[CPU images](library.md#cpu-images)

### Rebuild the player and game together

The 0.4.0 player reads compiled image formats 3 through 7. A known
`scene.replace` or `xpack.add_scene` call with `data` needs format 7.
Omitting the argument keeps the previous format. Certain deferred or
awaited calls also need a player that can keep temporary startup data
alive. Older players reject these marked images with `BL4002`. If the
compiler cannot identify a call through a function parameter, the older
player may reject it only when the call runs.
[Compiled programs](publishing.md#compiled-programs)

### Try the new tools in a level

- For a day and night cycle, animate a [tween value](library.md#tween-timelines)
  and use it to change the [color grade and glow](library.md#image-effects).
  Add [lightmaps and ripples](library.md#texture-mapping) to a separate layer.
- When a door opens, update the [tilemap](library.md#tilemaps) and check
  the new [route](library.md#pathfinding). Use a [shape cast](library.md#rigid-body-physics)
  to check whether the player fits.
- [Consume a button press](library.md#input) when a menu opens so it
  does not also select an item. Use [camera bounds](library.md#cameras)
  to keep the view inside the level when play resumes.
- Test a return trip with [asset preloading](library.md#resource-inspection)
  and [positioned audio](library.md#audio-playback). Check a known save with
  [binary decoding](library.md#binary-primitives) before you
  [replace a file](library.md#files-and-streams).

## Upgrading from Blit 0.2.1

This section records the move from 0.2.1 to 0.3.0. If your project is
already on 0.3.1, start with the 0.4.0 migration notes above.

Keep a copy of the complete old SDK, your project and a known-good save.
Extract the new SDK into a separate directory and select its `bin` directory
on your PATH. Confirm the installed version in `share/blit/sdk-version.txt` and
install the matching editor extension. Check the project entry,
run the game and rebuild any distributed games or expansion packs using the
new tools.

```sh
blit --help
blit --check main.bl
blit main.bl
blit build
```

Use the same compiler and player for a package. Blit 0.3.0 reads compiled
image formats 3 through 6. Programs declaring default function parameters
use format 6. Programs using named dictionary receiver methods without
defaults use format 5. Rebuild from source when changing SDK versions and
ship the entire new package. [Compiled programs](publishing.md#compiled-programs)

### Project manifests and separate packages

Use `blit migrate` in a project that still uses `publish.json`. The `blit new`
and `blit init` starters generate `blit.project` with separate, compressed,
unencrypted packaging. Existing manifests keep their settings. Rebuild games
with this SDK to pick up the native runtime dependency correction. Ship the
entire build output, including any `.blpk`, runtime libraries, notices and
native module alongside the launcher or app bundle.
[Project manifests](project.md) · [Publishing](publishing.md)

Launch the Texture Font Editor with `fontedit`.

### Canvases and filtering

New canvases use the window's drawable density while retaining their declared
drawing coordinates. If a pass needs an exact pixel grid or its exported
image must have particular dimensions, create a fixed-resolution canvas.

```blit
import canvas
import window

low_resolution := canvas.create(320, 180, canvas.resolution.FIXED,
    filter = window.filter.NEAREST)
free(low_resolution)
```

Set sampling on the destination window or canvas. Remove `linear` arguments
from `draw.blit` and `blit` calls. `blit.displace` still accepts
`map_linear` for its displacement map. `canvas.to_image` returns the
backing raster and `canvas.size` returns the logical dimensions. Use
`canvas.pixel_size` to query the backing dimensions before readback.
Recompile programs containing the earlier canvas or rendering signatures.
[Canvas reference](library.md#canvases)

`draw.blit` accepts a destination rectangle wherever a position was used.
The rectangle sizes the selected region before any explicit scale. Keep
using a position for the source's natural size. A camera with map bounds
now smooths toward the nearest permitted focus, so the view slows as it
approaches an edge. Use `camera.bounds` for the authored map limit and
`camera.visible_bounds` for the visible world rectangle.
When the position and size are already vectors, use `rect(position, size)`.
The four-number form `rect(x, y, width, height)` remains available.

### Maps and ownership

Existing LDtk and Tiled map assets work with the imported layer names. The
three-argument `tilemap.register_entity(registry, identifier, factory)` still
calls factories with the entity. Use its optional fourth argument to pass an
array of additional values. The registry snapshots the array, preserves
borrows and owns temporary argument arrays. Images,
sounds and fonts may keep an unused backing in the bounded asset cache after
the last owner is released. Keep calling `free` according to ownership.
[Entity factories](library.md#entity-factories)

### Browser publishing

Use `web-wasm32` for broad compatibility and `web-wasm64` where WebAssembly
Memory64 is available. The SDK includes precompiled players with `low`,
`normal`, `high` and `maximum` growth ceilings. The normal mode is the default.
Test the chosen memory mode on the browsers and devices you support. WebGPU
is tried first, then WebGL 2 automatically. Serve the complete output over
HTTPS or localhost and replay input, resizing and saving.

```sh
blit build --target web-wasm32
blit build --target web-wasm64
```

[Browser publishing and memory modes](publishing.md#browser)

### Projects from Blit 0.1.0

The following migration notes also apply when upgrading from earlier SDKs.

## Source and package compatibility

`switch` and `case` are reserved words. Rename any identifiers using those
names in existing scripts. Use an explicit alias for a file with a reserved
word as its base name, for example `import "./case.bl" as cases`. Rebuild
compiled programs, games and expansion packs with matching compiler and
player versions. Blit 0.3.0 reads compiled image formats 3 through 6. Use the matching SDK
player for packages built with computed dictionary keys or named dictionary
receiver methods.

## Typed defaults

Typed bindings can now omit an initializer. A binding of a named dictionary
type constructs a new instance with the same defaults as calling its
constructor with no field overrides. Enum-typed bindings and fields use the
first declared member by default. An empty enum has no default member.
Existing explicit initializers keep their behavior. [Typed defaults](language.md#typed-defaults)

Pass an enum type directly to `convert(value, enum_type)` to turn an exact
member name or declared numeric value into a typed enum member. The string
targets used for scalar conversions are still supported. [Enums](language.md#enums)

## Lifecycle and shutdown

Imported modules can export ordinary `fixed_update`, `update` and `draw`
functions with arbitrary signatures. A zero-argument `enter()` or `exit()`
returning `void` is now automatic for an imported module. Rename a function
with that signature if it was intended as a manually scheduled operation.
Remove explicit module initialization or shutdown calls, and release shared
resources in `exit()`. Module cleanup follows reverse dependency order.

Named dictionary instances now run zero-argument, void receiver `enter()` and
`exit()` automatically. In existing factories, finish setting fields before
the instance is returned or given to a longer-lived owner. Remove repeated
manual `item.enter()` and `item.exit()` calls. Keep `free(item)` and
`free(entities)` as usual. Removing an entity from a collection still transfers
ownership of an owned entry; moving one keeps it alive.

Only an owning reference can transfer an allocation to a dictionary or array.
Before this change, a dictionary created inside a helper could adopt a
borrowed parameter when it referenced a resource without a collection owner.
That resource now stays with the caller. For a helper such as `wrap(value)`
that returns `{child := value}`, keep `value` alive while using the wrapper
and free both owning allocations. For an owning wrapper, build it at the
call site or let the factory create the child itself.

```blit
fn describe(value : array) -> dict
    return { size := count(value), child := value }
end

values := [1, 2, 3]
description := describe(values)
free(description)
assert(values[0] == 1)

owner := { child := values }
detached := remove(owner, "child")
free(owner)
free(detached)
```

Avoid calling `describe([1, 2, 3])` directly. The function borrows the
anonymous allocation, and a BL5002 warning identifies the lost owner. To
return an owning child, create it within the function and return its owning
dictionary. To transfer through a helper using existing collection operations,
pass an owned carrier collection by borrow and use `remove` on
that carrier to detach the owner inside the helper. The caller frees the
empty carrier.

Leak warnings are emitted on normal shutdown. If a game aborts or the debugger
terminates it, defers still unwind and a fatal error retains its location and
stack trace. Fix leaks detected during normal exits and by `blit test`.

Scene-launched coroutines pause with their scenes and unwind when a launching
or active caller scene is removed. Signal connections belong to the host or
scene that registered them. Call `disconnect` from that context. A cross-scene
listener also disconnects when its bound scene is removed.

## Native execution

Keep running and publishing existing projects with `blit` and `blit build`.
Blit automatically chooses execution for the installed runtime and target.
There are no syntax or ownership changes for native execution. Distribute
the entire build output, including the native module when present. Use
`--no-jit` when running a script or `--backend vm` when publishing to select
the interpreter explicitly.
[Execution backends](compiler.md#execution-backends), [publishing](publishing.md#build-a-game)

## Window requests

`window.set_monitor`, `window.set_icon`, `window.set_fullscreen`,
`window.set_borderless` and `window.set_vsync` now return `bool`. Calls that
discard the result still work. Replace any error handling for an unavailable
operation with a check for `false`.

`window.monitor()` and `window.set_monitor(id)` use connected display IDs
from `monitor.list()` or `monitor.primary()`. Replace zero-based indices,
including `window.set_monitor(0)` for the first display. Read a new ID
at startup because display IDs are scoped to each run.

```blit
import monitor
import window

fn enter()
    window.create(960, 540)
    primary := monitor.primary()
    if primary != nil and not window.set_monitor(primary) then
        print("Keeping the current display")
    end
end
```

Native Wayland rejects positioning requests for ordinary windows. To use
an X11 or XWayland session for positioning, set `SDL_VIDEO_DRIVER=x11` before
starting the game. [Window reference](library.md#window-and-drawing-surface)

## Graphics enum options

Pass a `window.scale` enum to `window.create` and `window.set_viewport`.
For example, replace `mode = "pixel_perfect"` with
`scale = window.scale.PIXEL_PERFECT`.

When changing the viewport scale, pass `filter = window.filter.NEAREST`
or `filter = window.filter.LINEAR` if the game also needs to change
sampling. An omitted filter in `window.set_viewport` keeps the current
setting. The initial defaults in `window.create` follow the selected scale.

Pass an `image.format` enum to `image.encode`, for example
`image.encode(texture, image.format.PNG)`. `image.save` continues to select
the codec from the filename extension.

Use `blit.blend_mode` for drawing and particle blending, for example
`blit.blend(blit.blend_mode.ADD)` or
`particles.style(emitter, blend = blit.blend_mode.ADD)`. Pass a
`blit.mask_mode` value to `blit.push_mask`.

Compare the result of `locale.direction()` to `font.direction.LTR` or
`font.direction.RTL`. Catalog JSON accepts the existing lowercase
direction strings.

## Text bounds and alignment

Supply a `vec2` or `rect` as the second argument of `draw.text` and
`font.measure`. If a named draw call used `position`, rename it to
`bounds`. Add `vec2(0, 0)` to existing measure calls that need a single
unwrapped line. Move the old wrapping width into the rectangle width.
Use the height you have available for the text, or zero to wrap from a
top-aligned origin.

For the former horizontal-only left, center and right options, use
`font.align.TOP_LEFT`, `font.align.TOP_CENTER` and `font.align.TOP_RIGHT`.
For example, this centers a title horizontally across 320 pixels while
keeping its top at y = 12.

```blit
import canvas
import draw
import font

surface := canvas.create(320, 64)
draw.target(surface)
draw.text("Title", rect(0, 12, 320, 0), align = font.align.TOP_CENTER)
free(surface)
```

Measurement now reports the text block width and full height. Keep the
desired area width separately when sizing backgrounds.

## Audio enum options

Pass an `audio.filter` value to `audio.bus_filter`, for example
`audio.bus_filter("Master", audio.filter.LOWPASS, 500)`. A listener connected
to `audio.finished(voice)` now takes an `audio.finish_reason` value. Update
listener annotations and compare the argument to `audio.finish_reason.FINISHED`,
`STOPPED` or `ERROR`.

## Input enum options

Compare `input.device()` to `input.device_type.GAMEPAD` or
`input.device_type.KEYBOARD_MOUSE`. Compare the `kind` field in touch
records to an `input.touch_kind` member, such as `input.touch_kind.DOWN`.
Replace cursor strings such as `"crosshair"` with
`input.cursor_shape.CROSSHAIR`. Key, mouse button, gamepad control and
action names are still strings.

Compare the `type` field from `input.gamepad_info` to an
`input.gamepad_type` member such as `input.gamepad_type.XBOXONE`.

## Animation and tween enum options

Replace playback direction strings with `animation.direction` members, for
example `direction = animation.direction.PING_PONG`. Pass an `easing.curve`
member to the `ease` argument on property and callback tweens. Replace
`ease = "in_quad"` with `ease = easing.curve.IN_QUAD`. Direct easing
functions such as `easing.in_quad(amount)` are still available.

Compare `tween.status` and tween completion arguments with `tween.state`
members. For example, a completion listener can accept `reason : tween.state`
and compare it to `tween.state.FINISHED`.

## Map and pathfinding enum options

Pass a `tilemap.projection` value to `tilemap.create`, such as
`tilemap.projection.ISOMETRIC`. Use `tilemap.format.TILED` or
`tilemap.format.LDTK` to select an importer. Omit `format` or use
`tilemap.format.AUTO` for automatic detection. Use a `pathfinding.corners`
member such as `pathfinding.corners.ONE_OPEN` when creating a path grid.

## Particle enum options

Use `particles.shape_type` for emission and `particles.primitive` for
drawing. For example, call `particles.shape(emitter, particles.shape_type.CIRCLE, 8)`
to emit over a circle and `particles.style(emitter, particles.primitive.CIRCLE)`
to draw circles. Pass a `particles.collision_mode` member when overriding
the default collision behavior.

## Scene transition options

Pass enum members to the `style` and `direction` arguments. For example,
`scene.transition(before, after, 0.5, style = scene.transition_type.WIPE, direction = scene.direction.RIGHT)`
wipes between two canvases. The custom `effect` callback has the same signature.

## Localization plural forms

Compare `locale.plural` results to `locale.plural_form` members, for example
`locale.plural(1, "en") == locale.plural_form.ONE`. Catalog JSON continues
to use lowercase keys such as `"one"` and `"other"`.

## Networking options and states

Pass an `http.method` member, such as `http.method.POST`, to `http.start`.
Compare `tcp.status` and `ws.status` to their `tcp.state` and `ws.state`
members. The `kind` field in a WebSocket message uses `ws.message_kind`.
`net.stats` adds a `state` field using `net.state` alongside its existing
`connected` boolean.

## File kinds and seek origins

Use `fs.origin.START`, `CURRENT` or `END` when setting an explicit seek origin.
Compare the `kind` field from `fs.info` and `archive.info` to a member of
`fs.kind`, such as `fs.kind.FILE`.

## Binary byte order

Pass `binary.endian.BIG` or `binary.endian.LITTLE` when selecting an explicit
byte order for a binary read or write. Omit the argument for little-endian.

## Compression and archive formats

Use `compress.format` members with `compress.encode`, `compress.decode`
and `archive.create`. For example, replace `"gzip"` with
`compress.format.GZIP`. `AUTO` applies only to decoding. Archive builders
accept `ZSTD`, `GZIP` and `STORE`.

## Fractal noise

Pass a `noise.kind` member to `noise.fractal`, for example
`kind = noise.kind.SIMPLEX`. Omit `kind` to use Perlin noise.
