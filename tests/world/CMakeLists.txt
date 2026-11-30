aegis_add_test(
    world
    SOURCES
        events.test.cpp
        fixed_step.test.cpp
        frame_phases.test.cpp
        registry.test.cpp
        world.test.cpp
        stable_id.test.cpp
        transform_system.test.cpp
        types.test.cpp
    LIBS aegis-world aegis-reflect
)
