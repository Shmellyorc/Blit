include(FetchContent)

if(BLIT_ENABLE_MIR OR BLIT_STEAM_SDK)
    message(FATAL_ERROR "The browser player supports the Blit VM without native modules")
endif()

get_filename_component(blit_emcc_directory "${CMAKE_C_COMPILER}" DIRECTORY)
find_program(BLIT_EMBUILDER NAMES embuilder embuilder.bat
    HINTS "${blit_emcc_directory}" REQUIRED NO_DEFAULT_PATH)
find_program(BLIT_EM_CONFIG NAMES em-config em-config.bat
    HINTS "${blit_emcc_directory}" REQUIRED NO_DEFAULT_PATH)
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(blit_browser_target web-wasm64)
    set(blit_embuilder_arch --wasm64)
else()
    set(blit_browser_target web-wasm32)
endif()
execute_process(COMMAND "${BLIT_EMBUILDER}" ${blit_embuilder_arch} build zlib icu emdawnwebgpu
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${BLIT_EM_CONFIG}" CACHE OUTPUT_VARIABLE blit_emscripten_cache
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(blit_icu_source "${blit_emscripten_cache}/ports/icu/icu")
set(blit_icu_data "${blit_icu_source}/source/data/in/icudt68l.dat")
set(blit_browser_data "${CMAKE_CURRENT_BINARY_DIR}/blit-unicode.dat.gz")
add_custom_command(OUTPUT "${blit_browser_data}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/compress_browser_data.py"
        "${blit_icu_data}" "${blit_browser_data}"
    DEPENDS "${blit_icu_data}" tools/compress_browser_data.py
    VERBATIM)
add_custom_target(blit-browser-data DEPENDS "${blit_browser_data}")

add_library(blit_browser_icu INTERFACE)
target_compile_options(blit_browser_icu INTERFACE --use-port=icu)
target_link_options(blit_browser_icu INTERFACE --use-port=icu)

function(blit_browser_dependencies)
    set(ZSTD_BUILD_SHARED OFF)
    set(ZSTD_BUILD_STATIC ON)
    set(ZSTD_BUILD_PROGRAMS OFF)
    set(ZSTD_BUILD_TESTS OFF)
    set(ZSTD_MULTITHREAD_SUPPORT OFF)
    FetchContent_Declare(blit_zstd
        URL https://github.com/meta/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
        URL_HASH SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3
        SOURCE_SUBDIR build/cmake)
    FetchContent_MakeAvailable(blit_zstd)

    FetchContent_Declare(blit_browser_sdl
        URL https://codeload.github.com/Shmellyorc/blit-sdl3/tar.gz/235e5673a765c238be978fe060637a65f1da62d5
        URL_HASH SHA256=01327f6aee56fbcd7d9645d0c345ed6a9a7b8e55dad752584d31027bdaff3bf9
        SOURCE_SUBDIR downstream)
    FetchContent_MakeAvailable(blit_browser_sdl)
    include("${blit_browser_sdl_SOURCE_DIR}/downstream/cmake/WebAssembly.cmake")
    set(SDL_INSTALL OFF)
    add_subdirectory("${blit_browser_sdl_SOURCE_DIR}" "${blit_browser_sdl_BINARY_DIR}" EXCLUDE_FROM_ALL)
endfunction()
blit_browser_dependencies()

foreach(stage IN ITEMS vertex fragment)
    foreach(format IN ITEMS wgsl glsl)
        if(format STREQUAL "glsl")
            set(shader_source "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/drawing_${stage}_es300.glsl")
            set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/generated/blit_shader_${stage}_glsl.h")
            set(shader_terminate ON)
        else()
            set(shader_source "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/drawing_${stage}.wgsl")
            set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/generated/blit_shader_${stage}.h")
            set(shader_terminate OFF)
        endif()
        add_custom_command(OUTPUT "${shader_header}"
            COMMAND ${CMAKE_COMMAND} "-DINPUT=${shader_source}" "-DOUTPUT=${shader_header}"
                "-DSYMBOL=shader_${stage}_${format}" "-DTERMINATE=${shader_terminate}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_font.cmake"
            DEPENDS "${shader_source}" tools/embed_font.cmake
            VERBATIM)
        list(APPEND BLIT_BROWSER_SHADERS "${shader_header}")
    endforeach()
endforeach()

function(blit_browser_link target maximum_bytes)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME blit-player SUFFIX ".js")
    add_dependencies(${target} blit-browser-data)
    target_link_libraries(${target} PRIVATE blit_runtime blit_browser_icu)
    blit_c17(${target})
    set(network_js "${CMAKE_CURRENT_SOURCE_DIR}/tools/web-runtime/web_transport.js")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${network_js}")
    target_link_options(${target} PRIVATE
        "SHELL:--js-library \"${network_js}\""
        -lidbfs.js
        -sASYNCIFY -sASYNCIFY_STACK_SIZE=131072 -sSTACK_SIZE=2097152
        -sMAX_WEBGL_VERSION=2
        -sALLOW_MEMORY_GROWTH "-sMAXIMUM_MEMORY=${maximum_bytes}" -sEXIT_RUNTIME -sFORCE_FILESYSTEM
        "-sMODULARIZE" "-sEXPORT_ES6" "-sENVIRONMENT=web"
        "-sEXPORTED_RUNTIME_METHODS=FS,IDBFS,callMain")
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(unload_fix "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_web_unload.cmake")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${unload_fix}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" "-DPLAYER=$<TARGET_FILE:${target}>" -P "${unload_fix}"
            VERBATIM)
    endif()
endfunction()

function(blit_browser_players)
    set(BLIT_RUNTIME_TARGET "${blit_browser_target}")
    set(runtime_destination "share/blit/targets/${BLIT_RUNTIME_TARGET}")
    set(mode_table "${CMAKE_CURRENT_SOURCE_DIR}/src/publish_memory.def")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mode_table}")
    file(STRINGS "${mode_table}" modes)
    set(linked_limits)
    foreach(row IN LISTS modes)
        if(NOT row MATCHES "^BLIT_WEB_MEMORY\\([A-Z]+, ([a-z]+), ([0-9]+), ([0-9]+)\\)$")
            message(FATAL_ERROR "Invalid browser memory mode: ${row}")
        endif()
        set(mode "${CMAKE_MATCH_1}")
        set(maximum_mib "${CMAKE_MATCH_2}")
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(maximum_mib "${CMAKE_MATCH_3}")
        endif()
        if(maximum_mib IN_LIST linked_limits)
            continue()
        endif()
        list(APPEND linked_limits "${maximum_mib}")
        math(EXPR maximum_bytes "${maximum_mib} * 1048576")
        set(player_destination "${runtime_destination}/bin")
        set(target blit-player)
        if(NOT mode STREQUAL "normal")
            set(target "blit-player-${mode}")
            string(APPEND player_destination "/${mode}")
        endif()
        add_executable(${target} src/cli_entry.c src/player_main.c)
        blit_browser_link(${target} "${maximum_bytes}")
        if(mode STREQUAL "normal")
            install(TARGETS ${target} RUNTIME DESTINATION bin)
        else()
            set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${mode}")
        endif()
        install(TARGETS ${target} RUNTIME DESTINATION "${player_destination}" COMPONENT BrowserRuntime)
        install(FILES "$<TARGET_FILE_DIR:${target}>/blit-player.wasm" DESTINATION "${player_destination}"
            COMPONENT BrowserRuntime)
    endforeach()
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/tools/runtime.json.in"
        "${CMAKE_CURRENT_BINARY_DIR}/runtime.json" @ONLY)
    set(dawn_port "${blit_emscripten_cache}/ports/emdawnwebgpu/emdawnwebgpu_pkg")
    file(READ "${blit_emcc_directory}/LICENSE" emscripten_notice)
    file(READ "${dawn_port}/webgpu/src/LICENSE" dawn_notice)
    file(READ "${dawn_port}/webgpu_cpp/LICENSE" webgpu_notice)
    file(READ "${blit_icu_source}/LICENSE" icu_notice)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/DEPENDENCIES.txt"
        "\n--- Emscripten runtime ---\n${emscripten_notice}"
        "\n--- Emdawnwebgpu ---\n${dawn_notice}"
        "\n--- WebGPU C++ headers ---\n${webgpu_notice}"
        "\n--- ICU browser release ---\n${icu_notice}")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/runtime.json" DESTINATION "${runtime_destination}"
        COMPONENT BrowserRuntime)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/DEPENDENCIES.txt" DESTINATION "${runtime_destination}"
        COMPONENT BrowserRuntime)
    install(FILES "${blit_browser_data}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/web-runtime/index.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/web-runtime/blit-web.css"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/web-runtime/blit-web.js"
        DESTINATION "${runtime_destination}/bin" COMPONENT BrowserRuntime)
endfunction()
