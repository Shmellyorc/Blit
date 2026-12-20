# Blit

Blit is a game programming language with a C17 compiler, a register-based VM,
and native graphics, audio, simulation and networking libraries. The SDK runs
headless programs, debugs games and builds standalone packages with expansions.

## Build and run

A C17 toolchain, CMake 3.22 or later, and development packages for zlib and Zstandard build Blit from source. CMake defaults to the checksum-pinned Blit profile of blit-sdl3. It uses installed libzip 1.12 or later, libwebp, FreeType, HarfBuzz and Box2D 3.2.0 packages when available. It fetches checksum-pinned releases for missing packages and for Monocypher, stb, SheenBidi and miniaudio. Third-party source builds may also need a C++ toolchain and the platform's window-system development packages.

Blit uses the ICU4C common library (68 or later) for Unicode casing and case folding. Install the ICU development package or point CMake at an ICU SDK with `ICU_ROOT`. The default build also uses ICU's internationalization library. Configure with `-DBLIT_ENABLE_LOCALE=OFF` to build without localization while retaining Unicode string behavior.

The HTTP and WebSocket libraries use libcurl 8.16 or later. For WebSocket
clients, choose a libcurl build with `ws` and `wss` protocol support.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
./build/blit examples/foundation.bl
./build/blit test examples
./build/blitfmt examples/foundation.bl
```

See [editor integration](reference/editors.md) for language services, formatting
and debugging in VS Code, VSCodium, Vim and Neovim.

Use `blit new "My Game"` to start a project, `blit build` to make a runnable
package, and `blit build --xpack` for expansions. Blit selects the execution
backend automatically when running or publishing a project. The
[publishing reference](reference/publishing.md) covers asset selection and player
distribution.
The [project manifest reference](reference/project.md) covers `blit.project`,
BlitUI discovery, offline editor support, and migration from legacy files.

Pass `--check` to compile without running. Use `--root PROJECT` to override
the root, or to set it when checking a nested entry script.

Run `./build/blit examples/window.bl` to open the SDL3 window example or
`./build/blit examples/blit_showcase.bl` to see animated masks, palettes and
texture deformation. Enable `-DBLIT_GPU_TESTS=ON` to include the GPU integration
tests and run them with `ctest --test-dir build -L gpu --output-on-failure`.
The regular tests run without a display.

On Linux, `-DBLIT_DESKTOP_TESTS=ON` adds the native dialog test. The test
requires Python, Xvfb, Zenity, xdotool and xclip. It creates a private display
and selects files in a temporary directory. With GPU tests enabled, the
desktop suite also checks native X11 input and uses `setxkbmap` for Unicode
keyboard composition.

On Linux with a PulseAudio-compatible server, `-DBLIT_AUDIO_DEVICE_TESTS=ON`
adds a real-time playback test. It uses `pactl` and `parecord` to capture
output through a temporary sink. Run it with `ctest --test-dir build -L audio-device`.
Run `./build/blit examples/audio_routing.bl` to hear bus effects and a
crossfade. Pass `-- --offline` to run the same mixer without a sound device.

## Games and examples

- [Signal Ridge](examples/platformer.bl) is a platformer with an imported course
  and an animated runner. Cross the gaps,
  collect three beacons and reach the relay. Move with the arrows, A/D or
  the left stick. Jump with Space or the south gamepad button.
- [Lantern Courier](examples/isometric.bl) uses isometric tilemaps and
  weighted A* routing. Click streets and three lit markers to deliver the
  parcels. Press R to restart either game and Escape to exit.
- [Switchback Mine](examples/mine/main.bl) streams two LDtk levels. Use the
  arrows to move, hold Space to dig, and press E at the lift to change rooms.
- [Particle stress](examples/particle_stress.bl) renders 100,000 moving
  particles from shared images and animations. Space triggers a burst
  with trails. Pass `-- --benchmark` to print 60 measured frame intervals
  in milliseconds after warmup, with the FPS cap and vertical sync disabled.
- [Physics sandbox](examples/physics_sandbox.bl) shows contact geometry,
  moving platforms and a capsule controlled by the pointer.
- [Observatory Console](examples/observatory.bl) is a resizable receiver
  dashboard with reusable themes and ninepatch skins. Choose a band, edit the
  target, and start a scan. Use F6 to change the caption language and the top
  controls to select display settings or rebind the scan shortcut.
  [Dashboard without localization](examples/ui_showcase.bl)
- [Scene transitions](examples/scene_transitions.bl) blends two original
  landscapes through seven native effects and a script-drawn shutter. Use Left
  and Right to choose an effect or Space to reverse its direction.
- [Relay Circuit](examples/multiplayer/client.bl) is a multiplayer grid game.
  Carry three charges to the gold relay before the other pilots. Start the
  [headless server](examples/multiplayer/server.bl), then open two clients.

```sh
./build/blit examples/multiplayer/server.bl
./build/blit examples/multiplayer/client.bl
```

The Relay Circuit server defaults to port 47018 on loopback. To join another
machine, pass the server address and port after `--` when starting a client.

- [Language reference](reference/language.md)
- [Library reference](reference/library.md)
- [Compiler and diagnostic reference](reference/compiler.md)
- [Release qualification and benchmarks](reference/release.md)
- [Migration guide from 0.1.0](reference/migration.md)
- [MIT license](LICENSE) and [third-party notices](THIRD_PARTY.md)
