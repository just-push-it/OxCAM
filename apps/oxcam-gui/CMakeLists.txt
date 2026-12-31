# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Qt6 REQUIRED COMPONENTS Network Widgets)
# The background in-process stock runs below generation, in a TBB arena of low priority (#240).
find_package(TBB CONFIG REQUIRED)
# The signature on a release's hashes (ReleaseSignature.cpp).
find_package(unofficial-sodium CONFIG REQUIRED)

# The application's code, as a library: oxcam-gui is main.cpp on top of it, and the GUI checks
# (tests/gui, oxcam-gui-test) drive the same code. Test code never goes in here.
add_library(oxcam_gui_lib STATIC
    AgentLink.cpp
    AgentLink.hpp
    Appearance.cpp
    Appearance.hpp
    AppStartup.cpp
    AppStartup.hpp
    AppStyle.cpp
    AppStyle.hpp
    AppUpdate.cpp
    AppUpdate.hpp
    BugReportDialog.cpp
    BugReportDialog.hpp
    BuildInfo.hpp
    ComboLists.cpp
    ComboLists.hpp
    Commands.cpp
    Commands.hpp
    CuttingPresetDialog.cpp
    CuttingPresetDialog.hpp
    FieldFormulas.cpp
    FieldFormulas.hpp
    FoldSection.cpp
    FoldSection.hpp
    HolderImportDialog.cpp
    HolderImportDialog.hpp
    ImportReportDialog.cpp
    ImportReportDialog.hpp
    InspectionPartDialog.cpp
    InspectionPartDialog.hpp
    InspectionDefaults.cpp
    InspectionDefaults.hpp
    InspectionReport.cpp
    InspectionReport.hpp
    LatheFittingsDialog.cpp
    LatheFittingsDialog.hpp
    MachineLibrary.cpp
    MachineLibrary.hpp
    MachineLibraryDialog.cpp
    MachineLibraryDialog.hpp
    MachineLengthBox.hpp
    MachinePartsImportDialog.cpp
    MachinePartsImportDialog.hpp
    MainWindow.cpp
    MainWindow.hpp
    OcctView.cpp
    OcctView.hpp
    OpenCamSettings.cpp
    OpenCamSettings.hpp
    OperationDefaults.cpp
    OperationDefaults.hpp
    OperationGroups.cpp
    OperationGroups.hpp
    ParamEditors.cpp
    ParamEditors.hpp
    PartTable.cpp
    PartTable.hpp
    PdfWriter.cpp
    PdfWriter.hpp
    PdfReport.cpp
    PdfReport.hpp
    PostChoices.cpp
    PostChoices.hpp
    PostDialog.cpp
    PostDialog.hpp
    PostEditor.cpp
    PostEditor.hpp
    PostLibrary.cpp
    PostLibrary.hpp
    PostOptionsForm.cpp
    PostOptionsForm.hpp
    PostProcessDialog.cpp
    PostProcessDialog.hpp
    PostsDialog.cpp
    PostsDialog.hpp
    PreferencesDialog.cpp
    PreferencesDialog.hpp
    ProjectTree.cpp
    ProjectTree.hpp
    PropertyPanel.cpp
    PropertyPanel.hpp
    PropertyPanelGeometry.cpp
    PropertyPanelHeights.cpp
    PropertyPanelInsert.cpp
    PropertyPanelInspection.cpp
    PropertyPanelInternal.hpp
    PropertyPanelOperation.cpp
    PropertyPanelProject.cpp
    PropertyPanelSetup.cpp
    PropertyPanelTurret.cpp
    ReleaseSignature.cpp
    ReleaseSignature.hpp
    SetupPlacementPanel.cpp
    SetupPlacementPanel.hpp
    SetupSheetExport.cpp
    SetupSheetExport.hpp
    SetupSheetLibrary.cpp
    SetupSheetLibrary.hpp
    SetupSheetsDialog.cpp
    SetupSheetsDialog.hpp
    ShowBuiltins.hpp
    SketchEditor.cpp
    SketchEditor.hpp
    SnippetLibrary.cpp
    SnippetLibrary.hpp
    SnippetLibraryDialog.cpp
    SnippetLibraryDialog.hpp
    SimulationPanel.cpp
    SimulationPanel.hpp
    StartHub.cpp
    StartHub.hpp
    ToolLibraries.cpp
    ToolLibraries.hpp
    ToolLibrariesDialog.cpp
    ToolLibrariesDialog.hpp
    ToolLibraryDialog.cpp
    ToolLibraryDialog.hpp
    ToolpathDataDialog.cpp
    ToolpathDataDialog.hpp
    ToolProfileView.cpp
    ToolProfileView.hpp
    ToolTips.cpp
    ToolTips.hpp
    Translations.cpp
    Translations.hpp
    TurretPreview.cpp
    TurretPreview.hpp
    TurretWindow.cpp
    TurretWindow.hpp
    Units.cpp
    Units.hpp
    UpdateCheck.cpp
    UpdateCheck.hpp
    UpdateSystem.cpp
    UpdateSystem.hpp
    UserFiles.cpp
    UserFiles.hpp
    ViewColors.cpp
    ViewColors.hpp
    WaitCursor.hpp
    WheelGuard.cpp
    WheelGuard.hpp
    WorkholdingLengths.cpp
    WorkholdingLengths.hpp
    WorkholdingLibrary.cpp
    WorkholdingLibrary.hpp
    WorkholdingLibraryDialog.cpp
    WorkholdingLibraryDialog.hpp
    WorkholdingSetupDialog.cpp
    WorkholdingSetupDialog.hpp
    WorkholdingWizard.cpp
    WorkholdingWizard.hpp
)
target_include_directories(oxcam_gui_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(oxcam_gui_lib PUBLIC
    ocam::agent
    ocam::document
    ocam::strategies
    ocam::view
    Qt6::Network
    Qt6::Widgets
    TBB::tbb
    ${OCAM_OCCT_MODELING_LIBS}
    TKService TKV3d TKOpenGl
    PRIVATE unofficial-sodium::sodium)
if(WIN32)
    # The publisher's signature on an installer (UpdateSystem.cpp).
    target_link_libraries(oxcam_gui_lib PRIVATE wintrust crypt32)
endif()
set_target_properties(oxcam_gui_lib PROPERTIES AUTOMOC ON)
ocam_set_warnings(oxcam_gui_lib)
ocam_enable_sanitizers(oxcam_gui_lib)

# Which commit this is, and whether it is a release (BuildInfo.hpp). Looked up on every build.
set(OCAM_BUILD_INFO ${CMAKE_CURRENT_BINARY_DIR}/BuildInfo.cpp)
add_custom_target(oxcam_build_info
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DVERSION=${PROJECT_VERSION}
            -DOUTPUT=${OCAM_BUILD_INFO} -P ${PROJECT_SOURCE_DIR}/cmake/WriteBuildInfo.cmake
    BYPRODUCTS ${OCAM_BUILD_INFO}
    COMMENT ""
    VERBATIM)
target_sources(oxcam_gui_lib PRIVATE ${OCAM_BUILD_INFO})
set_source_files_properties(${OCAM_BUILD_INFO} PROPERTIES SKIP_AUTOMOC ON)
add_dependencies(oxcam_gui_lib oxcam_build_info)

# The application icon (docs/branding has the drawings): embedded under :/icons for the window
# and taskbar, and in the Windows executable through oxcam-gui.rc.
set(OCAM_ICON_SIZES 16 24 32 48 64 128 256)
list(TRANSFORM OCAM_ICON_SIZES PREPEND icons/oxcam- OUTPUT_VARIABLE OCAM_ICON_PNGS)
list(TRANSFORM OCAM_ICON_PNGS APPEND .png)
qt_add_resources(oxcam_gui_lib icons
    PREFIX /icons
    BASE icons
    FILES ${OCAM_ICON_PNGS})

# The start hub shows this version's section of the changelog (StartHub.cpp).
set_source_files_properties(${PROJECT_SOURCE_DIR}/CHANGELOG.md
    PROPERTIES QT_RESOURCE_ALIAS CHANGELOG.md)
qt_add_resources(oxcam_gui_lib changelog
    PREFIX /changelog
    FILES ${PROJECT_SOURCE_DIR}/CHANGELOG.md)

set(OCAM_GUI_SOURCES main.cpp)
if(WIN32)
    list(APPEND OCAM_GUI_SOURCES oxcam-gui.rc)
endif()
ocam_add_executable(oxcam-gui SOURCES ${OCAM_GUI_SOURCES} DEPS oxcam_gui_lib)

set_target_properties(oxcam-gui PROPERTIES WIN32_EXECUTABLE ON)

# Linux desktops: a launcher entry and the icon in the hicolor theme.
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(FILES oxcam.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    foreach(size IN LISTS OCAM_ICON_SIZES)
        install(FILES icons/oxcam-${size}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
            RENAME oxcam.png)
    endforeach()
    install(FILES ${PROJECT_SOURCE_DIR}/docs/branding/oxcam-badge.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME oxcam.svg)
endif()

# Translations (docs/translations.md): translations/oxcam_<language>.ts, compiled by Qt's
# lrelease and embedded under :/i18n. Qt's Linguist tools are optional: a Qt installation, a
# distribution's Qt 6 tools package or `pip install PySide6-Essentials` provide them; point
# OCAM_QT_TOOLS_DIR at their folder when they are not on the PATH. Without lrelease the
# interface is in English only.
set(OCAM_QT_TOOLS_DIR "" CACHE PATH "Folder with Qt's lupdate and lrelease (optional)")
# A tool found earlier may be gone since (a deleted Python environment): look for it again.
foreach(tool OCAM_LUPDATE OCAM_LRELEASE)
    if(${tool} AND NOT EXISTS "${${tool}}")
        unset(${tool} CACHE)
    endif()
endforeach()
find_program(OCAM_LUPDATE NAMES lupdate lupdate-qt6 pyside6-lupdate
    HINTS ${OCAM_QT_TOOLS_DIR} ${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS})
find_program(OCAM_LRELEASE NAMES lrelease lrelease-qt6 pyside6-lrelease
    HINTS ${OCAM_QT_TOOLS_DIR} ${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS})
file(GLOB OCAM_TS_FILES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/translations/oxcam_*.ts)
if(OCAM_LRELEASE AND OCAM_TS_FILES)
    set(qm_files)
    foreach(ts IN LISTS OCAM_TS_FILES)
        get_filename_component(name ${ts} NAME_WE)
        set(qm ${CMAKE_CURRENT_BINARY_DIR}/i18n/${name}.qm)
        add_custom_command(OUTPUT ${qm}
            COMMAND ${OCAM_LRELEASE} -silent ${ts} -qm ${qm}
            DEPENDS ${ts}
            COMMENT "Compiling translation ${name}"
            VERBATIM)
        list(APPEND qm_files ${qm})
    endforeach()
    qt_add_resources(oxcam_gui_lib translations
        PREFIX /i18n
        BASE ${CMAKE_CURRENT_BINARY_DIR}/i18n
        FILES ${qm_files})
else()
    message(STATUS "Qt's lrelease not found (OCAM_QT_TOOLS_DIR): the interface is in English only")
endif()
if(OCAM_LUPDATE)
    # Brings the .ts files up to date with the texts in the sources; run it after changing
    # interface texts or the libraries' (regenerate i18n/LibraryStrings.cpp first).
    add_custom_target(update_translations
        COMMAND ${OCAM_LUPDATE} -silent -locations none -no-ui-lines
                ${CMAKE_CURRENT_SOURCE_DIR} -ts ${OCAM_TS_FILES}
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Updating translations/*.ts"
        VERBATIM)
endif()

# Qt loads its platform plugin from <exe dir>/platforms and its TLS backend (HTTPS for the
# update check) from <exe dir>/tls. Copy them there so the build tree runs, and install a shared
# plugin into the CPack archive. A static plugin is linked into the executable and is not a file
# to ship.
include(GNUInstallDirs)
foreach(entry
        platforms:QWindowsIntegrationPlugin platforms:QCocoaIntegrationPlugin
        platforms:QXcbIntegrationPlugin tls:QSchannelBackendPlugin
        tls:QTlsBackendOpenSSLPlugin)
    string(REPLACE ":" ";" entry "${entry}")
    list(GET entry 0 dir)
    list(GET entry 1 plugin)
    if(TARGET Qt6::${plugin})
        add_custom_command(TARGET oxcam-gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:oxcam-gui>/${dir}
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:Qt6::${plugin}>
                    $<TARGET_FILE_DIR:oxcam-gui>/${dir}/
            VERBATIM)
        get_target_property(_ocam_plugin_type Qt6::${plugin} TYPE)
        if(_ocam_plugin_type STREQUAL "SHARED_LIBRARY" OR _ocam_plugin_type STREQUAL "MODULE_LIBRARY")
            install(FILES $<TARGET_FILE:Qt6::${plugin}>
                DESTINATION ${CMAKE_INSTALL_BINDIR}/${dir})
        endif()
    endif()
endforeach()

if(OCAM_BUILD_TESTS)
    # Writes i18n/LibraryStrings.cpp (docs/translations.md); a developer tool, not installed.
    ocam_add_executable(oxcam-i18n-strings SOURCES i18n/WriteLibraryStrings.cpp DEPS oxcam_gui_lib)
endif()
