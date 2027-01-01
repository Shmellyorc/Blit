#!/usr/bin/env bash
# Exercise a native SDK without depending on cross-job artifact storage.
set -euo pipefail

if [[ "$RUNNER_OS" != macOS ]]; then
  python -B tools/ci/native_receipt.py receipt "$BLIT_TARGET" "$RUNNER_TEMP/blit-install/sdk"
  exit
fi

# The native tools were built and tested first. Build the companion slice
# from the same sources, then execute the assembled tools on this runner.
export MACOSX_DEPLOYMENT_TARGET=13.0 SDL_GPU_DRIVER=metal
if [[ "$BLIT_TARGET" == macos-x64 ]]; then
  arch=arm64
  triplet=arm64-osx
  intel=sdk
  silicon=companion
else
  arch=x86_64
  triplet=x64-osx
  intel=companion
  silicon=sdk
fi
overlay="$RUNNER_TEMP/blit-triplets"
config="external-vcpkg/triplets/$triplet.cmake"
if [[ ! -f "$config" ]]; then config="external-vcpkg/triplets/community/$triplet.cmake"; fi
cp "$config" "$overlay/$triplet.cmake"
printf '\nset(VCPKG_OSX_DEPLOYMENT_TARGET 13.0)\nset(ENV{MACOSX_DEPLOYMENT_TARGET} 13.0)\n' >> "$overlay/$triplet.cmake"
cmake -S . -B other -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
  -DCMAKE_SYSTEM_NAME=Darwin "-DCMAKE_SYSTEM_PROCESSOR=$arch" "-DCMAKE_OSX_ARCHITECTURES=$arch" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DBLIT_SDL3_RELEASE_PROFILE=Blit \
  "-DCMAKE_TOOLCHAIN_FILE=$PWD/external-vcpkg/scripts/buildsystems/vcpkg.cmake" \
  "-DVCPKG_MANIFEST_DIR=$PWD/tools/ci" "-DVCPKG_TARGET_TRIPLET=$triplet" "-DVCPKG_OVERLAY_TRIPLETS=$overlay"
cmake --build other --parallel 3 2>&1 | tee "$RUNNER_TEMP/other-link.log"
if grep -Eq "built for newer .*macOS.*than being linked" "$RUNNER_TEMP/other-link.log"; then exit 1; fi
cmake --install other --prefix "$PWD/companion"
python -B tools/ci/dependency_notices.py "other/vcpkg_installed/$triplet" companion/DEPENDENCIES.txt
python -B tools/ci/check_sdk.py companion
python -B tools/macos_universal.py --sdk --intel-sdk "$intel" --arm-sdk "$silicon" --output assembled
python -B tools/package_texture_font_editor.py --sdk assembled/sdk --target macos-universal
archive="$RUNNER_TEMP/universal.tar.gz"
tar -czf "$archive" -C assembled sdk
shasum -a 256 "$archive"
mkdir installed
tar -xzf "$archive" -C installed
sdk="$PWD/installed/sdk"
python -B tools/ci/check_sdk.py "$sdk"
player="$sdk/share/blit/targets/macos-universal/bin/blit-player"
cmp "$sdk/bin/blit-player" "$player"
cmp "$sdk/share/blit/fontedit/org.blit.fontedit.app/Contents/MacOS/game-org.blit.fontedit" "$player"
test -x "$sdk/bin/fontedit"
sh -n "$sdk/bin/fontedit"
for lib in "$sdk"/lib/*.a; do lipo "$lib" -verify_arch x86_64 arm64; done
python -B tools/ci/native_receipt.py receipt macos-universal "$sdk"
python -B tests/project_init.py "$sdk/bin/blit" https://raw.githubusercontent.com/Shmellyorc/Blit/main/schemas/blit.project.schema.json
python -B tests/language_server.py "$sdk/bin/blitls" "$sdk/bin/blit"
python -B tests/crash_report.py "$sdk/bin/blit"
python -B tests/release_examples.py --build-only "$sdk/bin/blit" "$PWD" "$RUNNER_TEMP/games"
mv "$RUNNER_TEMP/games" "$RUNNER_TEMP/Moved games"
for app in "$RUNNER_TEMP/Moved games"/*/*.app; do
  cmp "$player" "$app/Contents/MacOS/game-$(basename "$app" .app)"
done
options=()
if [[ "$BLIT_GRAPHICS_AVAILABLE" != true ]]; then options+=(--headless); fi
python -B tests/release_examples.py --verify-only "$RUNNER_TEMP/Moved games" "${options[@]}"
