# Migrating from Blit 0.1.0

## Source and package compatibility

`switch` and `case` are reserved words. Rename any identifiers using those
names in existing scripts. Use an explicit alias for a file with a reserved
word as its base name, for example `import "./case.bl" as cases`. Rebuild
compiled programs, games and expansion packs with the 0.2.0 compiler and player
to use compiled image format 3, which preserves enum names for source-free
execution.

## Typed defaults

Typed bindings can now omit an initializer. A binding of a named dictionary
type constructs a new instance with the same defaults as calling its
constructor with no field overrides. Existing explicit initializers keep
their behavior. [Typed defaults](language.md#typed-defaults)

## Lifecycle and shutdown

Imported modules can export functions named `enter`, `fixed_update`, `update`,
`draw` and `exit` with arbitrary signatures. The language server checks these
declarations as ordinary module functions. Use `blit --check` on the game
entry to validate its callback signatures.

Leak warnings are emitted on normal shutdown. If a game aborts or the debugger
terminates it, defers still unwind and a fatal error retains its location and
stack trace. Fix leaks detected during normal exits and by `blit test`.

## Window requests

`window.set_monitor`, `window.set_icon`, `window.set_fullscreen`,
`window.set_borderless` and `window.set_vsync` now return `bool`. Calls that
discard the result still work. Replace any error handling for an unavailable
operation with a check for `false`.

```blit
import window

fn enter()
    window.create(960, 540)
    if not window.set_monitor(0) then
        print("Keeping the current display")
    end
end
```

Native Wayland rejects positioning requests for ordinary windows. To use
an X11 or XWayland session for positioning, set `SDL_VIDEO_DRIVER=x11` before
starting the game. [Window reference](library.md#window-and-drawing-surface)
