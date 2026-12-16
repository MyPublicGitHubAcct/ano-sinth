# Validates the built VST3 with pluginval at the strictest level (10). Runs as
# part of ctest after the plugin is built. See cmake/AnoesisPluginval.cmake and
# docs/development/plugin-validation.md.
#
# Skipped in sanitizer builds: an ASan- or TSan-instrumented plugin can't be loaded into
# a host that wasn't built with the same sanitizer.
#
# AU is not validated here. macOS only finds AUs that are installed in a
# Components folder, and the build doesn't install anything. That is a
# separate auval step (M0.6/M1.12).

if(BRUTALIS_SANITIZING)
    message(STATUS "pluginval: skipped (sanitizer build)")
    return()
endif()

anoesis_get_pluginval(pluginval_exe)

set(BRUTALIS_PLUGINVAL_STRICTNESS 10 CACHE STRING "pluginval strictness level (1-10)")

# The default rates (44.1, 48 and 96 kHz) and block sizes, and the host blocks
# the invariants name (1, 37 and 4096; docs/plugin/validators-and-state.md,
# decision 9). The seed is random each run, as decided: the log's first line,
# and --random-seed replays it. One log, replaced each run (decision 10):
# pluginval appends to a file it finds, so the fixture removes it first.
set(pluginval_log_dir "${CMAKE_CURRENT_BINARY_DIR}/logs")
add_test(NAME "pluginval:remove the last log"
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${pluginval_log_dir}/pluginval-VST3.txt")
set_tests_properties("pluginval:remove the last log" PROPERTIES
    FIXTURES_SETUP pluginval_log
    LABELS "pluginval")
add_test(NAME "pluginval:VST3"
    COMMAND "${pluginval_exe}"
        --strictness-level ${BRUTALIS_PLUGINVAL_STRICTNESS}
        --block-sizes 1,37,64,128,256,512,1024,4096
        --output-dir "${pluginval_log_dir}"
        --output-filename pluginval-VST3.txt
        # JUCE stores the bundle path as a generator expression; GENEX_EVAL
        # expands it fully.
        --validate "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
set_tests_properties("pluginval:VST3" PROPERTIES
    TIMEOUT 600
    FIXTURES_REQUIRED pluginval_log
    LABELS "pluginval")
