# aegis.assets.data, the CPU side of the assets: it links no GPU library (aegis-rhi-types, not aegis-rhi), so code
# without a GPU (the world, scene files, the editor's documents) links this and not aegis-assets.
add_library(aegis-assets-data STATIC)

target_link_libraries(
    aegis-assets-data
    PUBLIC
        # The importers take a core::JobSystem
        aegis-core
        aegis-math
        # AssetRef is a reflected field kind
        aegis-reflect
        aegis-rhi-types
    PRIVATE fastgltf glaze::glaze ktx meshoptimizer mikktspace stb-image tinyobjloader xxhash
)

target_sources(
    aegis-assets-data
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                animation_clip.cppm
                asset_database.cppm
                audio_clip.cppm
                collision_mesh.cppm
                asset_id.cppm
                asset_key.cppm
                asset_ref.cppm
                asset_store.cppm
                asset_types.cppm
                data.cppm
                embedded_images.cppm
                engine_content.cppm
                error.cppm
                external_images.cppm
                gpu_types.cppm
                image_data.cppm
                import_cache.cppm
                material.cppm
                material_desc.cppm
                mesh_blob.cppm
                mesh_data.cppm
                mesh_preprocessor.cppm
                model.cppm
                model_data.cppm
                pak.cppm
                project_store.cppm
                sidecar.cppm
                skeleton.cppm
                sub_asset_key.cppm
                texture_blob.cppm
                texture_data.cppm
    PRIVATE
        asset_database.cpp
        asset_id.cpp
        embedded_images.cpp
        external_images.cpp
        gltf_import.cpp
        image_data.cpp
        import_cache.cpp
        material.cpp
        material_desc.cpp
        mesh_blob.cpp
        mesh_data.cpp
        mesh_preprocessor.cpp
        model_import.cpp
        obj_import.cpp
        pak.cpp
        project_store.cpp
        sidecar.cpp
        sub_asset_key.cpp
        texture_blob.cpp
        texture_data.cpp
)
