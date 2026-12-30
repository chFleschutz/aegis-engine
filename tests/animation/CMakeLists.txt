aegis_add_test(
    animation
    SOURCES animation_system.test.cpp sampling.test.cpp
    LIBS
        aegis-animation
        aegis-assets-data
        aegis-math
        aegis-reflect
        aegis-serialize
        aegis-test-support
        aegis-world
)
