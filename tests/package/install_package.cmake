if(NOT DEFINED CMAKE_COMMAND OR NOT DEFINED BINARY_DIR OR
   NOT DEFINED INSTALL_PREFIX OR NOT DEFINED INSTALL_LIBDIR OR
   NOT DEFINED INSTALL_INCLUDEDIR OR NOT DEFINED PROJECT_VERSION OR
   NOT DEFINED SHARED_LIBRARY_FILE_NAME)
    message(FATAL_ERROR "package installation inputs are incomplete")
endif()

file(REMOVE_RECURSE "${INSTALL_PREFIX}")

set(install_command
    "${CMAKE_COMMAND}" --install "${BINARY_DIR}" --prefix "${INSTALL_PREFIX}")
if(DEFINED BUILD_CONFIG AND NOT BUILD_CONFIG STREQUAL "")
    list(APPEND install_command --config "${BUILD_CONFIG}")
endif()

execute_process(
    COMMAND ${install_command}
    RESULT_VARIABLE install_result
    OUTPUT_VARIABLE install_output
    ERROR_VARIABLE install_error
)
if(NOT install_result EQUAL 0)
    message(FATAL_ERROR
        "installation failed:\n${install_output}\n${install_error}")
endif()

set(header_directory "${INSTALL_PREFIX}/${INSTALL_INCLUDEDIR}/jushell")
foreach(header
    jushell.h
    result.h
    schema.h
    tree.h
    state.h
    revision.h
    commit.h
    render.h
    shell.h)
    if(NOT EXISTS "${header_directory}/${header}")
        message(FATAL_ERROR
            "installed header is missing: ${header_directory}/${header}")
    endif()
endforeach()

set(shared_library
    "${INSTALL_PREFIX}/${INSTALL_LIBDIR}/${SHARED_LIBRARY_FILE_NAME}")
if(NOT EXISTS "${shared_library}")
    message(FATAL_ERROR
        "installed shared library is missing: ${shared_library}")
endif()

if(STATIC_BUILD)
    if(NOT DEFINED STATIC_LIBRARY_FILE_NAME OR
       STATIC_LIBRARY_FILE_NAME STREQUAL "")
        message(FATAL_ERROR "static library filename is missing")
    endif()
    set(static_library
        "${INSTALL_PREFIX}/${INSTALL_LIBDIR}/${STATIC_LIBRARY_FILE_NAME}")
    if(NOT EXISTS "${static_library}")
        message(FATAL_ERROR
            "installed static library is missing: ${static_library}")
    endif()
endif()

set(cmake_package_directory
    "${INSTALL_PREFIX}/${INSTALL_LIBDIR}/cmake/jushell-c")
foreach(package_file
    jushell-c-config.cmake
    jushell-c-config-version.cmake
    jushell-c-targets.cmake)
    if(NOT EXISTS "${cmake_package_directory}/${package_file}")
        message(FATAL_ERROR
            "CMake package file is missing: ${cmake_package_directory}/${package_file}")
    endif()
endforeach()

set(pkg_config_file
    "${INSTALL_PREFIX}/${INSTALL_LIBDIR}/pkgconfig/libjushell-c.pc")
if(NOT EXISTS "${pkg_config_file}")
    message(FATAL_ERROR "pkg-config module is missing: ${pkg_config_file}")
endif()

file(READ "${pkg_config_file}" pkg_config)
foreach(required_text
    "Name: libjushell-c"
    "Version: ${PROJECT_VERSION}"
    "Libs:"
    "-ljushell"
    "Cflags:"
    "-I\${includedir}"
    "Requires.private: json-c")
    string(FIND "${pkg_config}" "${required_text}" required_index)
    if(required_index EQUAL -1)
        message(FATAL_ERROR
            "pkg-config module is missing ${required_text}:\n${pkg_config}")
    endif()
endforeach()

string(FIND "${pkg_config}" "\nRequires:" public_requires_index)
if(NOT public_requires_index EQUAL -1)
    message(FATAL_ERROR
        "pkg-config module exposes public Requires:\n${pkg_config}")
endif()
