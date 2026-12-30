# aegis.asset_library.gpu: the GPU asset types of an asset library on a device (registerGpuAssets). Apart from the
# library, so what imports only the library (a game) does not import aegis.rhi.
add_library(aegis-asset-library-gpu STATIC)
target_link_libraries(
    aegis-asset-library-gpu
    PUBLIC aegis-asset-library aegis-assets aegis-assets-store aegis-rhi
    PRIVATE
        aegis-core # Logs a model part larger than the upload budget, and reads the shader layouts
        aegis-paths # The compiled shaders' layouts of the engine templates
        aegis-serialize # Parses the engine templates
)
target_sources(
    aegis-asset-library-gpu
    PUBLIC FILE_SET CXX_MODULES FILES gpu_assets.cppm
    PRIVATE gpu_assets.cpp
)
