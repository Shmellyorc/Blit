# Testing an alternate SDL3 package

Select the pinned blit-sdl3 3.4.22-r1 release with `BLIT_SDL3_RELEASE_PROFILE=Blit` or `Full`. CMake downloads the SDK for the configured target, checks the archive's SHA-256, and links the exact SDL 3.4.22 static library. SDKs are available for Linux and Windows x64 and ARM64, and Universal macOS.

```sh
cmake -S . -B build-sdl-blit -DCMAKE_BUILD_TYPE=Release \
  -DBLIT_SDL3_RELEASE_PROFILE=Blit -DBLIT_GPU_TESTS=ON
cmake --build build-sdl-blit --config Release
ctest --test-dir build-sdl-blit -C Release --output-on-failure
```

To test a local package, supply the exact SDL3 CMake package directory and version in a fresh build directory with `BLIT_SDL3_CONFIG_DIR` and `BLIT_SDL3_VERSION`. The package must include the SDL static library. With both package selectors empty, Blit uses normal package discovery and its pinned upstream source fallback.

Use separate build directories for comparisons and retain the archive checksum and downstream commit with the results.
