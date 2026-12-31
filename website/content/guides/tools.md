## Internal graphics shaders

### Draw with the built-in pipeline

Save this as `main.bl`. The engine supplies the shaders for the gradient.

```blit
import window
import draw
import blit

window.create(320, 180, "Sky")
fn draw()
    sky := rect(0, 0, 320, 180)
    blit.gradient(sky, #1488ff, #ffe9c8)
end
```

### Check before opening the window

The first command validates the script. The second runs it on the selected graphics backend.

```sh
blit --check main.bl
blit main.bl
```

### Verify embedded shaders

Engine contributors can check the header from a source checkout with DXC installed. Substitute the path to your compiler.

```sh
python3 tools/embed_shaders.py --check --dxc /path/to/dxc
```

## Diagnostics

### Choose an error format

Use the first command to read errors in a terminal. Use the second to collect diagnostics for an editor or build log.

```sh
blit --check main.bl
blit --check --diagnostics=json main.bl
```

## Formatting

### Preview a change

Run from the directory containing `main.bl`. The formatter prints its result and leaves the file untouched.

```sh
blitfmt main.bl
```

### Check two files

For the score project from Imports and exports, check both files together. A nonzero exit status flags a formatting problem.

```sh
blitfmt --check main.bl score.bl
```

### Apply and verify

Use `--write` when you want to replace the source with its formatted version.

```sh
blitfmt --write main.bl
blitfmt --check main.bl
```

## Language server

### Configure the executable

In VS Code user settings, point the extension at the SDK executable. This example uses the copy on PATH.

```json
{
    "blit.languageServer.path": "blitls"
}
```

### Insert and navigate snippets

In VS Code or VSCodium, type a snippet prefix and accept it from the suggestions.
Use Tab and Shift+Tab to move between fields. To wrap selected code, select it
and run **Insert Snippet**. You can keep using personal and workspace snippets.

| Prefixes | Snippets |
| --- | --- |
| `for`, `forrev`, `fordict`, `fordictrev`, `forrange`, `forcond` | Collection loops, dictionary loops, numeric ranges, and conditional loops |
| `array`, `arrayval`, `arraytype`, `arraytypeval` | Empty and initialized arrays, with or without an element type |
| `dict`, `dictval`, `dicttype`, `dicttypeval`, `dictdef` | Empty, initialized, typed, and named dictionaries |
| `fn`, `fnexport`, `fnmethod`, `fnmethodexport` | Functions and named dictionary receiver methods |
| `if`, `ifelse`, `switch`, `try`, `defer`, `enum`, `region`, `print` | Control flow, source organization, and console output |
| `enter`, `exit`, `update`, `draw` | Scene callbacks |

`forrev` and `fordictrev` place `reverse` after `in`. The `forrange` snippet
uses `0..10`, which stops before 10. `forcond` expands to a loop beginning
with `for condition then`. Use the gutter at a region's opening line to fold
it.

### Complete a function call

Enable `blit.completion.functionArguments` to insert a call and editable fields
for the required arguments when accepting a function suggestion. Tab moves through
the fields. Signature help shows optional parameters, and named argument
completion can insert their names. Completion preserves a call's existing
arguments. The setting starts off so normal suggestions insert the function name
alone.

### Fix a missing import

When BlitLS underlines a recognized module in a call such as
`draw.text("Start", vec2.ZERO)`, use the lightbulb or **Quick Fix** to choose
**Import draw**. Quick Fix works when automatic suggestions are turned off.

### Try field completion

In a Blit buffer, retype the dot after `position`. Choose `x` or `y` from the suggestions.

```blit
position := vec2(64, 32)
print(position.x)
```

### Follow a definition

Use Go to Definition on the call to `double_score`. Renaming the function should update both occurrences.

```blit
fn double_score(score : int) -> int
    return score * 2
end

print(double_score(12))
```

Try adding `print(lives)` and `print(coins)` on separate lines before the
function. Leave both variables undefined. You can still hover over the
`double_score` call or jump to its definition while BlitLS reports the
error. Remove both lines before renaming the function.

## Execution backends

### Make a repeatable workload

Save as `main.bl`. Each backend should print 4950.

```blit
fn sum(limit : int) -> int
    result := 0
    for i in limit then result += i end
    return result
end

print(sum(100))
```

### Compare the interpreter and JIT

Run the same script twice. The JIT request falls back to the VM when native compilation is unavailable.

```sh
blit --no-jit main.bl
blit --jit main.bl
```

### Check which backend ran

Inspect the native compilation and fallback counts in the report.

```sh
blitprof --output backend.json main.bl
```

## Debugger and ownership

### Inspect an allocation

Save as `main.bl` and set a breakpoint on `free`. Expand `items` before stepping over the release.

```blit
items := ["map", "key"]
print(items[1])
free(items)
```

### Start paused

In VS Code, add this configuration to `.vscode/launch.json`. Open the folder containing `main.bl` and start debugging.

```json
{
    "version": "0.2.0",
    "configurations": [{
        "type": "blit",
        "request": "launch",
        "name": "Inspect items",
        "program": "${workspaceFolder}/main.bl",
        "stopOnEntry": true
    }]
}
```

### Track release sites

Run the same file with allocation history enabled when investigating a lifetime warning.

```sh
blit --debug-memory main.bl
```

With this option, Blit keeps a record of each release for the rest of the run.
The debugger also records this history. To measure memory across level changes,
run `blit main.bl` outside the debugger and repeat the same route.

Import `runtime` once at the top of the file. Take a snapshot at the same
point in each level and free it after reading it.

```blit
import runtime

stats := runtime.stats()
print(stats.managed_allocations, stats.managed_bytes)
free(stats)
```

These values describe live managed allocations. Your operating system also
counts memory used by other parts of the process, including debug history.

## Crash reports

### Record a clean exit

Use a new report filename for each run. Start with this small `main.bl` so you have a successful run to compare against.

```blit
print("Ready")
```

### Save the report

The process prints `Ready` and writes its exit status to a separate JSON file.

```sh
blit --crash-report first-run.json main.bl
```

### Read the JSON

With Python 3 installed, pretty-print the file in the terminal.

```sh
python3 -m json.tool first-run.json
```

## Profiling

### Measure a small loop

Save the script as `main.bl`. The profiler can show how often `advance` ran and how much CPU time it used.

```blit
fn advance(x : int) -> int
    return (x + 3) % 320
end

x := 0
for i in 10000 then x = advance(x) end
print(x)
```

### Keep script output separate

The terminal shows the final position. The profile goes to `cpu.json`.

```sh
blitprof --output cpu.json main.bl
```

### Sample a running game

Use a windowed game with a draw loop for this command. Play past the first 30 frames, then close the window. The report keeps up to 120 frame rows.

```sh
blitprof --warmup 30 --samples 120 --output frames.json main.bl
```

## Editor integration / VS Code and VSCodium

### Navigate asset folders

Type an opening quote or a directory separator in a standard-library path
argument to see matching local assets. Accept a folder with Tab, Enter, or
the mouse to keep the slash and immediately see its contents. Accept a
filename to finish the suggestion.

### Select SDK tools

Put these names in user settings if the SDK is on PATH. Replace any name with its absolute path to select a particular installation.

```json
{
    "blit.languageServer.path": "blitls",
    "blit.debugger.path": "blitdbg",
    "blit.profiler.path": "blitprof"
}
```

## Editor integration / Vim

### Load the Vim files

For an SDK installed in `/opt/blit`, add this to `.vimrc`. Open a Blit file and try `gggqG` to format it.

```vim
set runtimepath+=/opt/blit/share/blit/editors/vim
filetype plugin indent on
syntax enable
```

## Editor integration / Neovim

### Start the built-in client

Adjust the SDK path in `init.lua`, restart Neovim and open a `.bl` file.

```lua
local editors = "/opt/blit/share/blit/editors/"
vim.opt.runtimepath:append(editors .. "vim")
vim.opt.runtimepath:append(editors .. "neovim")
require("blit").setup()
```

## Runtime statistics

### Read a snapshot

The snapshot is an owned dictionary. Release it after reading the frame count.

```blit
import runtime

stats := runtime.stats()
print(stats.frames)
free(stats)
```

### Measure a resource

Start measurement before creating the image. The snapshot includes the live image even though no window is open.

```blit
import runtime
import image

runtime.measure()
icon := image.create(8, 8, #ffffff)
stats := runtime.stats()
print(stats.active_resources)
free(stats)
free(icon)
runtime.measure(enabled = false)
```

## Runtime statistics / Debug overlays

### Show live statistics

Draw the overlay last so the background cannot cover it.

```blit
import window
import draw
import runtime
import debug

window.create(640, 360, "Performance")
runtime.measure()

fn draw()
    draw.clear(#101113)
    debug.draw_performance(vec2(8, 8))
end
```

## Tests

### Check a score rule

Save each block as a separate test file and run it with `blit test score.test.bl` or `blit test bag.test.bl`.

```blit score.test.bl
import test

test.run("double coins", fn() -> void
    coins := 3
    assert(coins * 2 == 6)
end)
```

### Clean up after a test

The deferred release runs when the test function exits.

```blit bag.test.bl
import test

test.run("add an item", fn() -> void
    bag := []
    defer free(bag)
    add(bag, "key")
    assert(count(bag) == 1)
end)
```

### Run the folder

From the directory containing both test files, ask for machine-readable results.

```sh
blit test --json .
```
