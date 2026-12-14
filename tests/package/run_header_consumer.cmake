if(NOT DEFINED CMAKE_COMMAND OR NOT DEFINED SOURCE_DIR OR
   NOT DEFINED BUILD_DIR OR NOT DEFINED INSTALL_PREFIX OR
   NOT DEFINED INSTALL_INCLUDEDIR)
    message(FATAL_ERROR "header consumer inputs are incomplete")
endif()

file(REMOVE_RECURSE "${BUILD_DIR}")

execute_process(
    COMMAND
        "${CMAKE_COMMAND}"
        -S "${SOURCE_DIR}/tests/package/header_consumer"
        -B "${BUILD_DIR}"
        -DJUSHELL_INCLUDE_DIR=${INSTALL_PREFIX}/${INSTALL_INCLUDEDIR}
    RESULT_VARIABLE configure_result
    OUTPUT_VARIABLE configure_output
    ERROR_VARIABLE configure_error
)
if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR
        "header consumer configure failed:\n${configure_output}\n${configure_error}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}"
    RESULT_VARIABLE build_result
    OUTPUT_VARIABLE build_output
    ERROR_VARIABLE build_error
)
if(NOT build_result EQUAL 0)
    message(FATAL_ERROR
        "header consumer build failed:\n${build_output}\n${build_error}")
endif()

foreach(executable
    jushell_aggregate_header_consumer
    jushell_selected_tree_header_consumer)
    set(path
        "${BUILD_DIR}/${executable}${EXECUTABLE_SUFFIX}")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "header consumer is missing: ${path}")
    endif()
    execute_process(
        COMMAND "${path}"
        RESULT_VARIABLE run_result
        OUTPUT_VARIABLE run_output
        ERROR_VARIABLE run_error
    )
    if(NOT run_result EQUAL 0)
        message(FATAL_ERROR
            "${executable} failed:\n${run_output}\n${run_error}")
    endif()
endforeach()
