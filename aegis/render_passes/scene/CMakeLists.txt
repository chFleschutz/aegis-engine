# The frame scene the passes draw: FrameScene, InstanceStore, ViewPlan and the shadow views (module
# aegis.render_passes.scene). Unlike aegis-render-passes it waits for no shader build.
add_library(aegis-render-passes-scene STATIC)

target_link_libraries(
    aegis-render-passes-scene
    PUBLIC
        aegis-assets
        # instance_transform.cppm includes aegis/core/flags.h
        aegis-core
        aegis-math
        aegis-render-graph
        aegis-rhi
)

target_sources(
    aegis-render-passes-scene
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                scene.cppm
                frame_scene.cppm
                instance_store.cppm
                instance_tint.cppm
                instance_transform.cppm
                shadows.cppm
                view_plan.cppm
    PRIVATE frame_scene.cpp instance_store.cpp instance_tint.cpp shadows.cpp view_plan.cpp
)
