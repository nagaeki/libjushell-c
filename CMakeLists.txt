cmake_minimum_required(VERSION 3.16)

project(libjushell-c VERSION 1.0.0 LANGUAGES C)

include(GNUInstallDirs)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(JUSHELL_BUILD_STATIC "Build the optional static libjushell archive" OFF)

find_package(json-c CONFIG REQUIRED)

add_library(jushell_objects OBJECT src/jushell_impl.c)
set_target_properties(
    jushell_objects
    PROPERTIES
        C_VISIBILITY_PRESET hidden
        POSITION_INDEPENDENT_CODE ON
)
target_include_directories(
    jushell_objects
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(jushell_objects PRIVATE json-c::json-c)

add_library(jushell SHARED $<TARGET_OBJECTS:jushell_objects>)
add_library(jushell::jushell ALIAS jushell)

set_target_properties(
    jushell
    PROPERTIES
        C_VISIBILITY_PRESET hidden
        OUTPUT_NAME jushell
        SOVERSION 1
        VERSION ${PROJECT_VERSION}
)
target_link_libraries(jushell PRIVATE json-c::json-c)
target_include_directories(
    jushell
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

if(JUSHELL_BUILD_STATIC)
    add_library(jushell_static STATIC $<TARGET_OBJECTS:jushell_objects>)
    add_library(jushell::jushell_static ALIAS jushell_static)
    set_target_properties(
        jushell_static
        PROPERTIES
            EXPORT_NAME jushell_static
            OUTPUT_NAME jushell
    )
    target_link_libraries(jushell_static PRIVATE json-c::json-c)
    target_include_directories(
        jushell_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
endif()

enable_testing()

add_executable(
    jushell_tests
    tests/test_schema_tree.c
)
target_link_libraries(jushell_tests PRIVATE jushell::jushell)

add_test(NAME jushell_tests COMMAND jushell_tests)

add_executable(
    jushell_value_constructor_tests
    tests/test_value_constructors.c
)
target_link_libraries(
    jushell_value_constructor_tests
    PRIVATE jushell::jushell
)
add_test(
    NAME jushell_value_constructor_tests
    COMMAND jushell_value_constructor_tests
)

add_executable(jushell_state_tests tests/test_state.c)
target_link_libraries(jushell_state_tests PRIVATE jushell::jushell)
add_test(NAME jushell_state_tests COMMAND jushell_state_tests)

add_executable(jushell_commit_tests tests/test_commit.c)
target_link_libraries(
    jushell_commit_tests
    PRIVATE
        jushell::jushell
        json-c::json-c
)
add_test(NAME jushell_commit_tests COMMAND jushell_commit_tests)

add_executable(jushell_history_tests tests/test_history.c)
target_link_libraries(jushell_history_tests PRIVATE jushell::jushell)
add_test(NAME jushell_history_tests COMMAND jushell_history_tests)

add_executable(jushell_render_tests tests/test_render.c)
target_link_libraries(jushell_render_tests PRIVATE jushell::jushell)
add_test(NAME jushell_render_tests COMMAND jushell_render_tests)

add_executable(jushell_shell_tests tests/test_shell.c)
target_link_libraries(jushell_shell_tests PRIVATE jushell::jushell)
add_test(NAME jushell_shell_tests COMMAND jushell_shell_tests)

add_library(
    jushell_commit_header_compile
    OBJECT
    tests/commit_header_compile.c
)
target_include_directories(
    jushell_commit_header_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(
    jushell_commit_header_compile
    PRIVATE
        json-c::json-c
)

add_library(
    jushell_revision_header_compile
    OBJECT
    tests/revision_header_compile.c
)
target_include_directories(
    jushell_revision_header_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(
    jushell_revision_header_compile
    PRIVATE
        json-c::json-c
)

add_library(
    jushell_revision_declaration_compile
    OBJECT
    tests/revision_declaration_compile.c
)
target_include_directories(
    jushell_revision_declaration_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_executable(
    jushell_render_header_compile
    tests/render_header_compile.c
)
target_include_directories(
    jushell_render_header_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(
    jushell_render_header_compile
    PRIVATE
        json-c::json-c
)
add_test(
    NAME jushell_render_header_compile
    COMMAND jushell_render_header_compile
)

add_library(
    jushell_render_declaration_compile
    OBJECT
    tests/render_declaration_compile.c
)
target_include_directories(
    jushell_render_declaration_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_executable(
    jushell_shell_header_compile
    tests/shell_header_compile.c
)
target_include_directories(
    jushell_shell_header_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(
    jushell_shell_header_compile
    PRIVATE
        json-c::json-c
)
add_test(
    NAME jushell_shell_header_compile
    COMMAND jushell_shell_header_compile
)

add_library(
    jushell_shell_declaration_compile
    OBJECT
    tests/shell_declaration_compile.c
)
target_include_directories(
    jushell_shell_declaration_compile
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_executable(jushell_umbrella_compile tests/umbrella_compile.c)
target_link_libraries(jushell_umbrella_compile PRIVATE jushell::jushell)
add_test(NAME jushell_umbrella_compile COMMAND jushell_umbrella_compile)

set(jushell_package_install_prefix
    "${CMAKE_CURRENT_BINARY_DIR}/package-install")
if(TARGET jushell_static)
    set(jushell_static_library_file_name
        "$<TARGET_FILE_NAME:jushell_static>")
else()
    set(jushell_static_library_file_name "")
endif()

add_test(
    NAME jushell_package_shared_library
    COMMAND
        "${CMAKE_COMMAND}"
        "-DACTUAL_LIBRARY=$<TARGET_FILE:jushell>"
        "-DEXPECTED_SUFFIX=${CMAKE_SHARED_LIBRARY_SUFFIX}"
        -P
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/package/check_shared_library.cmake"
)

add_test(
    NAME jushell_package_install
    COMMAND
        "${CMAKE_COMMAND}"
        "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
        "-DINSTALL_PREFIX=${jushell_package_install_prefix}"
        "-DINSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}"
        "-DINSTALL_INCLUDEDIR=${CMAKE_INSTALL_INCLUDEDIR}"
        "-DPROJECT_VERSION=${PROJECT_VERSION}"
        "-DBUILD_CONFIG=$<CONFIG>"
        "-DSHARED_LIBRARY_FILE_NAME=$<TARGET_FILE_NAME:jushell>"
        "-DSTATIC_BUILD=${JUSHELL_BUILD_STATIC}"
        "-DSTATIC_LIBRARY_FILE_NAME=${jushell_static_library_file_name}"
        -P
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/package/install_package.cmake"
)
set_tests_properties(
    jushell_package_install
    PROPERTIES
        FIXTURES_SETUP jushell-package-install
)

add_test(
    NAME jushell_package_cmake_consumer
    COMMAND
        "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}/package-consumer-shared"
        "-DINSTALL_PREFIX=${jushell_package_install_prefix}"
        "-DTARGET_NAME=jushell::jushell"
        "-DSTATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/package-consumer-shared-state"
        "-DEXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
        -P
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/package/run_cmake_consumer.cmake"
)
set_tests_properties(
    jushell_package_cmake_consumer
    PROPERTIES
        FIXTURES_REQUIRED jushell-package-install
        TIMEOUT 120
)

add_test(
    NAME jushell_package_header_consumer
    COMMAND
        "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}/package-consumer-headers"
        "-DINSTALL_PREFIX=${jushell_package_install_prefix}"
        "-DINSTALL_INCLUDEDIR=${CMAKE_INSTALL_INCLUDEDIR}"
        "-DEXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
        -P
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/package/run_header_consumer.cmake"
)
set_tests_properties(
    jushell_package_header_consumer
    PROPERTIES
        FIXTURES_REQUIRED jushell-package-install
        TIMEOUT 120
)

if(JUSHELL_BUILD_STATIC)
    add_test(
        NAME jushell_package_cmake_static_consumer
        COMMAND
            "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}/package-consumer-static"
            "-DINSTALL_PREFIX=${jushell_package_install_prefix}"
            "-DTARGET_NAME=jushell::jushell_static"
            "-DSTATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/package-consumer-static-state"
            "-DEXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
            -P
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/package/run_cmake_consumer.cmake"
    )
    set_tests_properties(
        jushell_package_cmake_static_consumer
        PROPERTIES
            FIXTURES_REQUIRED jushell-package-install
            TIMEOUT 120
    )
endif()

find_program(JUSHELL_PKG_CONFIG_EXECUTABLE NAMES pkg-config pkgconf)
add_test(
    NAME jushell_package_pkg_config
    COMMAND
        "${CMAKE_COMMAND}"
        "-DPKG_CONFIG_EXECUTABLE=${JUSHELL_PKG_CONFIG_EXECUTABLE}"
        "-DINSTALL_PREFIX=${jushell_package_install_prefix}"
        "-DINSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}"
        "-DPROJECT_VERSION=${PROJECT_VERSION}"
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DC_COMPILER=${CMAKE_C_COMPILER}"
        "-DSTATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/package-consumer-pkg-config"
        "-DSTATIC_BUILD=${JUSHELL_BUILD_STATIC}"
        "-DEXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
        -P
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/package/check_pkg_config.cmake"
)
set_tests_properties(
    jushell_package_pkg_config
    PROPERTIES
        FIXTURES_REQUIRED jushell-package-install
        TIMEOUT 120
)

set(jushell_cmake_package_directory
    "${CMAKE_INSTALL_LIBDIR}/cmake/jushell-c")

install(
    TARGETS
        jushell
    EXPORT
        jushell-c-targets
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
if(JUSHELL_BUILD_STATIC)
    install(
        TARGETS
            jushell_static
        EXPORT
            jushell-c-targets
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )
endif()

install(
    DIRECTORY
        "${CMAKE_CURRENT_SOURCE_DIR}/include/jushell"
    DESTINATION
        "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING
        PATTERN "*.h"
)

install(
    EXPORT
        jushell-c-targets
    FILE
        jushell-c-targets.cmake
    NAMESPACE
        jushell::
    DESTINATION
        "${jushell_cmake_package_directory}"
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/jushell-c-config.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/jushell-c-config.cmake"
    INSTALL_DESTINATION
        "${jushell_cmake_package_directory}"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/jushell-c-config-version.cmake"
    VERSION
        "${PROJECT_VERSION}"
    COMPATIBILITY
        SameMajorVersion
)
install(
    FILES
        "${CMAKE_CURRENT_BINARY_DIR}/jushell-c-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/jushell-c-config-version.cmake"
    DESTINATION
        "${jushell_cmake_package_directory}"
)

file(
    RELATIVE_PATH
    jushell_pc_prefix_relative
    "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig"
    "${CMAKE_INSTALL_PREFIX}"
)
if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(jushell_pc_libdir "${CMAKE_INSTALL_LIBDIR}")
else()
    set(jushell_pc_libdir "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
endif()
if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(jushell_pc_includedir "${CMAKE_INSTALL_INCLUDEDIR}")
else()
    set(jushell_pc_includedir "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libjushell-c.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/libjushell-c.pc"
    @ONLY
)
install(
    FILES
        "${CMAKE_CURRENT_BINARY_DIR}/libjushell-c.pc"
    DESTINATION
        "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)
