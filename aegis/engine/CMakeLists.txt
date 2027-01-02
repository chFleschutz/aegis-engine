add_library(aegis-engine STATIC)
add_library(Aegis::Engine ALIAS aegis-engine)

# PUBLIC, so a game's targets build as C++23 (`import std`) also in a project that builds the engine as a subproject,
# where the engine's CMAKE_CXX_STANDARD doesn't reach
target_compile_features(aegis-engine PUBLIC cxx_std_23)

target_include_directories(aegis-engine PUBLIC ${AEGIS_MODULE_ROOT}/.. ${AEGIS_MODULE_ROOT})

target_include_directories(aegis-engine PRIVATE ${AEGIS_MODULE_ROOT}/..)

target_link_libraries(
    aegis-engine
    PUBLIC
        aegis-animation # aegis.game re-exports it: scripts play, stop and cross-fade an Animator's clips
        aegis-asset-library
        aegis-assets
        aegis-assets-data # UiCanvas names its document by an AssetRef; aegis.game re-exports it
        aegis-assets-store # aegis.game re-exports it
        aegis-audio # aegis.game re-exports it: GameContext::audio, and scripts play sounds
        aegis-core
        aegis-debug-draw # aegis.game re-exports it: scripts draw debug lines
        aegis-math # aegis.game re-exports it
        aegis-particles # aegis.game re-exports it: scripts play and stop particle emitters
        aegis-physics # aegis.game re-exports it: scripts drive characters and query the physics
        aegis-platform
        aegis-reflect
        aegis-render-bridge
        aegis-render-graph
        aegis-render-passes # Engine::setGraphBuild and Shell::buildGraph declare passes
        aegis-renderer
        aegis-rhi
        aegis-world
        aegis-scripting
        aegis-serialize
        aegis-ui # aegis.game re-exports it: scripts reach a canvas's controls
        aegis-ui-render # Presentation owns the canvas passes' source and glyph atlases
)

target_link_libraries(
    aegis-engine
    PRIVATE
        aegis-asset-library-gpu # Engine::createAssets registers the GPU asset types
        aegis-paths # launchGame locates the project
        imgui::imgui # Presentation: the ImGui context and its GLFW backend
        stb-image-write # The headless screenshot
)

target_sources(
    aegis-engine
    PRIVATE
        args.cpp
        camera_cuts.cpp
        canvas_frames.cpp
        device_files.cpp
        frame_limiter.cpp
        frame_timer.cpp
        cook.cpp
        engine.cpp
        game.cpp
        game_types.cpp
        input_router.cpp
        launch.cpp
        player_settings.cpp
        player_store.cpp
        presentation.cpp
        project_file.cpp
        save_folder.cpp
        scene_defaults.cpp
        scene_description.cpp
        ui_canvas.cpp
        world_host.cpp
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                camera_cuts.cppm
                canvas_frames.cppm
                device_files.cppm
                engine.cppm
                frame_limiter.cppm
                frame_timer.cppm
                game.cppm
                game_types.cppm
                input_capture.cppm
                input_router.cppm
                names.cppm
                player_settings.cppm
                player_store.cppm
                project_file.cppm
                save_folder.cppm
                scene_defaults.cppm
                scene_description.cppm
                ui_canvas.cppm
                world_host.cppm
)

if(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    target_link_libraries(aegis-engine PRIVATE ${X11_LIBRARIES})
endif()
