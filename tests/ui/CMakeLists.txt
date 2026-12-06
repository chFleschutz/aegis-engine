aegis_add_test(
    ui
    SOURCES control_tree.test.cpp containers.test.cpp registration.test.cpp
    LIBS aegis-ui aegis-math aegis-reflect
)

# The UI core builds without the GPU stack: drawing lives in a module of its own.
aegis_forbid_links(aegis-tests-ui FORBID vulkan-module GPUOpen::VulkanMemoryAllocator)
