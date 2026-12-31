# Games on the engine's launcher (docs/adr/0007-engine-hosts-the-game.md).
#
#   aegis_add_game(<Name>
#       SOURCES <a.cpp> ...     # the game's code; one file uses AEGIS_GAME_MODULE (aegis/launch/game_module.h)
#       PROJECT <dir>           # the game's project folder, its data
#       [SCENES <path> ...]     # scene files of the project to run as device tests (--scene)
#       [EDITOR_SELECT <name>]  # an entity of the first scene the editor test selects (--editor-select)
#       [EDITOR_UI <scene> <document> ...] # UI documents the editor edits in UI mode on that scene's canvases
#       [EDITOR_SKELETON <scene> <asset id>] # a skeleton the editor opens in its asset editor on that scene
#       [EDITOR_ASSETS <scene> <asset> ...]) # assets the editor opens in their asset editors on that scene: each a path, or
#                               # <name>=<asset ID> for a part of a file
#
# Creates
# - <Name>-module: the game's sources, compiled once. An OBJECT library, because a static one would let the
#   linker drop object files nothing references, such as the one with AEGIS_GAME_MODULE.
# - <Name>: the runtime executable, the launcher (aegis/launch/main.cpp, the only main()) plus the game.
#   It doesn't link aegis-editor.
# - <Name>-Editor: the same with the editor's shell (editor::EditorShell) installed.
# - <Name>-Cook: the launcher that writes the game's pak and exits (`<Name>-Cook <pak>`, docs/asset-system.md, "Import
#   cache and cooking"). It links the importers but not aegis-editor, and is a console executable in every build.
# On Windows <Name> and <Name>-Editor also carry the project's metadata (project.aegis, aegis.project_file): its 'icon'
# as the executable's icon, converted at build time by aegis-make-icon (tools/make_icon), and its 'name' and 'version' as the file's version
# resource where 'version' is "a.b.c" or "a.b.c.d". Configure reads project.aegis and runs again when it changes.
# All three look up the project as paths::locate does: --project, then project/ next to the executable, then PROJECT
# (compiled in as AEGIS_GAME_PROJECT_DIR, except into a Shipping <Name>). The shaders and the engine content are
# looked up the same way (paths::shaders, paths::content). Nothing is copied: a development build has nothing
# next to its executables and uses the build and source trees, so it never sees stale data; laying out a
# copied game is the install's job (Shipping only, below).
# In a Shipping build (cmake/AegisBuildTypes.cmake) <Name> is the game as it ships: it runs on <Name>.pak beside it,
# which the target <Name>-pak brings up to date before every build of <Name>, links no importer, has no
# AEGIS_GAME_PROJECT_DIR and opens no console on Windows; the configure fails if it links a decoder. <Name>-pak runs
# <Name>-Cook only when what the cook depends on changed: the game's code, project.aegis, or a file or folder of the
# project's content or the engine content, added and deleted ones included. To cook regardless, run `<Name>-Cook <pak>`.
# The pak goes to the folder <Name> builds into when aegis_add_game returns: a RUNTIME_OUTPUT_DIRECTORY set on <Name>
# later moves the executable but not the pak, so set CMAKE_RUNTIME_OUTPUT_DIRECTORY before the call instead. Its shaders come
# from shaders/ beside it or AEGIS_SHADER_DIR. <Name>-Cook and <Name>-Editor still link the importers and find the
# project, but like every Shipping target they have no configured engine content: a run by hand names it, <Name>-Cook's
# with --content and <Name>-Editor's with AEGIS_CONTENT_DIR. Building <Name> builds no editor source.
# `cmake --install` of a Shipping build gives <prefix>/<Name>/, a folder that runs as it is: <Name>,
# its runtime DLLs, <Name>.pak and the engine's compiled shaders in shaders/; `--component <Name>` installs that game
# alone. Nothing else installs, and installing any other build type installs nothing and says so, with or without
# --component. With tests on, <Name> renders headless as a `device` test: once per scene of SCENES
# (game-<name>-<scene file stem>), else once with its startup scene. Outside Shipping it also renders as it ships:
# game-<name>-cook cooks <build>/paks/<Name>.pak and game-<name>-pak runs <Name> --pak on it (with SCENES, both `slow`).
# <Name>-Editor runs headless too (game-<name>-editor, -editor-default, -editor-play, -editor-play-stop, -editor-full and
# -editor-folded, and with SCENES -editor-stats and -editor-statistics, -editor-profiler and -editor-renderer, each pinning
# that debug panel, and -editor-inspect, previewing "Main/Normal" in the Renderer panel; with SCENES -editor-default, -play, -play-stop, -full and -folded also carry the label `slow`),
# and once per document of EDITOR_UI (game-<name>-editor-ui-<document file stem>: --scene <scene> --editor-edit-ui
# <document>, which fails unless a canvas of the scene shows the document and UI mode lays it out), and with
# EDITOR_SKELETON once more (game-<name>-editor-skeleton: --scene <scene> --editor-edit-skeleton <asset id>, which fails
# unless its asset editor shows the skeleton with its joints), and once per asset of EDITOR_ASSETS
# (game-<name>-editor-asset-<file stem, or the name given>: --scene <scene> --editor-edit-asset <path or asset ID>, which
# fails unless the asset's editor shows it). A missing asset only logs a warning and renders a fallback, so that warning fails the test too.
# The game's smoke test (game-<name>, or with SCENES game-<name>-<first scene>) and game-<name>-editor-default save
# their last frame to <build>/screenshots/<test>.png; in a Debug build each has a golden test, <test>-golden, when the
# engine has its reference image (tests/device/golden/game-<name>.png, game-<name>-editor.png; tests/README.md,
# "Reference images").
# Writes <build>/<name>-resources/<name>.rc from the project file of 'project' (see aegis_add_game) and sets 'out_rc' to
# it, or to nothing when the file names neither an icon nor an "a.b.c[.d]" version. With an icon it also adds
# <name>-icon, the target that builds the .ico the .rc names.
function(_aegis_game_resources name project out_rc)
    set(${out_rc} "" PARENT_SCOPE)
    set(project_file "${project}/project.aegis")
    if(NOT EXISTS "${project_file}")
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${project_file}")
    file(READ "${project_file}" text)
    # string(JSON) reads comments as the project file allows them. A malformed file fails when the game starts, with
    # the engine's message.
    string(JSON kind ERROR_VARIABLE error TYPE "${text}")
    if(error OR NOT kind STREQUAL "OBJECT")
        message(
            WARNING
            "aegis_add_game(${name}): ${project_file} is no JSON object, so the executables get no icon"
        )
        return()
    endif()
    foreach(key IN ITEMS name version icon)
        string(JSON project_${key} ERROR_VARIABLE error GET "${text}" ${key})
        if(error)
            set(project_${key} "")
        endif()
    endforeach()

    set(dir "${CMAKE_CURRENT_BINARY_DIR}/${name}-resources")
    set(content "#pragma code_page(65001)\n")
    set(resources FALSE)
    if(project_icon)
        set(image "${project}/content/${project_icon}")
        if(EXISTS "${image}")
            set(ico "${dir}/${name}.ico")
            add_custom_command(
                OUTPUT "${ico}"
                COMMAND aegis-make-icon "${image}" "${ico}"
                DEPENDS aegis-make-icon "${image}"
                COMMENT "Building ${name}.ico from ${project_icon}"
                VERBATIM
            )
            add_custom_target(${name}-icon DEPENDS "${ico}")
            string(APPEND content "1 ICON \"${ico}\"\n")
            set(resources TRUE)
        else()
            message(
                WARNING
                "aegis_add_game(${name}): the icon '${project_icon}' of ${project_file} is not in ${project}/content"
            )
        endif()
    endif()

    if(project_version MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)(\\.([0-9]+))?$")
        set(parts ${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3} 0)
        if(CMAKE_MATCH_5)
            set(parts ${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3} ${CMAKE_MATCH_5})
        endif()
        set(fits TRUE)
        foreach(part IN LISTS parts)
            if(part GREATER 65535)
                set(fits FALSE)
            endif()
        endforeach()
        if(fits)
            list(JOIN parts "," numbers)
            # A quote in a resource string is doubled
            string(REPLACE "\"" "\"\"" quoted_version "${project_version}")
            string(REPLACE "\"" "\"\"" quoted_name "${project_name}")
            string(
                APPEND content
                "1 VERSIONINFO\n"
                "FILEVERSION ${numbers}\n"
                "PRODUCTVERSION ${numbers}\n"
                "FILEOS 0x40004\n"
                "FILETYPE 0x1\n"
                "BEGIN\n"
                "  BLOCK \"StringFileInfo\"\n"
                "  BEGIN\n"
                "    BLOCK \"040904b0\"\n"
                "    BEGIN\n"
                "      VALUE \"FileVersion\", \"${quoted_version}\"\n"
                "      VALUE \"ProductVersion\", \"${quoted_version}\"\n"
            )
            if(project_name)
                string(
                    APPEND content
                    "      VALUE \"FileDescription\", \"${quoted_name}\"\n"
                    "      VALUE \"ProductName\", \"${quoted_name}\"\n"
                )
            endif()
            string(
                APPEND content
                "    END\n"
                "  END\n"
                "  BLOCK \"VarFileInfo\"\n"
                "  BEGIN\n"
                "    VALUE \"Translation\", 0x409, 1200\n"
                "  END\n"
                "END\n"
            )
            set(resources TRUE)
        endif()
    endif()

    if(NOT resources)
        return()
    endif()
    # Through a copy that changes only with the text, so an unchanged project file rebuilds nothing
    file(WRITE "${dir}/${name}.rc.in" "${content}")
    configure_file("${dir}/${name}.rc.in" "${dir}/${name}.rc" COPYONLY)
    if(TARGET ${name}-icon)
        set_source_files_properties("${dir}/${name}.rc" PROPERTIES OBJECT_DEPENDS "${ico}")
    endif()
    set(${out_rc} "${dir}/${name}.rc" PARENT_SCOPE)
endfunction()

# Sets 'out' to the path of the Shipping game <name>'s pak, beside its executable. A plain path, where
# $<TARGET_FILE_DIR:<name>> would do, because add_custom_command(OUTPUT) takes no target's generator expression.
function(_aegis_pak_path name out)
    set(folder "")
    # What $<TARGET_FILE_DIR> reads, in its order; CMAKE_RUNTIME_OUTPUT_DIRECTORY[_SHIPPING] sets them on a new target
    foreach(property IN ITEMS RUNTIME_OUTPUT_DIRECTORY_SHIPPING RUNTIME_OUTPUT_DIRECTORY)
        get_target_property(value ${name} ${property})
        if(value)
            set(folder "${value}")
            break()
        endif()
    endforeach()
    cmake_path(ABSOLUTE_PATH folder BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE)
    cmake_path(APPEND folder "${name}.pak" OUTPUT_VARIABLE pak)
    set(${out} "${pak}" PARENT_SCOPE)
endfunction()

# The Shipping build of the runtime flavor <name> of the game with the project folder 'project': it runs on <name>.pak
# beside it, which the target <name>-pak writes with <name>-Cook when it is out of date. It links no importer and
# opens no console on Windows; the configure fails if anything pulls a decoder into it.
function(_aegis_ship_game name project)
    # <name>-Cook finds the game's project through AEGIS_GAME_PROJECT_DIR; a Shipping aegis.paths has no configured
    # engine content, so the cook names it.
    cmake_path(SET engine_content NORMALIZE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../content")
    _aegis_pak_path(${name} pak)
    # The cook lists what it depends on in <pak>.d. A listing made on every build adds the changes Ninja doesn't see in
    # those paths' write times (AegisListFiles.cmake says which). The cook leaves an unchanged pak's write time alone,
    # which is no reason to cook again: Ninja compares its inputs with the last cook's start (CMake sets `restat`).
    set(listing "${CMAKE_CURRENT_BINARY_DIR}/${name}-content.txt")
    add_custom_target(
        ${name}-content
        COMMAND
            ${CMAKE_COMMAND} "-DAEGIS_LISTING=${listing}" -P
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/AegisListFiles.cmake" -- "${project}/project.aegis"
            "${project}/content" "${engine_content}"
        BYPRODUCTS "${listing}"
        COMMENT "Listing the content of ${name}"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${pak}"
        COMMAND ${name}-Cook "${pak}" --content "${engine_content}"
        DEPENDS ${name}-Cook "${listing}"
        DEPFILE "${pak}.d"
        COMMENT "Cooking ${name}.pak"
        VERBATIM
    )
    add_custom_target(${name}-pak DEPENDS "${pak}")
    add_dependencies(${name}-pak ${name}-content)
    add_dependencies(${name} ${name}-pak)

    # GUI subsystem, with main() still the entry point
    if(WIN32)
        set_target_properties(${name} PROPERTIES WIN32_EXECUTABLE ON)
        target_link_options(${name} PRIVATE -Wl,/ENTRY:mainCRTStartup)
    endif()

    # aegis/assets/import/CMakeLists.txt names the decoders; it is configured before any game
    get_property(decoders GLOBAL PROPERTY AEGIS_DECODER_LIBRARIES)
    if(NOT decoders)
        message(
            FATAL_ERROR
            "aegis_add_game(${name}): no AEGIS_DECODER_LIBRARIES to keep out of the Shipping game"
        )
    endif()
    aegis_forbid_links(${name} FORBID aegis-assets-import ${decoders})

    # The installed folder runs on a machine with a Vulkan driver (and, on Linux, the libraries games/README.md names): the
    # game links the C++ runtime statically (AegisBuildTypes.cmake sets Windows's, Linux's is here), and the build fails
    # when it imports one.
    set(forbidden_imports "")
    if(WIN32)
        set(forbidden_imports "MSVCP*" "VCRUNTIME*" "ucrtbase*" "api-ms-win-crt-*")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # glibc stays dynamic: the game needs the build machine's or a newer one (games/README.md)
        target_link_options(${name} PRIVATE -static-libstdc++ -static-libgcc)
        set(forbidden_imports "libstdc++.so*" "libgcc_s.so*")
    endif()
    _aegis_split_symbols(${name})

    if(forbidden_imports)
        _aegis_find_objdump(objdump)
        add_custom_command(
            TARGET ${name}
            POST_BUILD
            COMMAND
                ${CMAKE_COMMAND} "-DAEGIS_OBJDUMP=${objdump}"
                "-DAEGIS_BINARY=$<TARGET_FILE:${name}>" -P
                "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/AegisCheckImports.cmake" -- ${forbidden_imports}
            COMMENT "Checking that ${name} imports no C++ runtime"
            VERBATIM
        )
    endif()
endfunction()

# The Shipping game <name> keeps the full debug info AegisBuildTypes.cmake compiles in, but in a file beside it in the
# build tree that the install leaves out (games/README.md, "Shipping a game"): <name>.pdb on Windows, <name>.debug on
# Linux, which the stripped <name> names in its .gnu_debuglink.
function(_aegis_split_symbols name)
    if(WIN32)
        # /DEBUG turns off lld-link's default /OPT:REF and /OPT:ICF, which Release links with
        target_link_options(${name} PRIVATE -Wl,/DEBUG:FULL -Wl,/OPT:REF -Wl,/OPT:ICF)
    else()
        if(NOT CMAKE_OBJCOPY)
            message(
                FATAL_ERROR
                "aegis_add_game(${name}): a Shipping game splits off its symbols with CMAKE_OBJCOPY"
            )
        endif()
        set(binary "$<TARGET_FILE:${name}>")
        set(symbols "$<TARGET_FILE:${name}>.debug")
        add_custom_command(
            TARGET ${name}
            POST_BUILD
            COMMAND ${CMAKE_OBJCOPY} --only-keep-debug "${binary}" "${symbols}"
            COMMAND ${CMAKE_OBJCOPY} --strip-debug "--add-gnu-debuglink=${symbols}" "${binary}"
            COMMENT "Moving ${name}'s symbols to ${name}.debug"
            VERBATIM
        )
    endif()
endfunction()

# The tool that lists a binary's imports (AegisCheckImports.cmake): llvm-objdump beside the C++ compiler, else
# CMAKE_OBJDUMP (GNU objdump prints the same `-p`).
function(_aegis_find_objdump out)
    file(REAL_PATH "${CMAKE_CXX_COMPILER}" compiler)
    cmake_path(GET compiler PARENT_PATH compiler_dir)
    find_program(
        AEGIS_LLVM_OBJDUMP
        llvm-objdump
        HINTS "${compiler_dir}"
        NO_DEFAULT_PATH
        DOC "llvm-objdump beside the C++ compiler, for the Shipping games' import check"
    )
    if(AEGIS_LLVM_OBJDUMP)
        set(${out} "${AEGIS_LLVM_OBJDUMP}" PARENT_SCOPE)
    elseif(CMAKE_OBJDUMP)
        set(${out} "${CMAKE_OBJDUMP}" PARENT_SCOPE)
    else()
        message(
            FATAL_ERROR
            "A Shipping game checks its imports with llvm-objdump, found neither in ${compiler_dir} nor as CMAKE_OBJDUMP"
        )
    endif()
endfunction()

# The install of the Shipping game <name>: <prefix>/<name>/ holds what it reads, <name> with its runtime DLLs, <name>.pak
# and the engine's compiled shaders in shaders/ (paths::shaders() falls back to that folder beside the executable),
# surface layouts (surfaces/*.layout.json) included. The layout stubs' SPIR-V is a by-product nothing loads. All three
# rules are in the component <name>, so `cmake --install <build> --component <name>` lays out that folder alone; each
# component has its own copy of the shaders. No rule is OPTIONAL: a plain install with a game left unbuilt fails rather
# than leaving its folder half laid out.
function(_aegis_install_game name)
    if(NOT TARGET compile_shaders)
        message(
            FATAL_ERROR
            "aegis_add_game(${name}): a Shipping game installs the engine's shaders, so COMPILE_SHADERS must be ON"
        )
    endif()
    get_target_property(shaders compile_shaders AEGIS_SHADER_OUTPUT_DIR)
    _aegis_pak_path(${name} pak)
    install(TARGETS ${name} RUNTIME DESTINATION ${name} COMPONENT ${name})
    install(FILES $<TARGET_RUNTIME_DLLS:${name}> "${pak}" DESTINATION ${name} COMPONENT ${name})
    install(
        DIRECTORY "${shaders}/"
        DESTINATION ${name}/shaders
        COMPONENT ${name}
        FILES_MATCHING
        PATTERN "*.spv"
        PATTERN "*.layout.json"
        PATTERN "*.layout.spv" EXCLUDE
        PATTERN "CMakeFiles" EXCLUDE
    )
endfunction()

function(aegis_add_game name)
    cmake_parse_arguments(
        G
        ""
        "PROJECT;EDITOR_SELECT"
        "SOURCES;SCENES;EDITOR_UI;EDITOR_SKELETON;EDITOR_ASSETS"
        ${ARGN}
    )
    if(NOT G_SOURCES OR NOT G_PROJECT)
        message(FATAL_ERROR "aegis_add_game(${name}) needs SOURCES and PROJECT")
    endif()
    list(LENGTH G_EDITOR_UI editor_ui_count)
    if(editor_ui_count EQUAL 1)
        message(FATAL_ERROR "aegis_add_game(${name}): EDITOR_UI needs a scene, then UI documents")
    endif()
    list(LENGTH G_EDITOR_SKELETON editor_skeleton_count)
    if(G_EDITOR_SKELETON AND NOT editor_skeleton_count EQUAL 2)
        message(
            FATAL_ERROR
            "aegis_add_game(${name}): EDITOR_SKELETON needs a scene, then a skeleton's asset ID"
        )
    endif()
    list(LENGTH G_EDITOR_ASSETS editor_assets_count)
    if(editor_assets_count EQUAL 1)
        message(
            FATAL_ERROR
            "aegis_add_game(${name}): EDITOR_ASSETS needs a scene, then asset paths or <name>=<asset ID>"
        )
    endif()
    cmake_path(ABSOLUTE_PATH G_PROJECT BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
    # Relative to this file, so a project that add_subdirectory()s the engine can call it too.
    cmake_path(SET launcher NORMALIZE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../aegis/launch/main.cpp")

    add_library(${name}-module OBJECT ${G_SOURCES})
    target_link_libraries(${name}-module PUBLIC Aegis::Engine)

    foreach(target IN ITEMS ${name} ${name}-Editor ${name}-Cook)
        add_executable(${target} "${launcher}")
        target_link_libraries(${target} PRIVATE ${name}-module Aegis::Engine)
    endforeach()
    # The engine sets these in its own folders only; a project that add_subdirectory()s the engine calls this from its
    # own. The two warnings are the std module's own (the root CMakeLists.txt says why).
    get_property(utf8_options GLOBAL PROPERTY AEGIS_UTF8_LINK_OPTIONS)
    foreach(target IN ITEMS ${name}-module ${name} ${name}-Editor ${name}-Cook)
        target_compile_definitions(${target} PRIVATE $<$<CONFIG:Shipping>:AEGIS_SHIPPING>)
        target_link_options(${target} PRIVATE ${utf8_options})
        set_target_properties(${target} PROPERTIES CXX_SCAN_FOR_MODULES ON)
        target_compile_options(
            ${target}
            PRIVATE
                "$<$<COMPILE_LANGUAGE:CXX>:-Wno-reserved-module-identifier;-Wno-include-angled-in-module-purview>"
        )
    endforeach()
    # The launcher passes the importers to the development store, which a shipped game doesn't open
    set(developed ${name}-Editor ${name}-Cook)
    if(CMAKE_BUILD_TYPE STREQUAL "Shipping")
        _aegis_ship_game(${name} "${G_PROJECT}")
        _aegis_install_game(${name})
    else()
        list(APPEND developed ${name})
        # Said once, however many games
        get_property(said GLOBAL PROPERTY _AEGIS_INSTALL_SAID)
        if(NOT said)
            set_property(GLOBAL PROPERTY _AEGIS_INSTALL_SAID TRUE)
            install(
                CODE
                    "message(STATUS \"No game installed: only a Shipping build installs its games (the *-shipping presets)\")"
                ALL_COMPONENTS
            )
        endif()
    endif()
    foreach(target IN LISTS developed)
        target_link_libraries(${target} PRIVATE aegis-assets-import)
        target_compile_definitions(${target} PRIVATE AEGIS_GAME_PROJECT_DIR="${G_PROJECT}")
    endforeach()
    target_link_libraries(${name}-Editor PRIVATE aegis-editor)
    target_compile_definitions(${name}-Editor PRIVATE AEGIS_LAUNCH_EDITOR)
    target_compile_definitions(${name}-Cook PRIVATE AEGIS_LAUNCH_COOK)

    if(WIN32)
        _aegis_game_resources(${name} "${G_PROJECT}" rc)
        if(rc)
            foreach(target IN ITEMS ${name} ${name}-Editor)
                target_sources(${target} PRIVATE "${rc}")
                if(TARGET ${name}-icon)
                    add_dependencies(${target} ${name}-icon)
                endif()
            endforeach()
        endif()
    endif()

    # Each test renders headless for a fixed number of frames; the exit code fails on a startup error, a render
    # error, a validation error or an asset that failed to load. The `gpu` lock keeps device runs from
    # overlapping. They render at 640x360, not the 1920x1080 default: a smoke test gains nothing from the
    # pixels, and on lavapipe (CI) the run time grows with them. They load compiled shaders, so they exist only when those are built.
    if(AEGIS_BUILD_TESTS AND TARGET compile_shaders)
        string(TOLOWER ${name} lowered)
        set(screenshots "${PROJECT_BINARY_DIR}/screenshots")
        file(MAKE_DIRECTORY "${screenshots}")
        set(args
            --headless
            --frames
            120
            --width
            640
            --height
            360
        )
        # The smoke test, the one the game's reference image is compared with, keeps its last frame
        if(G_SCENES)
            list(GET G_SCENES 0 first)
            cmake_path(GET first STEM stem)
            string(TOLOWER "game-${lowered}-${stem}" smoke_test)
            foreach(scene IN LISTS G_SCENES)
                cmake_path(GET scene STEM stem)
                string(TOLOWER "game-${lowered}-${stem}" test)
                set(test_args ${args} --scene ${scene})
                if(test STREQUAL smoke_test)
                    list(APPEND test_args --screenshot "${screenshots}/${test}.png")
                endif()
                add_test(NAME ${test} COMMAND ${name} ${test_args})
                set_tests_properties(
                    ${test}
                    PROPERTIES
                        LABELS "device;game"
                        RESOURCE_LOCK gpu
                        TIMEOUT 300
                        FAIL_REGULAR_EXPRESSION "Failed to load"
                )
            endforeach()
        else()
            set(smoke_test game-${lowered})
            add_test(
                NAME ${smoke_test}
                COMMAND ${name} ${args} --screenshot "${screenshots}/${smoke_test}.png"
            )
            set_tests_properties(
                ${smoke_test}
                PROPERTIES
                    LABELS "device;game;smoke"
                    RESOURCE_LOCK gpu
                    TIMEOUT 300
                    FAIL_REGULAR_EXPRESSION "Failed to load"
            )
        endif()

        # The game as it ships, but with asserts and validation on: game-<name>-cook cooks <build>/paks/<Name>.pak, the
        # fixture game-<name>-pak needs, which renders the game from it (--pak; with SCENES, the first scene). Not in a
        # Shipping build, whose <Name> runs on the pak beside it and takes no --pak. A game with SCENES cooks every one
        # of them (Examples, every sample), so its pair is `slow`, out of CI's lavapipe games shard.
        if(NOT CMAKE_BUILD_TYPE STREQUAL "Shipping")
            set(pak "${PROJECT_BINARY_DIR}/paks/${name}.pak")
            file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/paks")
            set(cook_test game-${lowered}-cook)
            set(pak_test game-${lowered}-pak)
            set(pak_args ${args} --pak "${pak}")
            set(pak_labels "device;game")
            if(G_SCENES)
                list(APPEND pak_args --scene ${first})
                list(APPEND pak_labels slow)
            endif()
            add_test(NAME ${cook_test} COMMAND ${name}-Cook "${pak}")
            add_test(NAME ${pak_test} COMMAND ${name} ${pak_args})
            set_tests_properties(
                ${cook_test}
                ${pak_test}
                PROPERTIES
                    LABELS "${pak_labels}"
                    RESOURCE_LOCK gpu
                    TIMEOUT 300
                    FAIL_REGULAR_EXPRESSION "Failed to load"
            )
            set_tests_properties(${cook_test} PROPERTIES FIXTURES_SETUP ${pak_test}-file)
            set_tests_properties(${pak_test} PROPERTIES FIXTURES_REQUIRED ${pak_test}-file)
        endif()

        # The editor flavor runs 60 frames of its UI over the viewport and keeps the screenshot,
        # <build>/screenshots/<test>.png, for a reviewer to look at: once with every panel open and EDITOR_SELECT's
        # entity selected (its Inspector and gizmo), once with the panels a fresh editor opens (no layout file in a
        # headless run), which is what a user sees first, once in play mode, once playing and stopping again from full
        # viewport's bar (inside the viewport's draw, where the editor session asserts that no world is swapped), once in full
        # viewport and once with the right column folded into the side rail and the Inspector of EDITOR_SELECT's entity
        # in its flyout. The first scene stands for the project. Each checks that the frame graph is built once, before the
        # first frame (--editor-check-graph): the first frame asks for the viewport's view onStartup named.
        set(editor_args
            --headless
            --frames
            60
            --width
            1280
            --height
            720
        )
        if(G_SCENES)
            list(APPEND editor_args --scene ${first})
        endif()
        # A game with SCENES loads its first scene under the editor, which is slow on a software driver: each of these
        # takes ~50 s on lavapipe, against ~10 s without a scene. They run the same editor state as the twins of a
        # game without SCENES (Template), so they get the label `slow` and CI's lavapipe games shard skips them
        # (-LE slow); a local ctest runs them all. The all-panels and -stats runs stay: they select an entity and need the scene.
        # Without SCENES, the game and its editor's -default run are in the smoke set CI runs on a PR (label `smoke`).
        set(scene_duplicate_variants
            "-default"
            "-play"
            "-play-stop"
            "-full"
            "-folded"
        )
        foreach(
            variant
            IN
            ITEMS "" "-default" "-play" "-play-stop" "-full" "-folded"
        )
            set(editor_test game-${lowered}-editor${variant})
            set(variant_args ${editor_args} --editor-check-graph)
            if(NOT variant)
                list(APPEND variant_args --editor-panels all)
                if(G_EDITOR_SELECT)
                    list(APPEND variant_args --editor-select "${G_EDITOR_SELECT}")
                endif()
            elseif(variant STREQUAL "-default")
                # The game's editor reference image: the status bar's frame rate and times change every run
                list(APPEND variant_args --editor-no-timings)
            elseif(variant STREQUAL "-play")
                list(APPEND variant_args --editor-play)
            elseif(variant STREQUAL "-play-stop")
                list(APPEND variant_args --editor-full-viewport --editor-play --editor-stop 10)
            elseif(variant STREQUAL "-full")
                list(APPEND variant_args --editor-full-viewport)
            elseif(variant STREQUAL "-folded")
                list(APPEND variant_args --editor-fold)
                if(G_EDITOR_SELECT)
                    list(APPEND variant_args --editor-select "${G_EDITOR_SELECT}")
                endif()
            endif()
            add_test(
                NAME ${editor_test}
                COMMAND
                    ${name}-Editor ${variant_args} --screenshot "${screenshots}/${editor_test}.png"
            )
            set(editor_labels "device;game;editor")
            if(G_SCENES AND variant IN_LIST scene_duplicate_variants)
                list(APPEND editor_labels slow)
            elseif(variant STREQUAL "-default")
                list(APPEND editor_labels smoke)
            endif()
            set_tests_properties(
                ${editor_test}
                PROPERTIES
                    LABELS "${editor_labels}"
                    RESOURCE_LOCK gpu
                    TIMEOUT 300
                    FAIL_REGULAR_EXPRESSION
                        "Failed to load;play never stopped;Editor graph check failed"
            )
        endforeach()
        # The reference images (aegis_add_golden_test, Debug only): aegis-test compares the screenshot the run saved, which
        # the fixture runs first, so `ctest -L golden` runs both. Not labelled `game`, so CI's lavapipe games shard
        # (-L game) leaves them out.
        if(COMMAND aegis_add_golden_test)
            cmake_path(
                SET golden
                NORMALIZE
                "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/device/golden"
            )
            set(run_tests ${smoke_test} game-${lowered}-editor-default)
            set(references game-${lowered}.png game-${lowered}-editor.png)
            # A reference added or deleted later adds or drops its test at the next build, which configures again
            list(TRANSFORM references PREPEND "${golden}/" OUTPUT_VARIABLE reference_paths)
            file(GLOB present CONFIGURE_DEPENDS ${reference_paths})
            foreach(run_test reference IN ZIP_LISTS run_tests references)
                if(NOT "${golden}/${reference}" IN_LIST present)
                    continue()
                endif()
                aegis_add_golden_test(
                    ${run_test}-golden
                    REFERENCE ${reference}
                    ARGS --image "${screenshots}/${run_test}.png"
                )
                if(TEST ${run_test}-golden)
                    set_tests_properties(
                        ${run_test}
                        PROPERTIES FIXTURES_SETUP ${run_test}-screenshot
                    )
                    set_tests_properties(
                        ${run_test}-golden
                        PROPERTIES FIXTURES_REQUIRED ${run_test}-screenshot
                    )
                endif()
            endforeach()
        endif()

        # During play the editor's statistics must count the play world: the check adds an instance that draws nothing
        # to it (StatisticsCheck), so it needs a scene with a mesh. It logs a failure, also when it never ran.
        if(G_SCENES)
            set(stats_test game-${lowered}-editor-stats)
            add_test(
                NAME ${stats_test}
                COMMAND ${name}-Editor ${editor_args} --editor-play --editor-check-stats
            )
            set_tests_properties(
                ${stats_test}
                PROPERTIES
                    LABELS "device;game;editor"
                    RESOURCE_LOCK gpu
                    TIMEOUT 300
                    FAIL_REGULAR_EXPRESSION "Failed to load;Editor statistics check failed"
            )
            # The debug panels draw only in front of their dock node, so each run pins one of them (--editor-panels
            # <name>) and keeps the screenshot, <build>/screenshots/<test>.png. Not `slow`: CI's lavapipe games shard
            # runs them, the only device runs of their draw().
            foreach(panel IN ITEMS Statistics Profiler Renderer)
                string(TOLOWER "game-${lowered}-editor-${panel}" panel_test)
                add_test(
                    NAME ${panel_test}
                    COMMAND
                        ${name}-Editor ${editor_args} --editor-panels ${panel} --screenshot
                        "${screenshots}/${panel_test}.png"
                )
                set_tests_properties(
                    ${panel_test}
                    PROPERTIES
                        LABELS "device;game;editor"
                        RESOURCE_LOCK gpu
                        TIMEOUT 300
                        FAIL_REGULAR_EXPRESSION "Failed to load"
                )
            endforeach()
            # The Renderer panel's preview of a frame-graph texture (--editor-inspect pins the panel in front): the run
            # fails unless the preview showed it. Twice as tall, as the drawer at 720 shows little below the panel's
            # table (the later --height wins). Not `slow`, like the panel runs.
            set(inspect_test game-${lowered}-editor-inspect)
            add_test(
                NAME ${inspect_test}
                COMMAND
                    ${name}-Editor ${editor_args} --height 1440 --editor-inspect Main/Normal
                    --screenshot "${screenshots}/${inspect_test}.png"
            )
            set_tests_properties(
                ${inspect_test}
                PROPERTIES
                    LABELS "device;game;editor"
                    RESOURCE_LOCK gpu
                    TIMEOUT 300
                    FAIL_REGULAR_EXPRESSION "Failed to load;Editor inspect check failed"
            )
        endif()
        # UI mode on a canvas of the scene: each document opens in it on the first frame and stays in it, its outlines
        # and toolbar drawn over the viewport (the screenshot). Not `slow`: CI's lavapipe games shard runs them (a
        # scene-loading editor run takes ~50 s there).
        if(G_EDITOR_UI)
            list(POP_FRONT G_EDITOR_UI ui_scene)
            foreach(document IN LISTS G_EDITOR_UI)
                cmake_path(GET document STEM stem)
                string(TOLOWER "game-${lowered}-editor-ui-${stem}" ui_test)
                add_test(
                    NAME ${ui_test}
                    COMMAND
                        ${name}-Editor --headless --frames 60 --width 1280 --height 720 --scene
                        ${ui_scene} --editor-edit-ui ${document} --screenshot
                        "${PROJECT_BINARY_DIR}/screenshots/${ui_test}.png"
                )
                set_tests_properties(
                    ${ui_test}
                    PROPERTIES
                        LABELS "device;game;editor"
                        RESOURCE_LOCK gpu
                        TIMEOUT 300
                        FAIL_REGULAR_EXPRESSION "Failed to load;Editor UI check failed"
                )
            endforeach()
        endif()
        # A skeleton in its asset editor: it opens on the first frame, docked left of the viewport, and shows the
        # skeleton's sockets and joints once its model has loaded. Not `slow`, like the UI mode runs.
        if(G_EDITOR_SKELETON)
            list(GET G_EDITOR_SKELETON 0 skeleton_scene)
            list(GET G_EDITOR_SKELETON 1 skeleton_id)
            set(skeleton_test game-${lowered}-editor-skeleton)
            add_test(
                NAME ${skeleton_test}
                COMMAND
                    ${name}-Editor --headless --frames 60 --width 1280 --height 720 --scene
                    ${skeleton_scene} --editor-edit-skeleton ${skeleton_id} --screenshot
                    "${PROJECT_BINARY_DIR}/screenshots/${skeleton_test}.png"
            )
            set_tests_properties(
                ${skeleton_test}
                PROPERTIES
                    LABELS "device;game;editor"
                    RESOURCE_LOCK gpu
                    TIMEOUT 300
                    FAIL_REGULAR_EXPRESSION "Failed to load;Editor skeleton check failed"
            )
        endif()
        # Assets in their asset editors: each opens on the first frame, docked left of the viewport (the screenshot), which
        # must resize the viewport's view and build the frame graph again only for the view of the editor's preview. Not `slow`, like the UI mode runs.
        if(G_EDITOR_ASSETS)
            list(POP_FRONT G_EDITOR_ASSETS asset_scene)
            foreach(asset IN LISTS G_EDITOR_ASSETS)
                if(asset MATCHES "^([^=]+)=([0-9a-f]+)$")
                    set(stem ${CMAKE_MATCH_1})
                    set(asset ${CMAKE_MATCH_2})
                else()
                    cmake_path(GET asset STEM stem)
                endif()
                string(TOLOWER "game-${lowered}-editor-asset-${stem}" asset_test)
                add_test(
                    NAME ${asset_test}
                    COMMAND
                        ${name}-Editor --headless --frames 60 --width 1280 --height 720 --scene
                        ${asset_scene} --editor-edit-asset ${asset} --editor-check-graph
                        --screenshot "${PROJECT_BINARY_DIR}/screenshots/${asset_test}.png"
                )
                set_tests_properties(
                    ${asset_test}
                    PROPERTIES
                        LABELS "device;game;editor"
                        RESOURCE_LOCK gpu
                        TIMEOUT 300
                        FAIL_REGULAR_EXPRESSION
                            "Failed to load;Editor asset check failed;Editor graph check failed"
                )
            endforeach()
        endif()
    endif()
endfunction()
