add_library(aegis-renderer STATIC)

# PUBLIC: renderer.cppm imports aegis.platform (the window it presents to) and aegis.rhi.
target_link_libraries(aegis-renderer PUBLIC aegis-platform aegis-rhi)

target_sources(
    aegis-renderer
    PUBLIC FILE_SET CXX_MODULES FILES error.cppm renderer.cppm
    PRIVATE renderer.cpp
)
