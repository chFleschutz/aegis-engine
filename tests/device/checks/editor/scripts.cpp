module;

#include <imgui.h> // The keys

module aegis.test;

import std;
import aegis.core;
import aegis.editor;
import aegis.math;
import aegis.serialize;
import aegis.world;
import :editor_driver;

// The scripts of aegis-test --editor (tests/README.md, "Editor scripts"): each does what a user does and reads the world,
// the undo history and the files for what came of it, never the pixels.
namespace aegis::test
{
namespace
{
constexpr int undo{ ImGuiMod_Ctrl | ImGuiKey_Z };
constexpr int redo{ ImGuiMod_Ctrl | ImGuiKey_Y };
constexpr int play{ ImGuiMod_Ctrl | ImGuiKey_P }; // Play, or Stop while playing

// Whether the world the panels show has 'count' entities called 'name', and the Hierarchy a row for each.
auto has(EditorDriver& editor, std::string_view name, std::size_t count) -> bool
{
    std::size_t entities{ 0 };
    for (auto&& [entity, entityName] : editor.registry().view<Name>().each())
        entities += entityName.name == name ? 1 : 0;
    return entities == count && editor.count(std::format("Hierarchy/{}", name)) == count;
}

// Whether the entity 'name' alone is selected.
auto isSelected(EditorDriver& editor, std::string_view name) -> bool
{
    const auto entity = findByName(editor.registry(), name);
    return entity && editor.context().selection().ids().size() == 1 && editor.context().isSelected(entity);
}

// Where the cube of the world the panels show is; none when it has no cube.
auto cubeLocation(EditorDriver& editor) -> std::optional<math::Float3>
{
    const auto cube = findByName(editor.registry(), "Cube");
    return cube ? std::optional{ editor.registry().get<Transform>(cube).location } : std::nullopt;
}

// The world the panels show as the text of the open scene's file; the error's text for one that can't be saved, which
// equals no world's.
auto worldText(EditorDriver& editor) -> std::string
{
    const auto scene = serialize::saveScene(editor.registry(), editor.types(), editor.context().scene().value_or(0));
    if (!scene)
        return serialize::describe(scene.error());
    const auto text = serialize::writeScene(*scene);
    return text ? *text : serialize::describe(text.error());
}

// Creates an entity from the Hierarchy's Create menu, which opens its rename; then a rename with F2, and both undone and
// redone.
auto createAndRename() -> EditorScript
{
    EditorScript script{ "create-and-rename" };
    script.click("Hierarchy/create")
        .click("Popup/Empty")
        .expect("the world and the Hierarchy have the new entity, whose name is being typed",
            [](auto& editor) { return has(editor, "Empty", 1) && isSelected(editor, "Empty") && editor.typing(); })
        .press(ImGuiKey_Enter)
        .expect("Enter ends the rename", [](auto& editor) { return !editor.typing(); })
        .press(ImGuiKey_F2)
        .type("Crate")
        .press(ImGuiKey_Enter)
        .expect("the entity has the name typed", [](auto& editor) { return has(editor, "Crate", 1) && has(editor, "Empty", 0) && !editor.typing(); })
        .press(undo)
        .expect("undo gives the entity its old name", [](auto& editor) { return has(editor, "Crate", 0) && has(editor, "Empty", 1); })
        .press(undo)
        .expect("undo takes the entity away", [](auto& editor) { return has(editor, "Crate", 0) && has(editor, "Empty", 0); })
        .press(redo)
        .expect("redo creates the entity again", [](auto& editor) { return has(editor, "Crate", 0) && has(editor, "Empty", 1); })
        .press(redo)
        .expect("redo renames the entity again", [](auto& editor) { return has(editor, "Crate", 1) && has(editor, "Empty", 0); });
    return script;
}

// Types a number into the Inspector, and undoes it.
auto editInInspector() -> EditorScript
{
    EditorScript script{ "edit-in-inspector" };
    script.click("Hierarchy/Cube")
        .expect("the click selects the cube", [](auto& editor) { return isSelected(editor, "Cube"); })
        .doubleClick("Inspector/Location/X")
        .type("5")
        .press(ImGuiKey_Enter)
        .expect("the cube is at the location typed", [](auto& editor) { return cubeLocation(editor) == math::Float3{ 5.0f, 0.0f, 0.0f }; })
        .press(undo)
        .expect("undo puts the cube back", [](auto& editor) { return cubeLocation(editor) == math::Float3{ 0.0f }; });
    return script;
}

// Duplicates the cube and deletes the copy, and undoes both.
auto duplicateAndDelete() -> EditorScript
{
    EditorScript script{ "duplicate-and-delete" };
    script.click("Hierarchy/Cube")
        .press(ImGuiMod_Ctrl | ImGuiKey_D)
        .expect("there are two cubes", [](auto& editor) { return has(editor, "Cube", 2); })
        .press(ImGuiKey_Delete)
        .expect("the copy is gone", [](auto& editor) { return has(editor, "Cube", 1); })
        .press(undo)
        .expect("undo brings the copy back", [](auto& editor) { return has(editor, "Cube", 2); })
        .press(undo)
        .expect("undo takes the copy away", [](auto& editor) { return has(editor, "Cube", 1); });
    return script;
}

// Moves the cube and saves the scene.
auto moveAndSave(const std::filesystem::path& sceneFile) -> EditorScript
{
    EditorScript script{ "move-and-save" };
    script.click("Hierarchy/Cube")
        .drag("Inspector/Location/X", "Inspector/Location/Z")
        .expect("the drag moves the cube along x", [](auto& editor) {
            const auto at = cubeLocation(editor);
            return at && at->x > 0.0f && at->y == 0.0f && at->z == 0.0f && editor.context().unsaved();
        })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("nothing is unsaved", [](auto& editor) { return !editor.context().unsaved(); })
        .expect("the scene file has the cube where it is now", [sceneFile](auto& editor) {
            const auto file = core::readText(sceneFile);
            return file && *file == worldText(editor);
        });
    return script;
}

// Plays the scene, in which the cube falls, and stops.
auto playAndStop() -> EditorScript
{
    EditorScript script{ "play-and-stop" };
    const auto before = std::make_shared<std::string>();
    script
        .expect("the scene has its cube", [before](auto& editor) {
            *before = worldText(editor);
            return has(editor, "Cube", 1);
        })
        .press(play)
        .expect("the cube falls in play", [before](auto& editor) {
            const auto at = cubeLocation(editor);
            return editor.context().playing() && at && at->z < 0.0f && worldText(editor) != *before;
        })
        .press(play)
        .expect("play has stopped", [](auto& editor) { return !editor.context().playing(); })
        .expect("the edited world is what it was before play", [before](auto& editor) { return worldText(editor) == *before; });
    return script;
}

// Finds a pass in the Renderer panel, goes from a texture it reads to that texture's preview, and closes it.
auto inspectPass() -> EditorScript
{
    EditorScript script{ "inspect-pass" };
    script.click("MainMenuBar/Debug")
        .click("Popup/Renderer")
        .expect("the main view's passes are listed, the shadow views' folded away",
            [](auto& editor) { return editor.count("Drawer/Main") == 1 && editor.count("Drawer/Shadows") == 1 && editor.count("Drawer/MainShadow0") == 0; })
        .click("Drawer/filter")
        .type("bloom")
        .expect("the filter leaves the pass alone", [](auto& editor) { return editor.count("Drawer/Bloom") == 1 && editor.count("Drawer/Shadows") == 0; })
        .click("Drawer/Bloom")
        .expect("the pass shows what it reads", [](auto& editor) { return editor.count("Drawer/TemporalColor") == 1; })
        .click("Drawer/TemporalColor")
        .expect("the texture is selected among the resources and previewed", [](auto& editor) { return editor.count("Drawer/Main/TemporalColor") == 1 && editor.count("Drawer/Reset") == 1; })
        .click("Drawer/Close")
        .expect("the preview is gone", [](auto& editor) { return editor.count("Drawer/Reset") == 0 && editor.count("Drawer/Close") == 0; })
        .click("Drawer/Passes")
        .expect("the pass is still selected, under its filter", [](auto& editor) { return editor.count("Drawer/TemporalColor") == 1; });
    return script;
}
}

auto editorScripts(const std::filesystem::path& sceneFile) -> std::vector<EditorScript>
{
    return { createAndRename(), editInInspector(), duplicateAndDelete(), moveAndSave(sceneFile), playAndStop(), inspectPass() };
}
}
