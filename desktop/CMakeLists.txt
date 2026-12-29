cmake_minimum_required(VERSION 3.24)

project(StudioFlow
    VERSION 0.1.0
    DESCRIPTION "StudioFlow audio/video post-production pipeline desktop client"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(STUDIOFLOW_BUILD_TESTS "Build StudioFlow QtTest unit tests" ON)
option(STUDIOFLOW_ENABLE_FFMPEG "Build optional LGPL FFmpeg media backend (M2b)" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core
    Gui
    Qml
    Quick
    QuickControls2
    Network
)

qt_standard_project_setup(REQUIRES 6.5)

add_subdirectory(engine)

# Core non-GUI library (configuration, shared utilities) so tests link quickly.
add_library(studioflow_core STATIC
    src/app/AppConfig.h
    src/app/AppConfig.cpp
)

target_include_directories(studioflow_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(studioflow_core PUBLIC
    Qt6::Core
)

if(MSVC)
    target_compile_options(studioflow_core PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(studioflow_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

set(STUDIOFLOW_APP_SOURCES
    src/main.cpp
    src/app/ApplicationController.h
    src/app/ApplicationController.cpp
    src/network/BackendClient.h
    src/network/BackendClient.cpp
)

if(WIN32)
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc.in
        ${CMAKE_CURRENT_BINARY_DIR}/app.rc
        @ONLY
    )
    list(APPEND STUDIOFLOW_APP_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
endif()

qt_add_executable(studioflow
    ${STUDIOFLOW_APP_SOURCES}
)

# Register QML files under clean module-relative aliases so
# engine.loadFromModule("StudioFlow", "Main") resolves without a "qml/" prefix.
set_source_files_properties(qml/Main.qml PROPERTIES
    QT_RESOURCE_ALIAS Main.qml
)
set_source_files_properties(qml/Theme.qml PROPERTIES
    QT_RESOURCE_ALIAS Theme.qml
    QT_QML_SINGLETON_TYPE TRUE
)
set_source_files_properties(qml/components/SidebarButton.qml PROPERTIES
    QT_RESOURCE_ALIAS components/SidebarButton.qml
)
set_source_files_properties(qml/components/SectionHeader.qml PROPERTIES
    QT_RESOURCE_ALIAS components/SectionHeader.qml
)
set_source_files_properties(qml/components/StatCard.qml PROPERTIES
    QT_RESOURCE_ALIAS components/StatCard.qml
)
set_source_files_properties(qml/components/StatusBadge.qml PROPERTIES
    QT_RESOURCE_ALIAS components/StatusBadge.qml
)
set_source_files_properties(qml/views/ProjectsView.qml PROPERTIES
    QT_RESOURCE_ALIAS views/ProjectsView.qml
)
set_source_files_properties(qml/views/AssetsView.qml PROPERTIES
    QT_RESOURCE_ALIAS views/AssetsView.qml
)
set_source_files_properties(qml/views/PipelineView.qml PROPERTIES
    QT_RESOURCE_ALIAS views/PipelineView.qml
)
set_source_files_properties(qml/views/SettingsView.qml PROPERTIES
    QT_RESOURCE_ALIAS views/SettingsView.qml
)

qt_add_qml_module(studioflow
    URI StudioFlow
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/Theme.qml
        qml/components/SidebarButton.qml
        qml/components/SectionHeader.qml
        qml/components/StatCard.qml
        qml/components/StatusBadge.qml
        qml/views/ProjectsView.qml
        qml/views/AssetsView.qml
        qml/views/PipelineView.qml
        qml/views/SettingsView.qml
)

target_link_libraries(studioflow PRIVATE
    studioflow_core
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
)

if(MSVC)
    target_compile_options(studioflow PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(studioflow PRIVATE -Wall -Wextra -Wpedantic)
endif()

set_target_properties(studioflow PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
)

if(STUDIOFLOW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
