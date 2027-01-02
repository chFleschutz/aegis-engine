add_library(aegis-debug-draw STATIC)

target_sources(
    aegis-debug-draw
    PUBLIC FILE_SET CXX_MODULES BASE_DIRS "${AEGIS_MODULE_ROOT}" FILES debug_draw.cppm
    PRIVATE debug_draw.cpp
)

# PUBLIC: the module interface imports aegis.math and aegis.world.
target_link_libraries(aegis-debug-draw PUBLIC aegis-math aegis-world)
