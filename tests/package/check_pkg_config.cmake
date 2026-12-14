if(NOT DEFINED PKG_CONFIG_EXECUTABLE OR
   PKG_CONFIG_EXECUTABLE STREQUAL "" OR
   PKG_CONFIG_EXECUTABLE MATCHES "-NOTFOUND$")
    message(STATUS "pkg-config is unavailable; skipping compile check")
    return()
endif()

if(NOT DEFINED INSTALL_PREFIX OR NOT DEFINED INSTALL_LIBDIR OR
   NOT DEFINED PROJECT_VERSION OR NOT DEFINED SOURCE_DIR OR
   NOT DEFINED C_COMPILER OR NOT DEFINED STATE_ROOT)
    message(FATAL_ERROR "pkg-config check inputs are incomplete")
endif()

set(check_environment "PKG_CONFIG_PATH=${INSTALL_PREFIX}/${INSTALL_LIBDIR}/pkgconfig")

execute_process(
    COMMAND
        "${CMAKE_COMMAND}"
        -E
        env
        "${check_environment}"
        "${PKG_CONFIG_EXECUTABLE}"
        --modversion
        libjushell-c
    RESULT_VARIABLE version_result
    OUTPUT_VARIABLE version_output
    ERROR_VARIABLE version_error
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(NOT version_result EQUAL 0)
    message(FATAL_ERROR
        "pkg-config could not resolve libjushell-c:\n${version_error}")
endif()
if(NOT version_output STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR
        "pkg-config version ${version_output} does not match ${PROJECT_VERSION}")
endif()

execute_process(
    COMMAND
        "${CMAKE_COMMAND}"
        -E
        env
        "${check_environment}"
        "${PKG_CONFIG_EXECUTABLE}"
        --cflags
        --libs
        libjushell-c
    RESULT_VARIABLE flags_result
    OUTPUT_VARIABLE flags_output
    ERROR_VARIABLE flags_error
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(NOT flags_result EQUAL 0)
    message(FATAL_ERROR
        "pkg-config flags failed:\n${flags_error}")
endif()
string(FIND "${flags_output}" "json-c" json_index)
if(NOT json_index EQUAL -1)
    message(FATAL_ERROR
        "dynamic pkg-config flags expose json-c: ${flags_output}")
endif()

separate_arguments(pkg_config_flags NATIVE_COMMAND "${flags_output}")
set(consumer_executable "${STATE_ROOT}/pkg-config-consumer${EXECUTABLE_SUFFIX}")
set(consumer_link_options
    "-Wl,-rpath,${INSTALL_PREFIX}/${INSTALL_LIBDIR}")
execute_process(
    COMMAND
        "${C_COMPILER}"
        -std=c99
        -Wall
        -Wextra
        -Werror
        "-I${SOURCE_DIR}/tests/package/no-json-c"
        "${SOURCE_DIR}/tests/package/consumer/installed_consumer.c"
        ${pkg_config_flags}
        ${consumer_link_options}
        -o
        "${consumer_executable}"
    RESULT_VARIABLE compile_result
    OUTPUT_VARIABLE compile_output
    ERROR_VARIABLE compile_error
)
if(NOT compile_result EQUAL 0)
    message(FATAL_ERROR
        "pkg-config consumer compile failed:\n${compile_output}\n${compile_error}")
endif()

file(REMOVE_RECURSE "${STATE_ROOT}")
file(MAKE_DIRECTORY "${STATE_ROOT}")
foreach(workflow direct shell)
    set(state_directory "${STATE_ROOT}/${workflow}")
    execute_process(
        COMMAND "${consumer_executable}" "${workflow}" "${state_directory}"
        RESULT_VARIABLE run_result
        OUTPUT_VARIABLE run_output
        ERROR_VARIABLE run_error
    )
    if(NOT run_result EQUAL 0)
        message(FATAL_ERROR
            "pkg-config ${workflow} consumer failed:\n${run_output}\n${run_error}")
    endif()
endforeach()

if(STATIC_BUILD)
    execute_process(
        COMMAND
            "${CMAKE_COMMAND}"
            -E
            env
            "${check_environment}"
            "${PKG_CONFIG_EXECUTABLE}"
            --libs
            --static
            libjushell-c
        RESULT_VARIABLE static_flags_result
        OUTPUT_VARIABLE static_flags_output
        ERROR_VARIABLE static_flags_error
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT static_flags_result EQUAL 0)
        message(FATAL_ERROR
            "static pkg-config flags failed:\n${static_flags_error}")
    endif()
    string(FIND "${static_flags_output}" "json-c" static_json_index)
    if(static_json_index EQUAL -1)
        message(FATAL_ERROR
            "static pkg-config flags omit private json-c: ${static_flags_output}")
    endif()
endif()
