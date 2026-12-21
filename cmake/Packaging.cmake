# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Install rules and CPack archives. Build an optimized preset, then:
#   cmake --build --preset msvc-release --target package
# produces OxCAM-<version>-<system>.zip with the applications, their shared-library
# dependencies (Windows: the vcpkg DLLs, the Visual C++ runtime and the Qt platform plugin;
# Linux: the executables without their debug information), the bundled machine, post
# and tool-library data, and the licence files.

include(GNUInstallDirs)

set(OCAM_INSTALL_TARGETS oxcam-cli)
if(TARGET oxcam-gui)
    list(APPEND OCAM_INSTALL_TARGETS oxcam-gui)
endif()

if(WIN32)
    # Ship the DLLs the executables load. vcpkg keeps release DLLs in <triplet>/bin and debug
    # ones in <triplet>/debug/bin.
    install(TARGETS ${OCAM_INSTALL_TARGETS}
        RUNTIME_DEPENDENCY_SET ocam_runtime
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    set(_vcpkg_root "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
    install(RUNTIME_DEPENDENCY_SET ocam_runtime
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
        POST_EXCLUDE_REGEXES "[Ss]ystem32" "[Ss]ys[Ww][Oo][Ww]64"
        DIRECTORIES "$<IF:$<CONFIG:Debug>,${_vcpkg_root}/debug/bin,${_vcpkg_root}/bin>")
    # The Visual C++ runtime (msvcp140*.dll, vcruntime140*.dll) is excluded above with System32,
    # where the build machine has it. A PC without the Visual C++ Redistributable, or with an
    # older one, has no such DLLs to load, so the archive carries them next to the programs.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
    # The Qt platform plugin is installed by apps/opencam-gui (where Qt is found).
else()
    # vcpkg's default Linux and macOS triplets link dependencies statically. A shared Qt
    # platform plugin, when the port builds one, is installed by apps/opencam-gui.
    install(TARGETS ${OCAM_INSTALL_TARGETS} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_STRIP)
        # GCC's debug information is in the executables themselves (macOS keeps it apart): it
        # made the 0.5.0 Linux archive 386 MB. Installed optimized builds drop it and keep the
        # symbol table, so a crash's backtrace still names the functions.
        foreach(target IN LISTS OCAM_INSTALL_TARGETS)
            install(CODE "
                string(TOUPPER \"\${CMAKE_INSTALL_CONFIG_NAME}\" _ocam_config)
                set(_ocam_bindir \"${CMAKE_INSTALL_BINDIR}\")
                if(NOT IS_ABSOLUTE \"\${_ocam_bindir}\")
                    set(_ocam_bindir \"\${CMAKE_INSTALL_PREFIX}/\${_ocam_bindir}\")
                endif()
                if(NOT _ocam_config STREQUAL \"DEBUG\")
                    execute_process(COMMAND \"${CMAKE_STRIP}\" --strip-debug
                        \"\$ENV{DESTDIR}\${_ocam_bindir}/$<TARGET_FILE_NAME:${target}>\"
                        COMMAND_ERROR_IS_FATAL ANY)
                endif()")
        endforeach()
    endif()
endif()

install(DIRECTORY ${PROJECT_SOURCE_DIR}/data/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/oxcam
    PATTERN "*.license" EXCLUDE)
install(FILES
        ${PROJECT_SOURCE_DIR}/LICENSE
        ${PROJECT_SOURCE_DIR}/README.md
        ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR})

set(CPACK_PACKAGE_NAME "OxCAM")
set(CPACK_PACKAGE_VENDOR "OxCAM contributors")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "OxCAM")
set(CPACK_PACKAGE_FILE_NAME "OxCAM-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
else()
    set(CPACK_GENERATOR "TGZ")
endif()
set(CPACK_SOURCE_GENERATOR "")
include(CPack)
