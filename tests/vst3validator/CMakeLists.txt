# Validates the built VST3 with Steinberg's VST3 validator, extensively (-e),
# as the CTest test "validator:VST3", labelled "pluginval" so the validators
# run together. M1.12 task 2 (docs/plugin/validators-and-state.md#as-built);
# see cmake/AnoesisVst3Validator.cmake and docs/development/plugin-validation.md.
#
# Skipped in sanitizer builds: an ASan- or TSan-instrumented plugin can't be
# loaded into a host that wasn't built with the same sanitizer.

if(BRUTALIS_SANITIZING)
    message(STATUS "VST3 validator: skipped (sanitizer build)")
    return()
endif()

anoesis_get_vst3_validator(vst3_validator_exe)

add_test(NAME "validator:VST3"
    COMMAND "${CMAKE_COMMAND}"
        "-DVALIDATOR=${vst3_validator_exe}"
        # JUCE stores the bundle path as a generator expression; GENEX_EVAL
        # expands it fully.
        "-DPLUGIN=$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>"
        "-DLOG=${CMAKE_CURRENT_BINARY_DIR}/validator-VST3.txt"
        -P "${PROJECT_SOURCE_DIR}/tools/vst3-validator-test.cmake")
set_tests_properties("validator:VST3" PROPERTIES
    # The codes go in the environment rather than on the command line, and the
    # script masks them, and the class IDs made from them, in all it prints.
    ENVIRONMENT "BRUTALIS_MANUFACTURER_CODE=${BRUTALIS_MANUFACTURER_CODE};BRUTALIS_PLUGIN_CODE=${BRUTALIS_PLUGIN_CODE}"
    TIMEOUT 300
    LABELS "pluginval")
