# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# libFuzzer targets (Clang only). Configure with the linux-clang-fuzz preset, which also builds
# the libraries with -fsanitize=fuzzer-no-link for coverage. Run, for example:
#   build/linux-clang-fuzz/bin/fuzz_toollib -max_total_time=300 data/tool-libraries
# Seeds: fuzz_post data/posts, fuzz_step data/fittings, fuzz_gcode a posted program.

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "OCAM_BUILD_FUZZERS requires Clang (libFuzzer)")
endif()

function(ocam_add_fuzzer name source library)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE ${library})
    target_compile_options(${name} PRIVATE -fsanitize=fuzzer,address,undefined)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer,address,undefined)
endfunction()

ocam_add_fuzzer(fuzz_toollib FuzzToolLibrary.cpp ocam::document)
ocam_add_fuzzer(fuzz_project FuzzProject.cpp ocam::document)
ocam_add_fuzzer(fuzz_archive FuzzArchive.cpp ocam::document)
ocam_add_fuzzer(fuzz_post FuzzPost.cpp ocam::post)
ocam_add_fuzzer(fuzz_gcode FuzzGcode.cpp ocam::post)
target_compile_definitions(fuzz_gcode PRIVATE OCAM_FUZZ_POSTS="${PROJECT_SOURCE_DIR}/data/posts")
ocam_add_fuzzer(fuzz_step FuzzStep.cpp ocam::cad)
