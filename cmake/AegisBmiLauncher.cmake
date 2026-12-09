# Compiler launcher that keeps a module's BMI when a compile writes the same bytes again
# (AEGIS_KEEP_UNCHANGED_BMIS in the root CMakeLists.txt; docs/agent-notes.md, "Unchanged BMIs").
#
#   cmake -P AegisBmiLauncher.cmake -- <compile command...>
#
# Clang rewrites a module interface unit's BMI on every compile, so the BMI gets a new mtime even
# when its bytes are the same, and Ninja rebuilds every importer. CMake already gives BMI-producing
# compiles `restat = 1` (in the dyndep files), so a BMI whose mtime stays put stops the cascade.
#
# For a compile that writes a BMI (its `.modmap` response file has `-fmodule-output=`), this points
# `-fmodule-output=` at a temporary file (a later flag wins over the response file's), runs the
# compile, and replaces the BMI only if the bytes differ. Every other compile runs unchanged.
cmake_minimum_required(VERSION 4.5)

set(command "")
set(after_separator OFF)
set(bmi "")
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(i RANGE 1 ${last})
    set(arg "${CMAKE_ARGV${i}}")
    if(NOT after_separator)
        if(arg STREQUAL "--")
            set(after_separator ON)
        endif()
        continue()
    endif()
    list(APPEND command "${arg}")
    # Two if()s: in one, CMAKE_MATCH_1 would expand before MATCHES sets it.
    if(arg MATCHES "^@(.*\\.modmap)$")
        set(modmap "${CMAKE_MATCH_1}")
        file(STRINGS "${modmap}" output_line REGEX "^-fmodule-output=")
        if(output_line MATCHES "^-fmodule-output=\"?([^\"]+)\"?$")
            set(bmi "${CMAKE_MATCH_1}")
        endif()
    endif()
endforeach()

if(NOT command)
    message(FATAL_ERROR "AegisBmiLauncher: no compile command after --")
endif()

if(bmi STREQUAL "")
    execute_process(COMMAND ${command} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        cmake_language(EXIT 1)
    endif()
    return()
endif()

set(fresh "${bmi}.new")
file(REMOVE "${fresh}")
execute_process(COMMAND ${command} "-fmodule-output=${fresh}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    file(REMOVE "${fresh}")
    cmake_language(EXIT 1)
endif()
if(NOT EXISTS "${fresh}")
    message(FATAL_ERROR "AegisBmiLauncher: the compile wrote no BMI at ${fresh}")
endif()

if(EXISTS "${bmi}")
    file(SHA256 "${bmi}" old_hash)
    file(SHA256 "${fresh}" new_hash)
    if(old_hash STREQUAL new_hash)
        file(REMOVE "${fresh}")
        return()
    endif()
endif()
file(RENAME "${fresh}" "${bmi}")
