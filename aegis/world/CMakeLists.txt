add_library(aegis-world STATIC)

target_sources(
    aegis-world
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS "${AEGIS_MODULE_ROOT}"
            FILES
                components.cppm
                entity.cppm
                events.cppm
                game_entity.cppm
                registry.cppm
                render_components.cppm
                types.cppm
                view_model.cppm
                world.cppm
                system.cppm
                time.cppm
                timer.cppm
                systems/camera_system.cppm
                systems/transform_system.cppm
    PRIVATE
        game_entity.cpp
        registry.cpp
        time.cpp
        timer.cpp
        types.cpp
        view_model.cpp
        world.cpp
        systems/camera_system.cpp
        systems/transform_system.cpp
)

# PUBLIC: the module interfaces import aegis.math, :render_components imports aegis.assets.data (not aegis.assets: the
# world links no GPU library),
# :types and :timer import aegis.reflect, the primary interface imports aegis.core (its clock), and they export EnTT's names.
target_link_libraries(
    aegis-world
    PUBLIC aegis-assets-data aegis-core aegis-math aegis-reflect EnTT::EnTT
)
