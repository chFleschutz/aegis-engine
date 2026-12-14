aegis_add_test(
    ui_render
    SOURCES canvas_quads.test.cpp gpu_types.test.cpp
    LIBS
        aegis-ui-render
        aegis-assets-data # AssetRef
        aegis-math
        aegis-rhi
        aegis-test-default-font # The default theme's font
        aegis-ui
)
