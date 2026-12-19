# Compiler policy: which compiler each platform uses, warning flags, and
# sanitizers. Rules: CLAUDE.md "Tech stack" and "Conventions".

include_guard(GLOBAL)

# Each platform builds with its standard compiler: Apple Clang on macOS, GCC on
# Linux, MSVC on Windows. Anything else fails configure unless
# BRUTALIS_ALLOW_ANY_COMPILER is ON (useful for one-off experiments only).
function(anoesis_check_platform_compiler)
    if(APPLE)
        set(expected "AppleClang")
    elseif(WIN32)
        set(expected "MSVC")
    elseif(UNIX)
        set(expected "GNU")
    else()
        return()
    endif()

    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL expected)
        set(msg "Expected the ${expected} compiler on this platform, found "
                "${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER}).")
        if(BRUTALIS_ALLOW_ANY_COMPILER)
            message(WARNING ${msg})
        else()
            message(FATAL_ERROR ${msg} " Set BRUTALIS_ALLOW_ANY_COMPILER=ON to override.")
        endif()
    endif()
endfunction()

# Strict warnings for project code. Applied per target, never globally, so
# third-party code (JUCE, Catch2) keeps its own settings.
#
# Beyond -Wall -Wextra -Wpedantic, GCC and Clang get the numeric warnings that
# matter most in DSP code. JUCE targets also get these through
# juce_recommended_warning_flags, but targets without JUCE (libs/dsp and its
# tests) need them spelled out here:
#   -Wfloat-equal       `x == 0.0f` must be written as an explicit comparison
#   -Wconversion        no silent double -> float or float -> int narrowing
#   -Wsign-conversion   no silent signed <-> unsigned (index arithmetic)
#   -Wshadow            no local that hides a member or outer variable
# MSVC's /W4 already covers the conversion warnings (C4244, C4267, C4456-8).
#
# GCC's -Wextra also warns of a field left out of a designated initializer,
# which the language value-initializes and this code relies on
# (`ArpInput{.tempo = t}`). Clang keeps that apart from the positional case
# (-Wmissing-designated-field-initializers, off), so GCC skips the warning and
# Clang's -Wextra still catches a positional list that stops short.
#
# MSVC skips C4459, "declaration hides global declaration". It checks each
# template where it is instantiated, against every namespace-scope name the
# source file has declared by then, in any namespace: a local `rate` in
# anoesis::dsp::Voice "hides" anoesis::test::arp_pattern::rate, which it can't
# even see. A source's names would have to avoid every local of every library
# template it uses. Real hiding is still caught: C4456-8 on MSVC (a local
# hiding a local, a parameter or a member), and -Wshadow on GCC and Clang.
#
# Targets that compile JUCE module sources (the plugin and the JUCE-based test
# runners) also compile those sources with these flags. JUCE headers are
# included as ordinary (non-system) headers, so they are held to the same
# standard as our code. The exception is GCC, where JUCE isn't -Wconversion
# clean: there JUCE's own compilation units skip -Wconversion
# (_anoesis_exempt_juce_units_from_gcc_conversion in AnoesisJuce.cmake), and
# JUCE's headers are system headers (add_subdirectory ... SYSTEM in the root
# CMakeLists.txt).
function(anoesis_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /wd4459)
        if(BRUTALIS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic
            -Wfloat-equal -Wconversion -Wsign-conversion -Wshadow
            $<$<CXX_COMPILER_ID:GNU>:-Wno-missing-field-initializers>)
        if(BRUTALIS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# Extra warnings for libs/dsp only:
#   -Wdouble-promotion  every implicit float -> double promotion: on a
#                       Cortex-M4F (single-precision FPU only) each one becomes
#                       a slow software double operation. Test code is exempt,
#                       because Catch2's matchers take double arguments.
#   -Wswitch-enum       a switch over an enum names every enumerator, even with
#                       a default: (M1.9 task 1, docs/interop/parameters.md).
#                       JUCE's recommended warnings include it, so the plugin's
#                       targets need libs/dsp's headers to pass it; it also
#                       catches a Phase 2 row that a default: would swallow.
#                       The two sources that dispatch groups of the 115
#                       engine::Params are exempt (libs/dsp/CMakeLists.txt).
function(anoesis_set_dsp_warnings target)
    anoesis_set_warnings(${target})
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wdouble-promotion -Wswitch-enum)
    endif()
endfunction()

# ASan + UBSan for the whole build (including JUCE and Catch2), so that
# instrumented and uninstrumented code are never mixed.
macro(anoesis_enable_sanitizers)
    if(MSVC)
        message(FATAL_ERROR "BRUTALIS_SANITIZERS supports Clang and GCC only.")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endmacro()

# ThreadSanitizer for the whole build (M1.9: the parameter layer's hand-offs
# between the host's threads and the audio thread). It can't be combined
# with ASan.
macro(anoesis_enable_thread_sanitizer)
    if(MSVC)
        message(FATAL_ERROR "BRUTALIS_TSAN supports Clang and GCC only.")
    endif()
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
endmacro()
