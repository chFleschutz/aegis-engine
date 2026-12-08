aegis_add_test(
    engine
    SOURCES graph_build.test.cpp parse_args.test.cpp project_file.test.cpp
    LIBS
        aegis-engine
        aegis-physics
        aegis-platform
        aegis-render-graph
        aegis-render-passes
        aegis-rhi
        aegis-serialize
        aegis-ui-render # The canvas passes' source and atlases
)
