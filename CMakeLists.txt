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

find_package(Qt6 6.7 REQUIRED COMPONENTS Widgets)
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
# Everything but main() is a library, so the GUI tests drive the same code.
qt_add_library(af2qt_ui STATIC
    src/MainWindow.cpp src/MainWindow.h src/MainWindowExtras.cpp
    # --- sessions: backups, archives, session clips, .otio, New Multitrack Session
    src/sessions/SessionFiles.cpp src/sessions/SessionFiles.h
    src/sessions/SessionDialogs.cpp src/sessions/SessionDialogs.h
    # --- end sessions
    src/Prefs.cpp src/Prefs.h
    src/Translator.cpp src/Translator.h
    src/Project.cpp src/Project.h
    src/Session.cpp src/Session.h
    src/Theme.cpp src/Theme.h
    src/TimeFormat.h
    src/dialogs/ClipPropertiesDialog.cpp src/dialogs/ClipPropertiesDialog.h
    src/dialogs/EffectDialog.cpp src/dialogs/EffectDialog.h
    src/fx/FxModel.cpp src/fx/FxModel.h
    src/fx/FxWidgets.cpp src/fx/FxWidgets.h
    src/fx/FxFaces.cpp src/fx/FxFaces.h
    src/fx/FxPanels.cpp src/fx/FxPanels.h
    # --- fx: the effect list with search, plug-in device panels
    src/fx/EffectMenu.cpp src/fx/EffectMenu.h
    src/fx/PluginFace.cpp src/fx/PluginFace.h
    # --- end fx
    src/fx/FxParts.cpp src/fx/FxParts.h
    src/fx/panels/Panels.h
    src/fx/panels/Dynamics.cpp
    src/fx/panels/Units.cpp
    src/fx/panels/Space.cpp
    src/fx/panels/Delay.cpp
    src/fx/panels/Modulation.cpp
    src/fx/panels/Studio.cpp
    src/fx/panels/Filters.cpp
    src/fx/panels/BandEq.cpp
    src/fx/panels/Phase.cpp
    src/fx/panels/Center.cpp
    src/fx/panels/Mixer.cpp
    src/fx/panels/TubeMaster.cpp
    src/fx/panels/ParametricEq.cpp
    src/fx/panels/Width.cpp
    src/dialogs/ExportDialog.cpp src/dialogs/ExportDialog.h
    src/dialogs/GenerateDialog.cpp src/dialogs/GenerateDialog.h
    src/dialogs/InstrumentDialog.cpp src/dialogs/InstrumentDialog.h
    src/dialogs/PluginControlsDialog.cpp src/dialogs/PluginControlsDialog.h
    src/dialogs/PluginManagerDialog.cpp src/dialogs/PluginManagerDialog.h
    src/dialogs/PreferencesDialog.cpp src/dialogs/PreferencesDialog.h
    src/dialogs/SpatializeDialog.cpp src/dialogs/SpatializeDialog.h
    src/dialogs/SpokenWordDialog.cpp src/dialogs/SpokenWordDialog.h
    # --- shell: the window around the editors (ui.rs 2.5), keyboard shortcuts (keymap.rs, shortcuts_ui.rs)
    src/MainWindowShell.cpp src/MainWindowMenus.cpp src/Shortcuts.cpp src/Shortcuts.h
    src/dialogs/ShortcutsDialog.cpp src/dialogs/ShortcutsDialog.h
    src/dialogs/SessionPropertiesDialog.cpp src/dialogs/SessionPropertiesDialog.h
    src/dialogs/MissingFilesDialog.cpp src/dialogs/MissingFilesDialog.h
    # --- end shell
    # --- shell-guide: Getting Started (guide.rs)
    src/dialogs/GuideDialog.cpp src/dialogs/GuideDialog.h src/dialogs/GuideScenes.cpp src/dialogs/GuideScenes.h
    # --- end shell-guide
    src/multitrack/MixerPanel.cpp src/multitrack/MixerPanel.h
    src/multitrack/MultitrackEditor.cpp src/multitrack/MultitrackEditor.h
    src/multitrack/MultitrackView.cpp src/multitrack/MultitrackView.h
    src/multitrack/OverviewStrip.cpp src/multitrack/OverviewStrip.h
    src/multitrack/PianoRoll.cpp src/multitrack/PianoRoll.h
    src/multitrack/SpacePanel.cpp src/multitrack/SpacePanel.h
    src/multitrack/TrackHeaders.cpp src/multitrack/TrackHeaders.h
    # --- multi: snapping choices (upstream 2.5.2)
    src/multitrack/Snapping.cpp src/multitrack/Snapping.h
    # --- end multi
    # --- mixwin: the Inspector (upstream inspector.rs)
    src/multitrack/Inspector.cpp src/multitrack/Inspector.h
    # --- end mixwin
    src/views/SpectralTools.h
    src/views/SpectralView.cpp src/views/SpectralView.h
    src/views/TimeLaneView.cpp src/views/TimeLaneView.h
    src/views/TimeRuler.cpp src/views/TimeRuler.h
    src/views/TimeView.cpp src/views/TimeView.h
    src/views/WaveformEditor.cpp src/views/WaveformEditor.h
    src/views/WaveformView.cpp src/views/WaveformView.h
    src/views/WheelInput.h
    src/widgets/Chrome.cpp src/widgets/Chrome.h
    src/widgets/Knob.cpp src/widgets/Knob.h
    src/widgets/LevelMeter.cpp src/widgets/LevelMeter.h
    src/widgets/AnalysisPanels.cpp src/widgets/AnalysisPanels.h
    src/widgets/DiagnosticsPanel.cpp src/widgets/DiagnosticsPanel.h
    src/widgets/EqGraph.cpp src/widgets/EqGraph.h
    src/widgets/FileInfoPanel.cpp src/widgets/FileInfoPanel.h
    src/widgets/HistoryPanel.cpp src/widgets/HistoryPanel.h
    # --- wave: dropped sound on the status bar (dropouts.rs); words on pictures (theme.rs readable)
    src/widgets/DropoutsLabel.cpp src/widgets/DropoutsLabel.h src/views/Readable.h
    # --- end wave
    # --- step2-jobs: the background tasks on the status bar
    src/widgets/TasksButton.cpp src/widgets/TasksButton.h
    # --- end step2-jobs
    src/widgets/FilesPanel.cpp src/widgets/FilesPanel.h
    src/widgets/MarkersPanel.cpp src/widgets/MarkersPanel.h
    src/widgets/RackPanel.cpp src/widgets/RackPanel.h
    src/widgets/StemsPanel.cpp src/widgets/StemsPanel.h
    src/Brand.cpp src/Brand.h
    src/chrome/ChromeFx.cpp src/chrome/ChromeFx.h
    # Retro: the win95 chrome, backlit caps, the theme font (retro.rs, backlit.rs, skin.rs fonts).
    src/chrome/Retro.cpp src/chrome/Retro.h src/chrome/Backlit.cpp src/chrome/Backlit.h
    src/chrome/Fonts.cpp src/chrome/Fonts.h
    # The glass HUD look (hud.rs, caustics.rs, pictures.rs, wind.rs).
    src/chrome/Hud.cpp src/chrome/Hud.h src/chrome/HudPaint.cpp src/chrome/HudPaint.h
    src/chrome/HudCaustics.cpp src/chrome/HudCaustics.h src/chrome/HudPictures.cpp src/chrome/HudPictures.h
    # Skin: columns, bands, bars, bevels, title and status line; neon life; live themes
    src/chrome/Skin.cpp src/chrome/Skin.h
    src/chrome/TitleBar.cpp src/chrome/TitleBar.h
    src/chrome/MallLife.cpp src/chrome/MallLife.h
    src/chrome/LiveTheme.cpp src/chrome/LiveTheme.h
    # Start-up and pointers: the boot sequence, theme splashes, jingles, theme pointers
    src/chrome/Boot.cpp src/chrome/Boot.h
    src/chrome/Splash.cpp src/chrome/Splash.h
    src/chrome/Jingles.cpp src/chrome/Jingles.h
    src/chrome/Pointers.cpp src/chrome/Pointers.h
    # --- chrome: the level knob (level_hud.rs), four-corner dividers
    # (corners.rs), the marker chrome (marker.rs), native plug-ins' own
    # panels (plugin_editor.rs)
    src/views/LevelHud.cpp src/views/LevelHud.h
    src/widgets/DockCorners.cpp src/widgets/DockCorners.h
    src/chrome/Marker.cpp src/chrome/Marker.h
    src/fx/PluginEditorView.cpp src/fx/PluginEditorView.h
    # --- end chrome
    # --- media: the Video panel and video row (video.rs), the Visualizer (visualizer.rs)
    src/widgets/VideoPanel.cpp src/widgets/VideoPanel.h
    src/multitrack/VideoRow.cpp src/multitrack/VideoRow.h
    src/widgets/VisualizerPanel.cpp src/widgets/VisualizerPanel.h
    # --- end media
)
target_include_directories(af2qt_ui PUBLIC src)
target_link_libraries(af2qt_ui PUBLIC Qt6::Widgets af2_bridge_cxx)
# AudiForm 2's own artwork, straight from the submodule (src/Brand): the
# Zero Point icon, the masks the theme's icon is painted from, and the
# themes' own icon pictures.
set(AF2_ICON_SIZES 16 20 24 32 40 48 64 128 256)
set(AF2_ICON_PICTURES abyss aero analog desktop95 pastel pastel-night phosphor prism solar studio sunset undercurrent)
set(AF2_ART)
foreach(size IN LISTS AF2_ICON_SIZES)
    list(APPEND AF2_ART upstream/assets/icon/audiform2-${size}.png
        upstream/assets/icon/masks/mask-${size}.png upstream/assets/icon/masks/fx-${size}.png)
    foreach(pic IN LISTS AF2_ICON_PICTURES)
        list(APPEND AF2_ART upstream/assets/icon/pictures/${pic}-${size}.png)
    endforeach()
endforeach()
# The themes' own pictures, start-up jingles and mouse pointers (src/chrome),
# as :/af2/themes/..., :/af2/jingles/..., :/af2/pointers/...
file(GLOB AF2_THEME_ART RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    upstream/assets/themes/*.png upstream/assets/themes/*.jpg
    upstream/assets/jingles/*.flac upstream/assets/pointers/*.png)
list(APPEND AF2_ART ${AF2_THEME_ART})
qt_add_resources(af2qt_ui "af2_art" PREFIX "/af2" BASE upstream/assets FILES ${AF2_ART})
target_compile_definitions(af2qt_ui PUBLIC
    AF2QT_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(af2qt_ui PRIVATE -Wall -Wextra)
endif()

qt_add_executable(audiform2qt src/main.cpp)
target_link_libraries(audiform2qt PRIVATE af2qt_ui)

set_target_properties(audiform2qt PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
)

install(TARGETS audiform2qt BUNDLE DESTINATION . RUNTIME DESTINATION bin)

# --- Tests ---------------------------------------------------------------
option(AF2QT_BUILD_TESTS "Build the GUI tests" ON)
if(AF2QT_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(af2qt_gui_tests tests/gui_tests.cpp)
    target_link_libraries(af2qt_gui_tests PRIVATE af2qt_ui Qt6::Test)
    add_test(NAME gui_tests COMMAND af2qt_gui_tests)
    # No display or audio device needed.
    set_tests_properties(gui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
