# Migrating to Blit 0.3.0

## Upgrading from Blit 0.2.1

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
image formats 3, 4 and 5. Programs defining named dictionary receiver methods
are written as format 5, which needs a compatible player. Other programs use
format 4. Rebuild from source when changing SDK versions, and ship the entire
new package. [Compiled programs](publishing.md#compiled-programs)

### Maps and ownership

Existing LDtk and Tiled map assets work with the imported layer names. The
three-argument `tilemap.register_entity(registry, identifier, factory)` still
calls factories with the entity. Use its optional fourth argument to pass an
array of additional values. The registry snapshots the array, borrows
resources that already have an owner and owns temporary arguments. Resource
ownership and scene/module initialization rules remain the same. Images,
sounds and fonts may keep an unused backing in the bounded asset cache after
the last owner is released. Keep calling `free` according to ownership.
[Entity factories](library.md#entity-factories)

### Retained UI and authored assets

Existing runtime UI code continues to work. The `.ui` loader accepts formats 1
and 2. The Designer saves format 2 and supports shared `.blitdefs` resources,
public properties, custom signals and reusable components. Keep definitions,
blueprints, themes and their referenced images or fonts together when
publishing. Existing `.refs` lookups continue to work. New scoped `.nodes`,
`.properties` and `.enums` accessors are optional. Instances have independent
property values. Use explicit text size to scale a texture font, or leave the
size unset to use its native pixel dimensions. Check the layout and caption
alignment when reopening older UI files. [BlitUI](blitui.md)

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
player versions. Blit 0.3.0 reads compiled image formats 3, 4 and 5. Use the matching SDK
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

Imported modules can export functions named `enter`, `fixed_update`, `update`,
`draw` and `exit` with arbitrary signatures. The language server checks these
declarations as ordinary module functions. Use `blit --check` on the game
entry to validate its callback signatures.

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

Use `font.align` and `font.direction` in measurement, drawing and UI typography.
For example, `draw.text("Title", vec2(0, 12), wrap = 320, align = font.align.CENTER)`
centers the title in a logical width of 320 pixels. Compare the result of
`locale.direction()` to `font.direction.LTR` or `font.direction.RTL`.
Catalog JSON accepts the existing lowercase direction strings.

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

## UI alignment and themes

Pass `ui.align` members for horizontal and vertical layout. For example,
`ui.style(panel, horizontal = ui.align.STRETCH, vertical = ui.align.CENTER)`
stretches the panel horizontally and centers it vertically. Caption alignment
in `ui.typography` uses `font.align`.

Use `ui.theme_create()` and `ui.set_theme(root, theme)` to share appearance
settings across a UI tree. Existing `ui.theme(node, ...)` calls still set a
subtree palette and can override shared theme colors. Buttons center captions
by default. An explicit `font.align.LEFT` now left-aligns button captions.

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
