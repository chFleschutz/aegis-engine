# aegis.ui: the engine's own retained UI (docs/adr/0016-own-retained-ui-for-games-and-editor.md). Pure logic: the
# control tree, its layout and its scaling, with no world, rhi or render module, so it is testable without a device
# and usable by the editor. Drawing it lives in a module of its own.
add_library(aegis-ui STATIC)

# PUBLIC: the module interfaces import aegis.math and aegis.reflect. aegis.core and aegis.assets.data are for the
# controls to come (logging, a texture's or a font's AssetRef field). PRIVATE: stb_truetype reads fonts, in .cpp files
# only.
target_link_libraries(
    aegis-ui
    PUBLIC aegis-assets-data aegis-core aegis-math aegis-reflect
    PRIVATE stb-truetype
)

target_sources(
    aegis-ui
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                ui.cppm
                containers.cppm
                control.cppm
                control_tree.cppm
                display.cppm
                draw_list.cppm
                drawing.cppm
                error.cppm
                font.cppm
                geometry.cppm
                input.cppm
                interactive.cppm
                item_list.cppm
                label.cppm
                line_edit.cppm
                option_button.cppm
                popup.cppm
                rects.cppm
                registration.cppm
                scroll_bar.cppm
                scroll_container.cppm
                text_layout.cppm
                theme.cppm
                utf8.cppm
    PRIVATE
        containers.cpp
        control.cpp
        control_tree.cpp
        display.cpp
        draw_list.cpp
        error.cpp
        font.cpp
        input.cpp
        interactive.cpp
        item_list.cpp
        label.cpp
        line_edit.cpp
        option_button.cpp
        popup.cpp
        registration.cpp
        scroll_bar.cpp
        scroll_container.cpp
        text_layout.cpp
        theme.cpp
)

# The canvas pass, which draws a control tree's draw list, needs the GPU stack.
add_subdirectory(render)
