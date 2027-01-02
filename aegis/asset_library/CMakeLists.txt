# The asset library: loads assets by ID. Its own target so aegis-test can check it without the engine. It needs no
# device: the GPU asset types come from aegis.asset_library.gpu (gpu/).
add_library(aegis-asset-library STATIC)
target_link_libraries(
    aegis-asset-library
    PUBLIC
        aegis-assets-data
        aegis-assets-store # AssetLibrary is created on an assets::AssetStore
        aegis-core # AssetCache checks its thread with core::ThreadCheck
        aegis-reflect
        aegis-rhi-types # rhi::CullMode of a prepared material file
        aegis-serialize # AssetLibraryError carries serialize::Error
        aegis-world
    PRIVATE
        # Decodes audio clips and resolves AudioSource's clip
        aegis-audio
        aegis-math # A material file's vectors
        aegis-paths
        aegis-ui # The cook reads the fonts and textures of UI documents' and themes' styles
)
target_sources(
    aegis-asset-library
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                asset_library.cppm
                asset_cache.cppm
                asset_library_error.cppm
                load_queue.cppm
                material_file.cppm
                model_parts.cppm
                staged_loader.cppm
                typed_asset_id.cppm
    PRIVATE
        asset_cache.cpp
        asset_library.cpp
        cook.cpp
        load_queue.cpp
        material_file.cpp
        model_parts.cpp
)

add_subdirectory(gpu)
