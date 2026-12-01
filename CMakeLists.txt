cmake_minimum_required(VERSION 3.22)
project(AudiForm2QT VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/upstream/Cargo.toml")
    message(FATAL_ERROR "The upstream submodule is missing: run `git submodule update --init`")
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

# --- Rust core -----------------------------------------------------------
# Corrosion builds the Rust bridge crate with cargo and generates the
# C++ side of its cxx bridge.
include(FetchContent)
FetchContent_Declare(
    Corrosion
    GIT_REPOSITORY https://github.com/corrosion-rs/corrosion.git
    GIT_TAG v0.5.2
)
FetchContent_MakeAvailable(Corrosion)

corrosion_import_crate(MANIFEST_PATH Cargo.toml CRATES af2_bridge)
corrosion_add_cxxbridge(af2_bridge_cxx
    CRATE af2_bridge
    MANIFEST_PATH rust/af2_bridge
    FILES lib.rs
)

# Native libraries the Rust crates link through build scripts, which
# Corrosion's link-library probe (an empty crate) does not see.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(ALSA REQUIRED) # cpal
    target_link_libraries(af2_bridge INTERFACE ALSA::ALSA)
endif()

# --- Qt frontend ---------------------------------------------------------
qt_add_executable(audiform2qt
    src/main.cpp
    src/MainWindow.cpp src/MainWindow.h
    src/Session.cpp src/Session.h
    src/TimeFormat.h
    src/views/WaveformView.cpp src/views/WaveformView.h
    src/widgets/LevelMeter.cpp src/widgets/LevelMeter.h
    src/widgets/FileInfoPanel.cpp src/widgets/FileInfoPanel.h
)
target_include_directories(audiform2qt PRIVATE src)
target_link_libraries(audiform2qt PRIVATE Qt6::Widgets af2_bridge_cxx)
target_compile_definitions(audiform2qt PRIVATE
    AF2QT_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(audiform2qt PRIVATE -Wall -Wextra)
endif()

set_target_properties(audiform2qt PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
)

install(TARGETS audiform2qt BUNDLE DESTINATION . RUNTIME DESTINATION bin)
