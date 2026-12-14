# The engine's passes, the frame scene they draw, IBL and the shader loader (module
# aegis.render_passes). Depends on compile_shaders (shaders/CMakeLists.txt).
add_library(aegis-render-passes STATIC)

target_link_libraries(
    aegis-render-passes
    PUBLIC
        aegis-assets
        aegis-core
        aegis-math
        aegis-reflect
        aegis-render-graph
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
                default_graph.cppm
                draw_order.cppm
                forward_pass.cppm
                frame_scene.cppm
                geometry_pass.cppm
                gpu_driven.cppm
                gpu_types.cppm
                ibl.cppm
                instance_store.cppm
                instance_transform.cppm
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
                shadows.cppm
                skinning_pass.cppm
                static_mesh_render_system.cppm
                ui_pass.cppm
                view_draw_counts.cppm
                view_plan.cppm
    PRIVATE
        ambient_occlusion.cpp
        default_graph.cpp
        draw_order.cpp
        forward_pass.cpp
        geometry_pass.cpp
        gpu_driven.cpp
        ibl.cpp
        instance_store.cpp
        lighting_pass.cpp
        pass_settings.cpp
        pipeline_library.cpp
        post_effects.cpp
        render_system.cpp
        scene_update_pass.cpp
        screen_passes.cpp
        shader.cpp
        shadows.cpp
        skinning_pass.cpp
        static_mesh_render_system.cpp
        ui_pass.cpp
        view_draw_counts.cpp
        view_plan.cpp
)
