cmake_minimum_required(VERSION 3.24)
project(BlitDrawPipeline LANGUAGES C)
include(FetchContent)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(BLIT_SDL3_RELEASE_PROFILE Blit)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
include("${root}/tools/BlitSDL3Release.cmake")
find_package(SDL3 ${BLIT_SDL3_RELEASE_VERSION} EXACT CONFIG REQUIRED COMPONENTS SDL3-static
    PATHS "${BLIT_SDL3_RELEASE_CONFIG_DIR}" NO_DEFAULT_PATH)

function(draw_test name implementation)
    add_executable(${name} draw.c "${implementation}")
    target_compile_features(${name} PRIVATE c_std_17)
    target_include_directories(${name} PRIVATE "${root}/src")
    target_link_libraries(${name} PRIVATE SDL3::SDL3-static)
    if(MSVC)
        target_compile_options(${name} PRIVATE /experimental:c11atomics)
    endif()
endfunction()

draw_test(candidate "${root}/src/gpu_draw.c")
if(CONTROL_HEADER)
    configure_file("${root}/src/gpu_draw.c" baseline/gpu_draw.c COPYONLY)
    configure_file("${CONTROL_HEADER}" baseline/shaders/drawing_embedded.h COPYONLY)
    target_compile_definitions(candidate PRIVATE TEST_EFFECTS)
    draw_test(control "${CMAKE_CURRENT_BINARY_DIR}/baseline/gpu_draw.c")
    target_compile_definitions(control PRIVATE
        shader_fragment_dxil_plain=shader_fragment_dxil
        shader_fragment_dxil_mapping=shader_fragment_dxil
        shader_fragment_dxil_filters=shader_fragment_dxil)
endif()
