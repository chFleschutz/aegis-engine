# cmake -DAEGIS_LISTING=<file> -P AegisListFiles.cmake -- <path>...
#
# Writes every <path>, and every file and folder under the ones that are folders, to <file>, each file with its write
# time, but only when that changes <file>. So what depends on <file> is out of date once a file was added, deleted,
# renamed or replaced. _aegis_ship_game runs it on every build of a Shipping game, for what Ninja can't tell from the
# write times of a depfile's paths:
# - An added file, on Windows: Ninja reads a folder's time from the listing of its parent folder, which NTFS brings up to
#   date only when something opens the folder.
# - A file replaced by an older one, whose time a copy keeps (Explorer, `cp -p`).
# - A <path> that did not exist, such as a project's first project.aegis.

if(NOT AEGIS_LISTING)
    message(FATAL_ERROR "AegisListFiles: -DAEGIS_LISTING=... is missing")
endif()

# The paths are the script's arguments after `--`.
set(listing "")
set(after_separator FALSE)
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(index RANGE ${last})
    if(after_separator)
        set(path "${CMAKE_ARGV${index}}")
        # A `[` of the path itself is no pattern
        string(REPLACE "[" "[[]" pattern "${path}")
        file(GLOB_RECURSE entries LIST_DIRECTORIES TRUE "${pattern}/*")
        foreach(entry IN LISTS entries ITEMS "${path}")
            set(time "")
            if(NOT IS_DIRECTORY "${entry}")
                file(TIMESTAMP "${entry}" time "%s") # Empty for a file that doesn't exist
            endif()
            string(APPEND listing "${entry} ${time}\n")
        endforeach()
    elseif(CMAKE_ARGV${index} STREQUAL "--")
        set(after_separator TRUE)
    endif()
endforeach()
if(listing STREQUAL "")
    message(FATAL_ERROR "AegisListFiles: no paths after `--`")
endif()

set(written "")
if(EXISTS "${AEGIS_LISTING}")
    file(READ "${AEGIS_LISTING}" written)
endif()
if(NOT listing STREQUAL written)
    file(WRITE "${AEGIS_LISTING}" "${listing}")
endif()
