# Projects and publishing

Run `blit new "My Game"` to create a project directory. Run `blit init` in an
existing directory, or pass that directory to `blit init`. Initialization fills
in missing project files and preserves existing regular files.

A new project contains `main.bl`, `blit.project`, and `assets/`. Run
`blit main.bl` from the project directory. The starter opens a window, draws a
movable marker, and handles arrow keys and Escape. Its entry, update, draw and exit
functions are ordinary Blit code. The generated manifest supplies a default game
name, ID, version and entry. It also sets the following package options.

```json
{
  "package": {
    "embedded": false,
    "compression": true,
    "encryption": false
  }
}
```

Add files under `assets/` and run `blit build`. Keep the separate, compressed
`.blpk` with the launcher when moving or distributing the game. Both `new` and
`init` use these settings when they create a manifest. Neither changes an
existing manifest. See [migration](project.md#compatibility-and-migration)
for legacy `publish.json` projects.

### Check a distribution copy

For example, run these commands from a Linux x64 project with the default output
directory. The tar archive preserves executable permissions.

```sh
blit build --target linux-x64
tar -C build/release -czf ../my-game.tar.gz linux-x64
```

Extract the archive in a new location. Run the launcher from a different
working directory with the project and SDK unavailable. Check a level change,
a save, a normal exit and an immediate restart. Ship just the selected target
folder. The parent build directory can contain older games and debug builds.
If a transfer from Windows lost execute permissions, verify the extracted files,
restore the launcher's execute bit on Linux (for example,
`chmod +x ./game-com.developer.mygame`) and repack the folder.

For a browser build, serve the contents of `build/release/wasm32/` or
`build/release/wasm64/` together. Keep the relative paths intact. Check the
actual hosting directory in a browser. See [Browser](#browser) for local
testing, storage and ZIP layout.

## Compiled programs

The SDK installs `blit-player` separately from the development commands. The
player loads compiled `.blc` programs directly. This command is also available
for checking a standalone image during development.

```sh
blit-player --bytecode game.blc --root /path/to/asset-root -- arg1 arg2
```

The default asset root is the directory containing the image. The player also
accepts `--virtual-time`, `--debug-memory`, `--diagnostics=json`, and
`--crash-report FILE`. Use `--` to pass arguments through to the Blit program.

A compiled image has bytecode and the tables the VM needs to run it.
The loader checks its little-endian data, format version, checksum,
operand references and register use before executing it. The 0.4.0
player can read compatible images from versions 3 through 7.

Passing `data` to a known `scene.replace` or `xpack.add_scene` call
requires format 7, whether you name the parameter or pass it by position.
An older player stops with `BL4002` before it runs the image. Calls
that omit the argument keep the previous format. Through a function
parameter, the compiler may have to leave target resolution until
runtime. An older player can then start the program and reject the call
later. Catching that failure can still leave a named child of an indexed
temporary unusable. Rebuild with the current compiler and matching
player for the newer ownership protection.

Without those version 7 requirements, functions with parameter defaults
need version 6 so the player has the code and metadata to fill omitted
arguments. Named dictionary receiver methods otherwise use version 5.
Other programs use version 4, which also supports enum-keyed dictionaries.

Build the image and select its player from the same SDK. If an engine
table or operand changes in an incompatible way, an image format needs
a new compatibility decision and version. Rebuild from source when
moving across that boundary. A compiled image runs code, so treat it
like a program you would only get from a trusted publisher.

Diagnostics keep relative script names and source positions, including Unicode
and UTF-16 columns. Debug builds retain additional local-variable metadata.
Images omit script text and absolute author paths. Any scene loaded by path at
runtime must have its compiled module and dependencies included at build time.

## Build a game

```sh
blit build
blit build --profile windows-demo
blit build main.bl --target linux-x64
```

`blit build` discovers `blit.project` from the working directory and its
ancestors. Use `--project DIRECTORY|MANIFEST` to select a project explicitly.
It uses `main.bl` by default. You can pass an entry explicitly. If no manifest
is selected from the working directory, Blit tries discovery starting at the
explicit script's directory, or builds using defaults if there is no manifest.
See [Project manifests](project.md) for details and legacy compatibility.
`--target` uses only root publishing
settings for the requested platform. Without a target or a configured profile,
the publisher uses the `targets` array or defaults to the host platform.

`blit build` selects a backend for each target. For the local Linux target,
it uses `cc` to build native code for eligible functions when a working C17
toolchain is available. If it cannot produce a native module, the game uses
MIR when supported by its Linux runtime. A cross-target Linux package can also
use MIR. The VM handles unsupported code and targets. Expansion packs carry
portable bytecode.

The optional `--backend` values are `auto`, `vm`, `jit`, and `aot`. `--backend jit`
requests MIR at launch, with VM fallback. `--backend aot` requires the local Linux
target and reports errors if it cannot build a native module. `--cc /path/to/cc`
overrides the compiler used for local native builds.

Distribute the whole build output. When present, `blit-native.so` ships beside
its original launcher and game archive. The launcher validates the module
against the compiled program. Pass `--blit-vm` before the game's arguments
to force VM execution. Use `--` to pass that spelling through to your game.
Pass `--blit-virtual-time` before the game's arguments to use controlled
scheduler time in a source-free gameplay or backend test.
Pass `--blit-crash-report FILE` before the game's arguments to write a local
report with project-relative compiled source locations. The file must not
already exist. The report uses VM execution to retain the last script and
native operation context.

### Publishing profiles

Set `targets` to an object to define named profiles. Each profile requires a
`target` and can supply `tags`.

```json
{
  "entry": "main.bl",
  "mode": "release",
  "assets": {"include": ["assets/**"], "exclude": ["**/*.psd"]},
  "targets": {
    "windows-full": {"target": "windows-x64"},
    "windows-demo": {
      "target": "windows-x64",
      "tags": ["demo"],
      "assets": {"include": ["assets/demo/**", "assets/shared/**"]}
    }
  }
}
```

`blit build` builds all profiles. `blit build --profile windows-demo` builds
only that profile. An unknown profile is an error. `--profile` and `--target`
are mutually exclusive. A `targets` array such as `["windows-x64", "linux-x64"]`
continues to select platforms using root settings.

The supported overrides are `entry`, `mode`, `scripts`, `assets.include`,
`assets.exclude`, `package.embedded`, `package.compression` and
`package.encryption`. Each omitted field inherits its root value. An explicit
array replaces the inherited array, including an empty array. An entry passed
on the command line takes precedence over the manifest entry. Profile names
start with a lowercase letter or digit and can include hyphens and underscores.
Profiles share the root game ID and use the same output layout as direct
builds. If two profiles select the same configuration and target, build one
at a time with `--profile`.

The game embeds its feature tags. The first tag identifies the target OS
(`windows`, `linux` or `macos`), followed by custom tags in their declared
order with duplicates removed. Custom tags use lowercase ASCII letters,
digits, dots, underscores and hyphens. Platform tags for other operating
systems are rejected. Source runs and standalone bytecode use the host OS tag.
Use `system.has_feature("demo")` to choose game behavior and the asset rules
to select shipped files.

### Root publishing settings

```json
{
  "name": "My Game",
  "id": "com.developer.mygame",
  "version": "1.0.0",
  "entry": "main.bl",
  "output": "build",
  "mode": "release",
  "assets": {"include": ["assets/**"], "exclude": ["**/*.psd"]},
  "package": {"embedded": false, "compression": true, "encryption": false}
}
```

`name`, `author`, `description`, and `icon` are optional metadata. IDs use
lowercase dotted labels and versions use semantic version syntax. The output
root is relative to the project and defaults to `build`. Packages are written to
`build/<configuration>/<target>/`, where the configuration is `release` or
`debug`. Browser builds use `wasm32` or `wasm64` as the target directory.
For example, a WASM64 release writes to `build/release/wasm64/`, and a
WASM32 debug build writes to `build/debug/wasm32/`. Expansion packs use
`xpack` as the target directory.

Each successful build prints the absolute path to its artifact. After a
successful rebuild, the previous package is available under
`build/.previous/<configuration>/<target>/<number>/`. A custom `output`
sets the root for both locations. Build from a directory containing ordinary
files and directories. Symlinks and special files in the scan cause a build
error.

If publishing stops abruptly, the next build may report an existing staging
path such as `build/release/.linux-x64-staging`. First check whether another
build is still running and let it finish. If the path remains after all builds
have stopped, move that staging directory outside the project and build
again. Keep the last successful package and its `.previous` history intact.
Blit leaves the staging files in place because another process may own them.

The asset scan uses sorted project paths and skips hidden paths, build output,
common development directories and build artifacts. Examples of skipped
directories include `build`, `build-*`, `dist`, `out`, `tests`, `node_modules`
and `CMakeFiles`. It also skips CMake presets and Visual Studio solution,
project and user files. Development file extensions are matched
case-insensitively, as are reserved filenames such as `blit.project` and
`CMakePresets.json`. Asset paths keep their spelling. Match case exactly
when loading a file. Top-level `docs/` is scanned only when an `assets.include`
pattern can select assets from it. Markdown outside `assets/` requires an
include pattern. The exclude list takes precedence. `*` matches within a
path segment, `?` matches one Unicode character, and a full `**` segment spans
zero or more segments. The compiled program and notices are included
independently of those lists.

Review the selected files before sharing a package. For example, an art
directory can contain editable originals and map backups alongside the
exported files. A project that loads only exported assets under `assets/`
could use this rule in `blit.project`.

```json
{
  "assets": {
    "include": ["assets/**"],
    "exclude": ["**/backups/**", "**/*.aseprite", "**/*.psd"]
  }
}
```

Check external tilesets, level files, fonts and audio used by later scenes.
Write saves and generated images under `fs.userdata` when the install
directory may be read-only.

Selected `.texturefont` descriptors bring the PNG sheets they reference into the
package, including sheets outside the include patterns. Publishing reports an
error when the required sheet is missing or explicitly excluded. Source project
manifests stay in the development project.

Reachable imports compile with the entry. The build also compiles the `.bl`
scripts found by the scan, excluding `.test.bl` files and snippets under
top-level `docs/`. To package a scene outside automatic discovery, add its
project-relative path to the `scripts` array. Computed scene paths work when
the referenced script is included.
Additional modules initialize when used. A missing compiled scene raises a
runtime error at the scene load. Release and debug packs both preserve source
locations. Debug packs also carry local metadata and record ownership history
during playback.

Omitting `embedded` still means `true`. New projects explicitly set it to
`false` to ship a separate `.blpk` alongside the launcher. Keep that file's generated name, which is the launcher filename
followed by `.blpk`. Asset readers use the archive's chunk index for seeks and
streaming. Packaged assets are read-only. Use `fs.userdata` for writable saves.
The game automatically resolves paths from the installed executable directory.

Compression defaults to Zstandard. Set `compression` to false to store assets
without compression. For ordinary compressed games and XPacks, a bounded
in-memory cache can reuse matching chunks across profiles and within the same
build command. Reuse checks the current bytes and compression settings.
For authenticated encryption set `encryption` to true
and supply the same 32-byte key in the `BLIT_PACKAGE_KEY` environment variable
at build and launch, encoded as 64 hexadecimal digits. Keep keys outside source
and publishing files. Game pack encryption protects archived bytes and checks
their integrity. Anyone with the key can read the archive.

Use the adjacent `LICENSES.txt` or run `./game-com.developer.mygame --blit-notices`
to view Blit and third-party notices. Deliver the notices with the game.

## Runtime targets

The publisher accepts `linux-x64`, `linux-arm64`, `windows-x64`,
`windows-arm64`, `macos-universal`, `web-wasm32`, and `web-wasm64`. A
target bundle contains the player and any redistributed runtime libraries
under one SDK version. Cross-packaging
uses portable bytecode and a matching target player. It can run on a host
without a target C compiler.

```sh
cmake --install build-release --config Release --prefix /path/to/sdk
python3 tools/stage_runtime.py --sdk /path/to/sdk --target linux-x64 \
    --output /path/to/runtime-targets
BLIT_RUNTIME_DIR=/path/to/runtime-targets blit build --target linux-x64
```

An installed publisher also discovers bundles in its SDK's
`share/blit/targets` directory. `BLIT_RUNTIME_DIR` selects a different directory
containing per-target subdirectories. A development build can use its adjacent
player and its generated runtime files for the host target. Before writing
a game, Blit checks the target version, architecture, executable format and
library imports of the player and each bundled library. A missing non-system
import fails the build. Replace an incomplete target with a complete one
built for the same SDK version and architecture.

If `BL4101` reports that a player lacks runtime level 2, the compiled
game needs string addition. This includes `+=` and adding two dynamically
typed values that could both be strings. Level 3 adds `scene.count()`,
`scene.list()` and exact identifier lookup in `scene.get()`. Check the reported player path
and any `BLIT_RUNTIME_DIR` override. Replace the whole affected target
with the matching SDK runtime, then rebuild. Earlier 0.4.0 players can
have the same version label. Editing `runtime.json` cannot upgrade them.
Games that use neither feature can still use otherwise compatible players.

A native Linux SDK build collects the player's direct and indirect shared
libraries and notices automatically. For additional redistributable libraries
use `stage_runtime.py --libraries DIRECTORY --notices FILE`. Supply their
complete licenses. Explicitly added Linux libraries require `patchelf` for
relative lookup. Use `--notices FILE` alone to append static library licenses.
Ship the entire output folder, including notices and any companion files.
The destination provides OS services, graphics drivers, audio devices and
the system trust store for TLS. Supply game-specific resources such as custom
fonts and CA files through the project's asset rules.

### Browser

Desktop SDK archives include both browser runtimes. Use the regular
manifest and select the browser target.

```sh
blit build --target web-wasm32
blit build --target web-wasm64
```

Use WASM32 for the broadest browser compatibility. WASM64 requires WebAssembly
Memory64 and uses 64-bit addresses for linear memory. Blit numbers, ownership
and game APIs follow the same rules for both targets. `system.architecture()` reports
`system.architecture.WASM32` or `system.architecture.WASM64` inside the game.

Blit exercised both runtimes on Linux in Chromium 155 with hardware WebGPU
and automatic WebGL 2 fallback. Both targets also passed standard Chromium
startup without extra browser flags, using WebGL 2 on the tested workstation.
Brave 159 passed earlier WebGPU and WebGL 2 checks. Firefox 162 passed a
flag-free startup and execution check using the maximum memory mode in both
architectures. Full Firefox game and graphics compatibility, Safari and
mobile compatibility still require device-specific testing. WASM64 needs
Memory64 support. Use WASM32 on browsers that lack it.
[WebAssembly browser feature status](https://webassembly.org/features/).

A named browser profile can set `memory` in `blit.project`:

```json
{
  "targets": {
    "browser-large": {"target": "web-wasm64", "memory": "high"}
  }
}
```

```sh
blit build --profile browser-large
```

| Memory mode | WASM32 growth ceiling | WASM64 growth ceiling |
| --- | --- | --- |
| `low` | 512 MiB | 512 MiB |
| `normal` (default) | 2 GiB | 4 GiB |
| `high` | 4 GiB | 8 GiB |
| `maximum` | 4 GiB | 16 GiB |

Each ceiling is encoded in the published module. The player starts at its
usual initial size and grows as needed. The SDK supplies the precompiled
player for each mode. Direct `--target` builds and profiles without
`memory` use `normal`. Both WASM32 4 GiB modes use the same player.
Emscripten's WASM32 allocator stays one 64 KiB page below 4 GiB to keep
heap sizes representable. Browser and device limits can still prevent
startup or growth. Blit reports a missing or mismatched runtime when
publishing.

The build prints the path to the browser launcher. Serve the whole
directory over HTTPS or localhost. Keep the JavaScript, CSS, player,
`blit-unicode.dat.gz`, `game.json`, `game.blpk` and `LICENSES.txt`
with it. Serve `blit-player.wasm` as `application/wasm`. The Unicode
data supplies language and text boundaries, and the separate,
unencrypted package supplies the game and its assets.

The browser player uses the VM. It tries WebGPU first and falls back
to WebGL 2 if the browser cannot provide a WebGPU device. When the GPU
queue fills, the game can wait for a display texture while the browser
continues to handle input. Movement based on the `update` delta keeps
its speed even when display frames take longer.

For a loopback preview, run
`python3 -m http.server --bind 127.0.0.1` in the build directory and
open `http://127.0.0.1:8000/`. **Play** starts the game and gives the
browser a user gesture for audio. The startup controls disappear, and
the canvas follows the available browser space. The game's scale and
filter decide how its logical surface fits there. After a user gesture
the game can request `window.set_fullscreen(true)`, subject to browser
and embedding permissions. The included HTML and CSS are the place
to customize the page around the game.

If startup reports an insecure page, use HTTPS or localhost. For a
failed download such as `./game.blpk`, check that the named file is
available beside the launcher and that the transfer completed. Restore
the complete build together and reload the page.

If neither renderer starts, the message distinguishes missing WebGPU
support, a missing adapter, and initialization failure. Browser and driver
support determine which graphics APIs and devices are available.

The browser drives the same `enter`, `fixed_update`, `update`,
`draw` and `exit` callbacks. A background tab can pause frames.
Save meaningful progress during play because closing the tab can
interrupt pending writes and can skip `exit`.

The game writes to a virtual filesystem. When the browser permits
IndexedDB, the player synchronizes that data in the background. A write
can succeed in the virtual filesystem before it reaches storage.
Normal player exit waits for pending writes. Storage limits and other
synchronization errors produce warnings about possible data loss. If the
site cannot open storage, or another tab holds its save lock, the player
warns that saves are temporary.

The storage identity follows the project ID, origin and browser profile.
Moving a localhost server to another port therefore changes which
saves the game sees. Relative saves keep their paths. If a project
needs separate save directories, `fs.userdata(game_id)` reserves one
under `.blit-userdata` for each valid, case-sensitive ID. Keep that
directory for the player to manage.

The `web` feature tag is available in browser packages. Use `http` and
`ws` for browser networking. Cross-origin HTTP requires the server to permit
the game's origin. Browsers control certificates, protected HTTP headers,
WebSocket handshake headers, and redirects. The browser HTTP transport
reports an error on redirects and when given a custom redirect limit.
Native TCP, UDP, and ENet connections require a desktop target. Browser-only
storage and networking restrictions apply when embedded as well.

Host expansion packs as separate files. A browser game can download an XPack
with `http`, write its bytes into the virtual filesystem, and mount it with
`xpack.mount`. Browser games use the browser's Gamepad API through SDL. Device
availability and haptic support depend on the browser and controller.

Archive the output directory contents with `index.html` at the root for
hosts that require a ZIP upload. Check that the host's iframe allows
WebGPU, fullscreen, input and storage as needed by the game.

#### Build the browser runtime from source

Use the Emscripten 7.0.5 SDK for this development revision. Activate it in
the build shell and use a separate build directory for each architecture.
Build all targets so the install step can find every memory profile.
Install only the `BrowserRuntime` component from each build. This keeps
both browser targets in the same SDK and preserves its native libraries.

```sh
emcmake cmake -S . -B build-web32 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
emcmake cmake -S . -B build-web64 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    -DCMAKE_C_FLAGS=-m64 -DCMAKE_CXX_FLAGS=-m64
cmake --build build-web32
cmake --build build-web64
cmake --install build-web32 --component BrowserRuntime --prefix /path/to/web-sdk
cmake --install build-web64 --component BrowserRuntime --prefix /path/to/web-sdk
BLIT_RUNTIME_DIR=/path/to/web-sdk/share/blit/targets blit build --target web-wasm32
BLIT_RUNTIME_DIR=/path/to/web-sdk/share/blit/targets blit build --target web-wasm64
```

Blit configures SDL_GPU, WebGL 2, the shader variants, and Asyncify for the browser
runtime. It uses browser animation callbacks for normal game frames.
Operations that wait on the browser, such as GPU initialization and explicit
pixel readback, can suspend the WebAssembly runtime. The browser build uses
single-threaded execution and works with ordinary static server headers.

### Linux

Each artifact contains an ELF launcher and desktop-entry metadata. An optional
square `icon` in `blit.project` generates a 256-pixel PNG named for the game ID.
For a desktop menu installation, install the launcher on `PATH`, the desktop
file under the desktop's applications directory, and the icon in the icon
theme at the size and ID indicated in the file. Preserve the launcher's
directory layout. The ELF loader uses `$ORIGIN/lib` for the complete dependency
tree, including indirect libraries. A static engine build may have no `lib/`.
ICU data is linked into the player or shipped with its matching ICU libraries.

Use a glibc-based distribution with the target CPU architecture and its
standard dynamic loader. The x64 compatibility build was tested on glibc
2.35 (Ubuntu 22.04). Check the target's `DEPENDENCIES.txt` or the game's
`LICENSES.txt` for the actual symbol requirements of that build. A different
toolchain, player, library set or native AOT module can raise this floor.
The system supplies glibc and its companion libraries, including libm.
Windowed games also need a working display session (X11 or Wayland) and
Vulkan loader and driver compatible with SDL_GPU. Audio needs an available
system backend such as PulseAudio or ALSA. Keep display, device and audio
drivers on the target system. See [building and testing](release.md#build-and-test)
for compatibility checks.

### Windows

Each artifact is a PE32+ executable. Set `windows.console` to true to choose
the console player. The default is a GUI player. The publisher adds file version
metadata and an optional icon to the unsigned SDK player before sealing the game
package. Windows numeric version components must fit in 16 bits. The full
semantic version is also present as text. [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)

When building the SDK from source, CMake installs the runtime bundle for the
Windows compiler's selected architecture. A cross-build with an ARM64 compiler
installs under `share/blit/targets/windows-arm64`. Both direct and delay-loaded
DLL imports are checked. Any third-party DLLs travel beside the executable.
Windows supplies its system DLLs and the graphics and audio stack. Use a
compatible Direct3D 12 driver for the default Windows graphics backend.

If a publisher signs a finished executable, keep the archive and its footer in
place. The player recognizes the footer immediately before a trailing PE
certificate table. Signature verification belongs to the operating system.

### macOS

`macos-universal` produces an `.app` with a universal player in `Contents/MacOS`,
a plist with the game's identity and category, and optional `.icns` in
`Contents/Resources`. `macos.category` defaults to `games`, which maps to
`public.app-category.games`. An embedded archive resides in the app's Resources
directory. When `embedded` is false, deliver the `.app.blpk` file beside the
`.app`. [Apple bundle layout](https://developer.apple.com/documentation/bundleresources/placing-content-in-a-bundle)

The SDK validates the macOS platform declaration in each slice of the
universal launcher and any bundled libraries. Both slices must resolve
non-system library imports inside the app's `Contents/Frameworks`. macOS
supplies the system frameworks and Metal driver. [Apple Mach-O load commands](https://github.com/apple-oss-distributions/xnu/blob/main/EXTERNAL_HEADERS/mach-o/loader.h)

Build universal SDKs with both architectures in `CMAKE_OSX_ARCHITECTURES` and
matching dependencies. Alternatively, use `tools/macos_universal.py` to join
two thin SDKs built from the same release with static engine dependencies.
The `--sdk` option combines the SDK tools as well as the player and installs
the runtime under `sdk/share/blit/targets/macos-universal`. The hosted macOS
universal SDK archive uses this layout, so `sdk/bin/blit build` finds the
runtime after extraction.
Sign and notarize the assembled app with the owner's Apple credentials when
preparing an external distribution.

## Build an expansion

Use an `xpack.json` in a separate expansion project and run `blit build --xpack`.
The command produces a portable `.xpack`. Ship it alongside a compatible game
or distribute it through the game's usual content channel.

```json
{
  "name": "Music and Levels",
  "id": "com.developer.mygame.levels",
  "version": "1.2.0",
  "game": "com.developer.mygame",
  "game_version": ">=1.0.0 <2.0.0",
  "mount": "levels",
  "dependencies": {"com.developer.mygame.common": ">=1.1.0 <2.0.0"},
  "assets": {"include": ["assets/**"]},
  "package": {"compression": true, "encryption": false}
}
```

An expansion requires `name`, `id`, `version` and the game's `game` ID. The
default mount is `xpacks/<id>`. `game_version` defaults to `*`. A range can be
an exact semantic version or a whitespace-separated set of `=`, `<`, `<=`, `>`,
and `>=` comparisons. Every comparison must hold. Prerelease identifiers use
semantic version ordering. Ordering ignores build metadata. The game mounts
dependencies before the pack that requires them.

The same asset and script discovery rules apply. `entry` is optional. For a
pack with code, it selects the main module in the image. If omitted, the build
selects the first explicit `scripts` entry or the first discovered script.
The game chooses which compiled scene to start. Even the first or only
script in a pack can declare a scene callback such as
`fn enter(difficulty : int)`. Use a matching player to load such packs.
The main game still requires a zero-argument entry callback. Mounting installs assets.
Loading a scene also requires permission to run the pack's code.

```blit
import scene
import xpack
expansion := xpack.mount("expansion.xpack", allow_scripts = true)
// The level declares fn enter(difficulty : int).
level := xpack.add_scene(expansion, "scenes/level.bl", data = 2)
scene.flush()
```

Use `allow_scripts = true` only for authors you trust. Pack code has the same
library access as the game. Games can offer asset-only mounting with the
default setting. Set `overlay = true` to opt into replacing asset paths at a
shared mount. For an encrypted pack, pass its 32-byte key to `xpack.mount`.
See the [expansion library reference](library.md#expansion-packs).

## Optional Steamworks bridge

Build the bridge with an authorized current Steamworks SDK. The SDK path is
the directory containing `public/steam/steam_api.h` and `redistributable_bin`.

```sh
cmake -S . -B build-steam -DBLIT_STEAM_SDK=/path/to/steamworks/sdk
cmake --build build-steam --target blit_steam_bridge
```

The bridge uses C++17 against Valve's headers and exports a small versioned
C interface to Blit. To use it, place `blit-steam.so`, `blit-steam.dll` or
`blit-steam.dylib` alongside the launcher. For a macOS app bundle, place
the bridge in `Contents/Resources`. Supply the matching Valve redistributable
so the system loader can resolve it from the bridge directory. For local
testing, `BLIT_STEAM_BRIDGE` can select a trusted bridge at a separate
filesystem path. Set `BLIT_STEAM_LIBRARY` at CMake configuration time when
the platform's SDK library uses a non-default location.

The normal Blit publisher and player have no link-time Steamworks dependency.
Distribute only the Valve redistributables permitted by your Steamworks
agreement. Use the App ID and development launch setup authorized for your
game. Keep development `steam_appid.txt` files out of distributed builds.
For Workshop or DLC content, distribute ordinary XPacks and mount them with
Blit's existing validation and script permissions.

See the [Steamworks SDK terms and resources](https://partner.steamgames.com/doc/sdk)
and the [Valve API overview](https://partner.steamgames.com/doc/sdk/api).
