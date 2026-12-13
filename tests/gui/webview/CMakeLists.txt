# M1.11 task 1, stage 1: the WebView probe (docs/gui/editor.md, "Native or
# WebView"). A project of its own, not part of the build: the build turns
# JUCE_WEB_BROWSER off for every target. Configured and run by try-webview.sh.
cmake_minimum_required(VERSION 3.22)
project(brutalis_webview_probe VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(BRUTALIS_ROOT "" CACHE PATH "The repository")
# JUCE's option to draw each dirty area on its own (a Metal layer on macOS)
# instead of their bounding box; try-webview.sh builds the probe both ways.
option(PROBE_MULTIPLE_PAINT_CALLS "JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS" OFF)
add_subdirectory(${BRUTALIS_ROOT}/external/JUCE ${CMAKE_BINARY_DIR}/juce)

juce_add_console_app(webview_probe)
target_sources(webview_probe PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/webview_probe.cpp
    ${BRUTALIS_ROOT}/tests/gui/binding_candidates.cpp)
target_compile_definitions(webview_probe PRIVATE
    JUCE_WEB_BROWSER=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_USE_CURL=0
    JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=$<BOOL:${PROBE_MULTIPLE_PAINT_CALLS}>)
target_link_libraries(webview_probe PRIVATE
    juce::juce_gui_extra
    juce::juce_recommended_config_flags)
