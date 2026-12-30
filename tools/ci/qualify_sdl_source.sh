#!/usr/bin/env bash
# Build the reviewed downstream source for Linux qualification only.
set -euo pipefail
checkout=$(realpath "${1:?SDL source checkout required}")
root=$(realpath -m "${2:?fresh qualification directory required}")
mkdir "$root"

revision=be72d62fd03dcbda8bd4f38e35ce5e254d73ab0c
parent=982f45e4c88b3a4aa37c34621ce3e396a7225f34
upstream=4efb4a0d95e8187a77f2574d197e6843e483c5bf
label=SDL-3.4.22-release-3.4.22-19-gbe72d62fd
export GIT_NO_REPLACE_OBJECTS=1

verify_digest() {
    local actual
    actual=$(sha256sum)
    [[ "${actual%% *}" == "$1" ]] || { echo "Unexpected digest for $2" >&2; return 1; }
    printf '%s  %s\n' "$1" "$2"
}

cmp licenses/sdl3.txt "$checkout/LICENSE.txt"
verify_digest ba878d743a30115a7feb386352d3f0b526d4dcc83333678dfa3c678603270290 production-pin <tools/BlitSDL3Release.cmake
cd "$checkout"
test "$(git rev-parse HEAD)" = "$revision"
test "$(git show -s --format=%P HEAD)" = "$parent"
test "$(git rev-parse HEAD~19)" = "$upstream"
test "$(git rev-parse 'HEAD^{tree}')" = 8807bc6d69f669049670ad0faea82d2d193b34b2
git cat-file commit HEAD | verify_digest 439f0cb0fefea9876b53e1f447c471200c796c028779d2810ba47fb1cc49eb28 commit
git ls-tree -rz --full-tree HEAD | verify_digest 7993cf9f7e9bdaf9a90135051ff892c4c6fe50de0f519b2f78c8489c2e944d87 source
git diff --no-ext-diff --no-textconv --no-color --abbrev=9 --src-prefix=a/ --dst-prefix=b/ \
    --diff-algorithm=myers --unified=3 HEAD^ HEAD |
    verify_digest 75c8c4295d40188f88dad0075386df6cd85aa8ed0eaf417e390d70bb9a364779 vulkan.patch
printf 'Upstream %s\nRollback %s\nCandidate %s\n' "$upstream" "$parent" "$revision"

# Build only committed files. Keep compiler outputs outside both checkouts.
mkdir "$root/source"
git archive "$revision" | tar -x -C "$root/source"
cd "$root/source"
sha256sum --check <<'DIGESTS'
1c040b8271b37e5076359f8fd54240e371114112924d2df81ef87c7d6a1dfdfd  LICENSE.txt
9bbf15cf28ddc25748f93e1fecd898d8ec453ed8baa5f4d16219848298d03e88  downstream/cmake/Blit.cmake
22f87635f75ed1bd9078796e9357e518b55b147ec3bd93620fbe38cf3fd01667  downstream/cmake/Distribution.cmake
1e80a1c813af9972ee74168454d7e74ca5cc459d60c3b283ebbd979b21fca130  src/gpu/vulkan/SDL_gpu_vulkan.c
a6e70fdb3c080881d98b4f2a4610f174d9397b86804da55e842cb97518c73147  downstream/gpu/gpu.c
DIGESTS
uname -m
cc --version
cmake --version
cmake -S . -B "$root/build" -G Ninja \
    -C downstream/cmake/Distribution.cmake -C downstream/cmake/Blit.cmake \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib "-DSDL_REVISION=$label" "-DCMAKE_INSTALL_PREFIX=$root/install"
cmake --build "$root/build" --parallel 3
cmake --install "$root/build"
cmp LICENSE.txt "$root/install/share/licenses/SDL3/LICENSE.txt"
grep -F "$label" "$root/install/include/SDL3/SDL_revision.h"
grep -aFq "$label" "$root/install/lib/libSDL3.a"
cd "$root"
# Cover the headers and package configuration as well as the linked archive.
find install -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum >install.sha256
sha256sum build/CMakeCache.txt install.sha256 install/lib/libSDL3.a install/lib/libSDL3.so \
    install/include/SDL3/SDL_revision.h install/share/licenses/SDL3/LICENSE.txt | tee SHA256SUMS
cmake -S source/downstream/gpu -B probe -G Ninja -DCMAKE_BUILD_TYPE=Release \
    "-DSDL3_DIR=$root/install/lib/cmake/SDL3"
cmake --build probe --parallel 2
glslc -fshader-stage=compute source/downstream/gpu/storage.comp -o storage.spv
SDL_VIDEODRIVER=offscreen SDL_VIDEO_DRIVER=offscreen probe/blit-sdl-gpu vulkan storage.spv
sha256sum --check SHA256SUMS
sha256sum --quiet --check install.sha256
