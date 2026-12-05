# The offline render tool and the golden renders (M1.8 task 6;
# docs/dsp/golden-renders.md). Not shipped: a developer's tool and the tests'
# instrument. No JUCE: it renders the library's engine on its own. The golden
# files are in tests/golden/render/.

add_library(anoesis_render_core STATIC
    cases.cpp
    fingerprint.cpp
    golden_render.cpp
    render.cpp
    sha256.cpp)
target_include_directories(anoesis_render_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(anoesis_render_core PUBLIC anoesis::test_support)
anoesis_set_warnings(anoesis_render_core)

# The command-line tool: list, render, compare (main.cpp says how).
add_executable(anoesis_render main.cpp)
target_link_libraries(anoesis_render PRIVATE anoesis_render_core)
anoesis_set_warnings(anoesis_render)

# Stage 1's measurement of how renders move under another libm: replaces the
# float functions with correctly rounded ones and nudges the double ones by an
# ulp (macOS only; off by default, never part of a build that is checked).
option(ANOESIS_RENDER_LIBM_PROBE "Stage-1 measurement: build anoesis_render with libm replaced" OFF)
if(ANOESIS_RENDER_LIBM_PROBE)
    target_sources(anoesis_render PRIVATE libm_probe.cpp)
endif()

add_executable(anoesis_render_tests
    fingerprint_test.cpp
    golden_render_test.cpp
    golden_report.cpp
    render_test.cpp
    sha256_test.cpp
    ../dsp/support/allocation_counter.cpp)
target_link_libraries(anoesis_render_tests PRIVATE anoesis_render_core Catch2::Catch2WithMain)
anoesis_set_warnings(anoesis_render_tests)
anoesis_register_tests(anoesis_render_tests)
