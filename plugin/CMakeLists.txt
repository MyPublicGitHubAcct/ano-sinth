# The Brutalis plugin: the only product-specific code. It wires the libraries
# together and owns the identity (names, codes, bundle ID).

# Public product info for C++ code. Holds only the public values; the private
# codes and bundle ID go to JUCE below and never into a header.
configure_file(brutalis_info.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/brutalis_info.hpp" @ONLY)

# Everything the plugin and its tests share: sources, include paths, and
# library links. Both the plugin and the test runner are final binaries, so
# each compiles these sources (and JUCE) once. Nothing else may link this.
add_library(brutalis_plugin_common INTERFACE)
target_sources(brutalis_plugin_common INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/source/amp_link.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/bank_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/browser.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/brutalis_theme.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/editor_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/editor_menus.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/editor_tables.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/engine_feed.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/engine_midi.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/engine_outputs.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/host_contract.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/instance_settings.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/locking.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/midi_control.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/parameter_laws.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/parameter_table.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/parameter_text.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/plugin_editor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/plugin_processor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/preset_actions.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/preset_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/reset_fade.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/session_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/settings_page.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/system_clipboard.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/shims/host_points.cpp)
target_include_directories(brutalis_plugin_common INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/source
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(brutalis_plugin_common INTERFACE
    anoesis::dsp
    anoesis::anoesis_gui
    anoesis::anoesis_interop
    juce::juce_audio_utils
    brutalis_factory_data
    brutalis_fonts)

# The VST3 is a shared object, and on Linux everything linked into one must be
# position-independent; macOS compiles that way anyway. Set here rather than in
# libs/dsp, which stays free of it for its other targets (STM32 later). JUCE's
# binary data libraries set it themselves.
set_target_properties(anoesis_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The factory banks (M1.10 task 5; docs/interop/init-patch.md#as-built): each
# released version's tracked file, embedded whole. A session names its
# version, so every released file stays; a change is a new version's file.
juce_add_binary_data(brutalis_factory_data
    HEADER_NAME brutalis_factory_data.h
    NAMESPACE brutalis_factory
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/factory/factory_1.brutalisbank)

# The editor's fonts (D9, C. Drafting; docs/gui/design.md#as-built): IBM Plex
# Sans Condensed and IBM Plex Mono, OFL 1.1, unmodified. Their licence, source
# and hashes are in fonts/OFL.txt and fonts/README.md.
juce_add_binary_data(brutalis_fonts
    HEADER_NAME brutalis_fonts.h
    NAMESPACE brutalis_fonts
    SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/fonts/IBMPlexSansCondensed-Medium.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/fonts/IBMPlexSansCondensed-SemiBold.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/fonts/IBMPlexMono-Regular.ttf)

# The AU's factory: JUCE names it after this prefix ("<prefix>Factory") in the
# Info.plist, and the AU shim exports it (below). The offset hosts call it.
set(BRUTALIS_AU_EXPORT_PREFIX BrutalisAU CACHE INTERNAL "The AU factory's name, less \"Factory\"")

# AU exists only on macOS.
set(brutalis_formats VST3 Standalone)
if(APPLE)
    list(APPEND brutalis_formats AU)
endif()

juce_add_plugin(brutalis
    PRODUCT_NAME             "${BRUTALIS_PRODUCT_NAME}"
    COMPANY_NAME             "${BRUTALIS_COMPANY_NAME}"
    BUNDLE_ID                "${BRUTALIS_BUNDLE_ID}"
    PLUGIN_MANUFACTURER_CODE "${BRUTALIS_MANUFACTURER_CODE}"
    PLUGIN_CODE              "${BRUTALIS_PLUGIN_CODE}"
    VERSION                  "${PROJECT_VERSION}"
    FORMATS                  ${brutalis_formats}
    IS_SYNTH                 TRUE
    NEEDS_MIDI_INPUT         TRUE
    NEEDS_MIDI_OUTPUT        FALSE
    IS_MIDI_EFFECT           FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    NEEDS_WEB_BROWSER        FALSE
    NEEDS_CURL               FALSE
    AU_EXPORT_PREFIX         ${BRUTALIS_AU_EXPORT_PREFIX})

target_link_libraries(brutalis PRIVATE brutalis_plugin_common)

# The shims (docs/interop/host-bridge.md#as-built): our entry points in front
# of JUCE's, which a compile definition renames on the format target (no JUCE
# file changes), so the host's automation points reach the processor with their
# sample offsets.
target_sources(brutalis_VST3 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source/shims/vst3_shim.cpp)
target_compile_definitions(brutalis_VST3 PRIVATE GetPluginFactory=juceVst3GetPluginFactory)
if(APPLE)
    target_sources(brutalis_AU PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source/shims/au_shim.cpp)
    target_compile_definitions(brutalis_AU PRIVATE
        ${BRUTALIS_AU_EXPORT_PREFIX}Factory=jucePlugin${BRUTALIS_AU_EXPORT_PREFIX}Factory)
endif()
anoesis_configure_juce_target(brutalis)

# Sanitizer builds leave the plugin out of the default build. No host can load
# an ASan- or TSan-instrumented plugin, so pluginval and auval are skipped there, and
# brutalis_plugin_tests already compiles the plugin's sources (through
# brutalis_plugin_common) under the sanitizers. Building the shared code and
# the format wrappers would only compile JUCE once more, under the slowest
# flags, for nothing. They can still be built by name.
if(BRUTALIS_SANITIZING)
    get_target_property(brutalis_format_targets brutalis JUCE_ACTIVE_PLUGIN_TARGETS)
    set_target_properties(brutalis ${brutalis_format_targets} PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()
