# The frame scene the passes draw: FrameScene, InstanceStore, ViewPlan and the shadow views (module
# aegis.render_passes.scene). Unlike aegis-render-passes it waits for no shader build.
add_library(aegis-render-passes-scene STATIC)

target_link_libraries(
    aegis-render-passes-scene
    PUBLIC aegis-assets aegis-math aegis-render-graph aegis-rhi
    PRIVATE aegis-core
)

target_sources(
    aegis-render-passes-scene
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                scene.cppm
                frame_scene.cppm
                instance_store.cppm
                instance_transform.cppm
                shadows.cppm
                view_plan.cppm
    PRIVATE instance_store.cpp shadows.cpp view_plan.cpp
)
