# anoesis::dsp: portable DSP library. MIT-licensed (see LICENSE in this folder).
#
# Rules (CLAUDE.md "Architecture and modularity"): no JUCE, no dependency on
# the other libs, no heap allocation after prepare(), no exceptions or RTTI
# needed, no OS/thread/file/log calls. It must stay buildable for bare-metal
# ARM, so it only uses the C++ standard library.

add_library(anoesis_dsp STATIC
    src/denormals.cpp
    src/chorus.cpp
    src/compressor.cpp
    src/decimator.cpp
    src/delay.cpp
    src/distortion.cpp
    src/effects_stage.cpp
    src/eq.cpp
    src/global_sources.cpp
    src/phaser.cpp
    src/reverb.cpp
    src/synth.cpp
    src/library.cpp
    src/min_blep_table.cpp
    src/oversampler.cpp
    src/public_headers.cpp)
add_library(anoesis::dsp ALIAS anoesis_dsp)

target_include_directories(anoesis_dsp PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(anoesis_dsp PUBLIC cxx_std_23)
anoesis_set_dsp_warnings(anoesis_dsp)

# -Wswitch-enum (cmake/AnoesisCompiler.cmake) except where a switch dispatches
# one group of the 115 engine::Params: naming every other enumerator would be
# about 700 case labels, each new Param added to all of them. There every
# parameter of the group has its own case, and default: means only "not this
# group" (decided 2026-12-05, docs/interop/parameters.md#the-decision).
if(NOT MSVC)
    set_source_files_properties(src/effects_stage.cpp src/synth.cpp PROPERTIES COMPILE_OPTIONS "-Wno-switch-enum")
endif()
