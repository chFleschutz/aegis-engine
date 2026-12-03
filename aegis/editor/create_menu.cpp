module;

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.core;
import aegis.reflect;
import aegis.serialize;
import aegis.world;
import :actions;
import :edits;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// Creates the entity 'name' with 'components' under 'parent', selects it and asks for its name to be typed.
void createAndSelect(EditorContext& editor, FrameContext& frame, std::string name, std::span<const reflect::TypeInfo* const> components, world::Entity parent)
{
    auto created = createEntity(editWorld(editor, frame), editor.undoStack(), name, parent, components);
    if (!created)
    {
        log::warn("Cannot create '{}': {}", name, describe(created.error()));
        return;
    }
    editor.select(*created);
    editor.requestRename();
}
}

void drawCreateMenu(EditorContext& editor, FrameContext& frame, world::Entity parent)
{
    // One click creates any of them: the components by category without submenus, the categories a separator apart and
    // each item marked by its component's icon
    if (ImGui::MenuItem(std::format("{} Empty", theme::icons::empty).c_str()))
        createAndSelect(editor, frame, "Empty", {}, parent);
    const std::string* category = nullptr;
    for (const auto* type : creatableComponents(frame.types, editor.world()->registry()))
    {
        if (!category || *category != type->meta.category)
        {
            category = &type->meta.category;
            ImGui::Separator();
        }
        const std::string name{ type->displayName() };
        ImGui::PushID(type->name.c_str());
        if (ImGui::MenuItem(std::format("{} {}", componentIcon(*type), name).c_str()))
            createAndSelect(editor, frame, name, std::span{ &type, 1 }, parent);
        ImGui::PopID();
    }
}

void drawEntityMenu(ActionRegistry& actions, EditorContext& editor, FrameContext& frame, world::Entity entity)
{
    auto& registry = editor.world()->registry();
    actions.menuItem("edit.rename", frame);
    actions.menuItem("edit.cut", frame);
    actions.menuItem("edit.copy", frame);
    actions.menuItem("edit.paste", frame);
    actions.menuItem("edit.duplicate", frame);
    actions.menuItem("edit.delete", frame);
    actions.menuItem("edit.focus", frame);
    if (canUnpack(registry, entity))
        actions.menuItem("edit.unpack", frame);
    // A scene instance's members take no children: they are recreated from its scene
    if (!registry.has<serialize::InstanceMember>(entity))
    {
        ImGui::SeparatorText("Create Child");
        drawCreateMenu(editor, frame, entity);
    }
}
}
