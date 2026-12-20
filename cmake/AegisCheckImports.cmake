# cmake -DAEGIS_OBJDUMP=<tool> -DAEGIS_BINARY=<file> -P AegisCheckImports.cmake -- <pattern>...
#
# Fails when the executable or library <file> imports a library that matches one of the <pattern>s: a shipped game must
# not need a runtime the machine may lack. <tool> is llvm-objdump or GNU objdump; `-p` lists a PE file's imports as
# `DLL Name: <dll>` and an ELF file's as `NEEDED <library>`. A pattern is a file name with `*` for any run of
# characters, matched against the whole name, case ignored. _aegis_ship_game runs it after the Shipping game links.

foreach(variable IN ITEMS AEGIS_OBJDUMP AEGIS_BINARY)
    if(NOT ${variable})
        message(FATAL_ERROR "AegisCheckImports: -D${variable}=... is missing")
    endif()
endforeach()

# The patterns are the script's arguments after `--`.
set(patterns "")
set(after_separator FALSE)
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(index RANGE ${last})
    if(after_separator)
        list(APPEND patterns "${CMAKE_ARGV${index}}")
    elseif(CMAKE_ARGV${index} STREQUAL "--")
        set(after_separator TRUE)
    endif()
endforeach()
if(NOT patterns)
    message(FATAL_ERROR "AegisCheckImports: no patterns after `--`")
endif()

execute_process(
    COMMAND "${AEGIS_OBJDUMP}" -p "${AEGIS_BINARY}"
    OUTPUT_VARIABLE dump
    ERROR_VARIABLE dump_error
    RESULT_VARIABLE dump_result
)
if(NOT dump_result EQUAL 0)
    message(
        FATAL_ERROR
        "AegisCheckImports: '${AEGIS_OBJDUMP} -p ${AEGIS_BINARY}' failed (${dump_result}): ${dump_error}"
    )
endif()

string(REGEX MATCHALL "(DLL Name:|NEEDED)[ \t]+[^ \t\r\n]+" entries "${dump}")
set(imports "")
foreach(entry IN LISTS entries)
    string(REGEX REPLACE "^(DLL Name:|NEEDED)[ \t]+" "" import "${entry}")
    list(APPEND imports "${import}")
endforeach()

# A pattern as an anchored regular expression: `.` and `+` (the file names' other regex characters) escaped, `*` for
# any run of characters.
set(regexes "")
foreach(pattern IN LISTS patterns)
    string(TOLOWER "${pattern}" regex)
    string(REPLACE "." "\\." regex "${regex}")
    string(REPLACE "+" "\\+" regex "${regex}")
    string(REPLACE "*" ".*" regex "${regex}")
    list(APPEND regexes "^${regex}$")
endforeach()

set(forbidden "")
foreach(import IN LISTS imports)
    string(TOLOWER "${import}" lowered)
    foreach(regex IN LISTS regexes)
        if(lowered MATCHES "${regex}")
            list(APPEND forbidden "${import}")
            break()
        endif()
    endforeach()
endforeach()

if(forbidden)
    list(JOIN forbidden ", " forbidden)
    list(JOIN patterns " " patterns)
    message(
        FATAL_ERROR
        "${AEGIS_BINARY} imports ${forbidden}, which a clean machine may lack (forbidden: ${patterns})"
    )
endif()
