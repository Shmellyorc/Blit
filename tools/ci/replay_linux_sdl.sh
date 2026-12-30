#!/usr/bin/env bash
# Exercise the installed Linux SDK, an independently staged player and moved games.
set -euo pipefail
sdk=$(realpath "${1:?installed SDK required}")
target=${2:?Linux target required}
work=$(realpath -m "${3:?fresh replay directory required}")
case "$target" in linux-x64|linux-arm64) ;; *) exit 2 ;; esac
mkdir "$work"
python3 -B tools/ci/check_sdk.py "$sdk"
cmp licenses/sdl3.txt "$sdk/share/blit/licenses/sdl3.txt"
python3 -B tools/stage_runtime.py --sdk "$sdk" --target "$target" \
    --output "$work/runtime" --notices "$sdk/share/blit/targets/$target/DEPENDENCIES.txt"
for app in "$sdk/bin/blit" "$sdk/bin/blit-player" "$work/runtime/$target/bin/blit-player"; do
    grep -aFq 'SDL-3.4.22-release-3.4.22-19-gbe72d62fd' "$app"
    sha256sum "$app"
done
tar -czf "$work/runtime.tar.gz" -C "$work/runtime" "$target"
mkdir "$work/installed" "$work/moved"
tar -xzf "$work/runtime.tar.gz" -C "$work/installed"
BLIT_RUNTIME_DIR="$work/installed" python3 -B tests/release_examples.py --build-only \
    "$sdk/bin/blit" "$PWD" "$work/examples"
tar -czf "$work/examples.tar.gz" -C "$work" examples
(cd "$work"; sha256sum runtime.tar.gz examples.tar.gz | tee SHA256SUMS)
tar -xzf "$work/examples.tar.gz" -C "$work/moved"
SDL_GPU_DRIVER=vulkan python3 -B tests/release_examples.py --verify-only "$work/moved/examples"
(cd "$work"; sha256sum --check SHA256SUMS)
