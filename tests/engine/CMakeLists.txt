aegis_add_test(
    engine
    SOURCES canvas_input.test.cpp graph_build.test.cpp parse_args.test.cpp project_file.test.cpp
    LIBS
        aegis-engine
        aegis-math
        aegis-physics
        aegis-platform
        aegis-render-graph
        aegis-render-passes
        aegis-rhi
        aegis-serialize
        aegis-ui
        aegis-ui-render # The canvas passes' source and atlases
        aegis-world
)
