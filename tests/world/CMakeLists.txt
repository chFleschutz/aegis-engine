aegis_add_test(
    world
    SOURCES
        camera_system.test.cpp
        events.test.cpp
        fixed_step.test.cpp
        frame_phases.test.cpp
        game_entity.test.cpp
        registry.test.cpp
        world.test.cpp
        stable_id.test.cpp
        timer.test.cpp
        transform_system.test.cpp
        types.test.cpp
        view_model.test.cpp
    LIBS aegis-world aegis-reflect aegis-core aegis-math aegis-test-support
)

# The world and its tests build without the GPU stack (#347): the configure fails if this links it again.
aegis_forbid_links(aegis-tests-world FORBID vulkan-module GPUOpen::VulkanMemoryAllocator)
