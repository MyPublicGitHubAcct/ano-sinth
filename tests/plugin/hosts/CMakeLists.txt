# Two minimal hosts (M1.9 task 3, stage 2; docs/interop/host-bridge.md#as-built)
# that send the built plugin parameter changes at sample offsets and check the
# output moves at those samples: through the shims, end to end. CTest label
# "offsets". The VST3 host runs on every platform, the AU host on macOS.
#
# Skipped in sanitizer builds, where the plugin isn't built (nothing could
# load it).
if(BRUTALIS_SANITIZING)
    message(STATUS "offset hosts: skipped (sanitizer build)")
    return()
endif()

set(vst3_sdk "${PROJECT_SOURCE_DIR}/external/JUCE/modules/juce_audio_processors_headless/format_types/VST3_SDK")

add_executable(vst3_offsets vst3_offsets.cpp)
target_compile_features(vst3_offsets PRIVATE cxx_std_23)
# The SDK is third-party: its headers (and funknown.cpp, which defines the
# interface IDs) keep their own warnings.
target_include_directories(vst3_offsets SYSTEM PRIVATE "${vst3_sdk}")
anoesis_set_warnings(vst3_offsets)
if(APPLE)
    target_link_libraries(vst3_offsets PRIVATE "-framework CoreFoundation")
elseif(UNIX)
    target_link_libraries(vst3_offsets PRIVATE ${CMAKE_DL_LIBS})
endif()
add_test(NAME "offsets:VST3"
    COMMAND vst3_offsets "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
set_tests_properties("offsets:VST3" PROPERTIES TIMEOUT 120 LABELS "offsets")

# The contract hosts (M1.12 task 1; docs/plugin/host-contract.md#as-built):
# what a host reads from the built plugin, checked against the decided
# contract, each with its report. CTest label "contract".
add_executable(vst3_contract vst3_contract.cpp)
target_compile_features(vst3_contract PRIVATE cxx_std_23)
target_include_directories(vst3_contract SYSTEM PRIVATE "${vst3_sdk}")
anoesis_set_warnings(vst3_contract)
if(APPLE)
    target_link_libraries(vst3_contract PRIVATE "-framework CoreFoundation")
elseif(UNIX)
    target_link_libraries(vst3_contract PRIVATE ${CMAKE_DL_LIBS})
endif()
add_test(NAME "contract:VST3"
    COMMAND vst3_contract "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>"
            "${PROJECT_VERSION}")
set_tests_properties("contract:VST3" PROPERTIES TIMEOUT 120 LABELS "contract")

# The state hosts (M1.12 task 2; docs/plugin/validators-and-state.md#as-built):
# the session through each format's real entry points, every session in the
# corpus included, each with its report. CTest label "state".
set(sessions "${PROJECT_SOURCE_DIR}/tests/golden/sessions")
add_executable(vst3_state vst3_state.cpp)
target_compile_features(vst3_state PRIVATE cxx_std_23)
target_include_directories(vst3_state SYSTEM PRIVATE "${vst3_sdk}")
anoesis_set_warnings(vst3_state)
target_link_libraries(vst3_state PRIVATE anoesis::test_uniform)
if(APPLE)
    target_link_libraries(vst3_state PRIVATE "-framework CoreFoundation")
elseif(UNIX)
    target_link_libraries(vst3_state PRIVATE ${CMAKE_DL_LIBS})
endif()
# windows.h defines min and max as macros unless NOMINMAX is set, and they
# break std::numeric_limits<T>::max(). The SDK's funknown.cpp, which each VST3
# host includes first, includes windows.h before anything of ours could define
# it, so it is set here, ahead of every include.
foreach(host vst3_offsets vst3_contract vst3_state)
    target_compile_definitions(${host} PRIVATE $<$<PLATFORM_ID:Windows>:NOMINMAX>)
endforeach()
add_test(NAME "state:VST3"
    COMMAND vst3_state "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>" "${sessions}")
set_tests_properties("state:VST3" PROPERTIES TIMEOUT 300 LABELS "state")

if(APPLE)
    add_executable(au_offsets au_offsets.cpp)
    target_compile_features(au_offsets PRIVATE cxx_std_23)
    anoesis_set_warnings(au_offsets)
    target_link_libraries(au_offsets PRIVATE "-framework AudioToolbox" "-framework CoreFoundation")
    # The factory the AU's Info.plist names: JUCE's AU_EXPORT_PREFIX and
    # "Factory" (plugin/CMakeLists.txt), the AU shim's.
    add_test(NAME "offsets:AU"
        COMMAND au_offsets "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_AU,JUCE_PLUGIN_ARTEFACT_FILE>>"
                "${BRUTALIS_AU_EXPORT_PREFIX}Factory")
    set_tests_properties("offsets:AU" PROPERTIES TIMEOUT 120 LABELS "offsets")

    # The AU contract host (M1.12 task 1): its checks and report.
    add_executable(au_contract au_contract.cpp)
    target_compile_features(au_contract PRIVATE cxx_std_23)
    anoesis_set_warnings(au_contract)
    target_link_libraries(au_contract PRIVATE "-framework AudioToolbox" "-framework CoreFoundation")
    add_test(NAME "contract:AU"
        COMMAND au_contract "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_AU,JUCE_PLUGIN_ARTEFACT_FILE>>"
                "${BRUTALIS_AU_EXPORT_PREFIX}Factory" "${PROJECT_VERSION}")
    set_tests_properties("contract:AU" PROPERTIES TIMEOUT 120 LABELS "contract")

    # The AU state host (M1.12 task 2): its checks and report.
    add_executable(au_state au_state.cpp)
    target_compile_features(au_state PRIVATE cxx_std_23)
    anoesis_set_warnings(au_state)
    target_link_libraries(au_state PRIVATE anoesis::test_uniform)
    target_link_libraries(au_state PRIVATE "-framework AudioToolbox" "-framework CoreFoundation")
    add_test(NAME "state:AU"
        COMMAND au_state "$<GENEX_EVAL:$<TARGET_PROPERTY:brutalis_AU,JUCE_PLUGIN_ARTEFACT_FILE>>"
                "${BRUTALIS_AU_EXPORT_PREFIX}Factory" "${sessions}")
    set_tests_properties("state:AU" PROPERTIES TIMEOUT 300 LABELS "state")
endif()
