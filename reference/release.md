# Release qualification

## Build and test

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
ctest --test-dir build-release --output-on-failure
cmake --install build-release --prefix /path/to/blit-sdk
```

Use `BLIT_GPU_TESTS`, `BLIT_DESKTOP_TESTS`, and `BLIT_AUDIO_DEVICE_TESTS` to
enable device and desktop integration tests. `BLIT_SANITIZERS=ON` enables
address and undefined-behavior checks in a GCC or Clang build. Use separate
build directories for different profiles. On Linux the desktop and live-audio
checks require Xvfb and a PulseAudio-compatible server respectively.

Provide ICU4C 68 or later for every runtime build. The common library supports
Unicode string operations. Builds with `BLIT_ENABLE_LOCALE=ON` also use
ICU's internationalization library. The release dependency manifest supplies
ICU for the static runtime bundles.

Native Linux builds use Python 3, the glibc dynamic loader and `readelf` to
stage the runtime. Debian-family builds can collect installed shared library
notices with `dpkg-query`. For other package managers, privately built libraries
or extra static licenses, set `-DBLIT_LINUX_NOTICES=/path/to/complete-notices`
to provide the complete license text for that dependency set.

To target older Linux systems, build the toolchain dependencies, player and SDK
in the oldest environment under test. The x64 glibc 2.35 build uses the pinned
blit-sdl3 source with its Distribution and Blit presets, selected through
`BLIT_SDL3_CONFIG_DIR`. It links static ICU including its data, curl with TLS
and compression, and the GCC runtimes (`-static-libgcc -static-libstdc++`).
Keep glibc and the interpreter external. A prebuilt archive compiled on a
newer distribution may require newer symbols even when statically linked.

Check the version **needs** with `readelf -WV` on the launcher, every library
and any native module. Inspect `readelf -dW` for imports and search paths.
Move the output and launch it on that baseline with no SDK, build paths or
development libraries available. Test the graphics and audio services used
by the game. The `game_package.linux_runtime` test also exercises a two-level
library chain and uses a minimal filesystem when bubblewrap is available.

MSVC builds require a compiler with C11 atomics support. The build enables
`/experimental:c11atomics` for MSVC C sources. [Microsoft C conformance](https://learn.microsoft.com/en-us/cpp/overview/visual-cpp-language-conformance)

Use `BLIT_REQUIRE_INTEROP_TESTS=ON` to require Python 3, Pillow with WebP
support and the OpenSSL command at configuration time. The release workflow
enables this option on every platform. The audio decoder test uses checked-in
FLAC, Ogg Vorbis and MP3 fixtures. FFmpeg is used to regenerate those inputs.

Use the [publishing reference](publishing.md) to stage a target bundle and run
`blit build`. The release sample suite builds the example artifacts,
removes the source projects and runs their graphical smoke paths, including
three scene changes in Island Ferry. The graphical Relay Circuit client
joins the local server and draws its first confirmed move. Two headless
clients then each deliver a charge. The server verifies both deliveries.

```sh
python3 -B tests/release_examples.py /path/to/blit-sdk/bin/blit . /path/to/release-examples
```

The suite defaults to SDL's offscreen video driver on Linux and uses the
platform's default video driver on Windows and macOS. Use `--video-driver`
to select a specific driver, or `--headless` to build all the packages and
run the multiplayer case on a worker without graphics support. A device
qualification run exercises the graphical examples as well. Use
`--graphics-timeout` to set the deadline per example on slower test systems.
Replay a previously built example tree on a machine for its target platform
with `--verify-only`. This uses the existing packaged games and checks for
accidentally included source files before launching them. Use `--build-only`
to assemble the packages for archival and run qualification after extraction.

```sh
python3 -B tests/release_examples.py --build-only /path/to/blit-sdk/bin/blit . /path/to/build-examples
python3 -B tests/release_examples.py --verify-only /path/to/release-examples
```

For browser qualification, use the installed SDK with both browser targets,
Python with Playwright and Pillow, and a sandboxed Chromium browser. The
Linux software checks run the browser lifecycle and memory profiles, then
package and replay the single-player examples. The test server supplies
`--smoke` to the example launchers in memory. Island Ferry uses the original
launcher and keyboard input for three crossings. The test verifies the
active graphics context, game results and shutdown.

```sh
export CHROMIUM=/path/to/chromium
for target in web-wasm32 web-wasm64; do
    bash tools/ci/qualify_browser.sh /path/to/blit-sdk "$target" webgpu
    bash tools/ci/qualify_browser.sh /path/to/blit-sdk "$target" webgl2
done
```

For device qualification, enable `BLIT_GPU_TESTS` at configuration time and
run `ctest --test-dir build-release -C Release -V -L '^gpu$'` from a graphical
session with the target driver. Set `SDL_GPU_DRIVER` to `vulkan` on Linux,
`direct3d12` on Windows or `metal` on macOS. The `graphics.window` test records
the actual SDL video and GPU drivers. Replay the packaged examples in the same
session and retain both logs.

Pull requests run a Linux x64 headless check. The separate platform qualification
workflow runs graphics, SDK staging and standalone package replay on demand. An
SDL compatibility check can also invoke it with a verified release archive while
the production dependency remains pinned in source.

The platform workflow configures native build and test lanes for
Linux x64 and ARM64, Windows x64 and ARM64, and Intel and Apple Silicon Macs.
Each Linux and Windows lane builds the examples from its extracted SDK and
runtime archives. It extracts the example archive to a fresh directory,
checks for source files and runs the packages. Linux runs the graphical
examples and the multiplayer match. Windows runs the headless multiplayer
match and also runs the graphical suite when SDL can create a Direct3D 12
device. The job retains the SDK, the separate runtime and example archives,
their SHA-256 manifest, and the replay log.

Once the selected native jobs pass, the macOS packaging job combines the tools
and player for both architectures into one SDK, installs the universal runtime
inside it and builds the example archive. On Intel and Apple Silicon, the replay
jobs use the extracted SDK's default runtime to build and test game packs and
expansions. They check that every app launcher matches the universal player,
exercise the language server and run the packaged multiplayer match. The jobs verify
archive checksums before and after replay. The thin builds and universal replay
also exercise graphics when a Metal device is available. The workflow records
the SDL backend and adapter at each graphics check. Graphics are untested on
runners without a suitable device. [GitHub-hosted runner architectures](https://docs.github.com/en/actions/how-tos/write-workflows/choose-where-workflows-run/choose-the-runner-for-a-job)

Select `linux`, `windows`, or `macos` for `platforms` in the workflow dispatch
to qualify only that platform. The Apple Silicon build and universal replay use the
standard `macos-26` runner by default. The `apple_silicon_runner` input also
accepts `macos-15`.

## Blit 0.1.0 platform evidence

Blit uses SDL3 for windows and input and SDL GPU for rendering. Device tests
exercise Blit's rendering, presentation and resource lifetime through those
APIs. Results record whether the adapter is physical, virtual or software.

| Target | Observed qualification | Untested hardware |
| --- | --- | --- |
| Linux x64 | GCC Debug and Release, GCC and Clang ASan/UBSan, physical Radeon Vulkan with validation layers, X11 and live audio. The hosted Ubuntu 24.04 SDK and packaged games passed with llvmpipe | |
| Linux ARM64 | Hosted Ubuntu 24.04 on ARM64 passed the SDK, software Vulkan, X11 and source-free game replay. The SDK also ran under full-system QEMU | Physical ARM64 devices |
| Windows x64 | Hosted Windows x64 and a local Windows 10 VM passed the SDK and game packages. The hosted Direct3D 12 tests used Microsoft Basic Render Driver. Wine also passed Vulkan and hardware-backed Direct3D 12 translation | Direct3D 12 on a physical adapter under Windows |
| Windows ARM64 | Hosted Windows ARM64 passed the SDK, software Direct3D 12 via Microsoft Basic Render Driver and source-free game replay. ARM64 Wine in QEMU also passed software Vulkan | Direct3D 12 on a physical adapter under Windows |
| macOS universal | Hosted Intel and Apple Silicon passed the universal SDK, game packs, expansions and packaged multiplayer. Apple Silicon passed the Metal suite and all seven graphical games with Apple Paravirtual Metal. The Intel runner had no supported Metal device | Physical Metal adapters |

Virtualized and software-rendered passes establish SDL integration on the
listed adapters. Steamworks is optional and requires Valve's SDK and a licensed
App ID for client verification. [Steamworks SDK](https://partner.steamgames.com/doc/sdk)

## Performance workload

The three-backend simulation in `tests/benchmarks/native_simulation.bl`
exercises a packed integer array, vector motion, and packed-record updates.
Compare the same source-free program image under the VM, MIR, and its
published generated C module. Use `blitprof --bytecode` with `--no-jit`,
`--jit`, and `--aot MODULE` respectively.
Verify the simulation's checksum and final position on every run and retain
the native-call and fallback counts with the timings.

```sh
python3 -B tools/benchmark_release.py --profiler /path/to/blit-sdk/bin/blitprof \
    --output /path/to/results --runs 3 --perf
```

Use `--perf` on Linux to retain user-space cycles, instructions, branches and
branch misses. The results include the raw profiler JSON, frame timings,
hardware-counter CSV, workload copies, binary hash and run commands. Linux
rendering defaults to SDL's offscreen video driver. Windows and macOS use SDL's
platform default. You can set `SDL_VIDEODRIVER` and `SDL_GPU_DRIVER` to select
the rendering drivers for a run.

The **Blit macOS benchmarks** workflow runs a full trial on a standard Apple
Silicon runner. Dispatch it with a platform qualification run ID and the
SHA-256 of its `blit-macos-arm64-sdk.tar.gz` archive. It reuses the SDK and
records the graphics adapter alongside the benchmark results.

The recorded run used GCC 16.2 with `-O3 -DNDEBUG`, an AMD Ryzen 7 1700X, and a
Radeon RX 6600 with Mesa RADV 26.3.2. Three trials covered 100,000 packed moving
records, 5,000 entities and 7,168 replacements, 385 Box2D bodies over 56 steps,
256 coroutines, and a 25,169,244-byte save and reload. Eight simulation steps
warmed the workload before 48 further steps. The whole-program timing includes
setup, warmup and teardown.

The rendering trials drew 10,000 sprites per frame with a scrolling tilemap,
canvas, mask and 512 repeat image loads during setup. A separate trial drew
100,000 moving particles with trails. Each rendering trial excluded 20 warmup
frames and retained 50 sprite or 60 particle frames. The profiler recorded two
passes for each renderer workload, one for throughput and one that waited for
GPU fences.

| Metric | Baseline median | Optimized median |
| --- | ---: | ---: |
| Simulation main-thread CPU per run | 7,267.109 ms | 6,931.082 ms |
| Sprite throughput frame wall time | 65.618 ms | 63.766 ms |
| Sprite throughput main-thread CPU per frame | 64.477 ms | 62.644 ms |
| Particle throughput frame wall time | 21.760 ms | 20.966 ms |
| Particle throughput main-thread CPU per frame | 21.491 ms | 20.805 ms |
| Sprite fenced submission completion per frame | 1.031 ms | 1.031 ms |
| Particle fenced submission completion per frame | 4.991 ms | 4.976 ms |

Medians pool the three trials for frame measurements and use the three run
totals for simulation. Fence values measure submission to observed completion
and include driver and queue time. The hardware counters cover the entire
profiled process, including compilation. The VM change removed duplicate
handle validation on successful argument binding and cleared only the argument
slots used by each call. Managed allocation counts per trial were 112,562 for
simulation, 518 for sprites and 12 for particles, with matching releases.

The packaged particle stress example also ran directly through the release
player with `--benchmark`. After 21 warmup intervals per trial, it recorded 60
intervals in each of three trials. The pooled median was 20.812 ms on the same
Linux host. This mode samples frame intervals without the profiler's
per-call or GPU-fence instrumentation.

The current stress example advances the main particle pool once per frame
before replenishing it. Three alternating trials per version used the same
release profiler and checked all 100,000 particles in every sampled frame.
The pooled median frame wall time was 21.447 ms with automatic synchronization
and 16.939 ms with the explicit frame step. Median thread CPU went from
21.103 ms to 16.702 ms. Both versions kept the same managed allocation count.
