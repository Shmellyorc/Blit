# Blit

Blit is a free, open-source, code-first 2D game development framework with its own programming language.

Designed around simplicity, performance and creative freedom, Blit combines native compilation, advanced blitting, automatic texture atlas packing, physics, animation, audio and networking in one integrated development environment. Build games without writing shaders, manually packing textures or assembling an entire framework yourself.

Inspired by the simplicity of fantasy consoles, without their artificial limitations.

**Write. Blit. Play.**

![Signal Ridge, a platformer built with Blit](website/assets/signal-ridge.webp)

[Website](https://blit-lang.com/) · [Downloads](https://blit-lang.com/downloads/) · [Documentation](https://blit-lang.com/docs/) · [Examples](https://blit-lang.com/examples/) · [Release history](https://github.com/Shmellyorc/Blit/releases)

## What you can build

- Draw sprites, shapes and text, apply palettes and image effects, and combine layers with offscreen canvases.
- Animate characters and particles, use cameras and build worlds from LDtk or Tiled maps with pathfinding and physics.
- Play effects and music, mix audio on buses, handle keyboard, mouse and gamepad input, and build multiplayer games.
- Write game logic in Blit with typed values, arrays, dictionaries, functions, signals and coroutines.
- Build native standalone games and use the built-in tools for debugging, formatting and editor integration.

This source tree and its references describe **Blit v0.3.1**. Visit [Downloads](https://blit-lang.com/downloads/) for published SDKs, and choose the documentation edition that matches your installed version. See the [language reference](reference/language.md), [standard library reference](reference/library.md) and [migration guide](reference/migration.md).

![A Blit graphics showcase](website/assets/blit_showcase.webp)

## Get started

Download the [SDK for your platform](https://blit-lang.com/downloads/), extract the entire archive and add its `bin` directory to your PATH. Keep the accompanying `share/blit` directory with the tools.

Create a project.

```sh
blit new my_game
cd my_game
```

The generated `blit.project` tells `blit build` to put discovered assets in a separate compressed `.blpk`. Distribute it beside the launcher with the rest of the [published folder](reference/publishing.md).

Replace `main.bl` with a small program that draws a square and moves it with the arrow keys.

```blit
import window
import input
import draw

window.create(320, 180, "My Game")
x := 144.0

fn update(delta : number)
    if input.key_down("Left") then x -= 120 * delta end
    if input.key_down("Right") then x += 120 * delta end
end

fn draw()
    draw.clear(#101625)
    draw.rect(rect(x, 74, 32, 32), #ff912d)
end
```

Run the game from the project directory.

```sh
blit main.bl
```

For a standalone game package, run `blit build`. The [first game guide](https://blit-lang.com/docs/#your-first-game) explains the project structure, update loop and publishing workflow.

## Platforms and tools

Native SDK releases cover Windows and Linux (x64 and ARM64) and universal macOS (Intel and Apple Silicon). The SDK also provides browser publishing targets for WASM32 and WASM64 with WebGPU and WebGL 2 rendering. Check the [downloads](https://blit-lang.com/downloads/) and [publishing reference](reference/publishing.md) for the edition and targets you need.

Develop with VS Code, VSCodium, Vim or Neovim. Install the [Blit extension for VS Code](https://marketplace.visualstudio.com/items?itemName=Shmellyorc.blit) from the Visual Studio Marketplace. See [editor integration](reference/editors.md) for language services and the debugger.

Use `fontedit`, the standalone [Texture Font Editor](reference/fontedit.md), to map glyphs from a PNG, preview text and save a reusable texture font.

## Examples

Explore the [website showcase](https://blit-lang.com/showcase/) or run these examples from a source checkout.

- [Signal Ridge](examples/platformer.bl) is a platformer with an imported course and an animated runner.
- [Lantern Courier](examples/isometric.bl) uses isometric maps and weighted A* routing.
- [Switchback Mine](examples/mine/main.bl) streams two LDtk levels.
- [Physics sandbox](examples/physics_sandbox.bl) demonstrates contact geometry and moving platforms.
- [Observatory Console](examples/observatory.bl) demonstrates localized text and mouse and keyboard input with a resizable viewport.
- [Relay Circuit](examples/multiplayer/client.bl) is a multiplayer game with a [headless server](examples/multiplayer/server.bl).

## Build from source

You need CMake 3.22 or later, a C17 compiler, development packages for zlib, Zstandard, ICU and libcurl, and a C++ toolchain for dependencies that need it. Native Linux builds also use Python 3 and `readelf` to collect runtime dependencies. CMake fetches checksum-pinned versions of dependencies when needed. Platform prerequisites and optional configurations are in the [build reference](reference/release.md).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix ./sdk
```

Add the absolute path to `sdk/bin` to PATH to run the built SDK. You can also run games directly with the compiler in the build directory.

## Contributing

Contributions and bug reports are welcome. Include your Blit version, platform and a small project or script that demonstrates the issue. Use the [issue tracker](https://github.com/Shmellyorc/Blit/issues) to report a bug or propose a change. The [contributing guide](https://blit-lang.com/contributing/) and [language](reference/language.md) and [library](reference/library.md) references cover development and usage.

## License

Blit is licensed under the [MIT license](LICENSE). See [third-party notices](THIRD_PARTY.md) for included dependencies and licenses.
