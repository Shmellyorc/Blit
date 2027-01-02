cmake_minimum_required(VERSION 3.22)
project(Blit VERSION 0.4.0 LANGUAGES C)
if(VCPKG_TOOLCHAIN OR EMSCRIPTEN)
    # Static dependency targets can require the C++ link driver.
    enable_language(CXX)
endif()
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    include(CMakePushCheckState)
    include(CheckCSourceCompiles)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_FLAGS "/std:c17 /experimental:c11atomics")
    check_c_source_compiles([=[
        #include <stdint.h>
        #include <stdatomic.h>

        int main(void)
        {
            _Atomic uint64_t counter = 0;
            return (int)atomic_fetch_add_explicit(&counter, 1, memory_order_relaxed);
        }
    ]=] BLIT_MSVC_C_ATOMICS)
    cmake_pop_check_state()
    if(NOT BLIT_MSVC_C_ATOMICS)
        message(FATAL_ERROR "Blit requires MSVC C17 with /experimental:c11atomics")
    endif()
endif()

include(CTest)
option(BLIT_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
option(BLIT_GPU_TESTS "Register integration tests that require a display and SDL GPU device" OFF)
option(BLIT_ENABLE_LOCALE "Build the ICU-backed localization library" ON)
set(BLIT_STEAM_SDK "" CACHE PATH "Authorized Steamworks SDK directory (enables the optional bridge)")
set(BLIT_STEAM_LIBRARY "" CACHE FILEPATH "Override the Steamworks bridge's SDK link library")
option(BLIT_ENABLE_MIR "Build the optional MIR JIT compiler" OFF)
option(BLIT_DESKTOP_TESTS "Register Linux desktop dialog integration tests using Xvfb and Zenity" OFF)
option(BLIT_AUDIO_DEVICE_TESTS "Register Linux PulseAudio playback and monitor capture tests" OFF)
option(BLIT_REQUIRE_INTEROP_TESTS "Require Python, Pillow WebP and OpenSSL for release tests" OFF)

if(BLIT_REQUIRE_INTEROP_TESTS AND NOT BUILD_TESTING)
    message(FATAL_ERROR "BLIT_REQUIRE_INTEROP_TESTS requires BUILD_TESTING")
endif()

set(BLIT_SDL3_CONFIG_DIR "" CACHE PATH "Exact SDL3 CMake package directory")
set(BLIT_SDL3_VERSION "" CACHE STRING "Required SDL3 version when selecting a package")
set(BLIT_SDL3_RELEASE_PROFILE "Blit" CACHE STRING "SDL3 dependency: Blit, Full or Official")
set_property(CACHE BLIT_SDL3_RELEASE_PROFILE PROPERTY STRINGS Blit Full Official)
if(NOT BLIT_SDL3_RELEASE_PROFILE MATCHES "^(Blit|Full|Official)?$")
    message(FATAL_ERROR "BLIT_SDL3_RELEASE_PROFILE must be Blit, Full or Official")
endif()
if(EMSCRIPTEN)
    include("${CMAKE_CURRENT_SOURCE_DIR}/tools/BlitWebRuntime.cmake")
elseif(NOT BLIT_SDL3_CONFIG_DIR AND BLIT_SDL3_RELEASE_PROFILE MATCHES "^(Blit|Full)$")
    if(MSVC AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
        set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
    endif()
    include(FetchContent)
    include("${CMAKE_CURRENT_SOURCE_DIR}/tools/BlitSDL3Release.cmake")
    set(BLIT_SDL3_CONFIG_DIR "${BLIT_SDL3_RELEASE_CONFIG_DIR}")
    set(BLIT_SDL3_VERSION "${BLIT_SDL3_RELEASE_VERSION}")
endif()

find_package(ZLIB 1.2.11 REQUIRED)
if(NOT EMSCRIPTEN)
    find_package(zstd 1.5 CONFIG REQUIRED)
    find_package(CURL 8.16 REQUIRED)
endif()
find_package(libzip 1.12 CONFIG QUIET)
if(NOT TARGET libzip::zip)
    include(FetchContent)
    function(blit_fetch_libzip)
        set(BUILD_SHARED_LIBS OFF)
        set(BUILD_TOOLS OFF)
        set(BUILD_REGRESS OFF)
        set(BUILD_OSSFUZZ OFF)
        set(BUILD_EXAMPLES OFF)
        set(BUILD_DOC OFF)
        set(LIBZIP_DO_INSTALL OFF)
        set(ENABLE_BZIP2 OFF)
        set(ENABLE_LZMA OFF)
        set(ENABLE_ZSTD OFF)
        set(ENABLE_COMMONCRYPTO OFF)
        set(ENABLE_GNUTLS OFF)
        set(ENABLE_OPENSSL OFF)
        set(ENABLE_WINDOWS_CRYPTO OFF)
        FetchContent_Declare(blit_libzip
            URL https://libzip.org/download/libzip-1.12.1.tar.xz
            URL_HASH SHA256=c40062022a1963c80573d48f6070792297cecd7c6bffe3aefcac0d8b9bee8913)
        FetchContent_MakeAvailable(blit_libzip)
    endfunction()
    blit_fetch_libzip()
endif()
if(EMSCRIPTEN)
    set(BLIT_ZSTD_TARGET libzstd_static)
elseif(TARGET zstd::libzstd_static)
    set(BLIT_ZSTD_TARGET zstd::libzstd_static)
else()
    set(BLIT_ZSTD_TARGET zstd::libzstd_shared)
endif()

include(FetchContent)
if(BLIT_ENABLE_MIR)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
       NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|aarch64|arm64)$")
        message(FATAL_ERROR "The Blit MIR backend currently supports Linux x86-64 and ARM64 builds")
    endif()
    FetchContent_Declare(blit_mir
        URL https://codeload.github.com/vnmakarov/mir/tar.gz/b1360f38e4e041b3f79a34e4ddee965214b5eace
        URL_HASH SHA256=0c033c0f972254fe8ad419f4be1fd29aa5b565fdec02b54fda400b06e61741fc
        SOURCE_SUBDIR blit-unused)
    FetchContent_MakeAvailable(blit_mir)
    add_library(blit_mir STATIC "${blit_mir_SOURCE_DIR}/mir.c" "${blit_mir_SOURCE_DIR}/mir-gen.c")
    target_include_directories(blit_mir SYSTEM PUBLIC "${blit_mir_SOURCE_DIR}")
    set_target_properties(blit_mir PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
    target_compile_options(blit_mir PRIVATE -fsigned-char)
endif()

FetchContent_Declare(blit_pcre2
    URL https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.49/pcre2-10.49.tar.gz
    URL_HASH SHA256=929f0b20e62879252a15886b06c89f1edef61a363cbd5826fb041080a5e557ae
    SOURCE_SUBDIR src)
FetchContent_MakeAvailable(blit_pcre2)
function(blit_add_pcre2)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_STATIC_LIBS ON)
    set(PCRE2_BUILD_PCRE2GREP OFF)
    set(PCRE2_BUILD_TESTS OFF)
    set(PCRE2_SUPPORT_JIT OFF)
    add_subdirectory("${blit_pcre2_SOURCE_DIR}" "${blit_pcre2_BINARY_DIR}" EXCLUDE_FROM_ALL)
endfunction()
blit_add_pcre2()
FetchContent_Declare(blit_enet
    URL https://codeload.github.com/lsalzman/enet/tar.gz/refs/tags/v1.3.18
    URL_HASH SHA256=28603c895f9ed24a846478180ee72c7376b39b4bb1287b73877e5eae7d96b0dd
    SOURCE_SUBDIR include)
FetchContent_MakeAvailable(blit_enet)
add_subdirectory("${blit_enet_SOURCE_DIR}" "${blit_enet_BINARY_DIR}" EXCLUDE_FROM_ALL)
target_include_directories(enet SYSTEM INTERFACE "${blit_enet_SOURCE_DIR}/include")
find_package(box2d 3.2.0 EXACT CONFIG QUIET)
if(NOT TARGET box2d::box2d)
    function(blit_fetch_box2d)
        set(BUILD_SHARED_LIBS OFF)
        set(BOX2D_SANITIZE ${BLIT_SANITIZERS})
        FetchContent_Declare(blit_box2d
            URL https://codeload.github.com/erincatto/box2d/tar.gz/refs/tags/v3.2.0
            URL_HASH SHA256=ffec747b27a2267016f8d0240d658c82d187fb2271fa0f69fcbe53fbc067180d)
        FetchContent_MakeAvailable(blit_box2d)
    endfunction()
    blit_fetch_box2d()
endif()
set(BLIT_SDL3_TARGET SDL3::SDL3)
if(EMSCRIPTEN)
    set(BLIT_SDL3_TARGET SDL3::SDL3-static)
elseif(BLIT_SDL3_CONFIG_DIR)
    if(NOT BLIT_SDL3_VERSION OR NOT EXISTS "${BLIT_SDL3_CONFIG_DIR}/SDL3Config.cmake")
        message(FATAL_ERROR "Set BLIT_SDL3_VERSION and provide an SDL3Config.cmake directory")
    endif()
    set(SDL3_DIR "${BLIT_SDL3_CONFIG_DIR}")
    find_package(SDL3 "${BLIT_SDL3_VERSION}" EXACT CONFIG REQUIRED COMPONENTS SDL3-static
        PATHS "${BLIT_SDL3_CONFIG_DIR}" NO_DEFAULT_PATH)
    file(REAL_PATH "${BLIT_SDL3_CONFIG_DIR}/SDL3Config.cmake" blit_requested_sdl_config)
    file(REAL_PATH "${SDL3_CONFIG}" blit_found_sdl_config)
    if(NOT blit_requested_sdl_config STREQUAL blit_found_sdl_config)
        message(FATAL_ERROR "CMake selected an unexpected SDL3 configuration: ${SDL3_CONFIG}")
    endif()
    set(BLIT_SDL3_TARGET SDL3::SDL3-static)
else()
    find_package(SDL3 3.4 CONFIG QUIET)
endif()
if(NOT TARGET SDL3::SDL3 AND NOT BLIT_SDL3_CONFIG_DIR)
    function(blit_fetch_sdl)
        set(SDL_SHARED OFF)
        set(SDL_STATIC ON)
        set(SDL_TESTS OFF)
        set(SDL_TEST_LIBRARY OFF)
        set(SDL_EXAMPLES OFF)
        set(SDL_INSTALL OFF)
        FetchContent_Declare(blit_sdl
            URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
            URL_HASH SHA256=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3)
        FetchContent_MakeAvailable(blit_sdl)
    endfunction()
    blit_fetch_sdl()
endif()
FetchContent_Declare(blit_monocypher
    URL https://monocypher.org/download/monocypher-4.0.3.tar.gz
    URL_HASH SHA512=40904ada5c7ee4f7741733e38b69a30a4b0561cbffba5ffe7c2dce16136d540251ec0d9056ff606510d3b5b708fb8a40db7e0870d4a0b2dc17ba2bfb880f8965)
FetchContent_MakeAvailable(blit_monocypher)
FetchContent_Declare(blit_stb
    URL https://codeload.github.com/nothings/stb/tar.gz/21866938dc8288aec83f31bb02e655a0d3847cd7
    URL_HASH SHA256=53acae7521c3456309e5ca44a738819040e2c458b1a8e808d2950abbea5e146c)
FetchContent_MakeAvailable(blit_stb)
set(BLIT_STB_IMAGE_HEADER "${CMAKE_CURRENT_BINARY_DIR}/stb/blit_stb_image.h")
add_custom_command(OUTPUT "${BLIT_STB_IMAGE_HEADER}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/stb"
    COMMAND ${CMAKE_COMMAND} "-DSOURCE=${blit_stb_SOURCE_DIR}/stb_image.h"
        "-DOUTPUT=${BLIT_STB_IMAGE_HEADER}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_stb_image.cmake"
    DEPENDS "${blit_stb_SOURCE_DIR}/stb_image.h" "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_stb_image.cmake"
    VERBATIM)
FetchContent_Declare(blit_plutosvg
    URL https://codeload.github.com/sammycage/plutosvg/tar.gz/refs/tags/v0.0.8
    URL_HASH SHA256=49d5cfe772d3aa10cd4879f2f6e189f5083c08e4c8ea01bf3d5b87c97dfca7d2
    SOURCE_SUBDIR source)
FetchContent_Declare(blit_plutovg
    URL https://codeload.github.com/sammycage/plutovg/tar.gz/refs/tags/v1.3.3
    URL_HASH SHA256=2b0d17a6e016f47b86f9c00e2cb82600041b1ea1f7d2a00c2d46ae542cbfed3c
    SOURCE_SUBDIR source)
FetchContent_MakeAvailable(blit_plutosvg blit_plutovg)
# Include the decoder in the runtime archive so all player and AOT targets use it.
set(BLIT_SVG_INCLUDES "${blit_plutosvg_SOURCE_DIR}/source" "${blit_plutovg_SOURCE_DIR}/include")
set(BLIT_SVG_DEFINITIONS PLUTOSVG_BUILD_STATIC PLUTOVG_BUILD_STATIC)
set(BLIT_SVG_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/blit_plutosvg.c")
set(BLIT_RASTER_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/blit_plutovg_raster.c")
set(BLIT_RASTER_INPUT "${blit_plutovg_SOURCE_DIR}/source/plutovg-ft-raster.c")
add_custom_command(OUTPUT "${BLIT_SVG_SOURCE}" "${BLIT_RASTER_SOURCE}"
    COMMAND ${CMAKE_COMMAND} "-DSOURCE=${blit_plutosvg_SOURCE_DIR}/source/plutosvg.c"
        "-DRASTER=${BLIT_RASTER_INPUT}" "-DRASTER_OUTPUT=${BLIT_RASTER_SOURCE}"
        "-DOUTPUT=${BLIT_SVG_SOURCE}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_plutosvg.cmake"
    DEPENDS "${blit_plutosvg_SOURCE_DIR}/source/plutosvg.c" "${BLIT_RASTER_INPUT}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_plutosvg.cmake"
    VERBATIM)
add_library(blit_svg OBJECT "${BLIT_SVG_SOURCE}" "${BLIT_RASTER_SOURCE}")
foreach(source IN ITEMS blend canvas font matrix paint path rasterize surface ft-math ft-stroker)
    target_sources(blit_svg PRIVATE "${blit_plutovg_SOURCE_DIR}/source/plutovg-${source}.c")
endforeach()
target_include_directories(blit_svg SYSTEM PRIVATE ${BLIT_SVG_INCLUDES} "${blit_plutovg_SOURCE_DIR}/source")
target_compile_definitions(blit_svg PRIVATE ${BLIT_SVG_DEFINITIONS} PLUTOVG_DISABLE_FONT_FACE_CACHE_LOAD)
set_target_properties(blit_svg PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES POSITION_INDEPENDENT_CODE YES)
if(BLIT_SANITIZERS AND NOT MSVC AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(blit_svg PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
endif()
FetchContent_Declare(blit_miniaudio
    URL https://codeload.github.com/mackron/miniaudio/tar.gz/refs/tags/0.11.26
    URL_HASH SHA256=838ba55a21c9142adf7b76bdc4351e5cd8b7ae128f46b25ec25f94ae9969c600
    SOURCE_SUBDIR extras)
FetchContent_MakeAvailable(blit_miniaudio)
if(NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
endif()
set(BLIT_MINIAUDIO_HEADER "${CMAKE_CURRENT_BINARY_DIR}/miniaudio/miniaudio.h")
set(BLIT_REVERB_HEADER "${CMAKE_CURRENT_BINARY_DIR}/miniaudio/blit_verblib.h")
add_custom_command(OUTPUT "${BLIT_MINIAUDIO_HEADER}" "${BLIT_REVERB_HEADER}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/miniaudio"
    COMMAND ${CMAKE_COMMAND} "-DSOURCE=${blit_miniaudio_SOURCE_DIR}/miniaudio.h"
        "-DOUTPUT=${BLIT_MINIAUDIO_HEADER}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_miniaudio.cmake"
    DEPENDS "${blit_miniaudio_SOURCE_DIR}/extras/nodes/ma_reverb_node/verblib.h"
        "${blit_miniaudio_SOURCE_DIR}/miniaudio.h" "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_miniaudio.cmake"
    VERBATIM)
add_library(blit_miniaudio STATIC src/miniaudio_backend.c "${BLIT_MINIAUDIO_HEADER}" "${BLIT_REVERB_HEADER}")
target_include_directories(blit_miniaudio SYSTEM PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/miniaudio")
target_include_directories(blit_miniaudio SYSTEM PUBLIC "${blit_miniaudio_SOURCE_DIR}/extras/nodes/ma_reverb_node")
target_include_directories(blit_miniaudio SYSTEM PRIVATE "${blit_stb_SOURCE_DIR}")
target_compile_definitions(blit_miniaudio PUBLIC MA_NO_NULL)
if(NOT EMSCRIPTEN)
    target_link_libraries(blit_miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()
set_target_properties(blit_miniaudio PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES)
if(BLIT_SANITIZERS AND NOT MSVC AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(blit_miniaudio PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
endif()
if(NOT WIN32)
    target_link_libraries(blit_miniaudio PRIVATE m)
endif()

find_package(WebP CONFIG QUIET)
if(TARGET WebP::webp)
    set(BLIT_WEBP_TARGET WebP::webp)
else()
    find_path(BLIT_WEBP_INCLUDE_DIR webp/decode.h)
    find_library(BLIT_WEBP_LIBRARY NAMES webp)
    if(BLIT_WEBP_INCLUDE_DIR AND BLIT_WEBP_LIBRARY)
        add_library(blit_webp UNKNOWN IMPORTED)
        set_target_properties(blit_webp PROPERTIES
            IMPORTED_LOCATION "${BLIT_WEBP_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${BLIT_WEBP_INCLUDE_DIR}")
        set(BLIT_WEBP_TARGET blit_webp)
    else()
        function(blit_fetch_webp)
            set(BUILD_SHARED_LIBS OFF)
            foreach(tool IN ITEMS ANIM_UTILS CWEBP DWEBP GIF2WEBP IMG2WEBP VWEBP WEBPINFO LIBWEBPMUX WEBPMUX EXTRAS)
                set(WEBP_BUILD_${tool} OFF)
            endforeach()
            FetchContent_Declare(blit_webp
                URL https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz
                URL_HASH SHA256=e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564)
            FetchContent_MakeAvailable(blit_webp)
        endfunction()
        blit_fetch_webp()
        set(BLIT_WEBP_TARGET webp)
    endif()
endif()
add_library(blit_crypto STATIC "${blit_monocypher_SOURCE_DIR}/src/monocypher.c")
target_include_directories(blit_crypto SYSTEM PUBLIC "${blit_monocypher_SOURCE_DIR}/src")
set_target_properties(blit_crypto PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

# Emscripten's sysroot can contain a different FreeType port. Both browser
# widths must compile the same pinned sources, regardless of that cache.
set(BLIT_FREETYPE_VERSION 2.15.0)
if(VCPKG_TOOLCHAIN AND NOT EMSCRIPTEN)
    find_package(Freetype ${BLIT_FREETYPE_VERSION} EXACT REQUIRED)
elseif(NOT EMSCRIPTEN)
    find_package(Freetype ${BLIT_FREETYPE_VERSION} EXACT QUIET)
endif()
if(NOT EMSCRIPTEN AND TARGET Freetype::Freetype)
    # Matching headers alone do not rule out an old library in CMake's cache.
    if(NOT CMAKE_CROSSCOMPILING)
        include(CMakePushCheckState)
        include(CheckCSourceRuns)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES Freetype::Freetype)
        unset(BLIT_FREETYPE_MATCH CACHE)
        check_c_source_runs([=[
            #include <ft2build.h>
            #include FT_FREETYPE_H
            int main(void) {
                FT_Library lib;
                FT_Int major, minor, patch;
                if (FT_Init_FreeType(&lib)) return 1;
                FT_Library_Version(lib, &major, &minor, &patch);
                FT_Done_FreeType(lib);
                return major != FREETYPE_MAJOR || minor != FREETYPE_MINOR || patch != FREETYPE_PATCH;
            }
        ]=] BLIT_FREETYPE_MATCH)
        cmake_pop_check_state()
        if(NOT BLIT_FREETYPE_MATCH)
            message(FATAL_ERROR "Check the cached FreeType headers and library. Blit requires FreeType ${BLIT_FREETYPE_VERSION}.")
        endif()
    endif()
    set(BLIT_FREETYPE_TARGET Freetype::Freetype)
else()
    function(blit_fetch_freetype)
        set(BUILD_SHARED_LIBS OFF)
        set(FT_DISABLE_HARFBUZZ ON)
        set(FT_DISABLE_BZIP2 ON)
        set(FT_DISABLE_BROTLI ON)
        FetchContent_Declare(blit_freetype
            URL https://download-mirror.savannah.gnu.org/releases/freetype/freetype-${BLIT_FREETYPE_VERSION}.tar.xz
            URL_HASH SHA256=93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5)
        FetchContent_MakeAvailable(blit_freetype)
    endfunction()
    blit_fetch_freetype()
    set(BLIT_FREETYPE_TARGET freetype)
endif()

if(NOT EMSCRIPTEN)
    find_package(harfbuzz 4 CONFIG QUIET)
endif()
if(TARGET harfbuzz::harfbuzz)
    set(BLIT_HARFBUZZ_TARGET harfbuzz::harfbuzz)
else()
    if(NOT EMSCRIPTEN)
        find_path(BLIT_HARFBUZZ_INCLUDE_DIR hb.h PATH_SUFFIXES harfbuzz)
        find_library(BLIT_HARFBUZZ_LIBRARY NAMES harfbuzz)
    endif()
    if(BLIT_HARFBUZZ_INCLUDE_DIR AND BLIT_HARFBUZZ_LIBRARY)
        add_library(blit_harfbuzz UNKNOWN IMPORTED)
        set_target_properties(blit_harfbuzz PROPERTIES
            IMPORTED_LOCATION "${BLIT_HARFBUZZ_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${BLIT_HARFBUZZ_INCLUDE_DIR}")
        set(BLIT_HARFBUZZ_TARGET blit_harfbuzz)
    else()
        enable_language(CXX)
        function(blit_fetch_harfbuzz)
            set(BUILD_SHARED_LIBS OFF)
            set(HB_BUILD_SUBSET OFF)
            FetchContent_Declare(blit_harfbuzz
                URL https://github.com/harfbuzz/harfbuzz/releases/download/12.3.2/harfbuzz-12.3.2.tar.xz
                URL_HASH SHA256=6f6db164359a2da5a84ef826615b448b33e6306067ad829d85d5b0bf936f1bb8)
            FetchContent_MakeAvailable(blit_harfbuzz)
        endfunction()
        blit_fetch_harfbuzz()
        set(BLIT_HARFBUZZ_TARGET harfbuzz)
    endif()
endif()

function(blit_fetch_sheenbidi)
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_Declare(blit_sheenbidi
        URL https://codeload.github.com/Tehreer/SheenBidi/tar.gz/refs/tags/v3.1.0
        URL_HASH SHA256=623545ee563622f60e87a8bdb9c4ae708d979416dcaad10d497ac06c5cd5dac1)
    FetchContent_MakeAvailable(blit_sheenbidi)
endfunction()
blit_fetch_sheenbidi()

set(BLIT_DEFAULT_FONT "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/DejaVuSans.ttf")
set(BLIT_EMBEDDED_FONT "${CMAKE_CURRENT_BINARY_DIR}/generated/blit_default_font.h")
add_custom_command(OUTPUT "${BLIT_EMBEDDED_FONT}"
    COMMAND ${CMAKE_COMMAND} -DINPUT=${BLIT_DEFAULT_FONT} -DOUTPUT=${BLIT_EMBEDDED_FONT}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_font.cmake"
    DEPENDS "${BLIT_DEFAULT_FONT}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_font.cmake"
    VERBATIM)

function(blit_c17 target)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
        if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
            target_compile_options(${target} PRIVATE /experimental:c11atomics)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    if(BLIT_SANITIZERS)
        if(MSVC OR NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            message(FATAL_ERROR "BLIT_SANITIZERS requires GCC or Clang with ASan and UBSan")
        endif()
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
        target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endif()
endfunction()

if(EMSCRIPTEN)
    set(BLIT_WEB_TRANSPORT src/web_transport_browser.c)
else()
    set(BLIT_WEB_TRANSPORT src/web_transport.c)
endif()
add_library(blit_runtime STATIC src/source.c src/diagnostic.c src/crash_report.c src/wire.c src/numeric_literal.c src/types.c src/value.c src/string_value.c src/heap.c src/closure.c src/signal.c
    src/bytecode.c src/native.c src/value_display.c src/math_library.c src/text_library.c src/game_value.c src/geometry.c
    src/grid.c src/random_state.c
    src/noise.c src/easing.c src/file_system.c src/binary.c src/json.c src/save.c src/compression.c src/archive.c src/vfs.c src/date.c
    src/paths.c src/program_storage.c src/program_link.c src/runtime_clock.c src/game_clock.c src/platform.c src/viewport.c
    src/graphics.c src/light_visibility.c src/gpu_draw.c src/draw_geometry.c src/debug_draw.c src/asset_cache.c src/image.c src/image_codec.c
    src/camera.c src/maxrects.c src/atlas.c src/font.c src/texture_font_asset.c src/text_layout.c src/clipping.c src/palette.c src/texture_mapping.c
    src/native_dialog.c src/physics.c src/audio.c src/audio_bus.c src/audio_effects.c
    src/input.c src/input_config.c src/input_trace.c src/animation.c src/tween.c src/tilemap.c
    src/tile_import.c src/tile_import_tiled.c src/tile_import_ldtk.c src/tile_entities.c src/tile_collision.c src/tile_navigation.c
    src/tile_world.c src/pathfinding.c
    src/particles.c src/particles_shape.c src/particles_motion.c src/polygon.c
    src/resource.c
    src/text_draw.c src/network.c src/rpc.c src/socket_transport.c
    ${BLIT_WEB_TRANSPORT} src/profiler.c src/program_image.c src/game_package.c src/checked_binary.c src/spatial.c
    src/preload.c src/asset_watch.c
    src/project_manifest.c src/publish_manifest.c src/feature_tags.c src/semver.c src/xpack.c src/steam.c
    src/native_function.c src/jit.c src/aot.c src/vm.c "${BLIT_EMBEDDED_FONT}" ${BLIT_BROWSER_SHADERS})
target_include_directories(blit_runtime PUBLIC src)
target_include_directories(blit_runtime PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_sources(blit_runtime PRIVATE "${BLIT_STB_IMAGE_HEADER}")
target_include_directories(blit_runtime SYSTEM PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/stb" "${blit_stb_SOURCE_DIR}")
target_sources(blit_runtime PRIVATE $<TARGET_OBJECTS:blit_svg>)
target_include_directories(blit_runtime SYSTEM PRIVATE ${BLIT_SVG_INCLUDES})
target_compile_definitions(blit_runtime PRIVATE ${BLIT_SVG_DEFINITIONS})
target_link_libraries(blit_runtime PRIVATE ZLIB::ZLIB ${BLIT_ZSTD_TARGET} libzip::zip blit_crypto ${BLIT_SDL3_TARGET}
    ${BLIT_WEBP_TARGET} ${BLIT_FREETYPE_TARGET} ${BLIT_HARFBUZZ_TARGET} SheenBidi::SheenBidi box2d::box2d blit_miniaudio)
target_link_libraries(blit_runtime PRIVATE enet pcre2-8-static)
if(EMSCRIPTEN)
    target_sources(blit_runtime PRIVATE src/webgl_draw.c)
    target_link_libraries(blit_runtime PRIVATE blit_browser_icu)
else()
    target_link_libraries(blit_runtime PRIVATE CURL::libcurl)
endif()
if(BLIT_ENABLE_MIR)
    target_compile_definitions(blit_runtime PRIVATE BLIT_ENABLE_MIR=1)
    target_link_libraries(blit_runtime PRIVATE blit_mir)
endif()
if(BLIT_ENABLE_LOCALE)
    target_sources(blit_runtime PRIVATE src/localization.c)
    target_compile_definitions(blit_runtime PRIVATE BLIT_ENABLE_LOCALE=1)
endif()
if(NOT EMSCRIPTEN)
    if(BLIT_ENABLE_LOCALE)
        find_package(ICU 68 REQUIRED COMPONENTS uc i18n)
        target_link_libraries(blit_runtime PRIVATE ICU::i18n)
    else()
        find_package(ICU 68 REQUIRED COMPONENTS uc)
    endif()
    target_link_libraries(blit_runtime PRIVATE ICU::uc)
    # Plain FindICU does not propagate the data archive for static ICU builds.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ICU_UC_LIBRARY_RELEASE MATCHES "[.]a$" AND NOT TARGET ICU::data)
        find_package(ICU 68 REQUIRED COMPONENTS data)
        target_link_libraries(blit_runtime PRIVATE ICU::data)
    endif()
endif()
get_target_property(BLIT_LIBZIP_INCLUDES libzip::zip INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(blit_runtime SYSTEM PRIVATE ${BLIT_LIBZIP_INCLUDES})
blit_c17(blit_runtime)
set(BLIT_PROCESSOR "${CMAKE_SYSTEM_PROCESSOR}")
if(WIN32 AND CMAKE_C_COMPILER_ARCHITECTURE_ID)
    set(BLIT_PROCESSOR "${CMAKE_C_COMPILER_ARCHITECTURE_ID}")
elseif(WIN32 AND CMAKE_VS_PLATFORM_NAME)
    set(BLIT_PROCESSOR "${CMAKE_VS_PLATFORM_NAME}")
endif()
string(TOLOWER "${BLIT_PROCESSOR}" BLIT_PROCESSOR)
if(BLIT_STEAM_SDK)
    if(NOT EXISTS "${BLIT_STEAM_SDK}/public/steam/steam_api.h")
        message(FATAL_ERROR "BLIT_STEAM_SDK must point to an extracted Steamworks SDK directory")
    endif()
    if(BLIT_STEAM_LIBRARY)
        set(blit_steam_link "${BLIT_STEAM_LIBRARY}")
    elseif(WIN32 AND BLIT_PROCESSOR MATCHES "^(x86_64|amd64|x64)$")
        set(blit_steam_link "${BLIT_STEAM_SDK}/redistributable_bin/win64/steam_api64.lib")
    elseif(APPLE)
        set(blit_steam_link "${BLIT_STEAM_SDK}/redistributable_bin/osx/libsteam_api.dylib")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND BLIT_PROCESSOR MATCHES "^(x86_64|amd64|x64)$")
        set(blit_steam_link "${BLIT_STEAM_SDK}/redistributable_bin/linux64/libsteam_api.so")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND BLIT_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(blit_steam_link "${BLIT_STEAM_SDK}/redistributable_bin/linuxarm64/libsteam_api.so")
    endif()
    if(NOT EXISTS "${blit_steam_link}")
        message(FATAL_ERROR "Steamworks link library is unavailable for this target. Set BLIT_STEAM_LIBRARY explicitly.")
    endif()
    enable_language(CXX)
    add_library(blit_steam_bridge SHARED src/steamworks_bridge.cpp)
    target_include_directories(blit_steam_bridge SYSTEM PRIVATE "${BLIT_STEAM_SDK}/public")
    target_link_libraries(blit_steam_bridge PRIVATE "${blit_steam_link}")
    set_target_properties(blit_steam_bridge PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO CXX_VISIBILITY_PRESET hidden PREFIX "" OUTPUT_NAME "blit-steam")
    if(MSVC)
        target_compile_options(blit_steam_bridge PRIVATE /W4)
    else()
        target_compile_options(blit_steam_bridge PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    if(APPLE)
        set_target_properties(blit_steam_bridge PROPERTIES BUILD_WITH_INSTALL_RPATH YES INSTALL_RPATH "@loader_path")
    elseif(UNIX)
        set_target_properties(blit_steam_bridge PROPERTIES BUILD_WITH_INSTALL_RPATH YES INSTALL_RPATH "$ORIGIN")
    endif()
endif()
if(WIN32)
    target_link_libraries(blit_runtime PRIVATE advapi32 bcrypt shell32 user32 winmm ws2_32)
else()
    target_link_libraries(blit_runtime PUBLIC m)
endif()
if(APPLE)
    find_library(BLIT_COREFOUNDATION CoreFoundation REQUIRED)
    find_library(BLIT_IOKIT IOKit REQUIRED)
    target_link_libraries(blit_runtime PRIVATE ${BLIT_COREFOUNDATION} ${BLIT_IOKIT})
endif()

add_library(blit_language STATIC src/lexer.c src/parser.c src/formatter.c
    src/program.c src/compiler.c src/asset_paths.c src/vm_source.c)
target_link_libraries(blit_language PUBLIC blit_runtime PRIVATE ${BLIT_FREETYPE_TARGET})
blit_c17(blit_language)

function(blit_console_tool name library)
    add_executable(${name} src/cli_entry.c ${ARGN})
    target_link_libraries(${name} PRIVATE ${library})
    blit_c17(${name})
    if(MINGW)
        target_link_options(${name} PRIVATE -municode)
    endif()
    install(TARGETS ${name} RUNTIME DESTINATION bin)
endfunction()

if(EMSCRIPTEN)
    blit_browser_players()
    return()
endif()

file(GLOB BLIT_LICENSE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/licenses/*.txt")
set(BLIT_EMBEDDED_NOTICES "${CMAKE_CURRENT_BINARY_DIR}/generated/blit_notices.h")
add_custom_command(OUTPUT "${BLIT_EMBEDDED_NOTICES}"
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -DOUTPUT=${BLIT_EMBEDDED_NOTICES}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_notices.cmake"
    DEPENDS LICENSE THIRD_PARTY.md ${BLIT_LICENSE_FILES} tools/embed_notices.cmake
    VERBATIM)
set(BLIT_NATIVE_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/generated/blit_native_headers.h")
add_custom_command(OUTPUT "${BLIT_NATIVE_HEADERS}"
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -DOUTPUT=${BLIT_NATIVE_HEADERS}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_native_headers.cmake"
    DEPENDS src/integer_math.h src/native_abi.h tools/embed_native_headers.cmake
    VERBATIM)
blit_console_tool(blit blit_language src/main.c src/test_runner.c src/project_init.c src/project_migrate.c
    src/publish_build.c src/publish_files.c src/publish_target.c src/publish_platform.c src/publish_windows.c
    src/aot_build.c "${BLIT_NATIVE_HEADERS}" "${BLIT_EMBEDDED_NOTICES}")
target_include_directories(blit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# Keep the cross-publisher's system ABI boundary identical to the native collector.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tools/linux-system.txt)
file(STRINGS tools/linux-system.txt blit_linux_system)
list(JOIN blit_linux_system "\",\"" blit_linux_system)
file(CONFIGURE OUTPUT generated/linux_system.h CONTENT
    "static const char *const linux_system[] = {\"@blit_linux_system@\"};\n" @ONLY)
set(blit_vscode_manifest "${CMAKE_CURRENT_BINARY_DIR}/generated/package.json")
include(tools/BlitProjectSchema.cmake)
target_compile_definitions(blit PRIVATE BLIT_SDK_VERSION="${PROJECT_VERSION}"
    BLIT_PROJECT_SCHEMA_URL="${blit_project_schema_url}")
target_link_libraries(blit PRIVATE blit_crypto ${BLIT_SDL3_TARGET})
blit_console_tool(blitfmt blit_language src/format_main.c)
blit_console_tool(blitls blit_language src/language_server.c src/lsp_features.c src/editor.c)
blit_console_tool(blitdbg blit_language src/debugger.c src/debug_expression.c)
blit_console_tool(blitprof blit_language src/profile_main.c)
blit_console_tool(blit-player blit_runtime src/player_main.c)
add_dependencies(blit blit-player)
set(BLIT_PLAYERS blit-player)
if(WIN32)
    blit_console_tool(blit-player-gui blit_runtime src/player_main.c)
    set_target_properties(blit-player-gui PROPERTIES WIN32_EXECUTABLE YES)
    target_compile_definitions(blit-player-gui PRIVATE BLIT_GUI_ENTRY=1)
    add_dependencies(blit blit-player-gui)
    list(APPEND BLIT_PLAYERS blit-player-gui)
    if(MSVC)
        foreach(player IN LISTS BLIT_PLAYERS)
            target_link_options(${player} PRIVATE "LINKER:/MANIFEST:NO")
        endforeach()
    endif()
elseif(APPLE)
    set_target_properties(blit-player PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(blit-player PROPERTIES BUILD_WITH_INSTALL_RPATH YES INSTALL_RPATH "$ORIGIN/lib")
    target_link_options(blit-player PRIVATE "LINKER:--disable-new-dtags")
endif()

set(BLIT_RUNTIME_TARGET "")
if(APPLE AND "arm64" IN_LIST CMAKE_OSX_ARCHITECTURES AND "x86_64" IN_LIST CMAKE_OSX_ARCHITECTURES)
    set(BLIT_RUNTIME_TARGET macos-universal)
elseif(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(BLIT_PROCESSOR MATCHES "^(arm64|aarch64)$")
        set(BLIT_RUNTIME_ARCH arm64)
    elseif(BLIT_PROCESSOR MATCHES "^(amd64|x86_64|x64)$")
        set(BLIT_RUNTIME_ARCH x64)
    endif()
    if(BLIT_RUNTIME_ARCH)
        if(WIN32)
            set(BLIT_RUNTIME_TARGET "windows-${BLIT_RUNTIME_ARCH}")
        else()
            set(BLIT_RUNTIME_TARGET "linux-${BLIT_RUNTIME_ARCH}")
        endif()
    endif()
endif()
if(BLIT_RUNTIME_TARGET)
    configure_file(tools/runtime.json.in generated/runtime.json @ONLY)
    set(BLIT_RUNTIME_DESTINATION "share/blit/targets/${BLIT_RUNTIME_TARGET}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        set(BLIT_LINUX_NOTICES "" CACHE FILEPATH "Complete license notices for the linked Linux shared libraries")
        set(blit_notice_args)
        if(BLIT_LINUX_NOTICES)
            list(APPEND blit_notice_args --notices "${BLIT_LINUX_NOTICES}")
        endif()
        set(blit_libs "$<TARGET_FILE_DIR:blit-player>/blit-runtime")
        set_property(TARGET blit-player APPEND PROPERTY LINK_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/linux_runtime.py" "${CMAKE_CURRENT_SOURCE_DIR}/tools/linux-system.txt"
            "${BLIT_LINUX_NOTICES}")
        add_custom_command(TARGET blit-player POST_BUILD
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/linux_runtime.py"
                    "$<TARGET_FILE:blit-player>" "${BLIT_RUNTIME_TARGET}" "${blit_libs}" ${blit_notice_args}
            VERBATIM)
        install(DIRECTORY "${blit_libs}/" DESTINATION "${BLIT_RUNTIME_DESTINATION}" COMPONENT runtime-target)
    endif()
    install(TARGETS ${BLIT_PLAYERS} RUNTIME DESTINATION "${BLIT_RUNTIME_DESTINATION}/bin" COMPONENT runtime-target)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/runtime.json" LICENSE THIRD_PARTY.md
        DESTINATION "${BLIT_RUNTIME_DESTINATION}" COMPONENT runtime-target)
    install(DIRECTORY licenses/ DESTINATION "${BLIT_RUNTIME_DESTINATION}/licenses" COMPONENT runtime-target)
endif()
install(FILES LICENSE THIRD_PARTY.md DESTINATION share/blit)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/sdk-version.txt" "${PROJECT_VERSION}\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/sdk-version.txt" DESTINATION share/blit)
install(CODE "set(CMAKE_EXECUTABLE_SUFFIX \"${CMAKE_EXECUTABLE_SUFFIX}\")")
install(SCRIPT tools/EditorTools.cmake)
install(DIRECTORY licenses/ DESTINATION share/blit/licenses)
install(DIRECTORY reference/ DESTINATION share/blit/reference)
install(DIRECTORY editors/ DESTINATION share/blit/editors
    PATTERN node_modules EXCLUDE PATTERN "vscode/package.json" EXCLUDE)
install(FILES "${blit_vscode_manifest}" DESTINATION share/blit/editors/vscode)
install(FILES schemas/blit.project.schema.json DESTINATION share/blit/schemas)
install(FILES schemas/blit.project.schema.json DESTINATION share/blit/editors/vscode/schemas)
install(FILES LICENSE DESTINATION share/blit/editors/vscode)

if(BUILD_TESTING)
    add_executable(blit_frontend_tests tests/frontend.c)
    target_link_libraries(blit_frontend_tests PRIVATE blit_language)
    blit_c17(blit_frontend_tests)
    add_test(NAME frontend COMMAND blit_frontend_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/switch.bl")

    add_executable(blit_bytecode_tests tests/bytecode.c)
    target_link_libraries(blit_bytecode_tests PRIVATE blit_language)
    blit_c17(blit_bytecode_tests)
    add_test(NAME bytecode COMMAND blit_bytecode_tests)
    add_executable(blit_image_emit src/cli_entry.c tests/image_emit.c)
    target_link_libraries(blit_image_emit PRIVATE blit_language)
    blit_c17(blit_image_emit)
    if(MINGW)
        target_link_options(blit_image_emit PRIVATE -municode)
    endif()

    add_executable(blit_heap_tests tests/heap.c)
    target_link_libraries(blit_heap_tests PRIVATE blit_language)
    blit_c17(blit_heap_tests)
    add_test(NAME heap COMMAND blit_heap_tests)

    add_executable(blit_game_clock_tests tests/game_clock.c)
    target_link_libraries(blit_game_clock_tests PRIVATE blit_language)
    blit_c17(blit_game_clock_tests)
    add_test(NAME game_clock COMMAND blit_game_clock_tests)

    add_executable(blit_viewport_tests tests/viewport.c)
    target_link_libraries(blit_viewport_tests PRIVATE blit_language)
    blit_c17(blit_viewport_tests)
    add_test(NAME viewport COMMAND blit_viewport_tests)

    add_executable(blit_pathfinding_tests tests/pathfinding.c)
    target_link_libraries(blit_pathfinding_tests PRIVATE blit_language)
    blit_c17(blit_pathfinding_tests)
    add_test(NAME pathfinding.oracle COMMAND blit_pathfinding_tests)

    add_executable(blit_particles_tests tests/particles.c)
    target_link_libraries(blit_particles_tests PRIVATE blit_language)
    blit_c17(blit_particles_tests)
    add_test(NAME particles.pool COMMAND blit_particles_tests)

    add_executable(blit_input_tests tests/input.c)
    target_link_libraries(blit_input_tests PRIVATE blit_language ${BLIT_SDL3_TARGET})
    blit_c17(blit_input_tests)
    add_test(NAME input COMMAND blit_input_tests)

    add_executable(blit_gamepad_tests tests/input_gamepad.c)
    target_link_libraries(blit_gamepad_tests PRIVATE blit_language ${BLIT_SDL3_TARGET})
    blit_c17(blit_gamepad_tests)
    add_test(NAME input.gamepad COMMAND blit_gamepad_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/input_gamepad.bl")

    add_executable(blit_network_tests tests/network.c)
    target_link_libraries(blit_network_tests PRIVATE blit_language enet)
    blit_c17(blit_network_tests)
    add_test(NAME network COMMAND blit_network_tests)
    set_tests_properties(network PROPERTIES TIMEOUT 15)

    add_executable(blit_image_tests tests/image.c)
    target_link_libraries(blit_image_tests PRIVATE blit_language)
    blit_c17(blit_image_tests)
    add_test(NAME image COMMAND blit_image_tests)

    add_executable(blit_svg_tests tests/svg.c)
    target_link_libraries(blit_svg_tests PRIVATE blit_svg)
    target_include_directories(blit_svg_tests SYSTEM PRIVATE ${BLIT_SVG_INCLUDES})
    target_compile_definitions(blit_svg_tests PRIVATE ${BLIT_SVG_DEFINITIONS})
    if(NOT WIN32)
        target_link_libraries(blit_svg_tests PRIVATE m)
    endif()
    blit_c17(blit_svg_tests)
    add_test(NAME svg.raster COMMAND blit_svg_tests)

    add_executable(blit_asset_cache_tests tests/asset_cache.c)
    target_link_libraries(blit_asset_cache_tests PRIVATE blit_language ${BLIT_SDL3_TARGET})
    blit_c17(blit_asset_cache_tests)
    add_test(NAME asset_cache COMMAND blit_asset_cache_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/audio/bands.flac"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/lifecycle/ownership/tile.png")

    add_executable(blit_maxrects_tests tests/maxrects.c)
    target_link_libraries(blit_maxrects_tests PRIVATE blit_language)
    blit_c17(blit_maxrects_tests)
    add_test(NAME maxrects COMMAND blit_maxrects_tests)

    add_executable(blit_text_tests tests/text_layout.c)
    target_link_libraries(blit_text_tests PRIVATE blit_language ${BLIT_FREETYPE_TARGET} ${BLIT_HARFBUZZ_TARGET})
    blit_c17(blit_text_tests)
    add_test(NAME text_layout COMMAND blit_text_tests)

    add_executable(blit_graphics_tests tests/graphics.c)
    target_link_libraries(blit_graphics_tests PRIVATE blit_language ${BLIT_SDL3_TARGET})
    blit_c17(blit_graphics_tests)
    add_test(NAME monitor.events COMMAND blit_graphics_tests --monitor-events
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/monitor.bl")
    set_tests_properties(monitor.events PROPERTIES ENVIRONMENT
        "SDL_VIDEO_DRIVER=dummy;SDL_VIDEODRIVER=dummy;SDL_GPU_DRIVER=blit_unavailable_gpu_driver")
    if(BLIT_GPU_TESTS)
        add_test(NAME graphics.window COMMAND blit_graphics_tests --visible)
        add_test(NAME graphics.fractional_window COMMAND blit_graphics_tests --fractional-window)
        add_test(NAME graphics.touch_input COMMAND blit_graphics_tests --touch-input
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/input_touch.bl")
        add_test(NAME graphics.fixed_input COMMAND blit_graphics_tests --fixed-input
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/input_fixed.bl")
        add_test(NAME graphics.window_events COMMAND blit_graphics_tests --window-events
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/window_events.bl")
        foreach(case IN ITEMS graphics_lifecycle graphics_manual graphics_asset_cache graphics_canvases graphics_canvas_density graphics_cameras graphics_text graphics_text_layout graphics_texture_font_effects graphics_polygon graphics_rounded_rect
                              graphics_clips graphics_blend graphics_mapping graphics_filters graphics_glow graphics_lighting graphics_showcase texture_font_editor)
            add_test(NAME cli.${case} COMMAND ${CMAKE_COMMAND}
                -DBLIT=$<TARGET_FILE:blit> -DCASE=${case} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/${case} -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
            set_tests_properties(cli.${case} PROPERTIES LABELS gpu)
        endforeach()
        foreach(case IN ITEMS physics_frames physics_debug physics_sandbox animation_draw tilemap_draw tile_import_draw tile_background_draw
                              particles_draw platformer isometric mine particle_stress tidelight grid_entities runtime_overlay scene_frames
                              scene_transitions scene_showcase scene_ferry)
            add_test(NAME cli.${case} COMMAND ${CMAKE_COMMAND}
                -DBLIT=$<TARGET_FILE:blit> -DCASE=${case} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/${case} -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
            set_tests_properties(cli.${case} PROPERTIES LABELS gpu)
        endforeach()
        set_tests_properties(graphics.window graphics.fractional_window graphics.touch_input graphics.fixed_input graphics.window_events PROPERTIES LABELS gpu)
    endif()

    if(BLIT_ENABLE_LOCALE)
        foreach(case IN ITEMS locale_catalog)
            add_test(NAME cli.${case} COMMAND ${CMAKE_COMMAND}
                -DBLIT=$<TARGET_FILE:blit> -DCASE=${case} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/${case} -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
        endforeach()
        if(BLIT_GPU_TESTS)
            add_test(NAME cli.locale_rtl_draw COMMAND ${CMAKE_COMMAND}
                -DBLIT=$<TARGET_FILE:blit> -DCASE=locale_rtl_draw -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/locale_rtl_draw -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
            set_tests_properties(cli.locale_rtl_draw PROPERTIES LABELS gpu)
            add_test(NAME cli.observatory COMMAND ${CMAKE_COMMAND}
                -DBLIT=$<TARGET_FILE:blit> -DCASE=observatory -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/observatory -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
            set_tests_properties(cli.observatory PROPERTIES LABELS gpu)
        endif()
    endif()

    foreach(case IN ITEMS
            example execution numeric strings concatenation arrays dictionaries dictionary_literal_keys dictionary_identity_keys dictionary_collision_map copy enums enum_defaults enum_conversion enum_dictionary_keys records packed_records
            receiver_methods receiver_missing receiver_private receiver_conflict receiver_bad_type
            receiver_legacy_private receiver_legacy_exported receiver_expected_fn errors defer closures
            coroutines signals create static_leak host_clock math_library game_values value_callbacks stdlib_values geometry grid spatial
            random random_bounds random_iteration random_stale noise noise_bounds noise_fractal easing
            path path_invalid file_system fs_invalid_mode fs_invalid_text fs_stale_file fs_copy_file
            binary binary_bounds binary_unsigned binary_nonfinite binary_buffer
            json json_duplicate json_bad_unicode json_bad_number json_cycle json_key json_depth
            checked_binary save_graph save_compact save_version save_signature save_truncated save_owner save_schema save_resource
            preload preload_virtual
            compression compression_limit compression_crc compression_truncated
            archive archive_encryption archive_layout archive_crc vfs vfs_readonly vfs_isolated vfs_escape
            date date_invalid date_pattern date_component game_clock time_scale time_paused
            timer timer_zero_repeat timer_manual_signal timer_callback_error
            system system_exit system_exit_task system_exit_cleanup system_exit_range system_bad_url monitor monitor_unavailable
            system_dialog_unawaited system_dialog_virtual system_dialog_headless
            window_headless window_bad_mode lifecycle_headless lifecycle_import_before_enter lifecycle_exit lifecycle_failure lifecycle_invalid switch nested_control_flow defaults default_parameters factories value_display
            image image_stale image_bad_data camera camera_bad_size font font_bad_sheet palette physics physics_queries
            physics_joints physics_contacts physics_one_way physics_character input_headless input_bindings animation temporary_collections tween tilemap tile_import tile_entities tile_factories tile_collision tile_object_ids tile_navigation tile_world tile_rooms tilemap_edit pathfinding particles
            ninepatch resource_info runtime_stats scene_layers scene_inspection scene_mutation scene_tasks scene_startup scene_callbacks scene_handoff
            net_roundtrip rpc_roundtrip socket_transport
            test_registration
            convert iteration reverse_iteration imports root check empty syntax type
            undeclared const assertion dynamic_type early_global range overflow divide_zero
            precision missing_return wrong_argument dynamic_argument private missing_import
            cycle outside ambiguous string_bounds interpolation_syntax string_unwind string_void
            array_stale array_borrow array_type array_unwind array_return_type array_leak iteration_free iteration_replace
            dict_duplicate dict_key dict_value dict_iter_free dict_literal_key_type dict_literal_key_range
            dict_literal_duplicate_number dict_literal_duplicate_string dict_literal_duplicate_bool dict_literal_duplicate_nil
            copy_stale enum_overflow enum_type enum_list_type enum_member unknown_type
            enum_empty_default enum_empty_field enum_default_type enum_dict_duplicate enum_dict_key_type enum_dict_value_type enum_dict_member
            convert_rounding convert_trailing record_unknown_field record_distinct_type record_fixed packed_stale packed_borrowed
            throw_type throw_trace defer_trace defer_return closure_free_borrow closure_const task_cancel pending_result
            defer_await signal_type signal_deadlock signal_lifetime allocation_history math_domain math_precision
            bad_color constant_vector geometry_invalid)
        add_test(NAME cli.${case} COMMAND ${CMAKE_COMMAND}
            -DBLIT=$<TARGET_FILE:blit> -DCASE=${case} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/${case}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
    endforeach()
    if(UNIX AND EXISTS "/usr/share/zoneinfo/America/New_York")
        add_test(NAME cli.date_dst COMMAND ${CMAKE_COMMAND}
            -DBLIT=$<TARGET_FILE:blit> -DCASE=date_dst -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/date_dst
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
    endif()
    if(NOT APPLE)
        add_test(NAME cli.fs_userdata COMMAND ${CMAKE_COMMAND}
            -DBLIT=$<TARGET_FILE:blit> -DCASE=fs_userdata -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/fs_userdata
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME cli.system_headless COMMAND ${CMAKE_COMMAND}
            -DBLIT=$<TARGET_FILE:blit> -DCASE=system_headless -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tests/system_headless
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake")
    endif()
    if(BLIT_REQUIRE_INTEROP_TESTS OR
       ((BLIT_DESKTOP_TESTS OR BLIT_AUDIO_DEVICE_TESTS) AND CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
    else()
        find_package(Python3 QUIET COMPONENTS Interpreter)
    endif()
    if(Python3_Interpreter_FOUND)
        set(blit_package_test_option)
        if(NOT BLIT_RUNTIME_TARGET)
            set(blit_package_test_option --no-package)
        endif()
        add_library(blit_steam_fixture SHARED tests/steam_bridge.c)
        target_include_directories(blit_steam_fixture PRIVATE src)
        blit_c17(blit_steam_fixture)
        add_test(NAME steam.bridge COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/steam_bridge.py" $<TARGET_FILE:blit> $<TARGET_FILE:blit_steam_fixture>
            ${blit_package_test_option})
        set_tests_properties(steam.bridge PROPERTIES TIMEOUT 35)
        add_test(NAME asset_reload COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/asset_reload.py" $<TARGET_FILE:blit>)
        set_tests_properties(asset_reload PROPERTIES TIMEOUT 35)
        add_test(NAME input.trace COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/input_trace.py" $<TARGET_FILE:blit>
            $<TARGET_FILE:blit_image_emit> $<TARGET_FILE:blit-player> $<TARGET_FILE:blitprof> ${blit_package_test_option})
        set_tests_properties(input.trace PROPERTIES TIMEOUT 35)
        add_test(NAME diagnostics COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostics.py" $<TARGET_FILE:blit>)
        add_test(NAME file.replace COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/file_replace.py" $<TARGET_FILE:blit>)
        add_test(NAME formatter COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/formatter.py" $<TARGET_FILE:blitfmt> $<TARGET_FILE:blit>
            "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(formatter PROPERTIES TIMEOUT 120)
        add_test(NAME language_server COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/language_server.py" $<TARGET_FILE:blitls> $<TARGET_FILE:blit>
            $<$<NOT:$<BOOL:${BLIT_ENABLE_LOCALE}>>:--without-locale>)
        set_tests_properties(language_server PROPERTIES TIMEOUT 60)
        add_test(NAME debugger COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/debugger.py" $<TARGET_FILE:blitdbg>)
        add_test(NAME crash_report COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/crash_report.py" $<TARGET_FILE:blit> ${blit_package_test_option})
        set_tests_properties(debugger crash_report PROPERTIES TIMEOUT 25)
        set(blit_lifecycle_backends)
        if(BLIT_ENABLE_MIR AND NOT CMAKE_CROSSCOMPILING)
            set(blit_lifecycle_backends --all-backends)
        endif()
        add_test(NAME lifecycle.ownership COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/lifecycle.py" $<TARGET_FILE:blit>
            ${blit_package_test_option} ${blit_lifecycle_backends})
        set_tests_properties(lifecycle.ownership PROPERTIES TIMEOUT 120)
        if(BLIT_GPU_TESTS)
            add_test(NAME lifecycle.callbacks COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/lifecycle.py" $<TARGET_FILE:blit>
                --gpu ${blit_package_test_option} ${blit_lifecycle_backends})
            set_tests_properties(lifecycle.callbacks PROPERTIES TIMEOUT 90 LABELS gpu)
        endif()
        add_test(NAME profiler.cpu COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/profiler.py" $<TARGET_FILE:blitprof> cpu "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(profiler.cpu PROPERTIES TIMEOUT 30)
        set(blit_project_init_options)
        if(APPLE AND NOT BLIT_RUNTIME_TARGET)
            list(APPEND blit_project_init_options --scaffold-only)
        endif()
        add_test(NAME project_init COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/project_init.py" $<TARGET_FILE:blit> "${blit_project_schema_url}"
            ${blit_project_init_options})
        add_test(NAME project_manifest COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/project_manifest.py" $<TARGET_FILE:blit>)
        add_test(NAME program_image COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/program_image.py" $<TARGET_FILE:blit>
            $<TARGET_FILE:blit_image_emit> $<TARGET_FILE:blit-player> "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(program_image PROPERTIES TIMEOUT 30)
        if(BLIT_ENABLE_MIR)
            add_test(NAME backend.mir COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/native_backends.py" $<TARGET_FILE:blit>
                $<TARGET_FILE:blitprof> $<TARGET_FILE:blit_image_emit> $<TARGET_FILE:blit-player>)
            set_tests_properties(backend.mir PROPERTIES TIMEOUT 30)
            if(NOT CMAKE_CROSSCOMPILING)
                add_test(NAME backend.semantics COMMAND ${Python3_EXECUTABLE} -B
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/backend_semantics.py" $<TARGET_FILE:blit>)
                set_tests_properties(backend.semantics PROPERTIES TIMEOUT 45)
            endif()
        endif()
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING AND BLIT_RUNTIME_TARGET)
            add_test(NAME backend.aot COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/native_backends.py" $<TARGET_FILE:blit>
                $<TARGET_FILE:blitprof> $<TARGET_FILE:blit_image_emit> $<TARGET_FILE:blit-player> aot)
            set_tests_properties(backend.aot PROPERTIES TIMEOUT 30)
        endif()
        add_test(NAME game_package COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_package.py" $<TARGET_FILE:blit>)
        set_tests_properties(game_package PROPERTIES TIMEOUT 35)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME game_package.elf_player COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/elf_player.py"
                $<TARGET_FILE:blit> $<TARGET_FILE:blit-player> "${PROJECT_VERSION}")
            set_tests_properties(game_package.elf_player PROPERTIES TIMEOUT 35)
            if(BLIT_RUNTIME_TARGET AND NOT CMAKE_CROSSCOMPILING)
                add_test(NAME game_package.linux_runtime COMMAND ${Python3_EXECUTABLE} -B
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/linux_publish.py"
                    $<TARGET_FILE:blit> $<TARGET_FILE:blit-player> "${CMAKE_C_COMPILER}"
                    "${BLIT_RUNTIME_TARGET}" "${PROJECT_VERSION}")
                set_tests_properties(game_package.linux_runtime PROPERTIES TIMEOUT 60)
            endif()
        endif()
        add_test(NAME xpack COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/xpack.py" $<TARGET_FILE:blit>)
        set_tests_properties(xpack PROPERTIES TIMEOUT 35)
        if(BLIT_RUNTIME_TARGET)
            add_test(NAME runtime_bundle COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/runtime_bundle.py" $<TARGET_FILE:blit>
                "${CMAKE_CURRENT_BINARY_DIR}" "${BLIT_RUNTIME_TARGET}" "${PROJECT_VERSION}")
            set_tests_properties(runtime_bundle PROPERTIES TIMEOUT 55)
        endif()
        if(BLIT_GPU_TESTS)
            add_test(NAME color_font COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/color_font.py" $<TARGET_FILE:blit>)
            set_tests_properties(color_font PROPERTIES TIMEOUT 30 LABELS gpu)
            add_test(NAME profiler.gpu COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/profiler.py" $<TARGET_FILE:blitprof> gpu "${CMAKE_CURRENT_SOURCE_DIR}")
            set_tests_properties(profiler.gpu PROPERTIES TIMEOUT 30 LABELS gpu)
        endif()
        add_test(NAME network.socket_peers COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/socket_peers.py" $<TARGET_FILE:blit>
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/socket_foreign.bl")
        set_tests_properties(network.socket_peers PROPERTIES TIMEOUT 15)
        find_program(BLIT_OPENSSL_EXECUTABLE NAMES openssl)
        if(BLIT_OPENSSL_EXECUTABLE)
            add_test(NAME network.web COMMAND ${Python3_EXECUTABLE} -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/web_transport.py" $<TARGET_FILE:blit> "${CMAKE_CURRENT_SOURCE_DIR}"
                "${BLIT_OPENSSL_EXECUTABLE}")
            set_tests_properties(network.web PROPERTIES TIMEOUT 60)
        elseif(BLIT_REQUIRE_INTEROP_TESTS)
            message(FATAL_ERROR "The network.web test requires an OpenSSL executable")
        endif()
        add_test(NAME network.relay COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/network_relay.py" $<TARGET_FILE:blit> "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(network.relay PROPERTIES TIMEOUT 22)
        add_test(NAME network.relay_simulated COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/network_relay.py" $<TARGET_FILE:blit> "${CMAKE_CURRENT_SOURCE_DIR}" --simulate)
        set_tests_properties(network.relay_simulated PROPERTIES TIMEOUT 22)
        add_test(NAME compression_interop COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/compression_interop.py" $<TARGET_FILE:blit>)
        add_test(NAME date_oracle COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/date_oracle.py" $<TARGET_FILE:blit>)
        execute_process(COMMAND ${Python3_EXECUTABLE} -c "from PIL import features; assert features.check('webp')"
            RESULT_VARIABLE BLIT_PILLOW_WEBP OUTPUT_QUIET ERROR_QUIET)
        if(BLIT_PILLOW_WEBP EQUAL 0)
            add_test(NAME image_interop COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/image_interop.py" $<TARGET_FILE:blit>)
        elseif(BLIT_REQUIRE_INTEROP_TESTS)
            message(FATAL_ERROR "The image_interop test requires Pillow with WebP support")
        endif()
        add_test(NAME test_runner COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py" $<TARGET_FILE:blit>)
        add_test(NAME audio_pcm COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_pcm.py" $<TARGET_FILE:blit>)
        add_test(NAME audio_stream COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_stream.py" $<TARGET_FILE:blit>)
        add_test(NAME audio_events COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_events.py" $<TARGET_FILE:blit>)
        add_test(NAME audio_bus COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_bus.py" $<TARGET_FILE:blit>)
        add_test(NAME audio_effects COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_effects.py" $<TARGET_FILE:blit>)
        add_test(NAME audio_codecs COMMAND ${Python3_EXECUTABLE} -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_codecs.py" $<TARGET_FILE:blit>)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME platform_helpers COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/platform_helpers.py" $<TARGET_FILE:blit>)
            if(BLIT_AUDIO_DEVICE_TESTS)
                find_program(BLIT_PACTL_EXECUTABLE pactl REQUIRED)
                find_program(BLIT_PARECORD_EXECUTABLE parecord REQUIRED)
                add_test(NAME audio_device COMMAND ${Python3_EXECUTABLE} -B
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_device.py" $<TARGET_FILE:blit>
                    "${BLIT_PACTL_EXECUTABLE}" "${BLIT_PARECORD_EXECUTABLE}")
                set_tests_properties(audio_device PROPERTIES LABELS audio-device TIMEOUT 30)
            endif()
            if(BLIT_DESKTOP_TESTS)
                find_program(BLIT_XVFB_EXECUTABLE Xvfb REQUIRED)
                find_program(BLIT_XDOTOOL_EXECUTABLE xdotool REQUIRED)
                find_program(BLIT_XCLIP_EXECUTABLE xclip REQUIRED)
                find_program(BLIT_ZENITY_EXECUTABLE zenity REQUIRED)
                add_test(NAME desktop.dialogs COMMAND ${Python3_EXECUTABLE}
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/dialogs_x11.py" $<TARGET_FILE:blit>
                    "${BLIT_XVFB_EXECUTABLE}" "${BLIT_XDOTOOL_EXECUTABLE}" "${BLIT_XCLIP_EXECUTABLE}")
                set_tests_properties(desktop.dialogs PROPERTIES LABELS desktop TIMEOUT 40)
                if(BLIT_GPU_TESTS)
                    find_program(BLIT_SETXKBMAP_EXECUTABLE setxkbmap REQUIRED)
                    add_test(NAME desktop.input COMMAND ${Python3_EXECUTABLE} -B
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/input_x11.py" $<TARGET_FILE:blit>
                        "${BLIT_XVFB_EXECUTABLE}" "${BLIT_XDOTOOL_EXECUTABLE}" "${BLIT_SETXKBMAP_EXECUTABLE}")
                    set_tests_properties(desktop.input PROPERTIES LABELS desktop TIMEOUT 35)
                    execute_process(COMMAND ${Python3_EXECUTABLE} -c
                        "from PIL import features; assert features.check_feature('xcb')"
                        RESULT_VARIABLE BLIT_PILLOW_X11 OUTPUT_QUIET ERROR_QUIET)
                    if(BLIT_PILLOW_X11 EQUAL 0)
                        add_test(NAME desktop.starter COMMAND ${Python3_EXECUTABLE} -B
                            "${CMAKE_CURRENT_SOURCE_DIR}/tests/starter_x11.py" $<TARGET_FILE:blit>
                            "${BLIT_XVFB_EXECUTABLE}" "${BLIT_XDOTOOL_EXECUTABLE}" "${BLIT_SETXKBMAP_EXECUTABLE}")
                        set_tests_properties(desktop.starter PROPERTIES LABELS desktop TIMEOUT 35)
                        add_test(NAME desktop.viewport_filter COMMAND ${Python3_EXECUTABLE} -B
                            "${CMAKE_CURRENT_SOURCE_DIR}/tests/viewport_x11.py" "$<TARGET_FILE:blit>"
                            "${BLIT_XVFB_EXECUTABLE}" "${BLIT_XDOTOOL_EXECUTABLE}" "${BLIT_SETXKBMAP_EXECUTABLE}")
                        set_tests_properties(desktop.viewport_filter PROPERTIES LABELS desktop TIMEOUT 35)
                        add_test(NAME desktop.packaged_starter COMMAND ${Python3_EXECUTABLE} -B
                            "${CMAKE_CURRENT_SOURCE_DIR}/tests/starter_x11.py" $<TARGET_FILE:blit>
                            "${BLIT_XVFB_EXECUTABLE}" "${BLIT_XDOTOOL_EXECUTABLE}" "${BLIT_SETXKBMAP_EXECUTABLE}" --packed)
                        set_tests_properties(desktop.packaged_starter PROPERTIES LABELS desktop TIMEOUT 35)
                    endif()
                endif()
            endif()
        endif()
    endif()
endif()
