cmake_minimum_required(VERSION 3.16)

project(jushell-installed-header-consumer LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT DEFINED JUSHELL_INCLUDE_DIR)
    message(FATAL_ERROR "JUSHELL_INCLUDE_DIR is required")
endif()

find_package(json-c CONFIG REQUIRED)

add_executable(jushell_aggregate_header_consumer aggregate.c)
target_include_directories(
    jushell_aggregate_header_consumer
    PRIVATE
        "${JUSHELL_INCLUDE_DIR}"
)
target_link_libraries(
    jushell_aggregate_header_consumer
    PRIVATE
        json-c::json-c
)

add_executable(jushell_selected_tree_header_consumer selected_tree.c)
target_include_directories(
    jushell_selected_tree_header_consumer
    PRIVATE
        "${JUSHELL_INCLUDE_DIR}"
)
target_link_libraries(
    jushell_selected_tree_header_consumer
    PRIVATE
        json-c::json-c
)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
        jushell_aggregate_header_consumer
        PRIVATE
            -Wall
            -Wextra
            -Werror
    )
    target_compile_options(
        jushell_selected_tree_header_consumer
        PRIVATE
            -Wall
            -Wextra
            -Werror
    )
endif()
