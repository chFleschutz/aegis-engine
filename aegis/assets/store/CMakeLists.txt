# aegis.assets.store, the asset stores: the asset database, the store interface, the development store with its import
# cache, the pak, and the mesh and texture blobs they hold (libktx writes and reads the texture's). Like
# aegis-assets-data it links no GPU library. Only what reads a store links it (the asset library, the importers, the
# engine and the editor); code that only names assets links aegis-assets-data.
add_library(aegis-assets-store STATIC)

target_link_libraries(
    aegis-assets-store
    PUBLIC
        aegis-assets-data
        # The importer takes a core::JobSystem
        aegis-core
    PRIVATE aegis-math glaze::glaze ktx xxhash
)

target_sources(
    aegis-assets-store
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                asset_database.cppm
                asset_store.cppm
                external_images.cppm
                import_cache.cppm
                importer.cppm
                mesh_blob.cppm
                model_prepare.cppm
                pak.cppm
                project_store.cppm
                store.cppm
                texture_blob.cppm
    PRIVATE
        asset_database.cpp
        external_images.cpp
        import_cache.cpp
        mesh_blob.cpp
        model_prepare.cpp
        pak.cpp
        project_store.cpp
        texture_blob.cpp
)
