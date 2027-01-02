# The engine's passes, IBL and the shader loader (module aegis.render_passes), which re-exports the frame scene they
# draw (scene/, aegis.render_passes.scene). Depends on compile_shaders (shaders/CMakeLists.txt).
add_subdirectory(scene)

add_library(aegis-render-passes STATIC)

target_link_libraries(
    aegis-render-passes
    PUBLIC
        aegis-assets
        aegis-core
        aegis-math
        aegis-reflect
        aegis-render-graph
        aegis-render-passes-scene
        aegis-renderer
        aegis-rhi
    PRIVATE aegis-paths
)

target_sources(
    aegis-render-passes
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                render_passes.cppm
                ambient_occlusion.cppm
                debug_lines.cppm
                decal_pass.cppm
                default_graph.cppm
                depth.cppm
                draw_order.cppm
                forward_pass.cppm
                geometry_pass.cppm
                gpu_driven.cppm
                gpu_types.cppm
                ground_grid.cppm
                ibl.cppm
                lighting_pass.cppm
                names.cppm
                pass_settings.cppm
                pipeline_cache.cppm
                pipeline_library.cppm
                post_effects.cppm
                render_system.cppm
                scene_update_pass.cppm
                screen_passes.cppm
                shader.cppm
                skinning_pass.cppm
                sprite_render_system.cppm
                static_mesh_render_system.cppm
                texture_inspect.cppm
                ui_pass.cppm
                view_draw_counts.cppm
    PRIVATE
        ambient_occlusion.cpp
        debug_lines.cpp
        decal_pass.cpp
        default_graph.cpp
        draw_order.cpp
        forward_pass.cpp
        geometry_pass.cpp
        gpu_driven.cpp
        ground_grid.cpp
        ibl.cpp
        lighting_pass.cpp
        pass_settings.cpp
        pipeline_library.cpp
        post_effects.cpp
        render_system.cpp
        scene_update_pass.cpp
        screen_passes.cpp
        shader.cpp
        skinning_pass.cpp
        sprite_render_system.cpp
        static_mesh_render_system.cpp
        texture_inspect.cpp
        ui_pass.cpp
        view_draw_counts.cpp
)
