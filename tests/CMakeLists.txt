# Catch2 test targets. The layout mirrors libs/ and plugin/: one test
# executable per library, each registered with CTest.
#
# How TDD works here: docs/development/testing.md

include(Catch)

# Registers a test executable's Catch2 test cases with CTest. Discovery runs
# when the tests run (PRE_TEST), not at build time, so a cross-compiled or
# universal binary never has to run during the build.
#
# The time limit only catches a hang. The longest tests take up to two minutes
# in debug, and several times that under a sanitizer or on a slow machine (a CI
# runner, a throttled VM), so it is far above both.
#
# TEST_SPEC registers only the cases a Catch2 spec matches, so a target can be
# registered in parts; what follows it is their CTest properties.
function(anoesis_register_tests target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "TEST_SPEC" "")
    catch_discover_tests(${target}
        TEST_SPEC ${arg_TEST_SPEC}
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "${target}:"
        PROPERTIES TIMEOUT 600 ${arg_UNPARSED_ARGUMENTS})
endfunction()

add_subdirectory(support)
add_subdirectory(dsp)
add_subdirectory(render)

if(BRUTALIS_BUILD_PLUGIN)
    add_subdirectory(gui)
    add_subdirectory(interop)
    add_subdirectory(plugin)
    if(BRUTALIS_PLUGINVAL)
        add_subdirectory(pluginval)
    endif()
    if(BRUTALIS_VST3_VALIDATOR)
        add_subdirectory(vst3validator)
    endif()
    if(BRUTALIS_AUVAL AND APPLE)
        add_subdirectory(auval)
    endif()
endif()
