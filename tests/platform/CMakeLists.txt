aegis_add_test(
    platform
    SOURCES
        error.test.cpp
        glfw_state.test.cpp
        input_map.test.cpp
        input_state.test.cpp
        key_bindings.test.cpp
    LIBS aegis-platform aegis-core aegis-math
)
