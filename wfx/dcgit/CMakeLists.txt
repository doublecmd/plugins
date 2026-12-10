cmake_minimum_required(VERSION 3.16)
project(dcgit CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(ENABLE_QT6 "Build Qt6 helper and WFX plugin variant" ON)
option(ENABLE_GTK3 "Build GTK3 helper and WFX plugin variant" ON)
option(ENABLE_TESTS "Build dcgit test executables" ON)

# --- Shared Core Library (UI-agnostic C++20, zero Qt/GTK dependencies) ---
add_library(dcgit_core STATIC
    src/core/BridgeInstaller.cpp
    src/core/CliOptions.cpp
    src/core/DcGitConfig.cpp
    src/core/GitProcess.cpp
    src/core/GitRepo.cpp
    src/core/MenuModel.cpp
    src/core/WfxEngine.cpp
)
target_include_directories(dcgit_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
)

# --- Qt6 Variant (dcgit_qt6 helper + dcgit_qt6.wfx plugin) ---
if(ENABLE_QT6)
    find_package(Qt6 QUIET COMPONENTS Core Gui Widgets)
    if(Qt6_FOUND)
        add_executable(dcgit_qt6
            src/qt6/main_qt6.cpp
            src/qt6/MicroDialogs.cpp
            src/qt6/PopupMenuDialog.cpp
            src/qt6/SettingsDialog.cpp
        )
        target_include_directories(dcgit_qt6 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/qt6
        )
        target_link_libraries(dcgit_qt6 PRIVATE
            dcgit_core
            Qt6::Widgets
            Qt6::Gui
            Qt6::Core
        )

        add_library(dcgit_qt6_wfx SHARED
            src/wfx/plugin_wfx.cpp
        )
        target_compile_definitions(dcgit_qt6_wfx PRIVATE
            DCGIT_HELPER_BINARY="dcgit_qt6"
        )
        target_include_directories(dcgit_qt6_wfx PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk
        )
        target_link_libraries(dcgit_qt6_wfx PRIVATE
            dcgit_core
            ${CMAKE_DL_LIBS}
        )
        set_target_properties(dcgit_qt6_wfx PROPERTIES
            PREFIX ""
            OUTPUT_NAME "dcgit_qt6"
            SUFFIX ".wfx"
        )
    else()
        message(STATUS "dcgit: Qt6 not found — Qt6 variant skipped")
    endif()
endif()

# --- GTK3 Variant (dcgit_gtk3 helper + dcgit_gtk3.wfx plugin) ---
if(ENABLE_GTK3)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 gtk+-3.0)
    if(GTK3_FOUND)
        add_executable(dcgit_gtk3
            src/gtk3/main_gtk3.cpp
            src/gtk3/MicroDialogsGtk.cpp
            src/gtk3/PopupMenuGtk.cpp
            src/gtk3/SettingsDialogGtk.cpp
        )
        target_include_directories(dcgit_gtk3 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/gtk3
            ${GTK3_INCLUDE_DIRS}
        )
        target_link_libraries(dcgit_gtk3 PRIVATE
            dcgit_core
            ${GTK3_LIBRARIES}
        )

        add_library(dcgit_gtk3_wfx MODULE
            src/wfx/plugin_wfx.cpp
        )
        target_compile_definitions(dcgit_gtk3_wfx PRIVATE
            DCGIT_HELPER_BINARY="dcgit_gtk3"
        )
        target_include_directories(dcgit_gtk3_wfx PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk
        )
        target_link_libraries(dcgit_gtk3_wfx PRIVATE
            dcgit_core
            ${CMAKE_DL_LIBS}
        )
        target_link_options(dcgit_gtk3_wfx PRIVATE -static-libstdc++ -static-libgcc)
        set_target_properties(dcgit_gtk3_wfx PROPERTIES
            PREFIX ""
            OUTPUT_NAME "dcgit_gtk3"
            SUFFIX ".wfx"
        )
    else()
        message(STATUS "dcgit: gtk+-3.0 not found — GTK3 variant skipped")
    endif()
endif()

# --- Tests ---
if(ENABLE_TESTS)
    add_executable(test_dcgit_core
        tests/test_core.cpp
    )
    target_link_libraries(test_dcgit_core PRIVATE dcgit_core)

    add_executable(test_dcgit_wfx
        tests/test_wfx.cpp
    )
    target_include_directories(test_dcgit_wfx PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../../sdk
    )
    target_link_libraries(test_dcgit_wfx PRIVATE
        dcgit_core
        ${CMAKE_DL_LIBS}
    )
endif()
