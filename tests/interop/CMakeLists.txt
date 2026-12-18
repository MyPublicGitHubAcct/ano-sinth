# Tests for libs/interop. The runner is a JUCE console app because it compiles
# the JUCE module (and the JUCE modules it depends on) into itself.
juce_add_console_app(anoesis_interop_tests)
target_sources(anoesis_interop_tests PRIVATE
    library_test.cpp
    # M1.9 task 1, stage 2: the parameter class and the binding as decided.
    parameter_binding_test.cpp
    # M1.9 task 3, stage 2: the host bridge's timeline and transport reader.
    host_bridge_test.cpp
    # M1.9 task 4, stage 2: the state cells, Published, the session, the
    # settings file, the instances' seeds.
    session_state_test.cpp
    # M1.9 task 5, stage 2: the CC map, the laws, pickup, the notification.
    midi_control_test.cpp
    # M1.9 task 6, stage 2: the lock set, the resolve, the load slot.
    locking_test.cpp
    # M1.9 task 7, stage 2: the row link (the AmpEnv link's generic part).
    row_link_test.cpp
    # M1.10 task 1, stage 2: the preset file as decided.
    preset_file_test.cpp
    # M1.10 task 2, stage 2: the bank file, the nested session sections and
    # the slot's drop, as decided.
    preset_bank_test.cpp
    # M1.10 task 3, stage 2: the program change reader, the slot rule and the
    # switch, as decided.
    program_change_test.cpp
    # M1.11 task 1, stage 2: the on-screen keyboard's queue and the wheels'
    # state as decided.
    key_queue_test.cpp
    # M1.10 task 4, stage 2: the generator and randomizer, the bank's edits,
    # the edited test, the panel codec, the clipboard and the rename rule.
    preset_actions_test.cpp
    # M1.10 task 4, stage 1: the preset and panel actions' candidates
    # (docs/interop/preset-actions.md).
    action_candidates.cpp
    action_candidates_test.cpp
    # M1.10 task 3, stage 1: program change and bank select's candidates
    # (docs/interop/program-change.md).
    program_change_candidates.cpp
    program_change_candidates_test.cpp
    # M1.10 task 2, stage 1: banks' candidates (docs/interop/banks.md).
    bank_candidates.cpp
    bank_candidates_test.cpp
    # M1.10 task 1, stage 1: the preset format's candidates
    # (docs/interop/preset-format.md).
    preset_candidates.cpp
    preset_candidates_test.cpp
    # M1.9 task 1, stage 1: the binding candidates (docs/interop/parameters.md).
    binding_candidates.cpp
    binding_candidates_test.cpp
    binding_report.cpp
    # Counts the audio side's allocations (replaces operator new in this runner).
    ${PROJECT_SOURCE_DIR}/tests/dsp/support/allocation_counter.cpp)
target_include_directories(anoesis_interop_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/dsp/support)

target_link_libraries(anoesis_interop_tests PRIVATE anoesis::anoesis_interop anoesis::test_uniform Catch2::Catch2WithMain)
anoesis_configure_juce_target(anoesis_interop_tests)
anoesis_register_tests(anoesis_interop_tests)
