# The editor's ImGui layer: EditorShell and the panels. Only a game's <Game>-Editor links it (aegis_add_game).
add_library(aegis-editor STATIC)

target_link_libraries(
    aegis-editor
    PUBLIC
        aegis-editor-core
        # The shell it implements
        aegis-engine
        aegis-ui # The controls UI mode picks and drags (Viewport)
        # The viewport's debug lines and the texture preview's inspection, and the passes that draw them
        # (EditorShell::buildGraph)
        aegis-render-graph
        aegis-render-passes
    PRIVATE
        aegis-animation # What a ViewModel moves (viewport.cpp)
        # The project's database the panels and the session read (projectDatabase), the asset files the session
        # writes and the assets an edit resolves (edits.cpp)
        aegis-asset-library
        aegis-assets-data # The state of a UI mode canvas's document
        aegis-assets
        aegis-audio # AudioSource, which gets an icon (viewport.cpp)
        aegis-core
        aegis-math
        aegis-particles # ParticleEmitter, which gets an icon (viewport.cpp)
        aegis-paths # The engine content's fonts
        aegis-reflect
        aegis-renderer
        aegis-rhi
        aegis-scripting
        aegis-serialize # InstanceMember
        aegis-world
        imgui::imgui
        imguizmo
)

# The version Help > About shows
target_compile_definitions(aegis-editor PRIVATE AEGIS_VERSION="${AegisEngine_VERSION}")

target_sources(
    aegis-editor
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                actions.cppm
                asset_editor.cppm
                asset_files.cppm
                control_image.cppm
                edits.cppm
                editor.cppm
                editor_shell.cppm
                import_settings.cppm
                launch.cppm
                lucide.cppm
                options.cppm
                palette.cppm
                panel.cppm
                panels.cppm
                preview_scene.cppm
                session.cppm
                statistics.cppm
                texture_preview.cppm
                theme.cppm
                view_modes.cppm
                viewport.cppm
                widgets.cppm
                workspace.cppm
    PRIVATE
        actions.cpp
        asset_editors/material_editor.cpp
        asset_editors/model_editor.cpp
        asset_editors/skeleton_editor.cpp
        asset_editors/texture_editor.cpp
        asset_editors/ui_document_editor.cpp
        asset_files.cpp
        control_image.cpp
        create_menu.cpp
        edits.cpp
        editor_shell.cpp
        hint.cpp
        import_settings.cpp
        launch.cpp
        options.cpp
        palette.cpp
        panels/about_panel.cpp
        panels/all_entities_panel.cpp
        panels/content_panel.cpp
        panels/console_panel.cpp
        panels/preferences_panel.cpp
        panels/inspector_panel.cpp
        panels/profiler_panel.cpp
        panels/renderer_panel.cpp
        panels/scene_panel.cpp
        panels/shortcuts_panel.cpp
        panels/statistics_panel.cpp
        preview_scene.cpp
        property_grid.cpp
        session.cpp
        statistics.cpp
        texture_preview.cpp
        theme.cpp
        view_modes.cpp
        viewport.cpp
        viewport_ui_mode.cpp
        widgets.cpp
        workspace.cpp
)
