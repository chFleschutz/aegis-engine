aegis_add_test(
    animation
    SOURCES animation_system.test.cpp sampling.test.cpp
    LIBS
        aegis-animation
        aegis-assets-data
        aegis-core
        aegis-math
        aegis-reflect
        aegis-serialize
        aegis-world
)
