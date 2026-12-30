# SDL dependency configurations

Blit defaults to the pinned, SHA-256-verified `Blit` SDK profile. CMake
selects the release archive for Linux or Windows x64 or ARM64, or macOS
Universal, and links SDL statically. Use a separate build directory for
each profile.

```sh
cmake -S . -B build-blit -DCMAKE_BUILD_TYPE=Release
cmake -S . -B build-full -DCMAKE_BUILD_TYPE=Release -DBLIT_SDL3_RELEASE_PROFILE=Full
cmake -S . -B build-official -DCMAKE_BUILD_TYPE=Release -DBLIT_SDL3_RELEASE_PROFILE=Official
```

`Official` uses an installed SDL3 3.4 package when available, with a
checksum-pinned official SDL source archive as the fallback. Add
`-DCMAKE_DISABLE_FIND_PACKAGE_SDL3=TRUE` to exercise that source build.
For a specific local package, pass its CMake package directory through
`BLIT_SDL3_CONFIG_DIR` and its exact version through `BLIT_SDL3_VERSION`.
The local package must include the static library.

For Windows release builds using vcpkg, select the matching
`x64-windows-static` or `arm64-windows-static` triplet. The published
blit-sdl3 libraries use the static release MSVC runtime. The Universal
library targets macOS 13 and later.

The daily release check qualifies newer immutable blit-sdl3 releases in a
separate platform workflow. It downloads and verifies the prospective SDK
for the test run. A pin update requires an explicit source change and release
qualification.

## Linux source qualification

The Linux source qualification workflow runs on the dedicated
`qualification/0.4.0-linux` branch. It checks out the reviewed
`Shmellyorc/blit-sdl3` commit at a depth of 20 to verify the upstream
base, the 18 replayed changes and the Vulkan correction. It checks the
production pin and upstream notice, builds the committed tree with the
distribution and Blit presets, and exercises Vulkan before linking Blit.
Both Linux architectures use that exact static library. A mismatch fails
qualification. The workflow records per-run checksums and publishes no SDK.

To reproduce the dependency check locally, run the following from the
Blit root with a Vulkan driver, Git, CMake, Ninja and glslc available.
Use a fresh output directory outside both source trees.

```sh
bash tools/ci/qualify_sdl_source.sh "$SDL_CHECKOUT" "$SDL_ROOT"
```

Configure a separate Blit build with
`-DBLIT_SDL3_CONFIG_DIR="$SDL_ROOT/install/lib/cmake/SDL3"` and
`-DBLIT_SDL3_VERSION=3.4.22`. After installation, run
`bash tools/ci/replay_linux_sdl.sh "$SDK" linux-x64 "$REPLAY"` with a
fresh output directory, substituting `linux-arm64` on ARM64.
To return to the production control, use a fresh build directory with
the default Blit profile and omit both overrides.
