aegis_add_test(
    physics
    SOURCES
        character.test.cpp
        components.test.cpp
        contacts.test.cpp
        forces.test.cpp
        layers.test.cpp
        mesh_shapes.test.cpp
        physics_system.test.cpp
        queries.test.cpp
        refused_calls.test.cpp
        spawned_bodies.test.cpp
        waiting_bodies.test.cpp
    LIBS
        aegis-asset-library # Reserves collision mesh slots and fills them later
        aegis-assets-data
        aegis-physics
        aegis-scripting
        aegis-serialize
        aegis-world
        aegis-reflect
        aegis-math
        aegis-test-support
)

# physics_system.test.cpp reads the golden save game.
target_compile_definitions(
    aegis-tests-physics
    PRIVATE AEGIS_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
)
