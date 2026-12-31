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

# aegis_add_device_test(<name> ARGS <aegis-test args> ... [LABELS <label> ...])
# Registers an aegis-test run that needs a GPU with a Vulkan driver (`ctest -LE device` skips it). It
# exits non-zero on any failed check or validation error. aegis-test returns 77 when the device lacks a
# feature the run needs, which CTest reports as skipped. Extra LABELS name that feature (`mesh-shaders`), or
# `long` for a run that takes 40 s or more on lavapipe: CI runs those in their own shard (tests/README.md), or
# `smoke` for the few that reach the most code for their time: the only device tests in CI's `smoke` scope.
# The `gpu` resource lock keeps device runs from overlapping when ctest runs tests in parallel. Callable from any
# directory (aegis_add_game's golden tests), so it reads no variable of this one.
function(aegis_add_device_test name)
    cmake_parse_arguments(T "" "" "ARGS;LABELS" ${ARGN})
    set(skip_return_code 77) # Keep in step with tests/device/test.cppm
    add_test(NAME ${name} COMMAND aegis-test ${T_ARGS})
    set_tests_properties(
        ${name}
        PROPERTIES
            LABELS "device;${T_LABELS}"
            RESOURCE_LOCK gpu
            TIMEOUT 300
            SKIP_RETURN_CODE ${skip_return_code}
    )
endfunction()

# aegis_add_golden_test(<name> REFERENCE <png> ARGS <aegis-test args> ... [TOLERANCE <0-255>] [LABELS <label> ...])
# Registers a golden test: an aegis-test run whose last frame must match tests/device/golden/<png> by the rule of
# --reference, or with TOLERANCE have no channel off by more than that, labelled `golden`. tools/update-golden.py
# updates the references. They come from windows-clang-debug on the dev GPU, so golden tests exist only in Debug builds:
# a Development or Release build registers none, and never shows a red golden test that is not the change's
# (tests/README.md, "Reference images"). Local only: the lavapipe CI job runs the other device tests but excludes these
# with -LE golden, since software rendering differs from the dev GPU (the triangle by 1 per channel, the scenes by up to
# 176 on ~80k pixels: beyond any tolerance that would still catch a regression).
function(aegis_add_golden_test name)
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        return()
    endif()
    cmake_parse_arguments(T "" "REFERENCE;TOLERANCE" "ARGS;LABELS" ${ARGN})
    if(NOT T_REFERENCE OR T_UNPARSED_ARGUMENTS)
        message(
            FATAL_ERROR
            "aegis_add_golden_test(${name}): needs REFERENCE <png>; unexpected: ${T_UNPARSED_ARGUMENTS}"
        )
    endif()
    set(reference "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/device/golden/${T_REFERENCE}")
    if(DEFINED T_TOLERANCE)
        set(comparison --compare "${reference}" --tolerance ${T_TOLERANCE})
    else()
        set(comparison --reference "${reference}")
    endif()
    aegis_add_device_test(${name} ARGS ${T_ARGS} ${comparison} LABELS golden ${T_LABELS})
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

    # The harness headless for a fixed number of frames.
    aegis_add_device_test(
        aegis-test-headless
        ARGS --headless --frames 600 ${samples_args}
        LABELS smoke
    )

    # A scene in a temporary project renders with the material file it names, and again after the file changed
    # (#141): engine content only, so it runs without the samples, on both geometry paths.
    aegis_add_device_test(aegis-test-material-file ARGS --headless --material-file --frames 30)
    aegis_add_device_test(
        aegis-test-material-file-gpu-driven
        ARGS --headless --material-file --gpu-driven --frames 30
        LABELS mesh-shaders
    )
    # Hot reload (#143): a texture changed on disk reaches the running engine through a rescan and a reload, and falls
    # back while it is deleted; a part removed from a glTF falls back and comes back. A temporary project, so it runs
    # without the samples, on both geometry paths.
    aegis_add_device_test(aegis-test-hot-reload ARGS --headless --hot-reload --frames 24)
    aegis_add_device_test(
        aegis-test-hot-reload-gpu-driven
        ARGS --headless --hot-reload --gpu-driven --frames 24
        LABELS mesh-shaders
    )
    # Reference images (aegis_add_golden_test). The stats window is left out, its timings change every run.
    aegis_add_golden_test(
        aegis-test-golden-triangle
        REFERENCE triangle.png
        ARGS --headless --frames 120 ${samples_args}
    )
    # The canvas pass (#673) draws a fixed draw list (style boxes, a nine-slice texture, text, a clip) onto a view's
    # "Final", with pixel checks that hold on any driver; engine content only, so it runs without the samples.
    aegis_add_device_test(aegis-test-canvas ARGS --headless --canvas --frames 60 LABELS smoke)
    # Device memory per heap and the frame graph's resource sizes (#938): a graph of its own on a device of its own,
    # so it runs without the samples.
    aegis_add_device_test(aegis-test-memory ARGS --headless --memory)
    aegis_add_golden_test(
        aegis-test-golden-canvas
        REFERENCE canvas.png
        ARGS --headless --canvas --frames 60
    )
endif()

if(TARGET compile_shaders AND AEGIS_SAMPLES)
    # The same harness rendering a loaded scene through the render graph (aegis.render_graph).
    aegis_add_device_test(aegis-test-scene ARGS --headless --scene --frames 120 LABELS smoke)
    aegis_add_device_test(
        aegis-test-scene-gpu-driven
        ARGS --headless --gpu-driven --frames 120
        LABELS mesh-shaders smoke
    )
    # Screen-space ambient occlusion turned off (#521): its pass records only a layout change and the lighting reads
    # no AO texture, validation clean.
    aegis_add_device_test(
        aegis-test-scene-no-ambient-occlusion
        ARGS --headless --scene --frames 60 --no-ambient-occlusion
    )
    # A lighting view mode's channel (#937): the forward pass records nothing and post-processing skips bloom, exposure
    # and tone mapping, validation clean on both geometry paths.
    aegis_add_device_test(
        aegis-test-scene-view-mode
        ARGS --headless --scene --frames 60 --view-mode Normal
    )
    aegis_add_device_test(
        aegis-test-scene-view-mode-gpu-driven
        ARGS --headless --gpu-driven --frames 60 --view-mode Normal
        LABELS mesh-shaders
    )
    # The samples' stress scene of 1024 point lights (#634): the lighting loop's cost under many lights, the baseline of
    # clustered light culling (#22). It checks only that the scene renders clean; the averaged pass timings it prints
    # are the measure.
    aegis_add_device_test(
        aegis-test-scene-lights
        ARGS --headless --scene-file scenes/stress/lights.scene --frames 120
        LABELS long
    )
    # Clustered light culling (#22) shades the stress scene as the loop over every light does, on both geometry paths:
    # each pair renders it with the loop into a PNG in the build folder (the fixture's setup), then clustered against
    # that PNG within 1/255. Headless runs are deterministic, so the two runs' last frames match.
    foreach(path IN ITEMS cpu gpu-driven)
        if(path STREQUAL "gpu-driven")
            set(path_args --gpu-driven)
            set(path_labels mesh-shaders)
        else()
            set(path_args)
            set(path_labels)
        endif()
        set(loop_png ${CMAKE_CURRENT_BINARY_DIR}/lights-loop-${path}.png)
        aegis_add_device_test(
            aegis-test-scene-lights-loop-${path}
            ARGS
                --headless
                --scene-file
                scenes/stress/lights.scene
                ${path_args}
                --no-clustered-lights
                --no-overlay
                --frames
                120
                --screenshot
                ${loop_png}
            LABELS ${path_labels} long
        )
        aegis_add_device_test(
            aegis-test-scene-lights-clustered-${path}
            ARGS
                --headless
                --scene-file
                scenes/stress/lights.scene
                ${path_args}
                --no-overlay
                --frames
                120
                --compare
                ${loop_png}
                --tolerance
                1
            LABELS ${path_labels} long
        )
        set_tests_properties(
            aegis-test-scene-lights-loop-${path}
            PROPERTIES FIXTURES_SETUP lights-loop-${path}
        )
        set_tests_properties(
            aegis-test-scene-lights-clustered-${path}
            PROPERTIES FIXTURES_REQUIRED lights-loop-${path}
        )
    endforeach()

    # The scene changes while frames are in flight: a model loaded, one destroyed, materials edited, DynamicTag changed.
    aegis_add_device_test(
        aegis-test-scene-mutation
        ARGS --headless --scene --mutate-scene --frames 150
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-mutation
        ARGS --headless --gpu-driven --mutate-scene --frames 150
        LABELS mesh-shaders
    )

    # A static renderer whose mesh slot is pending is drawn once the slot fills (#596), on both geometry paths.
    aegis_add_device_test(
        aegis-test-scene-late-ready
        ARGS --headless --scene --late-ready --frames 10
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-late-ready
        ARGS --headless --gpu-driven --late-ready --frames 10
        LABELS mesh-shaders
    )

    # A cube behind the main camera is counted culled in the main view, and --blend's blended cubes in neither count, on
    # both geometry paths (#517, #631); on the GPU-driven path a cube behind a box is counted occluded (#519).
    aegis_add_device_test(
        aegis-test-scene-culling
        ARGS --headless --scene --culling --blend --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-culling
        ARGS --headless --gpu-driven --culling --blend --frames 50
        LABELS mesh-shaders
    )

    # The shadow cascades follow the directional light's presence and count, in the same frame graph, on both paths,
    # while the UI shows a view: resizing them must leave its texture registered.
    aegis_add_device_test(
        aegis-test-scene-cascades
        ARGS --headless --scene --view --cascades --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-cascades
        ARGS --headless --gpu-driven --view --cascades --frames 30
        LABELS mesh-shaders
    )

    # "ShadowAtlas" is full only while a spot or point light casts a shadow, in the same frame graph, on both paths, while
    # the UI shows a view: resizing it must leave its texture registered.
    aegis_add_device_test(
        aegis-test-scene-shadow-atlas
        ARGS --headless --scene --view --shadow-atlas --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-shadow-atlas
        ARGS --headless --gpu-driven --view --shadow-atlas --frames 30
        LABELS mesh-shaders
    )

    # A script spawns the engine's cube while frames are in flight and destroys it again, on both geometry paths.
    aegis_add_device_test(
        aegis-test-scene-spawn
        ARGS --headless --scene --spawn --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-spawn
        ARGS --headless --gpu-driven --spawn --frames 30
        LABELS mesh-shaders
    )

    # A script saves the test scene's world to a save slot and loads it back, through the engine's save games.
    aegis_add_device_test(
        aegis-test-scene-save-game
        ARGS --headless --scene --save-game --frames 30
    )

    # An empty scene releases the test scene's assets, which load again after it, on both geometry paths.
    aegis_add_device_test(
        aegis-test-scene-unload
        ARGS --headless --scene --unload --frames 60
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-unload
        ARGS --headless --gpu-driven --unload --frames 60
        LABELS mesh-shaders
    )

    # The world is reset while the scene's assets load in the background, and the scene loads again (#597): every slot
    # publishes, and the uploads of the loads that finish after the reset pass validation.
    aegis_add_device_test(
        aegis-test-scene-reset-during-load
        ARGS --headless --scene --reset-during-load --frames 30
    )

    # An unlit cube next to a PBR one: the last frame shows its colour unlit, on both geometry paths.
    aegis_add_device_test(
        aegis-test-scene-unlit
        ARGS --headless --scene --unlit --no-overlay --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-unlit
        ARGS --headless --gpu-driven --unlit --no-overlay --frames 30
        LABELS mesh-shaders
    )

    # An unlit, double-sided plane seen from behind: the last frame shows its colour, on both paths.
    aegis_add_device_test(
        aegis-test-scene-double-sided
        ARGS --headless --scene --double-sided --no-overlay --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-double-sided
        ARGS --headless --gpu-driven --double-sided --no-overlay --frames 30
        LABELS mesh-shaders
    )

    # Two overlapping half-transparent cubes in front of the helmet: the forward pass draws them, the G-buffer does not,
    # on both paths.
    aegis_add_device_test(
        aegis-test-scene-blend
        ARGS --headless --scene --blend --frames 120
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-blend
        ARGS --headless --gpu-driven --blend --frames 120
        LABELS mesh-shaders
    )

    # The same cubes with an additive material, on both paths.
    aegis_add_device_test(
        aegis-test-scene-blend-additive
        ARGS --headless --scene --blend-additive --frames 120
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-blend-additive
        ARGS --headless --gpu-driven --blend-additive --frames 120
        LABELS mesh-shaders
    )

    # Three billboards, one of each blend (#1095): a textured one, one that blooms and a beam, on both paths.
    # The blooming one has a glow that falls off from its edge (#1107).
    aegis_add_device_test(
        aegis-test-scene-billboards
        ARGS --headless --scene --billboards --frames 120
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-billboards
        ARGS --headless --gpu-driven --scene --billboards --frames 120
        LABELS mesh-shaders
    )

    # A smoke and a spark emitter, stepped and drawn as sprites, on both paths.
    aegis_add_device_test(
        aegis-test-scene-particles
        ARGS --headless --scene --particles --frames 60
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-particles
        ARGS --headless --gpu-driven --scene --particles --frames 60
        LABELS mesh-shaders
    )

    # A cube with a ViewModel that reaches through a wall close to the camera, drawn in front of it, on both paths.
    aegis_add_device_test(
        aegis-test-scene-view-model
        ARGS --headless --scene --view-model --frames 60
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-view-model
        ARGS --headless --gpu-driven --scene --view-model --frames 60
        LABELS mesh-shaders
    )

    # A cube with two decals, one over its edge and one whose box the camera is in, on both paths.
    aegis_add_device_test(
        aegis-test-scene-decals
        ARGS --headless --scene --decals --frames 60
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-decals
        ARGS --headless --gpu-driven --scene --decals --frames 60
        LABELS mesh-shaders
    )

    # An opaque cube whose emissive is far brighter than white and blooms (#1093), on both paths.
    aegis_add_device_test(
        aegis-test-scene-emissive
        ARGS --headless --scene --emissive --frames 60
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-emissive
        ARGS --headless --gpu-driven --scene --emissive --frames 60
        LABELS mesh-shaders
    )

    # The scene through a second camera into a view of its own size, resized apart from the target.
    aegis_add_device_test(
        aegis-test-scene-view
        ARGS --headless --scene --view --frames 120
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-view
        ARGS --headless --gpu-driven --view --frames 120
        LABELS mesh-shaders
    )

    # Two views of different sizes in one frame, each matching itself rendered alone; culling keeps a cube in one only.
    aegis_add_device_test(
        aegis-test-scene-views
        ARGS --headless --scene --views --no-overlay --frames 60
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-views
        ARGS --headless --gpu-driven --views --no-overlay --frames 60
        LABELS mesh-shaders
    )

    # The shell steps its graph revision once: the frame graph is rebuilt once, not for the revision onStartup set.
    aegis_add_device_test(
        aegis-test-scene-graph-revision
        ARGS --headless --scene --graph-revision --frames 30
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-graph-revision
        ARGS --headless --gpu-driven --graph-revision --frames 30
        LABELS mesh-shaders
    )

    # A second world from the scene file, without the helmet, renders in the middle third of the frames.
    aegis_add_device_test(
        aegis-test-scene-worlds
        ARGS --headless --scene --worlds --frames 120
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-worlds
        ARGS --headless --gpu-driven --worlds --frames 120
        LABELS mesh-shaders
    )

    # The main camera's PostProcess, kept when the frame graph is rebuilt halfway.
    aegis_add_device_test(
        aegis-test-scene-post-process
        ARGS --headless --scene --post-process --frames 120
    )
    # The same settings from an unbounded post-process volume instead of the camera, beside a box volume it is out of.
    aegis_add_device_test(
        aegis-test-scene-post-process-volume
        ARGS --headless --scene --post-process-volume --frames 120
    )
    # The same settings color graded (#989): a white balance, contrast, saturation and a vignette.
    aegis_add_device_test(
        aegis-test-scene-color-grading
        ARGS --headless --scene --post-process --color-grading --frames 120
    )
    # The same settings through the samples' warm color lookup table (#990), after tone mapping.
    aegis_add_device_test(
        aegis-test-scene-color-lut
        ARGS
            --headless
            --scene
            --post-process
            --color-lut
            materials/textures/warm_lut.png
            --frames
            120
    )

    # A height fog below the camera (#988), scattering the sun, on both paths.
    aegis_add_device_test(
        aegis-test-scene-fog
        ARGS --headless --scene --fog --frames 120
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-fog
        ARGS --headless --gpu-driven --scene --fog --frames 120
        LABELS mesh-shaders
    )

    # A camera moving past the helmet, then cutting to the sky (#498): the frame right after the cut matches the frame 20
    # frames later, so no temporal AA history survives the cut, on both paths.
    aegis_add_device_test(
        aegis-test-scene-moving-camera
        ARGS --headless --scene --moving-camera --no-overlay --frames 70
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-moving-camera
        ARGS --headless --gpu-driven --moving-camera --no-overlay --frames 70
        LABELS mesh-shaders
    )

    # The gameplay scene (#466) with scripted input, for 6 s of simulation at frame times of 1/30, 1/60 and 1/144 s: the
    # boxes the character pushes rest at the same places, the Spawn action spawns the prefab, which falls onto the floor
    # and comes to rest, the looping ambient hum starts on begin and still plays at the end, the first push plays one more
    # sound, the moving platform's child follows it in the same frame, and the ball reaching the goal zone raises the gate
    # through the zone's entity reference and scores on the HUD (#534). Escape opens the pause menu, which stops the
    # simulation, and a click on its Resume button continues it. A short run then drives the menu through the platform
    # keys alone, as a player's reach the canvases: Tab, Space on its CheckBox, Left on its Slider and Escape, which the
    # modal menu keeps from the Pause action. Headless runs mix without an audio device, so this runs the same on every
    # machine.
    aegis_add_device_test(aegis-test-gameplay ARGS --headless --gameplay LABELS long smoke)
    # At 640x360 it takes 280 s on CI's lavapipe (#778), near the default 300 s
    set_tests_properties(aegis-test-gameplay PROPERTIES TIMEOUT 600)
    # Its last frame (the last run's, at 1/144 s) against a reference that shows the HUD, and that run's frame the pause
    # menu shows in against gameplay-menu.png beside it (see the reference images below).
    aegis_add_golden_test(
        aegis-test-golden-gameplay
        REFERENCE gameplay.png
        ARGS --headless --gameplay
        LABELS long
    )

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
    # shots and a wait the world has as many entities as before. The last frame, against its reference: the muzzle flash, a
    # tracer, sparks and three marks. On both geometry paths; `long`, as 451 frames at 640x360 with bloom and shadows.
    aegis_add_device_test(aegis-test-shots ARGS --headless --shots LABELS long)
    aegis_add_device_test(
        aegis-test-shots-gpu-driven
        ARGS --headless --shots --gpu-driven
        LABELS long mesh-shaders
    )
    set_tests_properties(aegis-test-shots aegis-test-shots-gpu-driven PROPERTIES TIMEOUT 600)
    aegis_add_golden_test(
        aegis-test-golden-shots
        REFERENCE shots.png
        ARGS --headless --shots
        LABELS long
    )
    aegis_add_golden_test(
        aegis-test-golden-shots-gpu-driven
        REFERENCE shots-gpu-driven.png
        ARGS --headless --shots --gpu-driven
        LABELS long mesh-shaders
    )

    # The UI scene (#675): its canvas draws ui/test.ui's title text and button where the layout puts them, a hot reload of
    # the document rebuilds the tree, dropping a change made at run time, and switching the document field to
    # ui/test_alt.ui shows that document instead.
    aegis_add_device_test(aegis-test-ui ARGS --headless --ui)

    # The controls scene (#1016): wheel steps and Tab scroll its settings, typing and the editing keys fill and submit
    # its Name field while its script sees no W, PageDown and Enter activate an item of its list, and Space, Down and
    # Enter pick its quality, all through the platform's events; its last frame, the Quality's list open, against
    # controls.png.
    aegis_add_device_test(aegis-test-controls ARGS --headless --controls)
    aegis_add_golden_test(
        aegis-test-golden-controls
        REFERENCE controls.png
        ARGS --headless --controls
    )

    # The debug-line pass (#935): a line through the test scene's helmet drawn whole beside it and dimmed behind its
    # front, then a box, a sphere and a grid, which --screenshot shows; on both geometry paths.
    aegis_add_device_test(aegis-test-debug-lines ARGS --headless --debug-lines)
    aegis_add_device_test(
        aegis-test-debug-lines-gpu-driven
        ARGS --headless --debug-lines --gpu-driven
        LABELS mesh-shaders
    )

    # Two worlds in one frame (#1178): the test scene in the main view and the animation scene in a view with a world of its
    # own, each as it renders alone, whatever changes in the other; on both geometry paths.
    aegis_add_device_test(aegis-test-view-worlds ARGS --headless --view-worlds)
    aegis_add_device_test(
        aegis-test-gpu-driven-view-worlds
        ARGS --headless --view-worlds --gpu-driven
        LABELS mesh-shaders
    )

    # The texture-inspection pass (#943): a G-buffer channel, the view's depth, a cascade of its directional shadow map, the
    # shadow atlas and a mip of bloom, each shown through "Main/Inspect" and read back, which must not be one colour.
    aegis_add_device_test(aegis-test-inspect-normal ARGS --headless --inspect Main/Normal)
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
    aegis_add_device_test(
        aegis-test-inspect-normal-gpu-driven
        ARGS --headless --inspect Main/Normal --gpu-driven
        LABELS mesh-shaders
    )

    # The scene's reference images (see above).
    aegis_add_golden_test(
        aegis-test-golden-scene
        REFERENCE scene.png
        ARGS --headless --scene --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-gpu-driven
        REFERENCE scene-gpu-driven.png
        ARGS --headless --gpu-driven --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # The helmet mirrored (a scale of -1 on x): it must look like the plain one, not inside out (#171).
    aegis_add_golden_test(
        aegis-test-golden-scene-mirrored
        REFERENCE scene-mirrored.png
        ARGS --headless --scene --mirror --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-mirrored-gpu-driven
        REFERENCE scene-mirrored-gpu-driven.png
        ARGS --headless --gpu-driven --mirror --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # The two overlapping half-transparent cubes in front of the helmet, lit by the forward pass and composed back to
    # front: with --blend-swap they trade places, so a fixed draw order composes one of the two images wrongly.
    aegis_add_golden_test(
        aegis-test-golden-scene-blend
        REFERENCE scene-blend.png
        ARGS --headless --scene --blend --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-blend-gpu-driven
        REFERENCE scene-blend-gpu-driven.png
        ARGS --headless --gpu-driven --blend --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-blend-swap
        REFERENCE scene-blend-swap.png
        ARGS --headless --scene --blend-swap --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-blend-swap-gpu-driven
        REFERENCE scene-blend-swap-gpu-driven.png
        ARGS --headless --gpu-driven --blend-swap --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # The same cubes adding their light: they brighten the helmet and each other, with no visible order.
    aegis_add_golden_test(
        aegis-test-golden-scene-blend-additive
        REFERENCE scene-blend-additive.png
        ARGS --headless --scene --blend-additive --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-blend-additive-gpu-driven
        REFERENCE scene-blend-additive-gpu-driven.png
        ARGS --headless --gpu-driven --blend-additive --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # Billboards in front of the helmet: a cut-out green icon, an orange square that blooms and a blue beam along its
    # entity's forward axis, from the lower left up to the right.
    aegis_add_golden_test(
        aegis-test-golden-scene-billboards
        REFERENCE scene-billboards.png
        ARGS --headless --scene --billboards --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-billboards-gpu-driven
        REFERENCE scene-billboards-gpu-driven.png
        ARGS --headless --gpu-driven --scene --billboards --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # A column of smoke that grows and fades on the left of the helmet, and a fountain of sparks on its right whose burst
    # is falling. A run steps the world by a fixed time, so the last frame always holds the same particles.
    aegis_add_golden_test(
        aegis-test-golden-scene-particles
        REFERENCE scene-particles.png
        ARGS --headless --scene --particles --frames 60 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-particles-gpu-driven
        REFERENCE scene-particles-gpu-driven.png
        ARGS --headless --gpu-driven --scene --particles --frames 60 --no-overlay
        LABELS mesh-shaders
    )
    # An orange cube with a ViewModel, whole in front of the wall that it reaches through.
    aegis_add_golden_test(
        aegis-test-golden-scene-view-model
        REFERENCE scene-view-model.png
        ARGS --headless --scene --view-model --frames 60 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-view-model-gpu-driven
        REFERENCE scene-view-model-gpu-driven.png
        ARGS --headless --gpu-driven --scene --view-model --frames 60 --no-overlay
        LABELS mesh-shaders
    )
    # A painting that ends at the edge of a cube, none of it on the face beside, over a turned metal plate whose studs catch
    # the light.
    aegis_add_golden_test(
        aegis-test-golden-scene-decals
        REFERENCE scene-decals.png
        ARGS --headless --scene --decals --frames 60 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-decals-gpu-driven
        REFERENCE scene-decals-gpu-driven.png
        ARGS --headless --gpu-driven --scene --decals --frames 60 --no-overlay
        LABELS mesh-shaders
    )
    # An orange cube over the visor, whose glow spreads past its edges.
    aegis_add_golden_test(
        aegis-test-golden-scene-emissive
        REFERENCE scene-emissive.png
        ARGS --headless --scene --emissive --frames 60 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-emissive-gpu-driven
        REFERENCE scene-emissive-gpu-driven.png
        ARGS --headless --gpu-driven --scene --emissive --frames 60 --no-overlay
        LABELS mesh-shaders
    )
    # Rendered with the main camera's PostProcess after the graph was rebuilt: not the plain scene's image.
    aegis_add_golden_test(
        aegis-test-golden-scene-post-process
        REFERENCE scene-post-process.png
        ARGS --headless --scene --post-process --frames 120 --no-overlay
    )
    # The same settings from post-process volumes (#377): exactly the main camera's frame.
    aegis_add_golden_test(
        aegis-test-golden-scene-post-process-volume
        REFERENCE scene-post-process.png
        ARGS --headless --scene --post-process-volume --frames 120 --no-overlay
    )
    # --post-process's frame graded: warmer, flatter in color and darker at the corners than scene-post-process.png.
    aegis_add_golden_test(
        aegis-test-golden-scene-color-grading
        REFERENCE scene-color-grading.png
        ARGS --headless --scene --post-process --color-grading --frames 120 --no-overlay
    )
    # --post-process's frame through the engine's neutral color lookup table: unchanged but for rounding, which may move
    # more pixels by 1 than --reference's root mean square allows.
    aegis_add_golden_test(
        aegis-test-golden-scene-color-lut-neutral
        REFERENCE scene-post-process.png
        TOLERANCE 1
        ARGS --headless --scene --post-process --color-lut neutral_lut.png --frames 120 --no-overlay
    )
    # --post-process's frame through the samples' warm_lut.png: warmer, with crushed blacks.
    aegis_add_golden_test(
        aegis-test-golden-scene-color-lut
        REFERENCE scene-color-lut.png
        ARGS
            --headless
            --scene
            --post-process
            --color-lut
            materials/textures/warm_lut.png
            --frames
            120
            --no-overlay
    )
    # The helmet tinted by the height fog, the horizon fogged and the sky glowing towards the sun, low on the frame's right.
    aegis_add_golden_test(
        aegis-test-golden-scene-fog
        REFERENCE scene-fog.png
        ARGS --headless --scene --fog --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-fog-gpu-driven
        REFERENCE scene-fog-gpu-driven.png
        ARGS --headless --gpu-driven --scene --fog --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # Back on the main world after the second one rendered, the last frame is the plain scene's. 360 frames: the 120 after
    # the switch back (a camera cut) let temporal AA converge to the plain run's frame exactly.
    aegis_add_golden_test(
        aegis-test-golden-scene-worlds
        REFERENCE scene.png
        ARGS --headless --scene --worlds --frames 360 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-scene-worlds-gpu-driven
        REFERENCE scene-gpu-driven.png
        ARGS --headless --gpu-driven --worlds --frames 360 --no-overlay
        LABELS mesh-shaders
    )
    # Auto exposure (#499): Sponza under a midday sun, the camera held in an arcade, moved into the sunlit courtyard and held
    # there; the end of each hold averages within half a stop of middle grey, on both paths. The holds and the move are
    # 15 frames each (tests/device/test.cppm): 47 frames, one more than the least --auto-exposure accepts, so the
    # courtyard's checked frame (the last but one) ends a full hold. Sponza costs 0.3-0.4 s a frame on lavapipe (#602).
    # Without a golden label, these are also Sponza's runs in CI's lavapipe job, which build its masked pipelines under
    # validation on both paths (game-examples-smoke renders it on the GPU-driven path too).
    aegis_add_device_test(
        aegis-test-scene-auto-exposure
        ARGS --headless --auto-exposure --no-overlay --frames 47
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-auto-exposure
        ARGS --headless --gpu-driven --auto-exposure --no-overlay --frames 47
        LABELS mesh-shaders
    )
    # Sponza's masked, double-sided materials (foliage, #135): cut out by their alpha, both sides drawn.
    aegis_add_golden_test(
        aegis-test-golden-sponza
        REFERENCE sponza.png
        ARGS --headless --scene-file scenes/sponza.scene --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-sponza-gpu-driven
        REFERENCE sponza-gpu-driven.png
        ARGS --headless --gpu-driven --scene-file scenes/sponza.scene --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    # A scene that sets its look by area (#991): Sponza seen from its courtyard through a warm scene-wide volume (white
    # balance, the warm lookup table, a vignette, auto exposure), with the cool arcade volume beside the camera but out
    # of its reach, and height fog that thins with height and glows towards the low sun down the courtyard. The plain runs
    # are lavapipe's: validation of the volumes, the fog and the table on Sponza, 30 frames to keep its shard short.
    aegis_add_golden_test(
        aegis-test-golden-look
        REFERENCE look.png
        ARGS --headless --scene-file scenes/look.scene --frames 120 --no-overlay
    )
    aegis_add_golden_test(
        aegis-test-golden-look-gpu-driven
        REFERENCE look-gpu-driven.png
        ARGS --headless --gpu-driven --scene-file scenes/look.scene --frames 120 --no-overlay
        LABELS mesh-shaders
    )
    aegis_add_device_test(
        aegis-test-scene-look
        ARGS --headless --scene-file scenes/look.scene --frames 30 --no-overlay
    )
    aegis_add_device_test(
        aegis-test-scene-gpu-driven-look
        ARGS --headless --gpu-driven --scene-file scenes/look.scene --frames 30 --no-overlay
        LABELS mesh-shaders
    )
    # Point light shadows (#520): a shadowed point light inside a room, with a caster for each cube face of its shadow
    # and a pillar whose shadow crosses a face edge, plus a second shadowed point light and a third past the budget.
    foreach(path IN ITEMS cpu gpu-driven)
        if(path STREQUAL "gpu-driven")
            set(path_args --gpu-driven)
            set(path_labels mesh-shaders)
            set(path_suffix -gpu-driven)
        else()
            set(path_args)
            set(path_labels)
            set(path_suffix)
        endif()
        aegis_add_golden_test(
            aegis-test-golden-point-shadows${path_suffix}
            REFERENCE point-shadows${path_suffix}.png
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/tests/point_shadows.scene
                --frames
                120
                --no-overlay
            LABELS ${path_labels}
        )
        # Normal maps with authored tangents (#661): Khronos' NormalTangentMirrorTest, whose mirrored-UV cells must
        # match its plain ones, beside an instance of it mirrored by a negative scale.
        aegis_add_golden_test(
            aegis-test-golden-normal-tangent-mirror${path_suffix}
            REFERENCE normal-tangent-mirror${path_suffix}.png
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/tests/normal_tangent_mirror.scene
                --frames
                120
                --no-overlay
            LABELS ${path_labels}
        )
        # Skeletal and node animation (#737): Khronos' Fox walking, skinned on the GPU, with a teapot attached to its
        # head joint and its deforming shadow, beside BoxAnimated's node animation. The headless clock's fixed step stops
        # both clips at the same time (120 steps, 2 s) in every run. The run without --compare is lavapipe's.
        aegis_add_device_test(
            aegis-test-scene-animation${path_suffix}
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/animation.scene
                --frames
                120
                --no-overlay
            LABELS ${path_labels}
        )
        aegis_add_golden_test(
            aegis-test-golden-animation${path_suffix}
            REFERENCE animation${path_suffix}.png
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/animation.scene
                --frames
                120
                --no-overlay
            LABELS ${path_labels}
        )
    endforeach()
endif()
