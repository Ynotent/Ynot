# Applies a patch to a fetched dependency once (safe to run again on every configure).
#   cmake -DPATCH=<file> -P apply_patch.cmake   (run in the dependency's source folder)
execute_process(COMMAND git apply --reverse --check --ignore-whitespace "${PATCH}"
                RESULT_VARIABLE already OUTPUT_QUIET ERROR_QUIET)
if(already EQUAL 0)
    message(STATUS "Patch already applied: ${PATCH}")
    return()
endif()
execute_process(COMMAND git apply --ignore-whitespace "${PATCH}" RESULT_VARIABLE r)
if(NOT r EQUAL 0)
    message(FATAL_ERROR "Couldn't apply ${PATCH}")
endif()
message(STATUS "Applied ${PATCH}")
