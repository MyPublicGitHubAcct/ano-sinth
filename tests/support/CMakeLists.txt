# anoesis_test_support: measurement and fixture code shared by the DSP tests
# (buffers, lifecycle contract checks, and later the signal generators, FFT,
# spectral measurements, and golden-file comparison).
#
# It lives under tests/, never in libs/dsp: it may allocate, use double
# precision freely, and read and write files. Like libs/dsp it has no JUCE
# dependency, so it can test the DSP library on its own.

add_library(anoesis_test_support STATIC
    src/buffer.cpp
    src/fft.cpp
    src/golden.cpp
    src/lifecycle.cpp
    src/measure.cpp
    src/signals.cpp
    src/spectrum.cpp
    src/stack.cpp
    src/window.cpp)
add_library(anoesis::test_support ALIAS anoesis_test_support)

# The portable uniform draws alone (uniform.hpp, header only), for the test
# targets that don't link the rest: the interop tests and the state hosts.
add_library(anoesis_test_uniform INTERFACE)
add_library(anoesis::test_uniform ALIAS anoesis_test_uniform)
target_include_directories(anoesis_test_uniform INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_include_directories(anoesis_test_support PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(anoesis_test_support PUBLIC anoesis::dsp)
# runWithStack() starts its own thread (pthread outside Windows).
find_package(Threads REQUIRED)
target_link_libraries(anoesis_test_support PRIVATE Threads::Threads)
# Golden files are committed under tests/golden/. Failed renders go to the
# build tree, never the source tree.
target_compile_definitions(anoesis_test_support PRIVATE
    ANOESIS_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden"
    ANOESIS_TEST_OUTPUT_DIR="${CMAKE_BINARY_DIR}/test-output")
anoesis_set_warnings(anoesis_test_support)

# The support code has its own tests: a measurement that is wrong makes every
# test built on it meaningless.
add_executable(anoesis_test_support_tests
    test/fft_test.cpp
    test/golden_test.cpp
    test/lifecycle_test.cpp
    test/measure_test.cpp
    test/spectrum_test.cpp
    test/stack_test.cpp
    test/uniform_test.cpp)
target_link_libraries(anoesis_test_support_tests PRIVATE anoesis::test_support Catch2::Catch2WithMain)
anoesis_set_warnings(anoesis_test_support_tests)
anoesis_register_tests(anoesis_test_support_tests)
