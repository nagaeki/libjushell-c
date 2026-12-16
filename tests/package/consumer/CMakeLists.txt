cmake_minimum_required(VERSION 3.16)

project(jushell-installed-consumer LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(jushell-c 0.1.0 CONFIG REQUIRED)

set(JUSHELL_CONSUMER_TARGET "jushell::jushell" CACHE STRING
    "Installed libjushell target to exercise")

if(NOT TARGET "${JUSHELL_CONSUMER_TARGET}")
    message(FATAL_ERROR
        "Requested libjushell target is unavailable: ${JUSHELL_CONSUMER_TARGET}")
endif()

add_executable(jushell_installed_consumer installed_consumer.c)
target_include_directories(
    jushell_installed_consumer
    BEFORE
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../no-json-c"
)
target_link_libraries(
    jushell_installed_consumer
    PRIVATE
        "${JUSHELL_CONSUMER_TARGET}"
)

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
    string(REPLACE "." "_" target_suffix "${header}")
    set(source "${CMAKE_CURRENT_BINARY_DIR}/declaration_${target_suffix}.c")
    file(WRITE "${source}"
        "#include <jushell/${header}>\nint main(void) { return 0; }\n")
    add_library(
        "jushell_${target_suffix}_declaration"
        OBJECT
        "${source}"
    )
    target_include_directories(
        "jushell_${target_suffix}_declaration"
        BEFORE
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/../no-json-c"
    )
    target_link_libraries(
        "jushell_${target_suffix}_declaration"
        PRIVATE
            "${JUSHELL_CONSUMER_TARGET}"
    )
endforeach()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
        jushell_installed_consumer
        PRIVATE
            -Wall
            -Wextra
            -Werror
    )
endif()
