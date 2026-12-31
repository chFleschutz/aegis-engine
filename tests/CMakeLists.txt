# Module scanning is enabled here because tests live outside the aegis/ scope that sets it.
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

# doctest entry point, compiled once and reused by every test executable.
add_library(aegis-test-main STATIC test_main.cpp)
target_link_libraries(aegis-test-main PUBLIC doctest::doctest)

# The engine content's Inter as the UI's default font (default_font.cpp), for the tests that measure text. An object
# library, so its initializer is linked even though nothing names it.
add_library(aegis-test-default-font OBJECT default_font.cpp)
target_link_libraries(aegis-test-default-font PUBLIC aegis-assets-data aegis-paths aegis-ui)

# Every unit test executable and nothing else: what the sanitizer build builds (README.md, "Sanitizers").
add_custom_target(aegis-unit-tests)

# aegis_add_test(<module> SOURCES <a.cpp> ... LIBS <lib> ...)
# Builds one executable per module, linking only that module's library, and registers it with CTest as one test
# of the same name, labelled with its module (`ctest -L <module>`). One test per executable, not per case: a
# process for each of the thousands of cases took most of the suite's time. `aegis-tests-<module> -tc="*<words>*"`
# runs single cases (tests/README.md). An executable that runs past AEGIS_UNIT_TEST_TIMEOUT seconds fails.
set(AEGIS_UNIT_TEST_TIMEOUT 120)
function(aegis_add_test module)
    cmake_parse_arguments(T "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(aegis-tests-${module} ${T_SOURCES})
    target_link_libraries(aegis-tests-${module} PRIVATE aegis-test-main ${T_LIBS})
    add_dependencies(aegis-unit-tests aegis-tests-${module})
    add_test(NAME aegis-tests-${module} COMMAND aegis-tests-${module})
    set_tests_properties(
        aegis-tests-${module}
        PROPERTIES LABELS ${module} TIMEOUT ${AEGIS_UNIT_TEST_TIMEOUT}
    )
endfunction()

add_subdirectory(animation)
add_subdirectory(asset_library)
add_subdirectory(assets)
add_subdirectory(audio)
add_subdirectory(core)
add_subdirectory(device) # aegis-test, the harness that checks a real device
add_subdirectory(editor)
add_subdirectory(engine)
add_subdirectory(math)
add_subdirectory(particles)
add_subdirectory(paths)
add_subdirectory(physics)
add_subdirectory(platform)
add_subdirectory(reflect)
add_subdirectory(render_bridge)
add_subdirectory(render_graph)
add_subdirectory(render_passes)
add_subdirectory(renderer)
add_subdirectory(rhi)
add_subdirectory(scripting)
add_subdirectory(serialize)
add_subdirectory(support) # aegis-test-support: what the tests of several modules share
add_subdirectory(ui)
add_subdirectory(ui_render)
add_subdirectory(world)

# aegis_add_device_test(<name> ARGS <aegis-test args> ... [REFERENCE <png>] [PATHS both] [LABELS <label> ...])
# Registers an aegis-test run that needs a GPU with a Vulkan driver (`ctest -LE device` skips it). It
# exits non-zero on any failed check or validation error. aegis-test returns 77 when the device lacks a
# feature the run needs, which CTest reports as skipped.
# PATHS both registers the run twice: <name> renders on the CPU-driven geometry path, and <name>-gpu-driven, with
# --gpu-driven and the label `mesh-shaders`, on the GPU-driven one.
# REFERENCE: the last frame must match tests/device/golden/<png> by the rule of --reference, one image for both paths.
# tools/update-golden.py updates the images. They come from windows-clang-debug on the dev GPU, so only a Debug build
# compares, and labels the test `golden`: a Development or Release build runs it without, and never shows a red test that
# is not the change's. On a software driver (CI's lavapipe jobs) the run renders and is validated, but compares nothing:
# its frames differ from the dev GPU's by more than any rule that would still catch a regression. A scene run with a
# reference gets --no-overlay in every build: the stats window's timings change every run (tests/README.md, "Reference
# images").
# LABELS: `long` for a run that takes 40 s or more on lavapipe, which CI runs in a shard of their own
# (tests/README.md), or `smoke` for the few that reach the most code for their time: the only device tests in CI's
# `smoke` scope.
# The `gpu` resource lock keeps device runs from overlapping when ctest runs tests in parallel. Callable from any
# directory (aegis_add_game's golden tests), so it reads no variable of this one.
function(aegis_add_device_test name)
    cmake_parse_arguments(T "" "REFERENCE;PATHS" "ARGS;LABELS" ${ARGN})
    if(T_UNPARSED_ARGUMENTS OR T_KEYWORDS_MISSING_VALUES)
        message(
            FATAL_ERROR
            "aegis_add_device_test(${name}): unexpected: '${T_UNPARSED_ARGUMENTS}', without a value: '${T_KEYWORDS_MISSING_VALUES}'"
        )
    endif()
    if(DEFINED T_PATHS AND NOT T_PATHS STREQUAL "both")
        message(FATAL_ERROR "aegis_add_device_test(${name}): PATHS takes 'both', not '${T_PATHS}'")
    endif()
    if(DEFINED T_REFERENCE)
        if("--scene" IN_LIST T_ARGS OR "--scene-file" IN_LIST T_ARGS)
            list(APPEND T_ARGS --no-overlay)
        endif()
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            list(
                APPEND T_ARGS
                --reference
                "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/device/golden/${T_REFERENCE}"
            )
            list(APPEND T_LABELS golden)
        endif()
    endif()

    set(skip_return_code 77) # Keep in step with tests/device/test.cppm
    set(tests ${name})
    if(DEFINED T_PATHS)
        list(APPEND tests ${name}-gpu-driven)
    endif()
    foreach(test IN LISTS tests)
        set(args ${T_ARGS})
        set(labels device ${T_LABELS})
        if(NOT "${test}" STREQUAL "${name}")
            list(APPEND args --gpu-driven)
            list(APPEND labels mesh-shaders)
        endif()
        add_test(NAME ${test} COMMAND aegis-test ${args})
        set_tests_properties(
            ${test}
            PROPERTIES
                LABELS "${labels}"
                RESOURCE_LOCK gpu
                TIMEOUT 300
                SKIP_RETURN_CODE ${skip_return_code}
        )
    endforeach()
endfunction()

# aegis_add_golden_test(<name> REFERENCE <png> IMAGE <png>)
# Registers a test that compares a saved frame, not one of its own, with a reference image: a game's screenshot
# (aegis_add_game). It has no device to tell that a software driver drew the frame, so it exists only in Debug builds and
# has the label `image-only`, which CI's lavapipe jobs exclude.
function(aegis_add_golden_test name)
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        return()
    endif()
    cmake_parse_arguments(T "" "REFERENCE;IMAGE" "" ${ARGN})
    if(NOT T_REFERENCE OR NOT T_IMAGE OR T_UNPARSED_ARGUMENTS)
        message(
            FATAL_ERROR
            "aegis_add_golden_test(${name}): needs REFERENCE <png> and IMAGE <png>; unexpected: '${T_UNPARSED_ARGUMENTS}'"
        )
    endif()
    aegis_add_device_test(
        ${name}
        ARGS --image "${T_IMAGE}"
        REFERENCE ${T_REFERENCE}
        LABELS image-only
    )
endfunction()

# The device tests load compiled shaders, so they exist only when the shaders are built
# (-DCOMPILE_SHADERS=OFF registers none). The ones that load the sample project exist only when it is checked out
# (AEGIS_SAMPLES); without it the harness skips its sample checks (--no-samples).
if(TARGET compile_shaders)
    if(AEGIS_SAMPLES)
        set(samples_args)
    else()
        set(samples_args --no-samples)
    endif()

    # The harness headless for a fixed number of frames, the last of which shows the triangle.
    aegis_add_device_test(
        aegis-test-headless
        ARGS --headless --frames 600 ${samples_args}
        REFERENCE triangle.png
        LABELS smoke
    )

    # A scene in a temporary project renders with the material file it names, and again after the file changed
    # (#141): engine content only, so it runs without the samples.
    aegis_add_device_test(
        aegis-test-material-file
        ARGS --headless --material-file --frames 30
        PATHS both
    )
    # Hot reload (#143): a texture changed on disk reaches the running engine through a rescan and a reload, and falls
    # back while it is deleted; a part removed from a glTF falls back and comes back. A temporary project, so it runs
    # without the samples.
    aegis_add_device_test(aegis-test-hot-reload ARGS --headless --hot-reload --frames 24 PATHS both)
    # The canvas pass (#673) draws a fixed draw list (style boxes, a nine-slice texture, text, a clip) onto a view's
    # "Final", with pixel checks that hold on any driver; engine content only, so it runs without the samples.
    aegis_add_device_test(
        aegis-test-canvas
        ARGS --headless --canvas --frames 60
        REFERENCE canvas.png
        LABELS smoke
    )
    # Device memory per heap and the frame graph's resource sizes (#938): a graph of its own on a device of its own,
    # so it runs without the samples.
    aegis_add_device_test(aegis-test-memory ARGS --headless --memory)
endif()

if(TARGET compile_shaders AND AEGIS_SAMPLES)
    # A scene run renders 30 frames unless its check or picture needs more: on lavapipe the frames take most of its time
    # (#542).

    # The same harness rendering a loaded scene through the render graph (aegis.render_graph).
    aegis_add_device_test(
        aegis-test-scene
        ARGS --headless --scene --frames 30
        REFERENCE scene.png
        PATHS both
        LABELS smoke
    )
    # Screen-space ambient occlusion turned off (#521): its pass records only a layout change and the lighting reads
    # no AO texture, validation clean.
    aegis_add_device_test(
        aegis-test-scene-no-ambient-occlusion
        ARGS --headless --scene --frames 60 --no-ambient-occlusion
    )
    # A lighting view mode's channel (#937): the forward pass records nothing and post-processing skips bloom, exposure
    # and tone mapping, validation clean.
    aegis_add_device_test(
        aegis-test-scene-view-mode
        ARGS --headless --scene --frames 60 --view-mode Normal
        PATHS both
    )
    # Clustered light culling (#22) shades the samples' stress scene of 1024 point lights (#634) as the loop over every
    # light does, on both geometry paths: each pair renders it with the loop into a PNG in the build folder (the fixture's
    # setup), then clustered against that PNG within 1/255. Headless runs are deterministic, so the two runs' last frames
    # match. The averaged pass timings the two print compare their cost; run them by hand with more --frames to measure it.
    foreach(suffix IN ITEMS "" "-gpu-driven")
        if(suffix)
            set(path_args --gpu-driven)
            set(path_labels mesh-shaders)
        else()
            set(path_args)
            set(path_labels)
        endif()
        set(loop_png ${CMAKE_CURRENT_BINARY_DIR}/lights-loop${suffix}.png)
        aegis_add_device_test(
            aegis-test-scene-lights-loop${suffix}
            ARGS
                --headless
                --scene-file
                scenes/stress/lights.scene
                ${path_args}
                --no-clustered-lights
                --no-overlay
                --frames
                30
                --screenshot
                ${loop_png}
            LABELS ${path_labels} long
        )
        aegis_add_device_test(
            aegis-test-scene-lights${suffix}
            ARGS
                --headless
                --scene-file
                scenes/stress/lights.scene
                ${path_args}
                --no-overlay
                --frames
                30
                --compare
                ${loop_png}
                --tolerance
                1
            LABELS ${path_labels} long
        )
        set_tests_properties(
            aegis-test-scene-lights-loop${suffix}
            PROPERTIES FIXTURES_SETUP lights-loop${suffix}
        )
        set_tests_properties(
            aegis-test-scene-lights${suffix}
            PROPERTIES FIXTURES_REQUIRED lights-loop${suffix}
        )
    endforeach()

    # The scene changes while frames are in flight: a model loaded, one destroyed, materials edited, DynamicTag changed.
    # The last change comes at frame 140.
    aegis_add_device_test(
        aegis-test-scene-mutation
        ARGS --headless --scene --mutate-scene --frames 150
        PATHS both
    )
    # The GPU-driven run alone takes over 40 s on lavapipe
    set_property(TEST aegis-test-scene-mutation-gpu-driven APPEND PROPERTY LABELS long)

    # A static renderer whose mesh slot is pending is drawn once the slot fills (#596).
    aegis_add_device_test(
        aegis-test-scene-late-ready
        ARGS --headless --scene --late-ready --frames 10
        PATHS both
    )

    # A cube behind the main camera is counted culled in the main view, and --blend's blended cubes in neither count
    # (#517, #631). On the GPU-driven path a cube behind a box is counted occluded too (#519), which takes more frames, so
    # each path has a call of its own.
    aegis_add_device_test(
        aegis-test-scene-culling
        ARGS --headless --scene --culling --blend --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-culling-gpu-driven
        ARGS --headless --scene --culling --blend --frames 50 --gpu-driven
        LABELS mesh-shaders
    )

    # The shadow cascades follow the directional light's presence and count, in the same frame graph,
    # while the UI shows a view: resizing them must leave its texture registered.
    aegis_add_device_test(
        aegis-test-scene-cascades
        ARGS --headless --scene --view --cascades --frames 30
        PATHS both
    )

    # "ShadowAtlas" is full only while a spot or point light casts a shadow, in the same frame graph, while
    # the UI shows a view: resizing it must leave its texture registered.
    aegis_add_device_test(
        aegis-test-scene-shadow-atlas
        ARGS --headless --scene --view --shadow-atlas --frames 30
        PATHS both
    )

    # A script spawns the engine's cube while frames are in flight and destroys it again.
    aegis_add_device_test(
        aegis-test-scene-spawn
        ARGS --headless --scene --spawn --frames 30
        PATHS both
    )

    # A script saves the test scene's world to a save slot and loads it back, through the engine's save games.
    aegis_add_device_test(
        aegis-test-scene-save-game
        ARGS --headless --scene --save-game --frames 30
    )

    # An empty scene releases the test scene's assets, which load again after it.
    aegis_add_device_test(
        aegis-test-scene-unload
        ARGS --headless --scene --unload --frames 60
        PATHS both
    )

    # The world is reset while the scene's assets load in the background, and the scene loads again (#597): every slot
    # publishes, and the uploads of the loads that finish after the reset pass validation.
    aegis_add_device_test(
        aegis-test-scene-reset-during-load
        ARGS --headless --scene --reset-during-load --frames 30
    )

    # An unlit cube next to a PBR one: the last frame shows its colour unlit.
    aegis_add_device_test(
        aegis-test-scene-unlit
        ARGS --headless --scene --unlit --no-overlay --frames 30
        PATHS both
    )

    # An unlit, double-sided plane seen from behind: the last frame shows its colour.
    aegis_add_device_test(
        aegis-test-scene-double-sided
        ARGS --headless --scene --double-sided --no-overlay --frames 30
        PATHS both
    )

    # The helmet mirrored (a scale of -1 on x): it must look like the plain one, not inside out (#171).
    aegis_add_device_test(
        aegis-test-scene-mirrored
        ARGS --headless --scene --mirror --frames 30
        REFERENCE scene-mirrored.png
        PATHS both
    )

    # Two overlapping half-transparent cubes in front of the helmet: the G-buffer does not draw them, the forward pass does,
    # lit and composed back to front. With --blend-swap they trade places, so a fixed draw order composes one of the two
    # images wrongly.
    aegis_add_device_test(
        aegis-test-scene-blend
        ARGS --headless --scene --blend --frames 30
        REFERENCE scene-blend.png
        PATHS both
    )
    aegis_add_device_test(
        aegis-test-scene-blend-swap
        ARGS --headless --scene --blend-swap --frames 30
        REFERENCE scene-blend-swap.png
        PATHS both
    )

    # The same cubes adding their light: they brighten the helmet and each other, with no visible order.
    aegis_add_device_test(
        aegis-test-scene-blend-additive
        ARGS --headless --scene --blend-additive --frames 30
        REFERENCE scene-blend-additive.png
        PATHS both
    )

    # Three billboards in front of the helmet, one of each blend (#1095): a cut-out green icon, an orange square that blooms,
    # with a glow that falls off from its edge (#1107), and a blue beam along its entity's forward axis, from the lower
    # left up to the right.
    aegis_add_device_test(
        aegis-test-scene-billboards
        ARGS --headless --scene --billboards --frames 30
        REFERENCE scene-billboards.png
        PATHS both
    )

    # Two emitters, stepped and drawn as sprites: a column of smoke that grows and fades on the left of the helmet, and a
    # fountain of sparks on its right whose burst is falling. A run steps the world by a fixed time, so the last frame
    # always holds the same particles.
    aegis_add_device_test(
        aegis-test-scene-particles
        ARGS --headless --scene --particles --frames 60
        REFERENCE scene-particles.png
        PATHS both
    )

    # An orange cube with a ViewModel, whole in front of the wall close to the camera that it reaches through.
    aegis_add_device_test(
        aegis-test-scene-view-model
        ARGS --headless --scene --view-model --frames 60
        REFERENCE scene-view-model.png
        PATHS both
    )

    # A cube with two decals: a painting that ends at the cube's edge, none of it on the face beside, over a turned metal
    # plate, whose box the camera is in and whose studs catch the light.
    aegis_add_device_test(
        aegis-test-scene-decals
        ARGS --headless --scene --decals --frames 60
        REFERENCE scene-decals.png
        PATHS both
    )

    # An opaque orange cube over the visor whose emissive is far brighter than white (#1093): its glow spreads past its
    # edges.
    aegis_add_device_test(
        aegis-test-scene-emissive
        ARGS --headless --scene --emissive --frames 60
        REFERENCE scene-emissive.png
        PATHS both
    )

    # The scene through a second camera into a view of its own size, resized apart from the target.
    aegis_add_device_test(
        aegis-test-scene-view
        ARGS --headless --scene --view --frames 30
        PATHS both
    )

    # Two views of different sizes in one frame, each matching itself rendered alone; culling keeps a cube in one only.
    aegis_add_device_test(
        aegis-test-scene-views
        ARGS --headless --scene --views --no-overlay --frames 60
        PATHS both
    )

    # The shell steps its graph revision once: the frame graph is rebuilt once, not for the revision onStartup set.
    aegis_add_device_test(
        aegis-test-scene-graph-revision
        ARGS --headless --scene --graph-revision --frames 30
        PATHS both
    )

    # A second world from the scene file, without the helmet, renders in the middle third of the frames. Back on the main
    # world, the last frame is the plain scene's. 102 frames: temporal AA has 34 after the switch back (a camera cut) to
    # converge, and the last frame has the plain run's place in the jitter sequence of 8 frames.
    aegis_add_device_test(
        aegis-test-scene-worlds
        ARGS --headless --scene --worlds --frames 102
        REFERENCE scene.png
        PATHS both
    )

    # The main camera's PostProcess, kept when the frame graph is rebuilt halfway: not the plain scene's image.
    set(post_process_png ${CMAKE_CURRENT_BINARY_DIR}/scene-post-process.png)
    aegis_add_device_test(
        aegis-test-scene-post-process
        ARGS --headless --scene --post-process --frames 30 --screenshot ${post_process_png}
        REFERENCE scene-post-process.png
    )
    # That frame through the engine's neutral color lookup table: unchanged but for rounding, which may move more pixels by 1
    # than --reference's root mean square allows, so it is compared with the frame the test above saved (its fixture).
    aegis_add_device_test(
        aegis-test-scene-color-lut-neutral
        ARGS
            --headless
            --scene
            --post-process
            --color-lut
            neutral_lut.png
            --no-overlay
            --frames
            30
            --compare
            ${post_process_png}
            --tolerance
            1
    )
    set_tests_properties(aegis-test-scene-post-process PROPERTIES FIXTURES_SETUP post-process-frame)
    set_tests_properties(
        aegis-test-scene-color-lut-neutral
        PROPERTIES FIXTURES_REQUIRED post-process-frame
    )
    # The same settings from an unbounded post-process volume (#377) instead of the camera, beside a box volume it is out
    # of: exactly the main camera's frame.
    aegis_add_device_test(
        aegis-test-scene-post-process-volume
        ARGS --headless --scene --post-process-volume --frames 30
        REFERENCE scene-post-process.png
    )
    # The same settings color graded (#989), with a white balance, contrast, saturation and a vignette: warmer, flatter in
    # color and darker at the corners than scene-post-process.png.
    aegis_add_device_test(
        aegis-test-scene-color-grading
        ARGS --headless --scene --post-process --color-grading --frames 30
        REFERENCE scene-color-grading.png
    )
    # The same settings through the samples' warm color lookup table (#990), after tone mapping: warmer, with crushed blacks.
    aegis_add_device_test(
        aegis-test-scene-color-lut
        ARGS
            --headless
            --scene
            --post-process
            --color-lut
            materials/textures/warm_lut.png
            --frames
            30
        REFERENCE scene-color-lut.png
    )

    # A height fog below the camera (#988): the helmet tinted, the horizon fogged and the sky glowing towards the sun, low on
    # the frame's right.
    aegis_add_device_test(
        aegis-test-scene-fog
        ARGS --headless --scene --fog --frames 30
        REFERENCE scene-fog.png
        PATHS both
    )

    # A camera moving past the helmet, then cutting to the sky (#498): the frame right after the cut matches the frame 20
    # frames later, so no temporal AA history survives the cut.
    aegis_add_device_test(
        aegis-test-scene-moving-camera
        ARGS --headless --scene --moving-camera --no-overlay --frames 70
        PATHS both
    )

    # The gameplay scene (#466) with scripted input, for 6 s of simulation at frame times of 1/30, 1/60 and 1/144 s: the
    # boxes the character pushes rest at the same places, the Spawn action spawns the prefab, which falls onto the floor
    # and comes to rest, the looping ambient hum starts on begin and still plays at the end, the first push plays one more
    # sound, the moving platform's child follows it in the same frame, and the ball reaching the goal zone raises the gate
    # through the zone's entity reference and scores on the HUD (#534). Escape opens the pause menu, which stops the
    # simulation, and a click on its Resume button continues it. A short run then drives the menu through the platform
    # keys alone, as a player's reach the canvases: Tab, Space on its CheckBox, Left on its Slider and Escape, which the
    # modal menu keeps from the Pause action. Headless runs mix without an audio device, so this runs the same on every
    # machine. The last timed run's last frame (at 1/144 s) shows the HUD, and that run's frame the pause menu shows in is
    # compared with gameplay-menu.png beside the reference.
    aegis_add_device_test(
        aegis-test-gameplay
        ARGS --headless --gameplay
        REFERENCE gameplay.png
        LABELS long smoke
    )
    # At 640x360 it takes 280 s on CI's lavapipe (#778), near the default 300 s
    set_tests_properties(aegis-test-gameplay PROPERTIES TIMEOUT 600)

    # A game's flow (#1052), asked for as its scripts ask: a scene change, a restart from the scene's file, scenes that
    # are refused or don't load, a created world's own scene change, and a quit that ends the run. Player data (#1054):
    # saved when asked, read by the next play and by a second engine, and the defaults behind a file that doesn't read.
    # The player's settings (#1058): saved and read the same way, and applying them headless changes only the buses'
    # volumes (#1083), which a run without EngineStart::playerSettings, as the editor's, leaves alone. The inputs a script
    # binds (#1059): kept in their file, read by the next run with the player's settings only, and removed by a reset.
    # Then the Examples game's menu and level (#1060) by clicks and keys: the goal, a restart, the best time in the next
    # engine, the settings, a rebinding and Quit.
    aegis_add_device_test(aegis-test-flow ARGS --headless --flow LABELS long)

    # The movement scene's course (#1050) from recorded input, 12.5 s of simulation at frame times of 1/30, 1/60 and
    # 1/144 s: the player jumps twice over the gap, runs along the wall over the pit, slides under the beam, is launched
    # onto the upper platform and ends on the finish platform, every checkpoint passed in order, at about the same place in
    # each run. A run with a gamepad then walks off the start platform and respawns at the first checkpoint.
    aegis_add_device_test(aegis-test-movement ARGS --headless --movement LABELS long)
    # About 3200 frames, at a quarter of the gameplay test's pixels
    set_tests_properties(aegis-test-movement PROPERTIES TIMEOUT 600)

    # The firing range (#1099): the Weapon script fires 14 shots by the Fire action, and each leaves one impact and one
    # tracer. An impact on the moving target moves with it and one on the wall stays, its sparks live and die, and after ten
    # shots and a wait the world has as many entities as before. The last frame shows the muzzle flash, a tracer, sparks and
    # three marks. `long`, as 451 frames at 640x360 with bloom and shadows.
    aegis_add_device_test(
        aegis-test-shots
        ARGS --headless --shots
        REFERENCE shots.png
        PATHS both
        LABELS long
    )
    set_tests_properties(aegis-test-shots aegis-test-shots-gpu-driven PROPERTIES TIMEOUT 600)

    # The UI scene (#675): its canvas draws ui/test.ui's title text and button where the layout puts them, a hot reload of
    # the document rebuilds the tree, dropping a change made at run time, and switching the document field to
    # ui/test_alt.ui shows that document instead.
    aegis_add_device_test(aegis-test-ui ARGS --headless --ui)

    # The controls scene (#1016): wheel steps and Tab scroll its settings, typing and the editing keys fill and submit
    # its Name field while its script sees no W, PageDown and Enter activate an item of its list, and Space, Down and
    # Enter pick its quality, all through the platform's events. The last frame shows the Quality's list open.
    aegis_add_device_test(aegis-test-controls ARGS --headless --controls REFERENCE controls.png)

    # The debug-line pass (#935): a line through the test scene's helmet drawn whole beside it and dimmed behind its
    # front, then a box, a sphere and a grid, which --screenshot shows.
    aegis_add_device_test(aegis-test-debug-lines ARGS --headless --debug-lines PATHS both)

    # Two worlds in one frame (#1178): the test scene in the main view and the animation scene in a view with a world of its
    # own, each as it renders alone, whatever changes in the other.
    aegis_add_device_test(aegis-test-view-worlds ARGS --headless --view-worlds PATHS both)

    # The texture-inspection pass (#943): a G-buffer channel, the view's depth, a cascade of its directional shadow map, the
    # shadow atlas and a mip of bloom, each shown through "Main/Inspect" and read back, which must not be one colour.
    aegis_add_device_test(
        aegis-test-inspect-normal
        ARGS --headless --inspect Main/Normal
        PATHS both
    )
    aegis_add_device_test(
        aegis-test-inspect-depth
        ARGS --headless --inspect Main/Depth --inspect-range 0 0.1
    )
    aegis_add_device_test(
        aegis-test-inspect-shadow-map
        ARGS --headless --inspect Main/DirectionalShadowMap --inspect-layer 1
    )
    aegis_add_device_test(aegis-test-inspect-shadow-atlas ARGS --headless --inspect ShadowAtlas)
    aegis_add_device_test(
        aegis-test-inspect-bloom
        ARGS --headless --inspect Main/Bloom --inspect-mip 2
    )

    # Auto exposure (#499): Sponza under a midday sun, the camera held in an arcade, moved into the sunlit courtyard and held
    # there; the end of each hold averages within half a stop of middle grey. The holds and the move are
    # 15 frames each (tests/device/test.cppm): 47 frames, one more than the least --auto-exposure accepts, so the
    # courtyard's checked frame (the last but one) ends a full hold. Sponza costs 0.3-0.4 s a frame on lavapipe (#602).
    aegis_add_device_test(
        aegis-test-scene-auto-exposure
        ARGS --headless --auto-exposure --no-overlay --frames 47
        PATHS both
    )
    # Sponza's masked, double-sided materials (foliage, #135): cut out by their alpha, both sides drawn.
    aegis_add_device_test(
        aegis-test-scene-sponza
        ARGS --headless --scene-file scenes/sponza.scene --frames 30
        REFERENCE sponza.png
        PATHS both
    )
    # A scene that sets its look by area (#991): Sponza seen from its courtyard through a warm scene-wide volume (white
    # balance, the warm lookup table, a vignette, auto exposure), with the cool arcade volume beside the camera but out
    # of its reach, and height fog that thins with height and glows towards the low sun down the courtyard.
    aegis_add_device_test(
        aegis-test-scene-look
        ARGS --headless --scene-file scenes/look.scene --frames 30
        REFERENCE look.png
        PATHS both
    )
    # Point light shadows (#520): a shadowed point light inside a room, with a caster for each cube face of its shadow
    # and a pillar whose shadow crosses a face edge, plus a second shadowed point light and a third past the budget.
    aegis_add_device_test(
        aegis-test-scene-point-shadows
        ARGS --headless --scene-file scenes/tests/point_shadows.scene --frames 30
        REFERENCE point-shadows.png
        PATHS both
    )
    # Normal maps with authored tangents (#661): Khronos' NormalTangentMirrorTest, whose mirrored-UV cells must
    # match its plain ones, beside an instance of it mirrored by a negative scale.
    aegis_add_device_test(
        aegis-test-scene-normal-tangent-mirror
        ARGS --headless --scene-file scenes/tests/normal_tangent_mirror.scene --frames 30
        REFERENCE normal-tangent-mirror.png
        PATHS both
    )
    # Skeletal and node animation (#737): Khronos' Fox walking, skinned on the GPU, with a teapot attached to its
    # head joint and its deforming shadow, beside BoxAnimated's node animation. The headless clock's fixed step stops
    # both clips at the same time in every run: 120 steps, 2 s, the pose the picture shows.
    aegis_add_device_test(
        aegis-test-scene-animation
        ARGS --headless --scene-file scenes/animation.scene --frames 120
        REFERENCE animation.png
        PATHS both
    )
endif()
