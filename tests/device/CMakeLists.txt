add_executable(aegis-test)

target_sources(
    aegis-test
    PRIVATE
        FILE_SET CXX_MODULES
            FILES test.cppm scene_check.cppm checks/editor/driver.cppm checks/scene/helpers.cppm
    PRIVATE
        main.cpp
        harness.cpp
        loaders.cpp
        scene_check.cpp
        checks/assets.cpp
        checks/canvas.cpp
        checks/controls.cpp
        checks/debug_lines.cpp
        checks/depth_pyramid.cpp
        checks/editor/driver.cpp
        checks/editor/run.cpp
        checks/editor/scripts.cpp
        checks/game_flow.cpp
        checks/game_flow_sample.cpp
        checks/gameplay.cpp
        checks/graph.cpp
        checks/ground_grid.cpp
        checks/hot_reload.cpp
        checks/ibl.cpp
        checks/input.cpp
        checks/inspect.cpp
        checks/lighting.cpp
        checks/locomotion.cpp
        checks/material_file.cpp
        checks/memory.cpp
        checks/meshlets.cpp
        checks/motion_vectors.cpp
        checks/movement.cpp
        checks/offscreen.cpp
        checks/rhi.cpp
        checks/scene.cpp
        checks/scene/auto_exposure.cpp
        checks/scene/billboards.cpp
        checks/scene/blend.cpp
        checks/scene/blend_additive.cpp
        checks/scene/blend_swap.cpp
        checks/scene/cascades.cpp
        checks/scene/color_grading.cpp
        checks/scene/color_lut.cpp
        checks/scene/color_lut_neutral.cpp
        checks/scene/culling.cpp
        checks/scene/debug_draw.cpp
        checks/scene/decals.cpp
        checks/scene/double_sided.cpp
        checks/scene/emissive.cpp
        checks/scene/fog.cpp
        checks/scene/graph_revision.cpp
        checks/scene/helpers.cpp
        checks/scene/hidden.cpp
        checks/scene/late_ready.cpp
        checks/scene/mirrored.cpp
        checks/scene/moving_camera.cpp
        checks/scene/mutation.cpp
        checks/scene/particles.cpp
        checks/scene/post_process.cpp
        checks/scene/post_process_volume.cpp
        checks/scene/reset_during_load.cpp
        checks/scene/save_game.cpp
        checks/scene/shadow_atlas.cpp
        checks/scene/spawn.cpp
        checks/scene/tint.cpp
        checks/scene/unlit.cpp
        checks/scene/unload.cpp
        checks/scene/view.cpp
        checks/scene/view_model.cpp
        checks/scene/views.cpp
        checks/scene/worlds.cpp
        checks/shots.cpp
        checks/skinning.cpp
        checks/targets.cpp
        checks/ui.cpp
        checks/uploads.cpp
        checks/view_worlds.cpp
        checks/window.cpp
)

target_link_libraries(
    aegis-test
    PRIVATE
        aegis-animation # --locomotion reads the Fox's Animator, layer and Pose
        aegis-asset-library
        aegis-asset-library-gpu # Libraries on the test device, and the engine templates
        aegis-assets
        aegis-assets-data # --canvas's texture and font references
        aegis-assets-import # The development store's importers, and loaders.cpp's decoding
        aegis-assets-store
        aegis-audio # --gameplay plays music through a load, --flow through scene changes; --view-worlds a sound
        aegis-core
        aegis-debug-draw # The script of the check "debug-draw"
        aegis-editor # --editor plays its scripts on the editor's shell
        aegis-engine # --scene runs through the app
        aegis-math
        aegis-particles # The emitters of the check "particles", --shots's sparks, --locomotion's dust
        aegis-paths
        aegis-physics # --gameplay, --movement, --shots and --targets read the scene's bodies, characters and colliders
        aegis-platform
        aegis-reflect
        aegis-render-bridge
        aegis-render-graph
        aegis-render-passes
        aegis-renderer
        aegis-rhi
        aegis-scripting # The scripts of the checks "spawn" and "debug-draw", --flow's scene changes and player data, the one --targets's target adds
        aegis-serialize # --material-file's edited copy of the file, the pending instance of the check "reset-during-load"
        aegis-test-default-font # --canvas draws text in the default font
        aegis-test-support # --reference's rule, the folder of --targets's save games
        aegis-ui # --canvas's draw list
        aegis-ui-render # --canvas's pass
        aegis-world
        imgui
        stb-image # The reference images
        stb-image-write # --screenshot
)

# --flow, --gameplay, --locomotion, --movement, --shots, --targets and --ui play samples' scenes with the Examples game's
# scripts: its module's objects come along.
if(AEGIS_SAMPLES)
    target_link_libraries(aegis-test PRIVATE Examples-module)
    target_compile_definitions(aegis-test PRIVATE AEGIS_TEST_EXAMPLES)
endif()

# accumulate.slang and swizzle.slang reach images through the engine's bindless module.
aegis_add_shaders(
    test-shaders
    SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/shader.slang
        ${CMAKE_CURRENT_SOURCE_DIR}/accumulate.slang
        ${CMAKE_CURRENT_SOURCE_DIR}/readback.slang
        ${CMAKE_CURRENT_SOURCE_DIR}/swizzle.slang
    MODULES ${CMAKE_SOURCE_DIR}/shaders/modules/bindless.slang
    INCLUDE_DIRS ${CMAKE_SOURCE_DIR}/shaders
)
set(SHADER_SPIRV "${CMAKE_CURRENT_BINARY_DIR}/shader.slang.spv")
add_dependencies(aegis-test test-shaders)
# The test's own fixture shaders, built next to it (not engine shaders, see aegis.paths).
target_compile_definitions(
    aegis-test
    PRIVATE
        AEGIS_TEST_SHADER_PATH="${SHADER_SPIRV}"
        AEGIS_TEST_ACCUMULATE_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/accumulate.slang.spv"
        AEGIS_TEST_READBACK_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/readback.slang.spv"
        AEGIS_TEST_SWIZZLE_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/swizzle.slang.spv"
)

# The scene checks register themselves (scene_check.cppm), so CTest learns of them from aegis-test: each link writes their
# registrations into a file that ctest includes. Without the shaders there are no device tests (tests/CMakeLists.txt).
if(TARGET compile_shaders)
    set(checks_file "${CMAKE_CURRENT_BINARY_DIR}/scene-checks.cmake")
    set(checks_script "${CMAKE_CURRENT_SOURCE_DIR}/list_checks.cmake")
    add_custom_command(
        TARGET aegis-test
        POST_BUILD
        COMMAND
            "${CMAKE_COMMAND}" -DPROGRAM=$<TARGET_FILE:aegis-test> -DOUTPUT=${checks_file}
            -DBUILD_TYPE=${CMAKE_BUILD_TYPE} -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/golden
            -DSAMPLES=${AEGIS_SAMPLES} -P "${checks_script}"
        VERBATIM
    )
    set_property(TARGET aegis-test APPEND PROPERTY LINK_DEPENDS "${checks_script}")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${checks_file}")
    # Until the first link, one test that fails. Only then: rewriting the file would lose the checks until the next link.
    # The label `device` keeps it out of the runs that build no aegis-test (CI's sanitizers).
    if(NOT EXISTS "${checks_file}")
        file(
            WRITE "${checks_file}"
            "add_test(aegis-test-checks_NOT_BUILT [==[${CMAKE_COMMAND}]==] -E false)\n"
            "set_tests_properties(aegis-test-checks_NOT_BUILT PROPERTIES LABELS device)\n"
        )
    endif()
endif()
