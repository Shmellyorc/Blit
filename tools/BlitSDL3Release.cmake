# SDK archives from the qualified blit-sdl3 v3.4.22-r1 distribution.
set(BLIT_SDL3_RELEASE_VERSION "3.4.22")
set(blit_sdl3_release_tag "blit-sdl3-v3.4.22-r1")

if(BLIT_SDL3_VERSION AND NOT BLIT_SDL3_VERSION STREQUAL BLIT_SDL3_RELEASE_VERSION)
    message(FATAL_ERROR "The pinned blit-sdl3 distribution provides SDL ${BLIT_SDL3_RELEASE_VERSION}")
endif()

if(NOT BLIT_SDL3_RELEASE_PROFILE MATCHES "^(Full|Blit)$")
    message(FATAL_ERROR "BLIT_SDL3_RELEASE_PROFILE must be Full or Blit")
endif()

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" blit_sdl3_arch)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(blit_sdl3_target macos-universal)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    if(CMAKE_C_COMPILER_ARCHITECTURE_ID)
        string(TOLOWER "${CMAKE_C_COMPILER_ARCHITECTURE_ID}" blit_sdl3_arch)
    endif()
    set(blit_sdl3_platform windows)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(blit_sdl3_platform linux)
endif()

if(blit_sdl3_platform)
    if(blit_sdl3_arch MATCHES "^(x86_64|amd64|x64)$")
        set(blit_sdl3_target "${blit_sdl3_platform}-x64")
    elseif(blit_sdl3_arch MATCHES "^(aarch64|arm64)$")
        set(blit_sdl3_target "${blit_sdl3_platform}-arm64")
    endif()
endif()

if(NOT blit_sdl3_target)
    message(FATAL_ERROR "No blit-sdl3 SDK for ${CMAKE_SYSTEM_NAME} ${blit_sdl3_arch}")
endif()

set(blit_sdl3_hash_linux-arm64-Blit "697b79e4c9bf60e17b52103616c7b3e3c5f4a88f15442aed85f87874d7c4cc3f")
set(blit_sdl3_hash_linux-arm64-Full "218c64e10849f1575e59f0ae22c7db1b6904c3fc90fc8eae0edecc998f085d42")
set(blit_sdl3_hash_linux-x64-Blit "0a32eabf46499e7a98d33f5911bf2104c7723ba88a15e209bb1daed1cbd77e60")
set(blit_sdl3_hash_linux-x64-Full "4933a56cb7f887402e01699acbdad4f8a753bd6ba3c8b68c0d270cc28074bccc")
set(blit_sdl3_hash_macos-universal-Blit "3b1f7d7f8f39addb21103ff3d21a4044fd818c34e8c85992e5173b6c238ea22d")
set(blit_sdl3_hash_macos-universal-Full "4ee7f438fc1f5160d2fda3e2122d6d9bb31fde5f2b11255d4023335fa2fb219b")
set(blit_sdl3_hash_windows-arm64-Blit "9945b1c387cdbd7550c18d99234eb72123bbd1470e49415aa225644a017ac26a")
set(blit_sdl3_hash_windows-arm64-Full "5467c2ae91994a7af1ac083d7ad60ad0479299d08b9a7815d6a6f6330e7a18a4")
set(blit_sdl3_hash_windows-x64-Blit "777616a3fe25497e43ffb98321d484dc8df9e68e99ba39ddd6dd6db507b29964")
set(blit_sdl3_hash_windows-x64-Full "a74c58212138311dec3af1c2d0a0cf81c11a04753ed878dc89b2015a3afaee33")

set(blit_sdl3_archive "blit-sdl3-candidate-${blit_sdl3_target}-${BLIT_SDL3_RELEASE_PROFILE}.tar.gz")
set(blit_sdl3_hash "${blit_sdl3_hash_${blit_sdl3_target}-${BLIT_SDL3_RELEASE_PROFILE}}")
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(blit_sdl3_release
    URL "https://github.com/Shmellyorc/blit-sdl3/releases/download/${blit_sdl3_release_tag}/${blit_sdl3_archive}"
    URL_HASH "SHA256=${blit_sdl3_hash}")
FetchContent_MakeAvailable(blit_sdl3_release)

file(GLOB_RECURSE blit_sdl3_configs LIST_DIRECTORIES FALSE
    "${blit_sdl3_release_SOURCE_DIR}/SDL3Config.cmake")
list(LENGTH blit_sdl3_configs blit_sdl3_config_count)
if(NOT blit_sdl3_config_count EQUAL 1)
    message(FATAL_ERROR "Expected one SDL3Config.cmake in ${blit_sdl3_archive}")
endif()
get_filename_component(BLIT_SDL3_RELEASE_CONFIG_DIR "${blit_sdl3_configs}" DIRECTORY)
