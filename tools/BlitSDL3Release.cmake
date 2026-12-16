# SDK archives from the qualified blit-sdl3 v3.4.22-r2 distribution.
set(BLIT_SDL3_RELEASE_VERSION "3.4.22")
set(blit_sdl3_release_tag "blit-sdl3-v3.4.22-r2")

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

set(blit_sdl3_hash_linux-arm64-Blit "7a9973997546b00a7103167dad86e5e4d477837cc163cf1908d01a7872f297eb")
set(blit_sdl3_hash_linux-arm64-Full "02e40a6ed6d38610c57541113b8a4698d6c70f7748b15ecf4b18c0a0e23c75ba")
set(blit_sdl3_hash_linux-x64-Blit "46268f72de8e4789b91d305e5055490957420f49e1c92be66612166f33a92727")
set(blit_sdl3_hash_linux-x64-Full "fccd35d981c4da1c354c64691304c9e5bceb4a22347f4a527f6b0f5ba33c172a")
set(blit_sdl3_hash_macos-universal-Blit "92eeae2adc5887d6343b224dd22f09fc27fa8f6bc71812dc138623da3d8b079f")
set(blit_sdl3_hash_macos-universal-Full "a4ae1d92ea2a2faf9cf3aba3ed1ba34e6fe0c9debdc7c7aec8efe6dfbd743feb")
set(blit_sdl3_hash_windows-arm64-Blit "1802245958d83c999f4e1049eac3013b15ba3d725924242203e260993d1465d7")
set(blit_sdl3_hash_windows-arm64-Full "5ccdfe3e6a3aabc4bd3d35ee2ec40b821e0619daf9186fb9346600be78bba34a")
set(blit_sdl3_hash_windows-x64-Blit "cce1079fda394167025b01425bc20cdeecee618c7a0bb1d52ac0d738f1c13e0f")
set(blit_sdl3_hash_windows-x64-Full "87081d68e4ba574ca271ebd14f92e72b98c09e85a17ec0d4d1a1cd1001feaa37")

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
