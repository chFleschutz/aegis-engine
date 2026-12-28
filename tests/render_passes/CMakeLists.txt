aegis_add_test(
    render_passes
    SOURCES
        auto_exposure.test.cpp
        color_grading.test.cpp
        debug_lines.test.cpp
        default_graph.test.cpp
        draw_order.test.cpp
        frame_data.test.cpp
        frame_scene_source.test.cpp
        gpu_driven.test.cpp
        gpu_types.test.cpp
        instance_store.test.cpp
        light_clusters.test.cpp
        pass_settings.test.cpp
        pipeline_cache.test.cpp
        pipeline_library.test.cpp
        shadows.test.cpp
        skinned_instance.test.cpp
        skinning_pass.test.cpp
        sprites.test.cpp
        texture_inspect.test.cpp
        view_plan.test.cpp
    LIBS
        aegis-render-passes
        aegis-render-passes-scene
        aegis-assets
        aegis-core
        aegis-math
        aegis-reflect
        aegis-rhi
)

# The checked-in plans of the default graphs (see default_graph.test.cpp).
target_compile_definitions(
    aegis-tests-render_passes
    PRIVATE AEGIS_PLAN_SNAPSHOT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/snapshots"
)
