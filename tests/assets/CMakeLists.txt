aegis_add_test(
    assets
    SOURCES
        animation_import.test.cpp
        asset_database.test.cpp
        asset_id.test.cpp
        asset_ref.test.cpp
        asset_key.test.cpp
        error.test.cpp
        external_images.test.cpp
        gpu_types.test.cpp
        image_data.test.cpp
        import_cache.test.cpp
        material.test.cpp
        material_template.test.cpp
        mesh_blob.test.cpp
        mesh_preprocessor.test.cpp
        model_import.test.cpp
        model_prepare.test.cpp
        pak.test.cpp
        sidecar.test.cpp
        skin_import.test.cpp
        sub_asset_key.test.cpp
        texture_blob.test.cpp
        texture_data.test.cpp
    LIBS
        aegis-assets
        aegis-serialize # The engine content's template files, read as aegis.assets loads them
        aegis-assets-data
        aegis-assets-import # The importers, and the import cache and stores import with them
        aegis-assets-store
        aegis-core
        aegis-math
        aegis-rhi
        aegis-rhi-types
        aegis-test-support
)

# gpu_types.test.cpp compares constants with the Slang sources they mirror.
target_compile_definitions(
    aegis-tests-assets
    PRIVATE AEGIS_TEST_SHADER_SOURCE_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

# sidecar.test.cpp reads the golden sidecar.
target_compile_definitions(
    aegis-tests-assets
    PRIVATE AEGIS_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
)

# asset_database.test.cpp checks the engine content constants against the content folder, and
# material_template.test.cpp its template files against the surface shaders' layouts.
target_compile_definitions(
    aegis-tests-assets
    PRIVATE AEGIS_TEST_CONTENT_DIR="${PROJECT_SOURCE_DIR}/content"
)
if(TARGET compile_shaders)
    target_compile_definitions(
        aegis-tests-assets
        PRIVATE AEGIS_TEST_SHADER_DIR="${PROJECT_BINARY_DIR}/shaders"
    )
    add_dependencies(aegis-tests-assets compile_shaders)
endif()
