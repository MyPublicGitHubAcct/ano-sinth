# M1.11 task 3, stage 1: the resize probe (docs/gui/resizing.md, "Through each
# format's wrapper"). A project of its own, not part of the build: a plugin
# whose editor is the toy design in a resizable frame, built as VST3, AU and
# Standalone with placeholder codes of its own, and a host that loads the
# VST3 and the AU through JUCE's own hosting and resizes them from both sides.
# Configured and run by try-resize.sh (macOS).
cmake_minimum_required(VERSION 3.22)
project(brutalis_resize_probe VERSION 0.1.0 LANGUAGES C CXX OBJCXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(BRUTALIS_ROOT "" CACHE PATH "The repository")
add_subdirectory(${BRUTALIS_ROOT}/external/JUCE ${CMAKE_BINARY_DIR}/juce)
add_subdirectory(${BRUTALIS_ROOT}/libs/gui ${CMAKE_BINARY_DIR}/anoesis_gui)

# The probe's own codes: not Brutalis's, and installed nowhere (the host
# registers the AU in its own process).
juce_add_plugin(resize_probe
    PRODUCT_NAME             "Resize Probe"
    COMPANY_NAME             "Probe"
    BUNDLE_ID                "org.example.resizeprobe"
    PLUGIN_MANUFACTURER_CODE Tprb
    PLUGIN_CODE              Rszp
    FORMATS                  VST3 AU Standalone
    IS_SYNTH                 TRUE
    NEEDS_MIDI_INPUT         TRUE
    NEEDS_MIDI_OUTPUT        FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    AU_EXPORT_PREFIX         ResizeProbeAU)
target_sources(resize_probe PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/probe_plugin.cpp
    ${BRUTALIS_ROOT}/tests/gui/resize_candidates.cpp)
target_include_directories(resize_probe PRIVATE ${BRUTALIS_ROOT}/tests/gui)
target_compile_definitions(resize_probe PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(resize_probe PRIVATE
    anoesis::anoesis_gui
    juce::juce_audio_utils
    juce::juce_recommended_config_flags)

juce_add_console_app(resize_host)
target_sources(resize_host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/probe_host.cpp)
target_compile_definitions(resize_host PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)
target_link_libraries(resize_host PRIVATE
    juce::juce_audio_processors
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    "-framework AudioToolbox"
    "-framework CoreFoundation"
    "-framework CoreAudioKit")
