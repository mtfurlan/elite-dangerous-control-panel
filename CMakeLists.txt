cmake_minimum_required(VERSION 3.13)

include(vendor/pico-sdk/pico_sdk_init.cmake)

project(ed_control_panel)

set(CMAKE_BUILD_TYPE Debug)
set(CMAKE_EXPORT_COMPILE_COMMANDS true)

pico_sdk_init()


add_subdirectory(vendor/adamboardman-pico-interfaces)
add_subdirectory(vendor/adamboardman-pico-mcp23017)
add_subdirectory(vendor/QuadratureDecoder)

add_subdirectory(src)
