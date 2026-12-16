# pluginval (https://github.com/Tracktion/pluginval): Tracktion's
# cross-platform plugin validator. It loads the built plugin in a host and runs
# its test suite (scan, open, audio processing, state, automation, threading,
# editor, buses). It runs as a CTest test, so every route that runs tests runs
# it too: tools/check.sh, the workflow presets, and Version CI.
#
# The binary is downloaded once at configure time from a pinned release,
# verified by SHA-256, and cached in .cache/pluginval/ (gitignored). Set
# BRUTALIS_PLUGINVAL_EXECUTABLE to use your own copy, for example when offline.
# pluginval is GPLv3. That doesn't affect us: we only run it, and never link or
# ship it.

include_guard(GLOBAL)

# 2.0.0-beta3 has the editor DPI test (Windows), and the allocation, editor
# stress and non-releasing processing tests that 1.0.4's build leaves out
# (docs/plugin/platforms-and-window.md). Its Linux binary needs glibc 2.38, and
# the minimum Linux, Ubuntu 22.04, has 2.35 (decision D8), so Linux runs 1.0.4.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_anoesis_pluginval_default "1.0.4")
else()
    set(_anoesis_pluginval_default "2.0.0-beta3")
endif()
set(BRUTALIS_PLUGINVAL_VERSION "${_anoesis_pluginval_default}" CACHE STRING
    "pluginval release to run: 2.0.0-beta3 or 1.0.4 (Linux: 2.0.0-beta3 needs glibc 2.38)")
set_property(CACHE BRUTALIS_PLUGINVAL_VERSION PROPERTY STRINGS "2.0.0-beta3" "1.0.4")

# SHA-256 of each pinned release's zips. To add a version, add its three from
# the release's assets (download each twice; the hashes must agree).
set(_anoesis_pluginval_sha256_2.0.0-beta3_macOS   "d13c260110e9a1d375e9130e79d20439dcdc9f7d0cfcad74a29197dd78d84ac3")
set(_anoesis_pluginval_sha256_2.0.0-beta3_Linux   "2e23d311c8c2664457b11be8f6cf4ed29cfdc08765c71c43934a1ed3360f118f")
set(_anoesis_pluginval_sha256_2.0.0-beta3_Windows "da158e918b60430c6a5223cd99cc2e746bda604e583258c400898caf4e95c523")
set(_anoesis_pluginval_sha256_1.0.4_macOS   "3c4c533bda0c5059eea3ddaea752d757ee2025041f0f47e6bcb0e87f6082b29f")
set(_anoesis_pluginval_sha256_1.0.4_Linux   "c01c49d8063965c4c2dea8324468336768f5c9139e0b1caebde14c2400b55352")
set(_anoesis_pluginval_sha256_1.0.4_Windows "c08e61ce3b96db41636f8ec7e76f4c7e2c13ebdac7fa1b5a1f52b4f32ec715ab")

# Sets <out_var> to the path of a pluginval executable, downloading it if needed.
function(anoesis_get_pluginval out_var)
    if(BRUTALIS_PLUGINVAL_EXECUTABLE)
        if(NOT EXISTS "${BRUTALIS_PLUGINVAL_EXECUTABLE}")
            message(FATAL_ERROR "BRUTALIS_PLUGINVAL_EXECUTABLE does not exist: ${BRUTALIS_PLUGINVAL_EXECUTABLE}")
        endif()
        set(${out_var} "${BRUTALIS_PLUGINVAL_EXECUTABLE}" PARENT_SCOPE)
        return()
    endif()

    if(APPLE)
        set(platform macOS)
        set(relative_exe "pluginval.app/Contents/MacOS/pluginval")
    elseif(WIN32)
        set(platform Windows)
        set(relative_exe "pluginval.exe")
    else()
        set(platform Linux)
        set(relative_exe "pluginval")
    endif()

    set(sha256 "${_anoesis_pluginval_sha256_${BRUTALIS_PLUGINVAL_VERSION}_${platform}}")
    if(NOT sha256)
        message(FATAL_ERROR
            "No pinned SHA-256 for pluginval ${BRUTALIS_PLUGINVAL_VERSION} (BRUTALIS_PLUGINVAL_VERSION). "
            "Use 2.0.0-beta3 or 1.0.4, or set BRUTALIS_PLUGINVAL_EXECUTABLE to a local copy.")
    endif()

    set(cache_dir "${PROJECT_SOURCE_DIR}/.cache/pluginval/${BRUTALIS_PLUGINVAL_VERSION}/${platform}")
    set(exe "${cache_dir}/${relative_exe}")

    if(NOT EXISTS "${exe}")
        set(zip "${cache_dir}/pluginval_${platform}.zip")
        set(url "https://github.com/Tracktion/pluginval/releases/download/v${BRUTALIS_PLUGINVAL_VERSION}/pluginval_${platform}.zip")
        message(STATUS "Downloading pluginval ${BRUTALIS_PLUGINVAL_VERSION} (${platform})")
        file(DOWNLOAD "${url}" "${zip}"
            EXPECTED_HASH SHA256=${sha256}
            STATUS download_status
            TLS_VERIFY ON)
        list(GET download_status 0 download_code)
        if(NOT download_code EQUAL 0)
            file(REMOVE "${zip}")
            message(FATAL_ERROR
                "Could not download pluginval: ${download_status}. "
                "Set BRUTALIS_PLUGINVAL_EXECUTABLE to a local copy, or BRUTALIS_PLUGINVAL=OFF.")
        endif()
        file(ARCHIVE_EXTRACT INPUT "${zip}" DESTINATION "${cache_dir}")
        file(REMOVE "${zip}")
        if(NOT WIN32)
            file(CHMOD "${exe}" PERMISSIONS
                OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
        endif()
    endif()

    set(${out_var} "${exe}" PARENT_SCOPE)
endfunction()
