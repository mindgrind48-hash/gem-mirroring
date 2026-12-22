cmake_minimum_required(VERSION 3.16)
project(ss_protocol CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(ss_protocol STATIC src/protocol.cpp)
target_include_directories(ss_protocol PUBLIC include)

add_executable(test_protocol tests/test_protocol.cpp)
target_link_libraries(test_protocol PRIVATE ss_protocol)
enable_testing()
add_test(NAME protocol_unit COMMAND test_protocol)
