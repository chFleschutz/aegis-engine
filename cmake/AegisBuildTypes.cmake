# Build types: CMAKE_BUILD_TYPE (CMAKE_CONFIGURATION_TYPES for a multi-config generator) is one of
#   Debug        no optimisation, asserts and Vulkan validation: for stepping through code
#   Development  Debug with optimisation: NDEBUG stays undefined (asserts and validation on), Debug
#                runtime and debug info; for day-to-day runs
#   Release      optimised, NDEBUG
#   Shipping     Release's flags plus AEGIS_SHIPPING, full debug info and the static C++ runtime (Windows's here,
#                Linux's on the game's link in AegisGame.cmake): a game as it ships, its symbols in a file beside it
#                in the build tree,
#                on its cooked pak (aegis_add_game cooks it) with no importer, no folder of the build or source
#                tree and, on Windows, no console or Visual C++ Redistributable. Single-config
#                generators only: aegis_add_game picks its links with if(), since aegis_forbid_links skips generator
#                expressions, so a multi-config generator's CMAKE_CONFIGURATION_TYPES leave it out.
# Included right after project(): the flags need the compiler, and the runtime and debug-info defaults
# (CMAKE_MSVC_*, which Clang on Windows follows) must be set before any target exists. A project that builds the
# engine as a subproject includes it right after its own project(), so all of it holds for its own targets too
# (games/README.md, "Shipping a game"); the engine's include is then a no-op.
include_guard(GLOBAL)

# Clang with its GNU-style driver is the only compiler (docs/adr/0021-clang-is-the-compiler.md): the flags below and
# aegis_add_game's are written for its command line, which cl and clang-cl don't take.
if(NOT CMAKE_CXX_COMPILER_LOADED)
    message(
        FATAL_ERROR
        "AegisBuildTypes.cmake needs the C++ compiler: include it after a project() that enables CXX"
    )
elseif(
    NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
    OR NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU"
)
    message(
        FATAL_ERROR
        "The C++ compiler is ${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER}), but aegis builds only with Clang's "
        "clang++ driver: use a *-clang-* preset or set CMAKE_CXX_COMPILER=clang++"
    )
endif()

set(AEGIS_BUILD_TYPES Debug Development Release Shipping)

get_property(AEGIS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(AEGIS_MULTI_CONFIG)
    set(CMAKE_CONFIGURATION_TYPES Debug Development Release CACHE STRING "Build types" FORCE)
else()
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
    endif()
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS ${AEGIS_BUILD_TYPES})
    if(NOT CMAKE_BUILD_TYPE IN_LIST AEGIS_BUILD_TYPES)
        message(
            FATAL_ERROR
            "CMAKE_BUILD_TYPE is '${CMAKE_BUILD_TYPE}'; use one of: ${AEGIS_BUILD_TYPES}"
        )
    endif()
endif()

# Development compile flags. Debug info comes from CMAKE_MSVC_DEBUG_INFORMATION_FORMAT on Windows,
# from -g elsewhere.
foreach(lang C CXX)
    if(WIN32)
        set(CMAKE_${lang}_FLAGS_DEVELOPMENT "-O1")
    else()
        set(CMAKE_${lang}_FLAGS_DEVELOPMENT "-O1 -g")
    endif()
endforeach()

# Link like Debug.
foreach(kind EXE SHARED MODULE STATIC)
    set(CMAKE_${kind}_LINKER_FLAGS_DEVELOPMENT "${CMAKE_${kind}_LINKER_FLAGS_DEBUG}")
endforeach()

# Development keeps Debug's runtime (_DEBUG, msvcrtd) and debug info, in the one format Clang's
# GNU-style driver supports (Embedded). CMake's defaults name only Debug and RelWithDebInfo. Shipping
# links the runtime statically (libcmt), so a shipped game needs no Visual C++ Redistributable
# (_aegis_ship_game checks its imports); every library is built from source with these flags.
set(CMAKE_MSVC_RUNTIME_LIBRARY
    "MultiThreaded$<$<CONFIG:Debug,Development>:Debug>$<$<NOT:$<CONFIG:Shipping>>:DLL>"
)
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Development,Shipping>:Embedded>")

# Imported targets with per-config files: Development links their Debug ones, matching the runtime.
set(CMAKE_MAP_IMPORTED_CONFIG_DEVELOPMENT Debug Release)

# Shipping compiles and links as Release does, but for the runtime above and full debug info in every target (the
# shipped game links the engine's libraries, whose frames a crash resolves too); AEGIS_SHIPPING tells the code it
# ships. Only the shipped game keeps its symbols, in a file beside it (_aegis_ship_game): on Windows nothing else
# writes a PDB (Clang's driver links with /DEBUG whenever it compiles with -g), on Linux the rest keep theirs inside.
foreach(lang C CXX)
    set(CMAKE_${lang}_FLAGS_SHIPPING "${CMAKE_${lang}_FLAGS_RELEASE}")
    if(NOT WIN32)
        string(APPEND CMAKE_${lang}_FLAGS_SHIPPING " -g")
    endif()
endforeach()
foreach(kind EXE SHARED MODULE STATIC)
    set(CMAKE_${kind}_LINKER_FLAGS_SHIPPING "${CMAKE_${kind}_LINKER_FLAGS_RELEASE}")
endforeach()
if(WIN32)
    foreach(kind EXE SHARED MODULE)
        string(APPEND CMAKE_${kind}_LINKER_FLAGS_SHIPPING " -Wl,/DEBUG:NONE")
    endforeach()
endif()
set(CMAKE_MAP_IMPORTED_CONFIG_SHIPPING Release)
add_compile_definitions($<$<CONFIG:Shipping>:AEGIS_SHIPPING>)

# AEGIS_SANITIZE: AddressSanitizer and UndefinedBehaviorSanitizer in every target, external/ and `import std` included:
# Clang refuses a module built with other sanitizers than its importer. A report ends the run (tests/README.md).
option(AEGIS_SANITIZE "Build with the address and undefined behaviour sanitizers (Linux only)" OFF)
if(AEGIS_SANITIZE)
    if(WIN32)
        message(
            FATAL_ERROR
            "AEGIS_SANITIZE is Linux only: AddressSanitizer on Windows doesn't support the debug C++ runtime that "
            "Debug builds use. Use the linux-clang-asan preset on Linux"
        )
    endif()
    set(aegis_sanitize_options
        -fsanitize=address,undefined
        -fno-sanitize-recover=all
        -fno-omit-frame-pointer
    )
    add_compile_options(
        ${aegis_sanitize_options}
        "-fsanitize-ignorelist=${CMAKE_CURRENT_LIST_DIR}/../tests/sanitizers/ignorelist.txt"
    )
    add_link_options(${aegis_sanitize_options})
    unset(aegis_sanitize_options)
endif()

# UTF-8 is the code page of every Windows executable, through a manifest the linker embeds. Without it
# std::filesystem::path::string() gives text in the system's ANSI code page and throws for a character it lacks, and
# std::getenv and main's arguments lose such characters. Windows before 10 1903 ignores the manifest.
# aegis_add_game reads the property, for a project that adds the engine without this include.
if(WIN32)
    set(aegis_utf8_link_options
        "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:LINKER:/MANIFESTINPUT:${CMAKE_CURRENT_LIST_DIR}/AegisUtf8.manifest>"
    )
    set_property(GLOBAL PROPERTY AEGIS_UTF8_LINK_OPTIONS "${aegis_utf8_link_options}")
    add_link_options("${aegis_utf8_link_options}")
    unset(aegis_utf8_link_options)
endif()
