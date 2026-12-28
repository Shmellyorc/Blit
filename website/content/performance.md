## Execution backends

The [native simulation](https://github.com/Shmellyorc/Blit/blob/06c061bfbc04ce9464c6a714428377fd37106818/tests/benchmarks/native_simulation.bl) runs 80 passes over 50,000 packed integer values and advances 1,200 bodies for 180 steps each. The program checks the final position, age and checksum (1,938,039,632).

| Publishing backend | Median wall time | Range |
| --- | --- | --- |
| Register VM | 4,283.90 ms | 4,271.36–4,361.44 ms |
| MIR JIT | 88.70 ms | 83.48–89.95 ms |
| Generated C | 47.88 ms | 45.61–50.15 ms |

These are full process times on a Ryzen 7 1700X running PikaOS 4 x86-64 with GCC 16.2, a CMake Release build and MIR enabled at revision `06c061bfbc04ce9464c6a714428377fd37106818`. To reproduce the original measurement with that revision, copy the workload to `main.bl` in an empty project and set `package.embedded` to false in its legacy `publish.json`. On the current SDK, select the same option in `blit.project`. Build three packages in turn using `blit build --backend vm`, `--backend jit` and `--backend aot`. For each, discard one warm-up and time five separate launches with a monotonic clock, from starting the player through process exit.

The times include startup and any first-call compilation. They exclude publishing. This workload concentrates arithmetic in eligible functions. A game that spends most of its time in drawing or audio can have a very different profile.

## Asset loading and spatial queries

The following measurements used the same local CPU and OS. Each tests one operation in isolation.

- **Preloading** · Seven warm-filesystem runs with four 2,048 × 2,048 images at `06daf229f59b93b0dfcd28fd4b8b56f9943cd1a3`. Median caller time was 228.92 ms for direct loading and 0.23 ms for queueing a preload. All four preloaded images were ready after 231.71 ms. The advantage was getting control back on the game thread sooner.
- **Spatial queries** · Five trials at `2fefa0e343fad1f1b03dde77cbf954697c93dba9` compared the native tree with a linear C scan over 16,384 objects. Median time for 8,192 queries was 8.09 ms with the index and 858.04 ms with the scan. The index used 3,850,960 bytes. The balance depends on scene density and update rate.

### Asset caching in the Blit 0.3.0 SDK

In three paired Linux Vulkan runs, a 60-transition scene replay loaded and released the same image, decoded sound and font in each scene. With [asset caching and idle eviction](https://github.com/Shmellyorc/Blit/commit/bd7cd381365d37b4eb656eb03844721b4786ff56), median process time fell from 765.4 ms to 264.4 ms. Texture uploads fell from 720 to 12. Median peak process memory rose by 736 KiB while the cache kept idle resources ready for reuse.

The same replay on an RX 6600 in headless Chromium measured 68.25 MiB of peak WebAssembly linear memory on WASM32 and 68.50 MiB on WASM64, with the same peak for each target before and after caching. These figures cover this repeated-load workload. A game that loads resources once can see a different balance.

## Save and package sizes

A byte count compares fixed outputs, so each fixture was measured once. At `4f81f69860fd2cb4b995529bed56403183e34627` the 4,096-boolean save fell from 4,122 bytes in v1 to 535 bytes in v2. Small game settings changed from 104 to 85 bytes. Data with little repetition may see little benefit.

In a two-profile packaging check at `e338abf96e2c87171207dcba1b8bc06116ee0ee1`, separate commands made 136 compression calls. A single invocation reused chunks and made 68. Both produced identical sidecars. These are debugger call counts for one comparison, not elapsed build times.
