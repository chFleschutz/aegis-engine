aegis_add_test(
    serialize
    SOURCES
        file.test.cpp
        json.test.cpp
        material.test.cpp
        material_template.test.cpp
        migration.test.cpp
        model.test.cpp
        player_data.test.cpp
        save_game.test.cpp
        scene.test.cpp
        scene_instance.test.cpp
        scene_override.test.cpp
        script_spawn.test.cpp
        state_field.test.cpp
        subtree.test.cpp
        theme.test.cpp
        ui_document.test.cpp
    LIBS
        aegis-serialize
        aegis-animation
        aegis-platform
        aegis-scripting
        aegis-ui
        aegis-world
        aegis-reflect
        aegis-assets-data
        aegis-rhi-types
        aegis-math
        aegis-core
        aegis-test-support
)

# Scene and material files and their tests build without the GPU stack (#347): the configure fails if this links it again.
aegis_forbid_links(aegis-tests-serialize FORBID vulkan-module GPUOpen::VulkanMemoryAllocator)

# scene.test.cpp, save_game.test.cpp, material.test.cpp and ui_document.test.cpp read the golden files.
target_compile_definitions(
    aegis-tests-serialize
    PRIVATE AEGIS_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
)
