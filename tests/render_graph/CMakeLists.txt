aegis_add_test(
    render_graph
    SOURCES
        array_layers.test.cpp
        buffer_capacity.test.cpp
        declarations.test.cpp
        error.test.cpp
        frustum.test.cpp
        graph_builder.test.cpp
        resource_usage.test.cpp
        schedule.test.cpp
        texture_extent.test.cpp
    LIBS aegis-render-graph aegis-core aegis-math aegis-rhi
)
