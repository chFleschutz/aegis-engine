add_executable(aegis-test)

target_sources(
    aegis-test
    PRIVATE FILE_SET CXX_MODULES FILES test.cppm
    PRIVATE
        main.cpp
        harness.cpp
        loaders.cpp
        checks/assets.cpp
        checks/canvas.cpp
        checks/controls.cpp
        checks/debug_lines.cpp
        checks/depth_pyramid.cpp
        checks/game_flow.cpp
        checks/game_flow_sample.cpp
        checks/gameplay.cpp
        checks/graph.cpp
        checks/hot_reload.cpp
        checks/ibl.cpp
        checks/input.cpp
        checks/inspect.cpp
        checks/lighting.cpp
        checks/material_file.cpp
        checks/memory.cpp
        checks/meshlets.cpp
        checks/motion_vectors.cpp
        checks/movement.cpp
        checks/offscreen.cpp
        checks/rhi.cpp
        checks/scene.cpp
        checks/shots.cpp
        checks/skinning.cpp
        checks/ui.cpp
        checks/uploads.cpp
        checks/view_worlds.cpp
        checks/window.cpp
)

target_link_libraries(
    aegis-test
    PRIVATE
        aegis-asset-library
        aegis-asset-library-gpu # Libraries on the test device, and the engine templates
        aegis-assets
        aegis-assets-data # --canvas's texture and font references
        aegis-assets-import # The development store's importers, and loaders.cpp's decoding
        aegis-assets-store
        aegis-audio # --gameplay plays music through a load, --flow through scene changes
        aegis-core
        aegis-engine # --scene runs through the app
        aegis-math
        aegis-particles # --particles's emitters, --shots's sparks
        aegis-paths
        aegis-physics # --gameplay, --movement and --shots read the scene's bodies, characters and colliders
        aegis-platform
        aegis-reflect
        aegis-render-bridge
        aegis-render-graph
        aegis-render-passes
        aegis-renderer
        aegis-rhi
        aegis-scripting # --spawn's script, --flow's scene changes and player data
        aegis-serialize # --material-file's edited copy of the file, --reset-during-load's pending instance
        aegis-test-default-font # --canvas draws text in the default font
        aegis-ui # --canvas's draw list
        aegis-ui-render # --canvas's pass
        aegis-world
        imgui
        stb-image # The reference images
        stb-image-write # --screenshot
)

# --flow, --gameplay, --movement, --shots and --ui play samples' scenes with the Examples game's scripts: its module's objects come along.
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
