# aegis.ui: the engine's own retained UI (docs/adr/0016-own-retained-ui-for-games-and-editor.md). Pure logic: the
# control tree, its layout and its scaling, with no world, rhi or render module, so it is testable without a device
# and usable by the editor. Drawing it lives in a module of its own.
add_library(aegis-ui STATIC)

# PUBLIC: the module interfaces import aegis.math and aegis.reflect. aegis.core and aegis.assets.data are for the
# controls to come (logging, a texture's or a font's AssetRef field).
target_link_libraries(aegis-ui PUBLIC aegis-assets-data aegis-core aegis-math aegis-reflect)

target_sources(
    aegis-ui
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                ui.cppm
                containers.cppm
                control.cppm
                control_tree.cppm
                error.cppm
                registration.cppm
    PRIVATE containers.cpp control.cpp control_tree.cpp error.cpp registration.cpp
)
