aegis_add_test(
    render_graph
    SOURCES
        declarations.test.cpp
        error.test.cpp
        frustum.test.cpp
        graph_builder.test.cpp
        resource_usage.test.cpp
        schedule.test.cpp
        texture_extent.test.cpp
    LIBS aegis-render-graph aegis-core aegis-math aegis-rhi
)
