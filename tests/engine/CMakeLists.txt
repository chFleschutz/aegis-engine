aegis_add_test(
    engine
    SOURCES
        camera_cuts.test.cpp
        canvas_controls.test.cpp
        canvas_input.test.cpp
        cook_main.test.cpp
        development_project.test.cpp
        engine_create.test.cpp
        frame_limit.test.cpp
        game_names.test.cpp
        game_types.test.cpp
        graph_build.test.cpp
        guide_scripts.test.cpp
        guide/door.cpp # The scripting guide's trial: as an agent wrote them from docs/scripting.md alone
        guide/pickup.cpp
        guide/projectile.cpp
        input_requests.test.cpp
        parse_args.test.cpp
        player_settings.test.cpp
        project_file.test.cpp
        ui_asset_loaders.test.cpp
    LIBS
        aegis-asset-library # registerUiAssetLoaders' library
        aegis-assets-data
        aegis-assets-store # The pak the cook writes
        aegis-audio
        aegis-core
        aegis-engine
        aegis-math
        aegis-paths # The engine content, which holds Inter
        aegis-physics
        aegis-platform
        aegis-reflect
        aegis-render-graph
        aegis-render-passes
        aegis-rhi
        aegis-scripting
        aegis-serialize
        aegis-test-support
        aegis-ui
        aegis-ui-render # The canvas passes' source and atlases
        aegis-world
)
