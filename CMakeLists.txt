# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.25)

project(OxCAM
    VERSION 0.6.0
    DESCRIPTION "Clean-room open-source CAM"
    HOMEPAGE_URL "https://github.com/just-push-it/OxCAM"
    LANGUAGES CXX)

if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported. Use a preset: cmake --preset <name>")
endif()

option(OCAM_BUILD_TESTS "Build unit tests" ON)
option(OCAM_BUILD_GUI "Build the Qt 6 desktop application" OFF)
option(OCAM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(OCAM_BUILD_FUZZERS "Build libFuzzer targets (Clang only)" OFF)
option(OCAM_BUILD_PYTHON "Build the Python bindings (needs nanobind)" OFF)
option(OCAM_TESTS_REQUIRE_RENDER
    "Render tests fail, instead of skipping, where render cannot draw (CI with a display)" OFF)
option(OCAM_DEV_TRACES
       "Compile the developers' debug traces (switched on by environment variables) into the libraries"
       OFF)
set(OCAM_SANITIZERS "" CACHE STRING "Semicolon list of sanitizers (e.g. address;undefined)")
option(OCAM_KEEP_ASSERTS
       "Keep assertions (no NDEBUG; libstdc++ assertions) in optimized builds, as CI does" OFF)
if(OCAM_KEEP_ASSERTS)
    # The optimized configurations define NDEBUG by default; without it Eigen's and the other
    # libraries' asserts stay live at optimized speed. (MSVC's checked iterators cannot be turned
    # on here: the vcpkg libraries are built without them and would not link.)
    foreach(config RELEASE RELWITHDEBINFO MINSIZEREL)
        foreach(lang C CXX)
            string(REGEX REPLACE "[/-]DNDEBUG" "" CMAKE_${lang}_FLAGS_${config}
                                 "${CMAKE_${lang}_FLAGS_${config}}")
        endforeach()
    endforeach()
    if(NOT MSVC)
        add_compile_definitions(_GLIBCXX_ASSERTIONS)
    endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)

list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)
include(CompilerWarnings)
include(Sanitizers)
include(ModuleGraph)
include(OxCAMHelpers)

# Imported targets are directory-scoped, so OpenCASCADE is found here for libs/cad, the GUI and
# the fixture generator alike.
find_package(OpenCASCADE CONFIG REQUIRED)

# OpenCASCADE's TKernel names the C++ library (stdc++) as a link library. GCC links it anyway;
# naming it puts the shared libstdc++ on the link line ahead of -static-libstdc++, which the
# Linux release build uses so its programs run on systems with an older libstdc++.
if(TARGET TKernel)
    get_target_property(_ocam_tkernel_libs TKernel INTERFACE_LINK_LIBRARIES)
    if(_ocam_tkernel_libs)
        list(REMOVE_ITEM _ocam_tkernel_libs "stdc++" "$<LINK_ONLY:stdc++>")
        set_target_properties(TKernel PROPERTIES INTERFACE_LINK_LIBRARIES "${_ocam_tkernel_libs}")
    endif()
endif()

# Generated test fixtures (STEP files and a sample project), used by tests in several directories.
set(OCAM_FIXTURE_DIR ${PROJECT_BINARY_DIR}/fixtures)

if(OCAM_BUILD_TESTS)
    enable_testing()
    find_package(Catch2 3 CONFIG REQUIRED)
    include(Catch)
endif()

add_subdirectory(libs)

# The data folder (built-in posts, machines, fittings, snippets, tool libraries) where an installed
# program finds it, ../share/oxcam from bin/: the programs, tests and the Python module built here
# find the same files the same way (ocam::dataDirectory, #261). Copied on every build; nothing in
# data/ is compiled in.
add_custom_target(ocam_data ALL
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${PROJECT_SOURCE_DIR}/data
            -DDEST=${PROJECT_BINARY_DIR}/share/oxcam -P ${PROJECT_SOURCE_DIR}/cmake/CopyData.cmake
    COMMENT "Copying data/ to share/oxcam"
    VERBATIM)
add_dependencies(ocam_foundation ocam_data)
add_subdirectory(apps)

if(OCAM_BUILD_PYTHON)
    add_subdirectory(bindings/python)
endif()

if(OCAM_BUILD_TESTS)
    add_subdirectory(tests)
    # Build tools (the user documentation's generated tables), checked by the tests.
    add_subdirectory(tools)
endif()

if(OCAM_BUILD_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()

include(Packaging)
