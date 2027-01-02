add_library(aegis-animation STATIC)

target_sources(
    aegis-animation
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS "${AEGIS_MODULE_ROOT}"
            FILES
                animation.cppm
                animation_system.cppm
                animation_system_impl.cppm
                components.cppm
                sampling.cppm
                skinned_mesh_renderer.cppm
    PRIVATE
        animation_layers.cpp
        animation_system.cpp
        clip_events.cpp
        components.cpp
        joint_attachments.cpp
        sampling.cpp
)

# PUBLIC: the module interfaces import aegis.assets.data, aegis.math, aegis.reflect and aegis.world.
# PRIVATE: only the .cpp files log through aegis.core.
target_link_libraries(
    aegis-animation
    PUBLIC aegis-assets-data aegis-math aegis-reflect aegis-world
    PRIVATE aegis-core
)
