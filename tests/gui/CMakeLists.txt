# Tests for libs/gui. The runner is a JUCE console app because it compiles
# the JUCE module (and the JUCE modules it depends on) into itself.
juce_add_console_app(anoesis_gui_tests)
target_sources(anoesis_gui_tests PRIVATE
    library_test.cpp
    # M1.11 task 1, stage 2: the control model, the knob, the limited
    # refresh and the headless harness as decided.
    refresh_test.cpp
    # M1.11 task 2, stage 2: the theme, the interaction, the controls and
    # the displays as decided (docs/gui/design.md#as-built).
    theme_test.cpp
    interaction_test.cpp
    controls_test.cpp
    # M1.11 task 3, stage 2: the zoom, the constrainer and the size menu as
    # decided (docs/gui/resizing.md#as-built).
    zoom_test.cpp
    # M1.11 task 4, stage 2: what the synth's layout needed of the library
    # (docs/gui/layout.md#as-built).
    layout_controls_test.cpp
    # M1.11 task 5, stage 2: the menus, the file questions, the worker, the
    # tile and the marks the browser needed (docs/gui/browser.md#as-built).
    browser_parts_test.cpp
    # M1.11 task 3, stage 1: resizing and high DPI on a toy design
    # (docs/gui/resizing.md). The probe plugin and host in resize/ are a
    # project of their own, built by their script, not part of this build.
    resize_candidates.cpp
    resize_candidates_test.cpp
    resize_report.cpp
    # M1.11 task 2, stage 1: the visual design's directions, the components,
    # the interaction and accessibility on a toy model (docs/gui/design.md).
    design_candidates.cpp
    design_candidates_test.cpp
    design_report.cpp
    # M1.11 task 1, stage 1: the bindings, a knob and the refresh on a toy
    # model (docs/gui/editor.md). The WebView probe in webview/ is a
    # standalone project built by its script, not part of this build.
    binding_candidates.cpp
    binding_candidates_test.cpp
    binding_report.cpp)

target_link_libraries(anoesis_gui_tests PRIVATE anoesis::anoesis_gui Catch2::Catch2WithMain)
anoesis_configure_juce_target(anoesis_gui_tests)
anoesis_register_tests(anoesis_gui_tests)
