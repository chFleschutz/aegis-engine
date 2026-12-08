# aegis.ui.render: the canvas pass, which draws aegis.ui's draw lists onto a view's "Final", and the glyph atlases' images
# (docs/adr/0016-own-retained-ui-for-games-and-editor.md). A module of its own beside aegis.ui, which stays free of rhi.
# Depends on compile_shaders (shaders/CMakeLists.txt) for shaders/ui/canvas.slang.
add_library(aegis-ui-render STATIC)

# PUBLIC: the module interfaces import all of them (aegis.assets.data for the texture keys, aegis.math for the GPU
# types).
target_link_libraries(
    aegis-ui-render
    PUBLIC aegis-assets-data aegis-math aegis-render-graph aegis-render-passes aegis-rhi aegis-ui
)

target_sources(
    aegis-ui-render
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                render.cppm
                canvas_pass.cppm
                canvas_quads.cppm
                canvas_source.cppm
                glyph_atlas_images.cppm
                gpu_types.cppm
    PRIVATE canvas_pass.cpp canvas_quads.cpp glyph_atlas_images.cpp
)
