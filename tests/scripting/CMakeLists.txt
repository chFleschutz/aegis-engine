aegis_add_test(
    scripting
    SOURCES kinematic_movement_controller.test.cpp script_system.test.cpp
    LIBS
        aegis-scripting
        aegis-assets-data
        aegis-core
        aegis-math
        aegis-platform
        aegis-reflect
        aegis-world
)
