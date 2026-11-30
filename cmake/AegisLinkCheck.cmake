# aegis_forbid_links(<target> FORBID <library>...)
#
# Fails the configure if <target> links one of the <library> targets, directly or through the link interfaces of what
# it links: code that must build without the GPU stack (the world, scene files, the editor's documents) keeps its test
# executable off vulkan-module and VMA this way. The check runs at the end of the configure, once every target's links
# are known, and names the chain of targets that pulled the library in. It looks through $<LINK_ONLY:...> (a static
# library's PRIVATE links) and skips other generator expressions and non-target items.

include_guard(GLOBAL)

function(aegis_forbid_links target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "FORBID")
    if(NOT arg_FORBID OR arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "aegis_forbid_links(${target}): expected FORBID <library>...")
    endif()
    # A deferred call reads its arguments' variables when it runs, so they are written in as bracket arguments here.
    set(arguments "[[${target}]]")
    foreach(library IN LISTS arg_FORBID)
        string(APPEND arguments " [[${library}]]")
    endforeach()
    cmake_language(
        EVAL CODE
            "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL _aegis_check_forbidden_links ${arguments})"
    )
endfunction()

# The target 'name' names, with an alias resolved, or "" if it names no target.
function(_aegis_link_target name out)
    set(result "")
    if(TARGET "${name}")
        get_target_property(aliased "${name}" ALIASED_TARGET)
        if(aliased)
            set(result "${aliased}")
        else()
            set(result "${name}")
        endif()
    endif()
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(_aegis_check_forbidden_links target)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "aegis_forbid_links: no target '${target}'")
    endif()
    set(forbidden "")
    foreach(library IN LISTS ARGN)
        _aegis_link_target("${library}" resolved)
        # A library that is no target in this configure (the GPU stack not built) can't be linked as one.
        if(resolved)
            list(APPEND forbidden "${resolved}")
        endif()
    endforeach()

    # Breadth first from the target; chain_<id> is how each target was reached.
    set(queue "${target}")
    set(seen "${target}")
    string(MAKE_C_IDENTIFIER "${target}" id)
    set(chain_${id} "${target}")
    while(queue)
        list(POP_FRONT queue current)
        string(MAKE_C_IDENTIFIER "${current}" currentId)
        set(links "")
        if(current STREQUAL target)
            get_target_property(direct "${current}" LINK_LIBRARIES)
            if(direct)
                list(APPEND links ${direct})
            endif()
        endif()
        get_target_property(interface "${current}" INTERFACE_LINK_LIBRARIES)
        if(interface)
            list(APPEND links ${interface})
        endif()

        foreach(item IN LISTS links)
            if(item MATCHES "^\\$<LINK_ONLY:([^$<>]+)>$")
                set(item "${CMAKE_MATCH_1}")
            endif()
            if(item MATCHES "^::@" OR item MATCHES "\\$<")
                continue()
            endif()
            _aegis_link_target("${item}" dependency)
            if(NOT dependency OR dependency IN_LIST seen)
                continue()
            endif()
            list(APPEND seen "${dependency}")
            string(MAKE_C_IDENTIFIER "${dependency}" dependencyId)
            set(chain_${dependencyId} "${chain_${currentId}} -> ${dependency}")
            if(dependency IN_LIST forbidden)
                message(
                    FATAL_ERROR
                    "${target} must not link ${dependency} (aegis_forbid_links), but does: ${chain_${dependencyId}}"
                )
            endif()
            list(APPEND queue "${dependency}")
        endforeach()
    endwhile()
endfunction()
