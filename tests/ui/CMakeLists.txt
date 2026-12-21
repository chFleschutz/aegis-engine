aegis_add_test(
    ui
    SOURCES
        control_tree.test.cpp
        containers.test.cpp
        draw.test.cpp
        input.test.cpp
        item_list.test.cpp
        line_edit.test.cpp
        option_button.test.cpp
        popup.test.cpp
        registration.test.cpp
        scroll.test.cpp
        text.test.cpp
        theme.test.cpp
    LIBS
        aegis-ui
        aegis-assets-data # AssetRef
        aegis-math
        aegis-paths # The engine content's fonts
        aegis-reflect
        aegis-test-default-font # The default theme's font
)

# The UI core builds without the GPU stack: drawing lives in a module of its own.
aegis_forbid_links(aegis-tests-ui FORBID vulkan-module GPUOpen::VulkanMemoryAllocator)
