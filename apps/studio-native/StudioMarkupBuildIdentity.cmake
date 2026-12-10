# Generate a native build identity on every Studio build.
# Missing Git or dirty source trees deliberately produce no identity.
cmake_minimum_required(VERSION 3.18)
set(identity "")
if(GIT_EXECUTABLE)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SOURCE_ROOT}" rev-parse --show-toplevel
        RESULT_VARIABLE root_result OUTPUT_VARIABLE root OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    get_filename_component(source_real "${SOURCE_ROOT}" REALPATH)
    get_filename_component(root_real "${root}" REALPATH)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SOURCE_ROOT}" rev-parse --verify HEAD
        RESULT_VARIABLE head_result OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SOURCE_ROOT}" status --porcelain --untracked-files=normal
        RESULT_VARIABLE status_result OUTPUT_VARIABLE status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    string(LENGTH "${head}" head_length)
    if(root_result EQUAL 0 AND source_real STREQUAL root_real AND
       head_result EQUAL 0 AND status_result EQUAL 0 AND status STREQUAL "" AND
       head_length EQUAL 40 AND head MATCHES "^[0-9a-f]+$")
        set(identity "${head}")
    endif()
endif()
file(CONFIGURE OUTPUT "${OUTPUT_HEADER}" CONTENT "#pragma once\n#define AIVERSE_STUDIO_MARKUP_BUILD_SHA \"@identity@\"\n" @ONLY)
