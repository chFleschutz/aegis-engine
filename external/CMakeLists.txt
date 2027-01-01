# No subproject installs anything: `cmake --install` lays out the Shipping games and nothing else
# (cmake/AegisGame.cmake). Each is turned off through its own option, or added EXCLUDE_FROM_ALL when it has none (its
# targets then build only where something links them).
set(ENTT_INCLUDE_HEADERS ON)
set(ENTT_INSTALL OFF)
add_subdirectory(entt)

# enkiTS: the task scheduler behind core::JobSystem. Its scheduler only, built here instead of through its CMakeLists.txt,
# which adds the C interface and the examples; include TaskScheduler.h only in aegis-core's .cpp files.
add_library(enkits STATIC enkits/src/TaskScheduler.cpp)
target_include_directories(enkits SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/enkits/src)
find_package(Threads REQUIRED)
target_link_libraries(enkits PUBLIC Threads::Threads)
# Upstream code: no warnings of ours.
set_target_properties(enkits PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(enkits PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)

set(FASTGLTF_COMPILE_AS_CPP20 ON)
add_subdirectory(fastgltf EXCLUDE_FROM_ALL)
# Development (cmake/AegisBuildTypes.cmake) turns simdjson's development checks into `__assume`s with
# side effects, which Clang warns about and fastgltf builds with its own -Werror.
target_compile_options(
    fastgltf
    PRIVATE $<$<AND:$<CONFIG:Development>,$<CXX_COMPILER_ID:Clang>>:-Wno-assume>
)

set(GLFW_BUILD_DOCS OFF)
set(GLFW_INSTALL OFF)
add_subdirectory(glfw)

set(GLM_BUILD_INSTALL OFF)
add_subdirectory(glm)

# No prototypes: ImGui's Vulkan backend keeps its own function pointers, which render_graph::UiPass
# fills through the RHI's instance (ImGui_ImplVulkan_LoadFunctions).
add_subdirectory(imgui)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
# Debug and Development: ImGui reports its items to glue/imgui_test_hooks.cpp, by which aegis-test --editor finds them by
# their labels (tests/README.md, "Editor scripts"). PUBLIC, as the definition changes what imgui_internal.h declares.
target_compile_definitions(imgui PUBLIC $<$<CONFIG:Debug,Development>:IMGUI_ENABLE_TEST_ENGINE>)
target_sources(
    imgui
    PRIVATE $<$<CONFIG:Debug,Development>:${CMAKE_CURRENT_SOURCE_DIR}/glue/imgui_test_hooks.cpp>
)
target_include_directories(imgui SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/glue)

add_subdirectory(imguizmo)
# Its CMakeLists.txt asks for C++20; CMake would then build a second std module just for it, with
# -std=gnu++20. Building it as C++23, like everything else, shares the one std module.
set_target_properties(imguizmo PROPERTIES CXX_STANDARD 23)

# libktx's KTX2 reader and writer: the part of KTX-Software in ktx/ (tools/update-ktx.sh), built here
# instead of through its CMakeLists.txt, which needs the whole repository. glue/ktx_stubs.c stands in for the zlib and
# KTX1 code it leaves out; version.h is what upstream's build generates. Its zstd supercompression is zstd's own.
file(STRINGS ktx/IMPORTED_VERSION KTX_IMPORTED_VERSION LIMIT_COUNT 1)
file(
    CONFIGURE
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/ktx-generated/version.h
    CONTENT
        "#define LIBKTX_VERSION ${KTX_IMPORTED_VERSION}\n#define LIBKTX_DEFAULT_VERSION v4.0.__default__\n"
)
add_library(
    ktx
    STATIC
    glue/ktx_stubs.c
    ktx/lib/checkheader.c
    ktx/lib/filestream.c
    ktx/lib/hashlist.c
    ktx/lib/memstream.c
    ktx/lib/strings.c
    ktx/lib/swap.c
    ktx/lib/texture.c
    ktx/lib/texture2.c
    ktx/lib/vkformat_check.c
    ktx/lib/vkformat_check_variant.c
    ktx/lib/vkformat_typesize.c
    ktx/lib/writer2.c
    ktx/external/dfdutils/colourspaces.c
    ktx/external/dfdutils/createdfd.c
    ktx/external/dfdutils/interpretdfd.c
    ktx/external/dfdutils/queries.c
    ktx/external/dfdutils/vk2dfd.c
)
target_include_directories(ktx SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ktx/include)
target_include_directories(
    ktx
    PRIVATE
        ${CMAKE_CURRENT_BINARY_DIR}/ktx-generated
        ktx/lib
        ktx/other_include
        ktx/external
        ktx/utils
)
target_compile_definitions(
    ktx
    PUBLIC KHRONOS_STATIC
    PRIVATE LIBKTX KTX_FEATURE_KTX2 KTX_FEATURE_WRITE KTX_OMIT_VULKAN=1
)
target_link_libraries(ktx PRIVATE libzstd_static)
# Upstream code: no warnings of ours, so a new compiler's warning does not fail the build.
set_target_properties(ktx PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(ktx PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)

set(MESHOPT_INSTALL OFF)
add_subdirectory(meshoptimizer)

# stb is header-only, one target per use, so a shipped game links no image decoder:
# - stb-image: stb_image, compiled once here. The importers' decoder (aegis-assets-import), and the tools and tests that
#   read PNGs (aegis-test, aegis-make-icon); tools/check-confined-uses.sh keeps it there.
# - stb-truetype: aegis.ui's font reader (include it only in aegis-ui's .cpp files); ImGui builds its own copy with
#   STBTT_STATIC, so the two don't clash.
# - stb-image-write: the include path only; each user defines STB_IMAGE_WRITE_IMPLEMENTATION in one .cpp of its own.
add_library(stb-image STATIC glue/stb_image_impl.cpp)
target_include_directories(stb-image SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(stb-truetype STATIC glue/stb_truetype_impl.cpp)
target_include_directories(stb-truetype SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(stb-image-write INTERFACE)
target_include_directories(stb-image-write SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

add_subdirectory(tinyobjloader EXCLUDE_FROM_ALL)

set(VMA_ENABLE_INSTALL OFF)
add_subdirectory(vma)

set(DOCTEST_WITH_TESTS OFF)
set(DOCTEST_NO_INSTALL ON)
# tests/test_main.cpp compiles doctest's main once; its prebuilt doctest_with_main (~30 TUs) goes unused.
set(DOCTEST_WITH_MAIN_IN_STATIC_LIB OFF)
add_subdirectory(doctest)

# glaze is header-only; its templates are heavy, so only .cpp files include it.
set(glaze_DEVELOPER_MODE OFF)
set(glaze_BUILD_EXAMPLES OFF)
set(glaze_INSTALL OFF)
add_subdirectory(glaze)

# xxHash: XXH3_64 for entity ID derivation and cache keys. Its implementation is compiled once here;
# include xxhash.h only in .cpp files.
add_library(xxhash STATIC glue/xxhash_impl.c)
target_include_directories(xxhash SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/xxhash)

# MikkTSpace: tangents for meshes without authored ones (MeshPreprocessor). Include mikktspace.h only in .cpp files.
add_library(mikktspace STATIC mikktspace/mikktspace.c)
target_include_directories(mikktspace SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/mikktspace)
# Upstream code: no warnings of ours.
set_target_properties(mikktspace PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(mikktspace PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
target_link_libraries(mikktspace PRIVATE $<$<PLATFORM_ID:Linux>:m>)

# miniaudio: aegis.audio's device, mixing and decoding (WAV, and Ogg Vorbis through stb_vorbis). Its implementation
# is compiled once here, without MP3 and FLAC; include miniaudio.h only in .cpp files of aegis.audio.
add_library(miniaudio STATIC glue/miniaudio_impl.c)
target_include_directories(miniaudio SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/miniaudio)
target_compile_definitions(miniaudio PUBLIC MA_NO_MP3 MA_NO_FLAC)
# Upstream code: no warnings of ours.
set_target_properties(miniaudio PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(miniaudio PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
# Linux: miniaudio loads its backends (ALSA, PulseAudio, JACK) with dlopen.
target_link_libraries(miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS} $<$<PLATFORM_ID:Linux>:m>)

# zstd: libktx's supercompression. The static library only; its CMakeLists.txt is in build/cmake.
set(ZSTD_BUILD_STATIC ON)
set(ZSTD_BUILD_SHARED OFF)
set(ZSTD_BUILD_PROGRAMS OFF)
set(ZSTD_BUILD_TESTS OFF)
set(ZSTD_LEGACY_SUPPORT OFF)
set(ZSTD_MULTITHREAD_SUPPORT OFF)
add_subdirectory(zstd/build/cmake EXCLUDE_FROM_ALL)
# Upstream code, like libktx: no warnings of ours.
set_target_properties(libzstd_static PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(libzstd_static PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)

# Jolt Physics: aegis.physics's rigid bodies, built through its own CMake (Build/), which adds only the Jolt library when
# it is not the top-level project. Its public defines (JPH_DEBUG, JPH_ENABLE_ASSERTS, JPH_OBJECT_STREAM, the SIMD levels,
# ...) must match between the library and its users, so they come only from the Jolt target's usage requirements: link
# it, never set a JPH_ define by hand. No GPU compute (it would build its own Vulkan code), debug renderer, profiler,
# install rules or flag overrides of its own (our presets set the flags).
set(OVERRIDE_CXX_FLAGS OFF)
set(ENABLE_ALL_WARNINGS OFF)
set(INTERPROCEDURAL_OPTIMIZATION OFF)
set(GENERATE_DEBUG_SYMBOLS OFF)
set(ENABLE_INSTALL OFF)
set(JPH_USE_DX12 OFF)
set(JPH_USE_VK OFF)
set(JPH_USE_MTL OFF)
set(JPH_USE_CPU_COMPUTE OFF)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF)
# Asserts follow ours: on in Debug and Development, off in Release and Shipping.
if(CMAKE_BUILD_TYPE MATCHES "^(Release|Shipping)$")
    set(USE_ASSERTS OFF)
else()
    set(USE_ASSERTS ON)
endif()
add_subdirectory(jolt/Build EXCLUDE_FROM_ALL)
# Upstream code: no warnings of ours.
set_target_properties(Jolt PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(Jolt PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
# Jolt's compile options leave its usage requirements: passed on to its users, they would also compile aegis.physics's
# module interfaces, which include no Jolt, with other flags than their importers, and CMake would build a second BMI of
# them for each importer (an extra build, and a Clang crash once). Its instruction-set flags (-mavx2, -mfpmath=sse,
# /arch:AVX2, ...) go with its JPH_USE_* defines, as its headers use those intrinsics, so they move onto
# JOLT_SOURCE_COMPILE_OPTIONS, which every aegis.physics implementation file takes (PHYSICS_SOURCES in
# aegis/physics/CMakeLists.txt). -pthread (Linux) stays a link option: glibc needs it at link time, not to compile.
get_target_property(JOLT_INTERFACE_OPTIONS Jolt INTERFACE_COMPILE_OPTIONS)
list(FILTER JOLT_INTERFACE_OPTIONS INCLUDE REGEX "^(-m|/arch:)")
# No fused multiply-adds but the ones Jolt writes as intrinsics. With -mfma, Clang fuses a * b + c by default, which
# rounds differently: aegis.physics's copies of inline functions that other targets compile too (aegis.math's) would
# give other results than theirs, and the linker keeps one copy of each, whichever object comes first.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    list(APPEND JOLT_INTERFACE_OPTIONS -ffp-contract=off)
endif()
set_target_properties(
    Jolt
    PROPERTIES INTERFACE_COMPILE_OPTIONS "" JOLT_SOURCE_COMPILE_OPTIONS "${JOLT_INTERFACE_OPTIONS}"
)
