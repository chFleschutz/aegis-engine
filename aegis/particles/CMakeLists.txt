add_library(aegis-particles STATIC)

target_sources(
    aegis-particles
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS "${AEGIS_MODULE_ROOT}"
            FILES particle_emitter.cppm particles.cppm random.cppm simulation.cppm
    PRIVATE particle_emitter.cpp simulation.cpp
)

# PUBLIC: the module interfaces import aegis.assets.data (Texture), aegis.math, aegis.reflect and aegis.world
# (SpriteBlend).
target_link_libraries(aegis-particles PUBLIC aegis-assets-data aegis-math aegis-reflect aegis-world)
