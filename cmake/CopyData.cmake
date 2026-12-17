# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# cmake -DSOURCE=<data> -DDEST=<build>/share/oxcam -P CopyData.cmake
# Makes DEST the same as SOURCE (without the *.license files, as the install has it): changed
# files are copied, and files no longer in SOURCE are removed, so a post deleted from data/posts
# leaves the build's list too.

cmake_minimum_required(VERSION 3.25) # policies in script mode (IN_LIST)

file(GLOB_RECURSE sources RELATIVE ${SOURCE} ${SOURCE}/*)
list(FILTER sources EXCLUDE REGEX "\\.license$")
foreach(f IN LISTS sources)
    get_filename_component(dir ${DEST}/${f} DIRECTORY)
    file(MAKE_DIRECTORY ${dir})
    file(COPY_FILE ${SOURCE}/${f} ${DEST}/${f} ONLY_IF_DIFFERENT)
endforeach()
file(GLOB_RECURSE copies RELATIVE ${DEST} ${DEST}/*)
foreach(f IN LISTS copies)
    if(NOT f IN_LIST sources)
        file(REMOVE ${DEST}/${f})
    endif()
endforeach()
