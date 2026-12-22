cmake_minimum_required(VERSION 3.20)
project(ScreenShareReceiver CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FFMPEG_DIR "" CACHE PATH "FFmpeg shared dev package (contains include/ and lib/)")
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../protocol protocol EXCLUDE_FROM_ALL)

add_executable(ScreenShareReceiver WIN32 main.cpp)
target_include_directories(ScreenShareReceiver PRIVATE ${FFMPEG_DIR}/include)
target_link_directories(ScreenShareReceiver PRIVATE ${FFMPEG_DIR}/lib)
target_link_libraries(ScreenShareReceiver PRIVATE ss_protocol avformat avcodec avutil swscale swresample
  d3d11 dxgi d3dcompiler ws2_32 dnsapi ole32 uuid windowsapp)
target_compile_definitions(ScreenShareReceiver PRIVATE _CRT_SECURE_NO_WARNINGS _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
