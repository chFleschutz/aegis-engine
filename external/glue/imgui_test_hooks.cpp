// The functions Dear ImGui calls with IMGUI_ENABLE_TEST_ENGINE, which its imgui_test_engine library would define.
#include "imgui_test_hooks.h"

ImGuiItemHook GImGuiItemHook = nullptr;

void ImGuiTestEngineHook_ItemAdd(ImGuiContext* ctx, ImGuiID id, const ImRect& bb, const ImGuiLastItemData*)
{
    if (GImGuiItemHook)
        GImGuiItemHook(*ctx, id, &bb, nullptr);
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* ctx, ImGuiID id, const char* label, ImGuiItemStatusFlags)
{
    if (GImGuiItemHook)
        GImGuiItemHook(*ctx, id, nullptr, label);
}

void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...)
{
}

// The label ImGui's ID Stack Tool shows for an item it can't name otherwise: none is kept.
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID)
{
    return nullptr;
}
