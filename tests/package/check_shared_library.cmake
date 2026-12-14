if(NOT DEFINED ACTUAL_LIBRARY OR ACTUAL_LIBRARY STREQUAL "")
    message(FATAL_ERROR "ACTUAL_LIBRARY is required")
endif()
if(NOT DEFINED EXPECTED_SUFFIX OR EXPECTED_SUFFIX STREQUAL "")
    message(FATAL_ERROR "EXPECTED_SUFFIX is required")
endif()

if(NOT EXISTS "${ACTUAL_LIBRARY}")
    message(FATAL_ERROR "library does not exist: ${ACTUAL_LIBRARY}")
endif()

get_filename_component(actual_name "${ACTUAL_LIBRARY}" NAME)
string(LENGTH "${EXPECTED_SUFFIX}" suffix_length)
string(LENGTH "${actual_name}" name_length)
if(name_length LESS suffix_length)
    message(FATAL_ERROR
        "default library ${actual_name} is not a shared library ending in ${EXPECTED_SUFFIX}")
endif()
math(EXPR suffix_start "${name_length} - ${suffix_length}")
string(SUBSTRING "${actual_name}" ${suffix_start} ${suffix_length}
    actual_suffix)
if(NOT actual_suffix STREQUAL EXPECTED_SUFFIX)
    message(FATAL_ERROR
        "default library ${actual_name} is not a shared library ending in ${EXPECTED_SUFFIX}")
endif()
