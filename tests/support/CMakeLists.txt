# What the unit tests of several modules share (test_support): LogCapture and TempFolder. A test executable that
# imports it names aegis-test-support in its LIBS. aegis-test takes compareImages from it (--reference).
add_library(aegis-test-support STATIC)

target_sources(
    aegis-test-support
    PUBLIC FILE_SET CXX_MODULES FILES test_support.cppm
    PRIVATE test_support.cpp
)

# aegis.core stays in test_support.cpp: the interface names no engine type.
target_link_libraries(aegis-test-support PRIVATE aegis-core)

aegis_add_test(support SOURCES compare_images.test.cpp temp_folder.test.cpp LIBS aegis-test-support)
