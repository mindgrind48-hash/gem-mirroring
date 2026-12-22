cmake_minimum_required(VERSION 3.25)
project(GemMirroringVirtualCam VERSION 2.0.0 LANGUAGES CXX)

add_library(GemMirroring.VirtualCam SHARED
    src/vcam_media_source.cpp
)

target_compile_features(GemMirroring.VirtualCam PRIVATE cxx_std_20)
target_compile_definitions(GemMirroring.VirtualCam PRIVATE
    NOMINMAX
    UNICODE
    _UNICODE
)

target_include_directories(GemMirroring.VirtualCam PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(GemMirroring.VirtualCam PRIVATE
    ole32
    advapi32
    d3d11
    dxgi
    mf
    mfplat
    mfuuid
    mfsensorgroup
    ksproxy
)

set_target_properties(GemMirroring.VirtualCam PROPERTIES
    OUTPUT_NAME "GemMirroring.VirtualCam"
    WINDOWS_EXPORT_ALL_SYMBOLS OFF
)
