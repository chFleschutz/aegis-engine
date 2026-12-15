# aegis-bench-ui: aegis.ui's per-frame layout, draw and quad packing on a tree of a few hundred controls, without a
# device. Built only with -DAEGIS_BUILD_BENCHMARKS=ON and never part of ctest: timings are not a test.
# Module scanning is enabled here because the tool lives outside the aegis/ scope that sets it.
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

add_executable(aegis-bench-ui bench_ui.cpp)
target_link_libraries(
    aegis-bench-ui
    PRIVATE
        aegis-assets-data
        aegis-math
        aegis-paths # The engine content's Inter
        aegis-ui
        aegis-ui-render # detail::packCanvasQuads, which needs no device
)
