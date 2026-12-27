add_library(aegis-scripting STATIC)

# PUBLIC: the module interfaces import aegis.world, aegis.assets.data, aegis.math, aegis.platform and aegis.reflect.
# PRIVATE: the implementation imports aegis.core.

target_link_libraries(
    aegis-scripting
    PUBLIC aegis-assets-data aegis-math aegis-platform aegis-reflect aegis-world
    PRIVATE aegis-core
)

target_sources(
    aegis-scripting
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS "${AEGIS_MODULE_ROOT}"
            FILES
                scripting.cppm
                game_state.cppm
                input_bindings.cppm
                player_data.cppm
                player_settings.cppm
                save_games.cppm
                scene_changes.cppm
                script.cppm
                script_system.cppm
                movement/kinematic_movement_controller.cppm
    PRIVATE
        game_state.cpp
        player_data.cpp
        save_games.cpp
        scene_changes.cpp
        script.cpp
        script_system.cpp
        movement/kinematic_movement_controller.cpp
)

target_include_directories(aegis-scripting PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
