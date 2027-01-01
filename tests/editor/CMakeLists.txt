aegis_add_test(
    editor
    SOURCES
        asset_browser.test.cpp
        autosave.test.cpp
        canvas_size.test.cpp
        chord.test.cpp
        color.test.cpp
        commands.test.cpp
        component_text.test.cpp
        console.test.cpp
        context.test.cpp
        drawers.test.cpp
        editor_camera.test.cpp
        edits.test.cpp
        error.test.cpp
        frame_time_history.test.cpp
        graph_resources.test.cpp
        full_viewport.test.cpp
        hierarchy.test.cpp
        image_zoom.test.cpp
        import_settings_document.test.cpp
        inspector.test.cpp
        material_document.test.cpp
        overrides.test.cpp
        palette.test.cpp
        picking.test.cpp
        play.test.cpp
        preferences.test.cpp
        preview_view_pool.test.cpp
        property_model.test.cpp
        recent_picks.test.cpp
        recent_scenes.test.cpp
        scene_document.test.cpp
        scene_file.test.cpp
        selection.test.cpp
        selection_edits.test.cpp
        side_rail.test.cpp
        settled_extent.test.cpp
        skeleton_document.test.cpp
        theme_overrides.test.cpp
        ui_document.test.cpp
        ui_mode.test.cpp
        undo_stack.test.cpp
    LIBS
        aegis-editor-core
        aegis-assets-data
        aegis-core
        aegis-math
        aegis-reflect
        aegis-rhi-types
        aegis-scripting
        aegis-serialize
        aegis-test-support
        aegis-ui
        aegis-world
)

# The editor's documents (aegis.editor.core) and their tests build without the GPU stack (#347): the configure fails if this links it again.
aegis_forbid_links(aegis-tests-editor FORBID vulkan-module GPUOpen::VulkanMemoryAllocator)

# The editor's ImGui layer (aegis.editor): only its pure parts, no ImGui context or device.
aegis_add_test(
    editor-ui
    SOURCES asset_editor.test.cpp options.test.cpp texture_preview.test.cpp view_modes.test.cpp
    LIBS aegis-editor aegis-engine aegis-reflect aegis-render-graph aegis-render-passes aegis-rhi
)
