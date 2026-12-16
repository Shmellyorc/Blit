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
