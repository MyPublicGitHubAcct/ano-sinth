# Tests for plugin/. The runner compiles the plugin's sources itself (through
# brutalis_plugin_common) rather than linking the plugin's shared-code
# library, so the tests exercise exactly the same code without format wrappers.
juce_add_console_app(brutalis_plugin_tests)
target_sources(brutalis_plugin_tests PRIVATE
    plugin_processor_test.cpp
    # M1.9 task 1, stage 2: the engine in the processor, and the IDs.
    plugin_engine_test.cpp
    parameter_ids_test.cpp
    render_script.cpp
    # M1.9 task 2, stage 2: the parameter table as decided.
    parameter_table_test.cpp
    menu_keys_test.cpp
    # M1.9 task 3, stage 2: the host bridge as decided, and the VST3 shim's
    # proxies.
    host_bridge_test.cpp
    vst3_proxies_test.cpp
    # M1.9 task 4, stage 2: the state outside presets as decided.
    session_state_test.cpp
    # M1.9 task 5, stage 2: MIDI control as decided.
    midi_control_test.cpp
    # M1.9 task 6, stage 2: locking as decided.
    locking_test.cpp
    # M1.9 task 7, stage 2: the AmpEnv link as decided.
    amp_link_test.cpp
    # M1.10 task 1, stage 2: the preset file as decided, and its corpus.
    preset_file_test.cpp
    preset_corpus_test.cpp
    # M1.10 task 2, stage 2: the session corpus, every version restoring as
    # its build saved it.
    session_corpus_test.cpp
    # M1.10 task 2, stage 2: banks, the host's programs and the session as
    # decided, and the bank corpus.
    bank_test.cpp
    bank_corpus_test.cpp
    # M1.10 task 3, stage 2: program change and bank select as decided.
    program_change_test.cpp
    # M1.10 task 4, stage 2: the preset and panel actions as decided.
    preset_actions_test.cpp
    # M1.10 task 5, stage 2: the init patch and the factory content as
    # decided.
    init_patch_test.cpp
    # M1.11 task 1, stage 2: the editor, the bindings and the thread
    # boundary as decided.
    editor_test.cpp
    # M1.11 task 4, stage 2: the synth's layout as decided
    # (docs/gui/layout.md#as-built).
    layout_test.cpp
    # M1.11 task 5, stage 2: the browser, the menus and the settings page as
    # decided (docs/gui/browser.md#as-built).
    browser_test.cpp
    # M1.12 task 1, stage 2: the plugin's contract with the host as decided
    # (docs/plugin/host-contract.md#as-built).
    host_contract_test.cpp
    # M1.12 task 1, stage 1: the plugin's contract with the host, measured in
    # process (docs/plugin/host-contract.md).
    contract_report.cpp
    # M1.12 task 2, stage 2: the state round trips as decided
    # (docs/plugin/validators-and-state.md#as-built).
    round_trip_test.cpp
    # M1.12 task 2: a restore's cost, measured in process
    # (docs/plugin/validators-and-state.md, table 6).
    round_trip_report.cpp
    # M1.12 task 3, stage 2: the editor in a real window on macOS as decided
    # (docs/plugin/platforms-and-window.md#as-built).
    window_test.cpp
    # M1.12 task 3, stage 1: the same, measured.
    window_report.cpp
    # M1.11 task 5, stage 1: the browser, the menus and the settings page on
    # Brutalis (docs/gui/browser.md).
    browser_candidates.cpp
    browser_candidates_test.cpp
    browser_report.cpp
    # M1.11 task 4, stage 1: the synth's layout on Brutalis
    # (docs/gui/layout.md).
    layout_candidates.cpp
    layout_candidates_test.cpp
    layout_report.cpp
    # M1.11 task 3, stage 1: resizing and high DPI on Brutalis
    # (docs/gui/resizing.md).
    resize_report.cpp
    # M1.11 task 2, stage 1: the design candidates on Brutalis's rows
    # (docs/gui/design.md).
    design_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/gui/design_candidates.cpp
    # M1.11 task 1, stage 1: the editor, the bindings and the thread
    # boundary on Brutalis (docs/gui/editor.md).
    editor_candidates.cpp
    editor_candidates_test.cpp
    editor_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/gui/binding_candidates.cpp
    # M1.10 task 5, stage 1: the init patch and the factory content on Brutalis
    # (docs/interop/init-patch.md).
    init_patch_candidates.cpp
    init_patch_candidates_test.cpp
    init_patch_report.cpp
    # M1.10 task 4, stage 1: the preset and panel actions on Brutalis
    # (docs/interop/preset-actions.md).
    preset_action_candidates.cpp
    preset_action_candidates_test.cpp
    preset_actions_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/interop/action_candidates.cpp
    # M1.10 task 3, stage 1: program change and bank select on Brutalis
    # (docs/interop/program-change.md).
    program_change_router.cpp
    program_change_candidates_test.cpp
    program_change_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/interop/program_change_candidates.cpp
    # M1.10 task 2, stage 1: banks, programs and the session on Brutalis
    # (docs/interop/banks.md).
    program_candidates.cpp
    program_candidates_test.cpp
    bank_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/interop/bank_candidates.cpp
    # M1.10 task 1, stage 1: the preset format's candidates on Brutalis
    # (docs/interop/preset-format.md).
    preset_file_candidates.cpp
    preset_file_candidates_test.cpp
    preset_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/interop/preset_candidates.cpp
    # M1.9 task 7, stage 1: the AmpEnv link's candidates on task 6's plugin
    # (docs/interop/amp-envelope-link.md).
    link_candidates.cpp
    link_candidates_test.cpp
    link_report.cpp
    # M1.9 task 6, stage 1: locking's candidates on task 5's plugin
    # (docs/interop/locking.md).
    lock_candidates.cpp
    lock_candidates_test.cpp
    lock_report.cpp
    # M1.9 task 5, stage 1: MIDI control's candidates on task 4's plugin
    # (docs/interop/midi-control.md).
    midi_candidates.cpp
    midi_candidates_test.cpp
    midi_report.cpp
    # M1.9 task 4, stage 1: the state outside presets' candidates on task 3's
    # plugin (docs/interop/session-state.md).
    state_candidates.cpp
    state_candidates_test.cpp
    state_report.cpp
    # M1.9 task 3, stage 1: the host bridge's candidates on task 2's plugin
    # (docs/interop/host-bridge.md).
    bridge_candidates.cpp
    bridge_candidates_test.cpp
    bridge_report.cpp
    # M1.9 task 2, stage 1: the full parameter table on task 1's layer
    # (docs/interop/parameter-table.md).
    table_candidates.cpp
    table_candidates_test.cpp
    table_processor.cpp
    table_report.cpp
    # M1.9 task 1, stage 1: the Synth in a processor, on the binding
    # prototype (docs/interop/parameters.md).
    processor_candidates.cpp
    processor_candidates_test.cpp
    processor_report.cpp
    ${PROJECT_SOURCE_DIR}/tests/interop/binding_candidates.cpp
    ${PROJECT_SOURCE_DIR}/tests/dsp/support/allocation_counter.cpp)
target_include_directories(brutalis_plugin_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/interop
    ${PROJECT_SOURCE_DIR}/tests/dsp/support)

# The render tool's patches (tests/render): the six representative patches
# the factory examples are made from (M1.10 task 5). It brings
# anoesis::test_support with it.
target_link_libraries(brutalis_plugin_tests PRIVATE brutalis_plugin_common anoesis_render_core Catch2::Catch2WithMain)
anoesis_configure_juce_target(brutalis_plugin_tests)
# The tracked factory bank files, which the generator test compares (and
# writes, with ANOESIS_UPDATE_GOLDEN=1).
target_compile_definitions(brutalis_plugin_tests PRIVATE BRUTALIS_FACTORY_FOLDER="${PROJECT_SOURCE_DIR}/plugin/factory")
# The window tests apart, under their own label (ctest -L window): they open
# windows on the desktop, one test at a time. On Linux and Windows they skip.
anoesis_register_tests(brutalis_plugin_tests TEST_SPEC "~[window]")
anoesis_register_tests(brutalis_plugin_tests TEST_SPEC "[window]" LABELS window RUN_SERIAL TRUE)

# The offset hosts: the built plugin, end to end through its shims.
add_subdirectory(hosts)

# The plugin targets (shared code plus every format wrapper) are in the default
# build, except in sanitizer builds, where nothing can load them
# (plugin/CMakeLists.txt).
get_target_property(brutalis_format_targets brutalis JUCE_ACTIVE_PLUGIN_TARGETS)
set(brutalis_target_states "")
foreach(plugin_target IN ITEMS brutalis ${brutalis_format_targets})
    list(APPEND brutalis_target_states
        "${plugin_target}=$<BOOL:$<TARGET_PROPERTY:${plugin_target},EXCLUDE_FROM_ALL>>")
endforeach()
list(JOIN brutalis_target_states "," brutalis_target_states)
add_test(NAME "brutalis_plugin_tests:plugin targets are built unless sanitizing"
    COMMAND ${CMAKE_COMMAND}
            -DEXPECT_EXCLUDED=$<BOOL:${BRUTALIS_SANITIZING}>
            -DTARGET_STATES=${brutalis_target_states}
            -P ${PROJECT_SOURCE_DIR}/tests/cmake/check_plugin_targets_in_all.cmake)
