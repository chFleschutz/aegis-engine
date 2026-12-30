aegis_add_test(
    asset_library
    SOURCES
        asset_cache.test.cpp
        asset_library.test.cpp
        cook.test.cpp
        error.test.cpp
        material_file.test.cpp
        model_parts.test.cpp
        staged_loader.test.cpp
    LIBS
        aegis-asset-library
        aegis-asset-library-gpu # loadEngineTemplates
        aegis-audio # AudioSource, whose clip a scene's components name
        aegis-core
        aegis-paths # The engine content and the compiled shaders' layouts
        aegis-assets
        aegis-assets-import # The development store's importers
        aegis-assets-store
        aegis-math
        aegis-reflect
        aegis-rhi-types # rhi::CullMode of a prepared material file
        aegis-serialize
        aegis-ui # The controls a cooked UI document holds
        aegis-world
)

# asset_library.test.cpp and cook.test.cpp copy the mono tone of the audio tests into their projects.
target_compile_definitions(
    aegis-tests-asset_library
    PRIVATE AEGIS_TEST_AUDIO_DIR="${PROJECT_SOURCE_DIR}/tests/audio/data"
)
