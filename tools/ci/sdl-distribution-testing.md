# Testing an alternate SDL3 package

This integration branch can use a local official SDL3 package or a blit-sdl3 candidate. Provide the exact CMake package directory and upstream version. The selected package must include the static SDL library.

```sh
cmake -S . -B build-sdl-check -DCMAKE_BUILD_TYPE=Release \
  -DBLIT_SDL3_CONFIG_DIR=/path/to/sdk/lib/cmake/SDL3 \
  -DBLIT_SDL3_VERSION=3.4.18 -DBLIT_GPU_TESTS=ON
cmake --build build-sdl-check --config Release
ctest --test-dir build-sdl-check -C Release --output-on-failure
```

Use a separate build directory for each package, and retain the archive checksum and downstream commit with the results. Omitting the selector retains regular package discovery and the pinned upstream source fallback.
