# aegis.assets.importers, the importers: the decoders behind assets::Importer (aegis.assets.store's :importer). Only what
# imports links it: the development launchers, the tests and the device checks. The decoding libraries are PRIVATE, so
# they reach no other target; tools/check-confined-uses.sh keeps their names out of every other CMake file.
add_library(aegis-assets-import STATIC)

# The decoding libraries. A Shipping game's runtime flavor must link none of them, nor this library: aegis_add_game
# forbids the list (aegis_forbid_links), so a decoder added here is kept out of shipped games too.
set(decoders
    fastgltf
    meshoptimizer
    mikktspace
    stb-image
    tinyobjloader
)
set_property(GLOBAL PROPERTY AEGIS_DECODER_LIBRARIES ${decoders})

target_link_libraries(
    aegis-assets-import
    PUBLIC
        aegis-assets-data
        aegis-assets-store # importer() is an assets::Importer
        aegis-core # importModel takes a core::JobSystem
        aegis-math # MeshPreprocessor's input streams
    PRIVATE ${decoders}
)

target_sources(
    aegis-assets-import
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                import.cppm
                image_import.cppm
                importer.cppm
                mesh_preprocessor.cppm
                model_import.cppm
                texture_import.cppm
    PRIVATE
        gltf_import.cpp
        image_import.cpp
        importer.cpp
        mesh_preprocessor.cpp
        model_import.cpp
        obj_import.cpp
        texture_import.cpp
)
