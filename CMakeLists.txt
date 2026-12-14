cmake_minimum_required(VERSION 3.16)

project(libjushell-c VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(json-c CONFIG REQUIRED)

add_library(jushell src/jushell_impl.c)
add_library(jushell::jushell ALIAS jushell)

target_link_libraries(jushell PRIVATE json-c::json-c)

target_include_directories(
    jushell
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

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
