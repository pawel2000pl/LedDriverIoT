# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.12)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_compile_definitions(HTTPS_LOGLEVEL=0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(iot-led-driver)
