cmake_minimum_required(VERSION 3.25)
project(GemMirroringNative VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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
)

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
