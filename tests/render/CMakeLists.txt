# The offline render tool and the golden renders (M1.8 task 6;
# docs/dsp/golden-renders.md). Not shipped: a developer's tool and the tests'
# instrument. No JUCE: it renders the library's engine on its own. The golden
# files are in tests/golden/render/. The CPU baselines' patches (M1.8 task 7;
# docs/performance/engine-baselines.md) are here too, with their hidden
# [!benchmark] cases in anoesis_render_tests.

add_library(anoesis_render_core STATIC
    bench_patches.cpp
    cases.cpp
    fingerprint.cpp
    golden_render.cpp
    render.cpp
    sha256.cpp
    tail_candidates.cpp)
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
    bench_patches_benchmark.cpp
    bench_patches_test.cpp
    fingerprint_test.cpp
    golden_render_test.cpp
    golden_report.cpp
    render_test.cpp
    sha256_test.cpp
    tail_candidates_test.cpp
    tail_report.cpp
    ../dsp/support/allocation_counter.cpp)
target_link_libraries(anoesis_render_tests PRIVATE anoesis_render_core Catch2::Catch2WithMain)
anoesis_set_warnings(anoesis_render_tests)
anoesis_register_tests(anoesis_render_tests)

# The CPU baselines' benchmarks exist and stay out of the default run, as
# anoesis_dsp_tests' do. tools/bench.sh runs both executables' benchmarks.
add_test(NAME "anoesis_render_tests:benchmarks exist and are hidden from the default run"
    COMMAND ${CMAKE_COMMAND} -DTEST_EXECUTABLE=$<TARGET_FILE:anoesis_render_tests>
            -P ${PROJECT_SOURCE_DIR}/tests/cmake/check_benchmarks_hidden.cmake)
