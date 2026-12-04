# The asset library: loads assets by ID on a device. Its own target so aegis-test can check it without the engine.
add_library(aegis-asset-library STATIC)
target_link_libraries(
    aegis-asset-library
    PUBLIC
        aegis-assets
        aegis-core # AssetCache checks its thread with core::ThreadCheck
        aegis-reflect
        aegis-rhi
        aegis-rhi-types # rhi::CullMode of a prepared material file
        aegis-serialize # AssetLibraryError carries serialize::Error
        aegis-world
    PRIVATE
        # Decodes audio clips and resolves AudioSource's clip
        aegis-audio
        aegis-paths
)
target_sources(
    aegis-asset-library
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                asset_library.cppm
                asset_cache.cppm
                asset_library_error.cppm
                material_file.cppm
                model_parts.cppm
    PRIVATE asset_cache.cpp asset_library.cpp material_file.cpp model_parts.cpp
)
