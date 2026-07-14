# Required CMake version
cmake_minimum_required(VERSION 3.22)


# Set up ESP-IDF build environment
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Force the ESP-IDF build system to only compile required components
idf_build_set_property(MINIMAL_BUILD ON)

# Project name
project(app)