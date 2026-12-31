# The editor's model: selection, the shared context, the command palette's matching, the editor camera, picking, the inspector's property model, the edits and undo history, scene files and their autosaves, the material files the material editor edits, the skeletons' sockets the skeleton editor edits, the texture editor's zoom, the UI documents' controls, the frame times the Profiler panel graphs, and the rows of the Renderer panel's resource table. No ImGui, no GPU; tested by aegis-tests-editor.
add_library(aegis-editor-core STATIC)

target_link_libraries(
    aegis-editor-core
    PUBLIC
        aegis-assets-data # AlphaMode of material files and their edits, the sockets of skeletons and their edits
        aegis-core
        aegis-math
        aegis-reflect
        aegis-rhi-types # CullMode of material files and their edits
        aegis-serialize # Subtree snapshots of the structural edits, the play copy and scene files
        aegis-ui # The control trees of the edited UI documents, which the editor edits as data and never draws
        aegis-world
    PRIVATE
        aegis-scripting # Attaching and detaching scripts
        glaze::glaze
)

target_sources(
    aegis-editor-core
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                core.cppm
                asset_browser.cppm
                autosave.cppm
                chord.cppm
                color.cppm
                console.cppm
                canvas_size.cppm
                commands.cppm
                component_text.cppm
                context.cppm
                drawers.cppm
                edits.cppm
                error.cppm
                full_viewport.cppm
                editor_camera.cppm
                frame_time_history.cppm
                graph_resources.cppm
                hierarchy.cppm
                image_zoom.cppm
                inspector.cppm
                material_document.cppm
                palette.cppm
                picking.cppm
                play.cppm
                preferences.cppm
                preview_view_pool.cppm
                property_model.cppm
                recent_picks.cppm
                recent_scenes.cppm
                scene_document.cppm
                scene_file.cppm
                selection.cppm
                selection_edits.cppm
                settings_file.cppm
                skeleton_document.cppm
                side_rail.cppm
                settled_extent.cppm
                theme_overrides.cppm
                ui_document.cppm
                ui_mode.cppm
                undo_stack.cppm
    PRIVATE
        asset_browser.cpp
        autosave.cpp
        chord.cpp
        color.cpp
        canvas_size.cpp
        commands.cpp
        component_text.cpp
        console.cpp
        context.cpp
        drawers.cpp
        edits.cpp
        error.cpp
        full_viewport.cpp
        editor_camera.cpp
        frame_time_history.cpp
        graph_resources.cpp
        hierarchy.cpp
        image_zoom.cpp
        inspector.cpp
        material_document.cpp
        palette.cpp
        picking.cpp
        play.cpp
        preferences.cpp
        preview_view_pool.cpp
        property_model.cpp
        recent_picks.cpp
        recent_scenes.cpp
        scene_document.cpp
        scene_file.cpp
        selection.cpp
        selection_edits.cpp
        settings_file.cpp
        skeleton_document.cpp
        side_rail.cpp
        settled_extent.cpp
        theme_overrides.cpp
        ui_document.cpp
        ui_mode.cpp
        undo_stack.cpp
)
