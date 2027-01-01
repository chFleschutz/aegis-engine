# Writes the CTest registrations of the scene checks into OUTPUT, a file ctest includes: what the just linked aegis-test
# (PROGRAM) prints for --list=ctest. BUILD_TYPE, GOLDEN: --build-type's and --golden's values; SAMPLES: whether the sample
# project is checked out. A script and not a redirection, so a run that fails leaves the file as it was.
cmake_minimum_required(VERSION 4.5)

set(args
    --list=ctest
    --build-type
    ${BUILD_TYPE}
    --golden
    ${GOLDEN}
)
if(NOT SAMPLES)
    list(APPEND args --no-samples)
endif()
execute_process(
    COMMAND "${PROGRAM}" ${args}
    OUTPUT_VARIABLE tests
    ENCODING UTF-8
    COMMAND_ERROR_IS_FATAL ANY
)
file(WRITE "${OUTPUT}" "# Written by list_checks.cmake when aegis-test links\n${tests}")
