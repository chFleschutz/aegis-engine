# Module scanning is enabled here because tests live outside the aegis/ scope that sets it.
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

include(${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake)

# doctest entry point, compiled once and reused by every test executable.
add_library(aegis-test-main STATIC test_main.cpp)
target_link_libraries(aegis-test-main PUBLIC doctest::doctest)

# The engine content's Inter as the UI's default font (default_font.cpp), for the tests that measure text. An object
# library, so its initializer is linked even though nothing names it.
add_library(aegis-test-default-font OBJECT default_font.cpp)
target_link_libraries(aegis-test-default-font PUBLIC aegis-assets-data aegis-paths aegis-ui)

# aegis_add_test(<module> SOURCES <a.cpp> ... LIBS <lib> ...)
# Builds one executable per module linking only that module's library, then registers its
# cases with CTest so `ctest` aggregates across every executable. Each case is labelled with its
# module, so `ctest -L <module>` runs one module (CTest names cases by TEST_CASE, not TEST_SUITE).
# A case that runs past AEGIS_UNIT_TEST_TIMEOUT seconds fails: every commit runs the suite, so it stays fast.
set(AEGIS_UNIT_TEST_TIMEOUT 30)
function(aegis_add_test module)
    cmake_parse_arguments(T "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(aegis-tests-${module} ${T_SOURCES})
    target_link_libraries(aegis-tests-${module} PRIVATE aegis-test-main ${T_LIBS})
    doctest_discover_tests(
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
add_subdirectory(ui)
add_subdirectory(ui_render)
add_subdirectory(world)

# aegis_add_device_test(<name> ARGS <aegis-test args> ... [LABELS <label> ...])
# Registers an aegis-test run that needs a GPU with a Vulkan driver (`ctest -LE device` skips it). It
# exits non-zero on any failed check or validation error. aegis-test returns 77 when the device lacks a
# feature the run needs, which CTest reports as skipped. Extra LABELS name that feature (`mesh-shaders`), or
# `long` for a run that takes 40 s or more on lavapipe: CI runs those in their own shard (tests/README.md).
# The `gpu` resource lock keeps device runs from overlapping when ctest runs tests in parallel.
set(AEGIS_TEST_SKIP_RETURN_CODE 77) # Keep in step with tests/device/test.cppm
function(aegis_add_device_test name)
    cmake_parse_arguments(T "" "" "ARGS;LABELS" ${ARGN})
    add_test(NAME ${name} COMMAND aegis-test ${T_ARGS})
    set_tests_properties(
        ${name}
        PROPERTIES
            LABELS "device;${T_LABELS}"
            RESOURCE_LOCK gpu
            TIMEOUT 300
            SKIP_RETURN_CODE ${AEGIS_TEST_SKIP_RETURN_CODE}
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

    # The harness headless for a fixed number of frames.
    aegis_add_device_test(aegis-test-headless ARGS --headless --frames 600 ${samples_args})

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
    # Reference images: the last frame against tests/device/golden, generated on the dev GPU (see tests/README.md). Local
    # only: the lavapipe CI job runs the other device tests but excludes these with -LE golden, since software
    # rendering differs from the dev GPU (the triangle by 1 per channel, the scenes by up to 176 on ~80k pixels:
    # beyond any tolerance that would still catch a regression). The stats window is left out, its timings
    # change every run.
    aegis_add_device_test(
        aegis-test-golden-triangle
        ARGS
            --headless
            --frames
            120
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/triangle.png
            --tolerance
            0
            ${samples_args}
        LABELS golden
    )
    # The canvas pass (#673) draws a fixed draw list (style boxes, a nine-slice texture, text, a clip) onto a view's
    # "Final", with pixel checks that hold on any driver; engine content only, so it runs without the samples.
    aegis_add_device_test(aegis-test-canvas ARGS --headless --canvas --frames 60)
    aegis_add_device_test(
        aegis-test-golden-canvas
        ARGS
            --headless
            --canvas
            --frames
            60
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/canvas.png
            --tolerance
            0
        LABELS golden
    )
endif()

if(TARGET compile_shaders AND AEGIS_SAMPLES)
    # The same harness rendering a loaded scene through the render graph (aegis.render_graph).
    aegis_add_device_test(aegis-test-scene ARGS --headless --scene --frames 120)
    aegis_add_device_test(
        aegis-test-scene-gpu-driven
        ARGS --headless --gpu-driven --frames 120
        LABELS mesh-shaders
    )
    # Screen-space ambient occlusion turned off (#521): its pass records only a layout change and the lighting reads
    # no AO texture, validation clean.
    aegis_add_device_test(
        aegis-test-scene-no-ambient-occlusion
        ARGS --headless --scene --frames 60 --no-ambient-occlusion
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
    aegis_add_device_test(aegis-test-gameplay ARGS --headless --gameplay LABELS long)
    # At 640x360 it takes 280 s on CI's lavapipe (#778), near the default 300 s
    set_tests_properties(aegis-test-gameplay PROPERTIES TIMEOUT 600)
    # Its last frame (the last run's, at 1/144 s) against a reference that shows the HUD, and that run's frame the pause
    # menu shows in against gameplay-menu.png beside it (see the reference images below).
    aegis_add_device_test(
        aegis-test-golden-gameplay
        ARGS
            --headless
            --gameplay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/gameplay.png
            --tolerance
            0
        LABELS golden long
    )

    # The UI scene (#675): its canvas draws ui/test.ui's title text and button where the layout puts them, a hot reload of
    # the document rebuilds the tree, dropping a change made at run time, and switching the document field to
    # ui/test_alt.ui shows that document instead.
    aegis_add_device_test(aegis-test-ui ARGS --headless --ui)

    # The scene's reference images (see above).
    aegis_add_device_test(
        aegis-test-golden-scene
        ARGS
            --headless
            --scene
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene.png
            --tolerance
            0
        LABELS golden
    )
    aegis_add_device_test(
        aegis-test-golden-scene-gpu-driven
        ARGS
            --headless
            --gpu-driven
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-gpu-driven.png
            --tolerance
            0
        LABELS golden mesh-shaders
    )
    # The helmet mirrored (a scale of -1 on x): it must look like the plain one, not inside out (#171).
    aegis_add_device_test(
        aegis-test-golden-scene-mirrored
        ARGS
            --headless
            --scene
            --mirror
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-mirrored.png
            --tolerance
            0
        LABELS golden
    )
    aegis_add_device_test(
        aegis-test-golden-scene-mirrored-gpu-driven
        ARGS
            --headless
            --gpu-driven
            --mirror
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-mirrored-gpu-driven.png
            --tolerance
            0
        LABELS golden mesh-shaders
    )
    # The two overlapping half-transparent cubes in front of the helmet, lit by the forward pass and composed back to
    # front: with --blend-swap they trade places, so a fixed draw order composes one of the two images wrongly.
    aegis_add_device_test(
        aegis-test-golden-scene-blend
        ARGS
            --headless
            --scene
            --blend
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-blend.png
            --tolerance
            0
        LABELS golden
    )
    aegis_add_device_test(
        aegis-test-golden-scene-blend-gpu-driven
        ARGS
            --headless
            --gpu-driven
            --blend
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-blend-gpu-driven.png
            --tolerance
            0
        LABELS golden mesh-shaders
    )
    aegis_add_device_test(
        aegis-test-golden-scene-blend-swap
        ARGS
            --headless
            --scene
            --blend-swap
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-blend-swap.png
            --tolerance
            0
        LABELS golden
    )
    aegis_add_device_test(
        aegis-test-golden-scene-blend-swap-gpu-driven
        ARGS
            --headless
            --gpu-driven
            --blend-swap
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-blend-swap-gpu-driven.png
            --tolerance
            0
        LABELS golden mesh-shaders
    )
    # Rendered with the main camera's PostProcess after the graph was rebuilt: not the plain scene's image.
    aegis_add_device_test(
        aegis-test-golden-scene-post-process
        ARGS
            --headless
            --scene
            --post-process
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-post-process.png
            --tolerance
            0
        LABELS golden
    )
    # Back on the main world after the second one rendered, the last frame is the plain scene's. 360 frames: the 120 after
    # the switch back (a camera cut) let temporal AA converge to the plain run's frame exactly.
    aegis_add_device_test(
        aegis-test-golden-scene-worlds
        ARGS
            --headless
            --scene
            --worlds
            --frames
            360
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene.png
            --tolerance
            0
        LABELS golden
    )
    aegis_add_device_test(
        aegis-test-golden-scene-worlds-gpu-driven
        ARGS
            --headless
            --gpu-driven
            --worlds
            --frames
            360
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/scene-gpu-driven.png
            --tolerance
            0
        LABELS golden mesh-shaders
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
    aegis_add_device_test(
        aegis-test-golden-sponza
        ARGS
            --headless
            --scene-file
            scenes/sponza.scene
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/sponza.png
            --tolerance
            0
        LABELS golden
    )
    aegis_add_device_test(
        aegis-test-golden-sponza-gpu-driven
        ARGS
            --headless
            --gpu-driven
            --scene-file
            scenes/sponza.scene
            --frames
            120
            --no-overlay
            --compare
            ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/sponza-gpu-driven.png
            --tolerance
            0
        LABELS golden mesh-shaders
    )
    # Point light shadows (#520): a shadowed point light inside a room, with a caster for each cube face of its shadow
    # and a pillar whose shadow crosses a face edge, plus a second shadowed point light and a third past the budget.
    foreach(path IN ITEMS cpu gpu-driven)
        if(path STREQUAL "gpu-driven")
            set(path_args --gpu-driven)
            set(path_labels golden mesh-shaders)
            set(path_run_labels mesh-shaders)
            set(path_suffix -gpu-driven)
        else()
            set(path_args)
            set(path_labels golden)
            set(path_run_labels)
            set(path_suffix)
        endif()
        aegis_add_device_test(
            aegis-test-golden-point-shadows${path_suffix}
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/tests/point_shadows.scene
                --frames
                120
                --no-overlay
                --compare
                ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/point-shadows${path_suffix}.png
                --tolerance
                0
            LABELS ${path_labels}
        )
        # Normal maps with authored tangents (#661): Khronos' NormalTangentMirrorTest, whose mirrored-UV cells must
        # match its plain ones, beside an instance of it mirrored by a negative scale.
        aegis_add_device_test(
            aegis-test-golden-normal-tangent-mirror${path_suffix}
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/tests/normal_tangent_mirror.scene
                --frames
                120
                --no-overlay
                --compare
                ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/normal-tangent-mirror${path_suffix}.png
                --tolerance
                0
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
            LABELS ${path_run_labels}
        )
        aegis_add_device_test(
            aegis-test-golden-animation${path_suffix}
            ARGS
                --headless
                ${path_args}
                --scene-file
                scenes/animation.scene
                --frames
                120
                --no-overlay
                --compare
                ${CMAKE_CURRENT_SOURCE_DIR}/device/golden/animation${path_suffix}.png
                --tolerance
                0
            LABELS ${path_labels}
        )
    endforeach()
endif()
