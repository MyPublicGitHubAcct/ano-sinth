# Steinberg's VST3 validator (the VST3 SDK's `validator`, from
# public.sdk/samples/vst-hosting/validator): the SDK's own host that checks a
# VST3 against the specification. It runs as the CTest test "validator:VST3"
# (tests/pluginval/CMakeLists.txt), so every route that runs tests runs it:
# tools/check.sh, the workflow presets, and Version CI.
#
# JUCE bundles only part of the SDK, without the validator. So the SDK's
# sources are downloaded once at configure time as the five tag archives the
# validator needs (13.5 MB), each verified by SHA-256, and the validator is
# built from them with the SDK's own CMake and cached in .cache/vst3sdk/
# (gitignored). Set BRUTALIS_VST3_VALIDATOR_EXECUTABLE to use your own copy,
# for example when offline. The SDK is MIT (since 3.8). We only build and run
# the validator: nothing of it enters Brutalis.
# docs/development/plugin-validation.md, docs/plugin/validators-and-state.md.

include_guard(GLOBAL)

set(ANOESIS_VST3_SDK_TAG "v3.8.1_build_84")

# The SDK's repository and the four of its submodules the validator needs,
# each as a GitHub tag archive: the folder in the SDK it goes to, and its
# SHA-256 for ANOESIS_VST3_SDK_TAG. When you bump the tag, update these from
# the new archives (download each twice; the hashes must agree).
set(_anoesis_vst3_parts vst3sdk vst3_base vst3_pluginterfaces vst3_public_sdk vst3_cmake)
set(_anoesis_vst3_folder_vst3sdk             ".")
set(_anoesis_vst3_folder_vst3_base           "base")
set(_anoesis_vst3_folder_vst3_pluginterfaces "pluginterfaces")
set(_anoesis_vst3_folder_vst3_public_sdk     "public.sdk")
set(_anoesis_vst3_folder_vst3_cmake          "cmake")
set(_anoesis_vst3_sha256_vst3sdk             "a551b95b0f39452bce0e9568b4954dc4e74e9c7f94b8af1b954b852f82af0736")
set(_anoesis_vst3_sha256_vst3_base           "3ac62b2e271b87863ce50399b40549c204fc21065134247f87d8b84381692ced")
set(_anoesis_vst3_sha256_vst3_pluginterfaces "19e88e225b6ecb4a3c429d3ff2fd511be9c6c8b8b1c7e86b05949b45c0553e2d")
set(_anoesis_vst3_sha256_vst3_public_sdk     "f683db0c831dd6603a1bb8c7747a6e1dd223ac3423e288b08c5706cf30b76ae8")
set(_anoesis_vst3_sha256_vst3_cmake          "c44d53d89f826e62d4823c114e4922e08ba811db4c92c27a08ead33d9e4d9b3e")

# Sets <out_var> to the path of a validator executable, building it if needed.
function(anoesis_get_vst3_validator out_var)
    if(BRUTALIS_VST3_VALIDATOR_EXECUTABLE)
        if(NOT EXISTS "${BRUTALIS_VST3_VALIDATOR_EXECUTABLE}")
            message(FATAL_ERROR "BRUTALIS_VST3_VALIDATOR_EXECUTABLE does not exist: ${BRUTALIS_VST3_VALIDATOR_EXECUTABLE}")
        endif()
        set(${out_var} "${BRUTALIS_VST3_VALIDATOR_EXECUTABLE}" PARENT_SCOPE)
        return()
    endif()

    if(APPLE)
        set(platform macOS)
    elseif(WIN32)
        set(platform Windows)
    else()
        set(platform Linux)
    endif()
    set(root "${PROJECT_SOURCE_DIR}/.cache/vst3sdk/${ANOESIS_VST3_SDK_TAG}")
    set(exe "${root}/${platform}/validator${CMAKE_EXECUTABLE_SUFFIX}")
    if(EXISTS "${exe}")
        set(${out_var} "${exe}" PARENT_SCOPE)
        return()
    endif()

    # The sources: each archive into its folder of the SDK. A tag archive's
    # top folder is the repository's name and the tag without its "v".
    set(sdk "${root}/source")
    string(REGEX REPLACE "^v" "" archive_tag "${ANOESIS_VST3_SDK_TAG}")
    file(REMOVE_RECURSE "${sdk}")
    foreach(part IN LISTS _anoesis_vst3_parts)
        set(archive "${root}/${part}.tar.gz")
        set(url "https://github.com/steinbergmedia/${part}/archive/refs/tags/${ANOESIS_VST3_SDK_TAG}.tar.gz")
        message(STATUS "Downloading the VST3 SDK's ${part} (${ANOESIS_VST3_SDK_TAG})")
        file(DOWNLOAD "${url}" "${archive}"
            EXPECTED_HASH SHA256=${_anoesis_vst3_sha256_${part}}
            STATUS download_status
            TLS_VERIFY ON)
        list(GET download_status 0 download_code)
        if(NOT download_code EQUAL 0)
            file(REMOVE "${archive}")
            message(FATAL_ERROR
                "Could not download the VST3 SDK's ${part}: ${download_status}. "
                "Set BRUTALIS_VST3_VALIDATOR_EXECUTABLE to a local copy, or BRUTALIS_VST3_VALIDATOR=OFF.")
        endif()
        set(unpacked "${root}/unpacked")
        file(REMOVE_RECURSE "${unpacked}")
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${unpacked}")
        file(REMOVE "${archive}")
        set(folder "${sdk}/${_anoesis_vst3_folder_${part}}")
        file(MAKE_DIRECTORY "${folder}")
        file(COPY "${unpacked}/${part}-${archive_tag}/" DESTINATION "${folder}")
        file(REMOVE_RECURSE "${unpacked}")
    endforeach()

    # The build: the SDK's CMake, the validator alone, with this build's
    # generator and compilers. On macOS the SDK's CMake asks xcodebuild for
    # Xcode's version and stops without Xcode; given XCODE_VERSION, it asks
    # nothing, and the build needs only the command-line tools.
    set(build "${root}/build-${platform}")
    file(REMOVE_RECURSE "${build}")
    set(configure_args
        -S "${sdk}" -B "${build}" -G "${CMAKE_GENERATOR}"
        -DCMAKE_BUILD_TYPE=Release
        -DSMTG_ENABLE_VSTGUI_SUPPORT=OFF
        -DSMTG_ENABLE_VST3_PLUGIN_EXAMPLES=OFF
        # Off: the hosting examples' editorhost needs GTK 3 and gtkmm on
        # Linux. The validator is built whatever this flag says.
        -DSMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF
        -DSMTG_RUN_VST_VALIDATOR=OFF
        -DSMTG_CREATE_PLUGIN_LINK=OFF)
    if(CMAKE_MAKE_PROGRAM)
        list(APPEND configure_args "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
    endif()
    if(CMAKE_C_COMPILER AND CMAKE_CXX_COMPILER)
        list(APPEND configure_args "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}" "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
    endif()
    set(environment "")
    if(APPLE)
        list(APPEND configure_args -DXCODE_VERSION=16.0)
        set(environment XCODE_VERSION=16.0)
    endif()
    set(build_result 1)
    message(STATUS "Building Steinberg's VST3 validator (${ANOESIS_VST3_SDK_TAG}, ${platform})")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env ${environment} "${CMAKE_COMMAND}" ${configure_args}
        RESULT_VARIABLE configure_result
        OUTPUT_FILE "${root}/configure-${platform}.log"
        ERROR_FILE "${root}/configure-${platform}.log")
    if(configure_result EQUAL 0)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --build "${build}" --target validator
            RESULT_VARIABLE build_result
            OUTPUT_FILE "${root}/build-${platform}.log"
            ERROR_FILE "${root}/build-${platform}.log")
    endif()
    file(GLOB_RECURSE built LIST_DIRECTORIES false "${build}/bin/validator${CMAKE_EXECUTABLE_SUFFIX}")
    if(NOT configure_result EQUAL 0 OR NOT build_result EQUAL 0 OR NOT built)
        message(FATAL_ERROR
            "Could not build the VST3 validator: see ${root}/configure-${platform}.log and "
            "${root}/build-${platform}.log. "
            "Set BRUTALIS_VST3_VALIDATOR_EXECUTABLE to a local copy, or BRUTALIS_VST3_VALIDATOR=OFF.")
    endif()
    list(GET built 0 built_exe)
    file(MAKE_DIRECTORY "${root}/${platform}")
    file(COPY_FILE "${built_exe}" "${exe}")
    file(COPY_FILE "${sdk}/LICENSE.txt" "${root}/${platform}/LICENSE.txt")
    # Only the validator and the SDK's license are kept.
    file(REMOVE_RECURSE "${build}" "${sdk}")
    if(NOT WIN32)
        file(CHMOD "${exe}" PERMISSIONS
            OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    endif()
    set(${out_var} "${exe}" PARENT_SCOPE)
endfunction()
