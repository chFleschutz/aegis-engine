# Native files (scenes, materials, UI documents) through the type registry.
add_library(aegis-serialize STATIC)

# PUBLIC: the module interfaces import aegis.world, aegis.ui, aegis.assets.data (AssetRef), aegis.rhi.types (CullMode)
# and aegis.reflect. PRIVATE: glaze and xxHash stay in .cpp files, only the implementation attaches scripts, logs and writes files,
# material_template.cpp imports aegis.math, and model.cpp aegis.animation (a skinned model's components).
target_link_libraries(
    aegis-serialize
    PUBLIC aegis-assets-data aegis-reflect aegis-rhi-types aegis-ui aegis-world
    PRIVATE aegis-animation aegis-core aegis-math aegis-scripting glaze::glaze xxhash
)

target_sources(
    aegis-serialize
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                serialize.cppm
                document.cppm
                error.cppm
                file.cppm
                json.cppm
                material.cppm
                material_template.cppm
                migration.cppm
                model.cppm
                player_data.cppm
                save_game.cppm
                scene.cppm
                theme.cppm
                ui_document.cppm
    PRIVATE
        document.cpp
        error.cpp
        file.cpp
        json.cpp
        material.cpp
        material_template.cpp
        migration.cpp
        model.cpp
        player_data.cpp
        save_game.cpp
        scene.cpp
        theme.cpp
        ui_document.cpp
)
