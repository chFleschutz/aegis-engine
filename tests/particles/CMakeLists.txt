aegis_add_test(
    particles
    SOURCES particle_emitter.test.cpp particle_system.test.cpp random.test.cpp simulation.test.cpp
    LIBS
        aegis-particles
        aegis-assets-data
        aegis-math
        aegis-reflect
        aegis-serialize # particle_emitter.test.cpp writes and reads a scene file
        aegis-test-support # particle_system.test.cpp captures the log
        aegis-world
)
