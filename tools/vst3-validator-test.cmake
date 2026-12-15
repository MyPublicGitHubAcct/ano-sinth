# Runs Steinberg's VST3 validator on a built VST3, extensively (-e). Used by
# the CTest test "validator:VST3" (tests/pluginval/CMakeLists.txt); it can also
# be run by hand. A CMake script, so it runs wherever CMake does.
#
#   cmake -DVALIDATOR=<validator> -DPLUGIN=<path/to/Plugin.vst3> [-DLOG=<file>]
#         -P tools/vst3-validator-test.cmake
#
#   env: BRUTALIS_MANUFACTURER_CODE, BRUTALIS_PLUGIN_CODE  (the 4-char codes)
#
# The validator prints each class's ID, and JUCE derives the class IDs from the
# identity codes, which are private. So everything it prints is masked before
# it reaches the log or the screen: every class ID (32 hex digits, or dashed
# as a GUID), then the codes in any form left (as words, and as hex in either
# byte order, whole or split by a dash). The masked output is then searched for every form; if one is
# left, nothing is printed and the test fails. LOG (replaced each run; by
# default vst3-validator.txt in the working folder) keeps the masked output.
# Fails if the validator does.

cmake_minimum_required(VERSION 3.25)

if(NOT VALIDATOR OR NOT PLUGIN)
    message(FATAL_ERROR "usage: cmake -DVALIDATOR=<validator> -DPLUGIN=<Plugin.vst3> [-DLOG=<file>] -P ${CMAKE_CURRENT_LIST_FILE}")
endif()
set(manufacturer "$ENV{BRUTALIS_MANUFACTURER_CODE}")
set(code "$ENV{BRUTALIS_PLUGIN_CODE}")
if(manufacturer STREQUAL "" OR code STREQUAL "")
    message(FATAL_ERROR "vst3-validator-test: BRUTALIS_MANUFACTURER_CODE and BRUTALIS_PLUGIN_CODE must be set")
endif()
if(NOT EXISTS "${VALIDATOR}")
    message(FATAL_ERROR "vst3-validator-test: validator not found: ${VALIDATOR}")
endif()
if(NOT EXISTS "${PLUGIN}")
    message(FATAL_ERROR "vst3-validator-test: plugin not found: ${PLUGIN}")
endif()

# CMake's regular expressions have no {n} and no case flag: these build them.
set(hex_digit "[0-9A-Fa-f]")
string(REPEAT "${hex_digit}" 32 hex32)
string(REPEAT "${hex_digit}" 8 hex8)
string(REPEAT "${hex_digit}" 4 hex4)
string(REPEAT "${hex_digit}" 12 hex12)
set(guid "[{]?${hex8}-${hex4}-${hex4}-${hex4}-${hex12}[}]?")

# <out>: the text's bytes as upper-case hex, in order or reversed.
function(hex_of text reversed out)
    set(result "")
    string(LENGTH "${text}" n)
    math(EXPR last "${n} - 1")
    foreach(i RANGE 0 ${last})
        if(reversed)
            math(EXPR at "${last} - ${i}")
        else()
            set(at ${i})
        endif()
        string(SUBSTRING "${text}" ${at} 1 c)
        string(HEX "${c}" h)
        string(APPEND result "${h}")
    endforeach()
    string(TOUPPER "${result}" result)
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

# <out>: a pattern matching the hex in either case.
function(any_case hex out)
    set(result "")
    string(LENGTH "${hex}" n)
    math(EXPR last "${n} - 1")
    foreach(i RANGE 0 ${last})
        string(SUBSTRING "${hex}" ${i} 1 c)
        string(TOLOWER "${c}" lower)
        if(c STREQUAL lower)
            string(APPEND result "${c}")
        else()
            string(APPEND result "[${c}${lower}]")
        endif()
    endforeach()
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

# <out>: a pattern matching the text as a word (no letter or digit beside it),
# capturing what is on either side. The codes are letters and digits.
function(as_word text out)
    set(${out} "(^|[^A-Za-z0-9])${text}([^A-Za-z0-9]|$)" PARENT_SCOPE)
endfunction()

set(patterns "")
set(names "")
foreach(pair "${manufacturer};<manufacturer>" "${code};<plugin>")
    list(GET pair 0 text)
    list(GET pair 1 name)
    hex_of("${text}" FALSE forward)
    hex_of("${text}" TRUE backward)
    any_case("${forward}" forward_pattern)
    any_case("${backward}" backward_pattern)
    as_word("${text}" word_pattern)
    list(APPEND patterns "${word_pattern}" "${forward_pattern}" "${backward_pattern}")
    list(APPEND names "\\1${name}\\2" "${name}" "${name}")
    # The hex split by a GUID's dash, wherever the dash falls.
    foreach(hex IN ITEMS "${forward}" "${backward}")
        foreach(at RANGE 1 7)
            string(SUBSTRING "${hex}" 0 ${at} head)
            string(SUBSTRING "${hex}" ${at} -1 tail)
            any_case("${head}" head_pattern)
            any_case("${tail}" tail_pattern)
            list(APPEND patterns "${head_pattern}-${tail_pattern}")
            list(APPEND names "${name}")
        endforeach()
    endforeach()
endforeach()

function(mask text out)
    string(REGEX REPLACE "${guid}" "<class ID>" text "${text}")
    string(REGEX REPLACE "${hex32}" "<class ID>" text "${text}")
    list(LENGTH patterns n)
    math(EXPR last "${n} - 1")
    foreach(i RANGE 0 ${last})
        list(GET patterns ${i} p)
        list(GET names ${i} r)
        # Twice: a word's match takes the character after it, which may begin
        # the next.
        string(REGEX REPLACE "${p}" "${r}" text "${text}")
        string(REGEX REPLACE "${p}" "${r}" text "${text}")
    endforeach()
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

execute_process(
    COMMAND "${VALIDATOR}" -e "${PLUGIN}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
mask("${output}" masked)

foreach(p IN LISTS patterns)
    if(masked MATCHES "${p}")
        message(FATAL_ERROR "vst3-validator-test: the mask left an identity code in the validator's output; "
                            "nothing of it is printed. Fix the mask in ${CMAKE_CURRENT_LIST_FILE}.")
    endif()
endforeach()

# Printed from the log: the output can be longer than a command line may be.
if(NOT LOG)
    set(LOG "${CMAKE_CURRENT_BINARY_DIR}/vst3-validator.txt")
endif()
file(WRITE "${LOG}" "${masked}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${LOG}")

if(NOT status EQUAL 0)
    message(FATAL_ERROR "vst3-validator-test: FAILED (validator exit ${status})")
endif()
