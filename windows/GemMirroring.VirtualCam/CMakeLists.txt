cmake_minimum_required(VERSION 3.25)
project(GemMirroringVirtualCam VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(GemMirroring.VirtualCam SHARED
    src/vcam_module.cpp
)

if(WIN32)
    target_link_libraries(GemMirroring.VirtualCam PRIVATE ole32)
endif()
