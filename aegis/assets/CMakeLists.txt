add_subdirectory(data)
add_subdirectory(store)
add_subdirectory(import)

add_library(aegis-assets STATIC)

# aegis.assets, the GPU side: re-exports aegis.assets.data (data/) and aegis.assets.store (store/) and adds the asset
# objects that need a device.
target_link_libraries(
    aegis-assets
    PUBLIC aegis-assets-data aegis-assets-store aegis-math aegis-rhi
    PRIVATE aegis-core
)

target_sources(
    aegis-assets
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                assets.cppm
                defaults.cppm
                environment.cppm
                loader.cppm
                material_block.cppm
                static_mesh.cppm
                texture.cppm
                upload.cppm
    PRIVATE defaults.cpp loader.cpp material_block.cpp static_mesh.cpp texture.cpp
)
