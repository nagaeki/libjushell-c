if(NOT DEFINED CMAKE_COMMAND OR NOT DEFINED SOURCE_DIR OR
   NOT DEFINED BUILD_DIR OR NOT DEFINED INSTALL_PREFIX OR
   NOT DEFINED TARGET_NAME OR NOT DEFINED STATE_ROOT)
    message(FATAL_ERROR "CMake consumer inputs are incomplete")
endif()

file(REMOVE_RECURSE "${BUILD_DIR}" "${STATE_ROOT}")
file(MAKE_DIRECTORY "${STATE_ROOT}")

execute_process(
    COMMAND
        "${CMAKE_COMMAND}"
        -S "${SOURCE_DIR}/tests/package/consumer"
        -B "${BUILD_DIR}"
        -DCMAKE_PREFIX_PATH=${INSTALL_PREFIX}
        -DJUSHELL_CONSUMER_TARGET=${TARGET_NAME}
    RESULT_VARIABLE configure_result
    OUTPUT_VARIABLE configure_output
    ERROR_VARIABLE configure_error
)
if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR
        "consumer configure failed:\n${configure_output}\n${configure_error}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}"
    RESULT_VARIABLE build_result
    OUTPUT_VARIABLE build_output
    ERROR_VARIABLE build_error
)
if(NOT build_result EQUAL 0)
    message(FATAL_ERROR
        "consumer build failed:\n${build_output}\n${build_error}")
endif()

set(consumer_executable
    "${BUILD_DIR}/jushell_installed_consumer${EXECUTABLE_SUFFIX}")
if(NOT EXISTS "${consumer_executable}")
    message(FATAL_ERROR
        "consumer executable is missing: ${consumer_executable}")
endif()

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
            "${workflow} consumer failed:\n${run_output}\n${run_error}")
    endif()
endforeach()
