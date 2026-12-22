cmake_minimum_required(VERSION 3.25)
project(GemMirroringNative VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(FFMPEG_DIR "" CACHE PATH "Optional FFmpeg shared dev package root containing include/ and lib/")

add_library(GemMirroring.Native SHARED
    src/native_engine.cpp
)

target_include_directories(GemMirroring.Native
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(GemMirroring.Native
    PRIVATE
        GEMM_NATIVE_EXPORTS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

if(WIN32)
    target_link_libraries(GemMirroring.Native PRIVATE
        d3d11
        dxgi
        d3dcompiler
        ole32
        uuid
    )
endif()

if(FFMPEG_DIR AND EXISTS "${FFMPEG_DIR}/include/libavcodec/avcodec.h")
    message(STATUS "Building GemMirroring.Native with FFmpeg from ${FFMPEG_DIR}")
    target_include_directories(GemMirroring.Native PRIVATE "${FFMPEG_DIR}/include")
    target_link_directories(GemMirroring.Native PRIVATE "${FFMPEG_DIR}/lib")
    target_compile_definitions(GemMirroring.Native PRIVATE GEMM_HAS_FFMPEG=1)
    target_link_libraries(GemMirroring.Native PRIVATE
        avcodec
        avformat
        avutil
        swscale
        swresample
    )
else()
    message(STATUS "Building GemMirroring.Native without FFmpeg (protocol + D3D11 core)")
    target_compile_definitions(GemMirroring.Native PRIVATE GEMM_HAS_FFMPEG=0)
endif()

include(CTest)
if(BUILD_TESTING)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    add_executable(gemm_native_tests
        ../Tests/NativeTests/test_gemm_packet.cpp
    )
    target_include_directories(gemm_native_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(gemm_native_tests PRIVATE GTest::gtest_main)

    include(GoogleTest)
    gtest_discover_tests(gemm_native_tests)
endif()
