## Compiled programs

### Pass a level name to a game

Save this as `main.bl`. With no arguments it prints `tutorial`. With one argument it prints the level you chose.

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

### Compare source and compiled output

Running from source checks the current compiler and runtime together.
Running the compiled program checks what a packaged player receives.
Use the same source, SDK and argument on both paths. The two runs should
print `canyon`, including when you move the compiled program outside
the source directory.

```sh
blit main.bl -- canyon
blit-player --bytecode game.blc -- canyon
```

## Build a game

### Package a starter project

Start in an empty working directory with the SDK on your PATH. The last
command prints the location of the game. Move or distribute the entire output
folder, including the launcher, its separate `.blpk` package, and any runtime
libraries, platform metadata and notices.

```sh
blit new Orbit
cd Orbit
blit --check main.bl
blit build --backend vm
```

### Choose a build

The following are alternatives. For `windows-demo`, use the profile below and install the Windows runtime bundle first.

## Build a game / Publishing profiles

### Limit a demo to one level

A profile can select assets and set a feature flag the game can read.
This project shares one entry script across both builds. Its demo
profile sets `demo`, so the same level-selection code prints `1` in the
demo and `8` in the full build. Save this as `main.bl` in a separate
project and use the manifest below.

```blit
import system

levels := 8
if system.has_feature("demo") then
    levels = 1
end
print(levels)
```

## Build a game / Root publishing settings

### Start with one entry

Save this `blit.project` next to `main.bl`. It uses the same package options
as the manifests created by `blit new` and `blit init`. With no explicit asset
rules, Blit discovers eligible files under the project directory, including
art and audio under `assets/`. Use `assets.include` to narrow the scan and
`assets.exclude` to leave files out. Exclusions take precedence.

Run `blit build` from that folder. The host package goes to
`build/release/<target>/`, such as `build/release/linux-x64/`. Set `mode` to
`debug` to build under `build/debug/`.

```json blit.project
{
  "name": "Orbit",
  "id": "com.example.orbit",
  "version": "1.0.0",
  "entry": "main.bl",
  "package": {
    "embedded": false,
    "compression": true,
    "encryption": false
  }
}
```

Use `embedded: true` to attach the archive to a Linux or Windows launcher or
store it inside a macOS app bundle. Browser builds always use a separate
`game.blpk`. An `.xpack` is an optional expansion built separately for a
compatible game.

## Runtime targets / Linux

Run from the project folder with the matching Linux runtime installed. Use `linux-arm64` for an ARM64 build.

```sh
blit build --target linux-x64
```

## Runtime targets / Windows

With the x64 Windows bundle installed, generate the executable from the same project.

```sh
blit build --target windows-x64
```

## Runtime targets / macOS

Use the universal runtime bundle to package both supported architectures in one app.

```sh
blit build --target macos-universal
```

## Runtime targets / Browser

With the matching browser runtimes installed, package the
same project for WebAssembly.

```sh
blit build --target web-wasm32
blit build --target web-wasm64
```

The commands print the path to `build/release/wasm32/index.html` or
`build/release/wasm64/index.html`. Use WASM32 for browser compatibility.
WASM64 requires WebAssembly Memory64. Serve the complete output directory,
including its separate `game.blpk`, over HTTPS or localhost and choose **Play**. Blit tries
WebGPU first, then uses WebGL 2 when a WebGPU device is unavailable. The
startup controls disappear and the game canvas fills the browser content area. The game controls viewport scaling and can request
fullscreen with `window.set_fullscreen(true)` after player input. Game code
keeps the same lifecycle and uses Blit's VM.

A browser profile can select its maximum linear memory with `memory` in
`blit.project`. Builds without that setting use `normal`, which allows
growth up to 2 GiB on WASM32 and 4 GiB on WASM64. The publishing reference
lists the other modes and the profile syntax.

For a local run, change into the generated game directory and serve it with
`python3 -m http.server --bind 127.0.0.1`. Open
`http://127.0.0.1:8000/` in the browser. Keep `LICENSES.txt` with the game.
When a host takes a ZIP upload, put `index.html` at the root of the ZIP.

Save progress during play. An abruptly closed tab can skip `exit()`.
Browser saves use IndexedDB when the page permits persistent storage.
Relative saves keep their paths. Use `fs.userdata(game_id)` for separate
save directories within the same project. IDs are case-sensitive. Keep the
project ID, site origin and browser profile the same between sessions.
The browser saves changes in the background. Watch for warnings about
temporary storage or failed writes, even when a file operation succeeds.
Use HTTP and WebSocket services for browser games and configure the server to
allow the game's origin. See the publishing reference for target installation
and browser restrictions.

## Build an expansion

### Package a bonus level

Extract the [bonus level project](/source/expansion.zip). From the extracted project root, enter the pack folder and build its contents.

```sh
cd bonus
blit build --xpack
```

### Verify the destination

Copy the file at the printed path beside this script as `bonus.xpack`. Check the game's ID and the pack's ID before mounting anything.

```blit
import xpack

pack := xpack.inspect("bonus.xpack")
print("For game", pack.game)
print("Pack ID", pack.id)
free(pack)
```

### Write your own manifest

## Build an expansion / Start a scene from a trusted pack

Return to the original bonus project. Add this file as `bonus/scenes/level.bl`. Run `blit build --xpack` inside `bonus` again. Copy the rebuilt pack to the host project as `expansion.xpack`.

```blit level.bl
fn enter(difficulty : int)
    print("Bonus level {difficulty}")
end
```

In a new host project, save this as `blit.project` so the host ID matches the one in the bonus pack.

```json blit.project
{
  "id": "org.blit.demo",
  "version": "1.0.0"
}
```

Save the following beside the pack as `main.bl`. Run `blit main.bl`. The host passes `2` to the level. Flushing the scene queue should print `Bonus level 2`. Only enable scripts for packs you trust.

## Optional Steamworks bridge

### Check startup

Save this as `main.bl`. It prints the initialization error if the bridge or service is unavailable, so you can diagnose a local setup.

```blit
import steam

try
    steam.init()
    steam.poll()
    print("Steam ready")
catch reason
    print(reason)
end
steam.shutdown()
```

### Select a local bridge

On Linux, replace the path with your own trusted build. This override lasts for one launch.

```sh
BLIT_STEAM_BRIDGE=/path/to/blit-steam.so blit main.bl
```

### Compile the bridge
