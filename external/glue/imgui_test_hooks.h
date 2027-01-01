#pragma once

// The hook aegis-test reads Dear ImGui's items by (tests/device/checks/editor/driver.cpp). ImGui calls the functions of
// imgui_test_hooks.cpp for each item of a context whose TestEngineHookItems is set, in Debug and Development builds
// (IMGUI_ENABLE_TEST_ENGINE, external/CMakeLists.txt). The imgui_test_engine library, whose interface they are, is not
// used: it has a license of its own.

#include <imgui_internal.h>

#ifdef IMGUI_ENABLE_TEST_ENGINE
// Called twice for an item, in any order: with its rectangle on screen (and no label), and with its label (and no
// rectangle), which only an item in view has. A later call for the same item replaces what an earlier one said.
using ImGuiItemHook = void (*)(ImGuiContext& context, ImGuiID id, const ImRect* rect, const char* label);

// Null, which drops the items, until a test sets it.
extern ImGuiItemHook GImGuiItemHook;
#endif
