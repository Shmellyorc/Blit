#!/usr/bin/env bash
# Run both software rendering paths on the packaged SDK in a headless browser.
set -euo pipefail
sdk=$(realpath "${1:?installed SDK required}")
target=${2:?browser target required}
renderer=${3:?browser renderer required}
case "$target" in web-wasm32|web-wasm64) ;; *) exit 2 ;; esac
chrome=$(command -v "${CHROMIUM:-google-chrome}")
args=(--blit "$sdk/bin/blit" --runtime-dir "$sdk/share/blit/targets" --target "$target"
      --chromium "$chrome" --renderer "$renderer"
      --browser-flag=--disable-background-networking --browser-flag=--disable-dev-shm-usage
      --browser-flag=--enable-unsafe-swiftshader)
fallback=()
case "$renderer" in
    webgpu)
        # Keep the Vulkan loader, compositor and WebGPU on Chrome's SwiftShader.
        # Host driver discovery can lose the device on the first canvas resize.
        driver="$(dirname "$(realpath "$chrome")")/vk_swiftshader_icd.json"
        test -r "$driver" || { echo "Missing Chrome Vulkan driver manifest: $driver" >&2; exit 1; }
        export VK_DRIVER_FILES="$driver" VK_ICD_FILENAMES="$driver"
        args+=(--browser-flag=--enable-features=Vulkan --browser-flag=--use-angle=vulkan
               --browser-flag=--use-vulkan=swiftshader --browser-flag=--enable-unsafe-webgpu
               --browser-flag=--use-webgpu-adapter=swiftshader)
        ;;
    webgl2)
        args+=(--browser-flag=--use-angle=swiftshader)
        fallback+=(--simulate-no-adapter)
        ;;
    *) exit 2 ;;
esac
sha256sum "$sdk/bin/blit" "$sdk/share/blit/targets/$target/bin/blit-player.wasm"
python3 -B -u tests/browser_runtime.py "${args[@]}" "${fallback[@]}"
python3 -B -u tests/browser_examples.py "${args[@]}"
