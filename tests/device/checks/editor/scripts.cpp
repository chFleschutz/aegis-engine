module;

#include <imgui.h> // The keys

#include "../../../assets/skinned_gltf.h"

module aegis.test;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.editor;
import aegis.math;
import aegis.reflect;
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

// The roughness a material file sets; none for one that sets none.
auto roughness(const serialize::MaterialFile& material) -> std::optional<double>
{
    const auto* value = material.parameters.find("roughness");
    return value ? value->number() : std::nullopt;
}

// The roughness that the material file at 'path' sets; none too for a file that can't be read.
auto fileRoughness(const std::filesystem::path& path) -> std::optional<double>
{
    const auto text = core::readText(path);
    return text ? serialize::parseMaterial(*text).transform(roughness).value_or(std::nullopt) : std::nullopt;
}

// The fixture's material as its editor has it; null while it isn't open.
auto openMaterial(EditorDriver& editor) -> const editor::MaterialDocument*
{
    return editor.context().materials().find(fixture::material);
}

// The roughness of that material in the editor; none too while it isn't open.
auto openRoughness(EditorDriver& editor) -> std::optional<double>
{
    const auto* material = openMaterial(editor);
    return material ? roughness(material->file()) : std::nullopt;
}

// For act: writes 'text' to 'file', or deletes the file, and has the editor look for changed files.
auto changeFile(EditorDriver& editor, const std::filesystem::path& file, std::string_view text) -> std::expected<void, std::string>
{
    if (auto written = core::writeFileAtomically(file, text); !written)
        return written;
    editor.rescan();
    return {};
}

auto deleteFile(EditorDriver& editor, const std::filesystem::path& file) -> std::expected<void, std::string>
{
    std::error_code error;
    if (!std::filesystem::remove(file, error))
        return std::unexpected{ std::format("cannot delete '{}': {}", file.string(), error.message()) };
    editor.rescan();
    return {};
}

// 'sockets' as "<name> on <joint>" each.
auto socketTexts(std::span<const assets::Socket> sockets) -> std::vector<std::string>
{
    return sockets | std::views::transform([](const assets::Socket& socket) { return std::format("{} on {}", socket.name, socket.joint); }) | std::ranges::to<std::vector>();
}

// The sockets of the fixture's skeleton as its editor has them; none while it isn't open.
auto openSockets(EditorDriver& editor) -> std::vector<std::string>
{
    const auto* skeleton = editor.context().skeletons().find(fixture::skeleton);
    return skeleton ? socketTexts(skeleton->sockets()) : std::vector<std::string>{};
}

// The sidecar at 'path'; none for one that can't be read.
auto readSidecar(const std::filesystem::path& path) -> std::optional<assets::Sidecar>
{
    const auto text = core::readText(path);
    if (!text)
        return std::nullopt;
    auto sidecar = assets::parseSidecar(*text);
    return sidecar ? std::optional{ std::move(*sidecar) } : std::nullopt;
}

// How many of the console's lines hold 'text'.
auto logged(EditorDriver& editor, std::string_view text) -> std::size_t
{
    return editor.context().console().entries({ .search = std::string{ text } }).size();
}

// The fixture's model with its name 'from' changed to 'to'.
auto renamedModel(std::string_view from, std::string_view to) -> std::string
{
    std::string text{ skinnedGltf };
    const auto name = std::format("\"name\": \"{}\"", from);
    return text.replace(text.find(name), name.size(), std::format("\"name\": \"{}\"", to));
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

// Opens the cube's material, drags its roughness and saves it; then another program changes the file.
auto editMaterial(const std::filesystem::path& materialFile) -> EditorScript
{
    static constexpr double writtenRoughness{ 0.25 }; // By the other program
    const auto window = editor::assetWindowTitle(fixture::material);
    const auto before = std::make_shared<std::optional<double>>();

    EditorScript script{ "edit-material" };
    script
        .act("open red.material", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::material);
            return {};
        })
        .expect("its editor is open, with nothing unsaved", [window, before](auto& editor) {
            *before = openRoughness(editor);
            return *before && editor.title(window) == "red.material" && !editor.context().unsaved();
        })
        .drag(window + "/Roughness", "Hierarchy/Cube")
        .expect("the drag raises the roughness, and the title has the * of an unsaved change", [window, before](auto& editor) {
            return openRoughness(editor) > *before && editor.title(window) == "red.material*";
        })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("the material file has the roughness of the editor", [materialFile, before](auto& editor) {
            const auto written = fileRoughness(materialFile);
            return written > *before && written == openRoughness(editor);
        })
        .expect("nothing is unsaved", [window](auto& editor) { return editor.title(window) == "red.material" && !editor.context().unsaved(); })
        .act("change the roughness in the file", [materialFile](auto& editor) -> std::expected<void, std::string> {
            const auto* material = openMaterial(editor);
            if (!material)
                return std::unexpected{ std::string{ "the material is not open" } };
            auto file = material->file();
            file.parameters.set("roughness", reflect::Node::makeNumber(writtenRoughness));
            const auto text = serialize::writeMaterial(file);
            if (!text)
                return std::unexpected{ serialize::describe(text.error()) };
            if (auto written = core::writeFileAtomically(materialFile, *text); !written)
                return written;
            editor.rescan();
            return {};
        })
        .expect("the editor has the file's roughness, with nothing unsaved", [window](auto& editor) {
            return openRoughness(editor) == writtenRoughness && editor.title(window) == "red.material";
        });
    return script;
}

// Edits the cube's material and moves the cube, deletes the material's file and saves: the scene is written, and the
// material's edits stay, to be undone, redone and discarded.
auto deletedMaterial(const std::filesystem::path& materialFile, const std::filesystem::path& sceneFile) -> EditorScript
{
    static constexpr math::Float3 moved{ 5.0f, 0.0f, 0.0f };
    const auto window = editor::assetWindowTitle(fixture::material);
    const auto before = std::make_shared<std::optional<double>>();
    const auto edited = std::make_shared<std::optional<double>>();
    const auto isEdited = [window, edited](EditorDriver& editor) { return openRoughness(editor) == *edited && editor.title(window) == "red.material*"; };
    const auto isAsBefore = [window, before](EditorDriver& editor) { return openRoughness(editor) == *before && editor.title(window) == "red.material"; };

    EditorScript script{ "deleted-material" };
    script
        .act("open red.material", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::material);
            return {};
        })
        .expect("its editor is open", [window, before](auto& editor) {
            *before = openRoughness(editor);
            return *before && editor.title(window) == "red.material";
        })
        .drag(window + "/Roughness", "Hierarchy/Cube")
        .expect("the drag raises the roughness", [before, edited, isEdited](auto& editor) {
            *edited = openRoughness(editor);
            return *edited > *before && isEdited(editor);
        })
        .click("Hierarchy/Cube")
        .doubleClick("Inspector/Location/X")
        .type("5")
        .press(ImGuiKey_Enter)
        .expect("the cube is at the location typed", [](auto& editor) { return cubeLocation(editor) == moved; })
        .act("delete the material file", [materialFile](auto& editor) { return deleteFile(editor, materialFile); })
        .expect("the editor says so and keeps the edit", [window, isEdited](auto& editor) { return editor.count(window + "/Discard Edits") == 1 && isEdited(editor); })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("the scene file has the cube where it is now", [sceneFile](auto& editor) {
            const auto file = core::readText(sceneFile);
            return file && *file == worldText(editor) && cubeLocation(editor) == moved && !editor.context().sceneUnsaved();
        })
        .expect("the material's edit is still unsaved, which one warning says, and its file is not back", [materialFile, isEdited](auto& editor) {
            const auto warnings = editor.context().console().entries({ .search = "Cannot save the edits of 'materials/red.material'" });
            return isEdited(editor) && warnings.size() == 1 && !std::filesystem::exists(materialFile);
        })
        .press(undo)
        .expect("undo puts the cube back", [isEdited](auto& editor) { return cubeLocation(editor) == math::Float3{ 0.0f } && isEdited(editor); })
        .press(undo)
        .expect("undo takes the material's edit back", isAsBefore)
        .press(redo)
        .expect("redo edits the material again", isEdited)
        .click(window + "/Discard Edits")
        .expect("the material is as its file was, and the button is gone", [window, isAsBefore](auto& editor) { return isAsBefore(editor) && editor.count(window + "/Discard Edits") == 0; });
    return script;
}

// Breaks and deletes the model file while a socket and an import setting are unsaved, as an export does on its way: both
// stay and are saved once the file is back. Then exports it with the picked joint renamed, and with the skin renamed.
auto brokenExport(const std::filesystem::path& modelFile, const std::filesystem::path& sceneFile) -> EditorScript
{
    static constexpr math::Float3 moved{ 5.0f, 0.0f, 0.0f };
    const auto sidecarFile = assets::sidecarPath(modelFile);
    const auto window = editor::assetWindowTitle(fixture::skeleton);
    const auto modelWindow = editor::assetWindowTitle(fixture::model);
    const auto other = std::make_shared<std::string>(); // The window of the skeleton the last export adds
    const std::vector<std::string> edited{ "Hat on tip", "Socket on upper" };
    const std::vector<std::string> withRoot{ "Hat on tip", "Socket on upper", "Socket 1 on root" };
    const auto openSkeleton = [](EditorDriver& editor) -> std::expected<void, std::string> {
        editor.openAsset(fixture::skeleton);
        return {};
    };
    // Both edits are there and unsaved
    const auto isEdited = [window, edited](EditorDriver& editor) {
        const auto* settings = editor.context().importSettings().find(fixture::model);
        return openSockets(editor) == edited && editor.title(window) == "skinned.gltf · Skeleton/rig*" && settings && settings->dirty() &&
               settings->value({}, editor::ImportSetting::StrictNames) == true;
    };

    EditorScript script{ "broken-export" };
    script
        .act("open skinned.gltf", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::model);
            return {};
        })
        .click(modelWindow + "/strictNames")
        .expect("its import settings are unsaved", [modelWindow](auto& editor) { return editor.title(modelWindow) == "skinned.gltf*"; })
        .act("open its skeleton", openSkeleton)
        .expect("the skeleton's editor is open, with its socket", [window](auto& editor) { return editor.title(window) == "skinned.gltf · Skeleton/rig" && openSockets(editor) == std::vector<std::string>{ "Hat on tip" }; })
        .click(window + "/upper")
        .click(window + "/Add Socket")
        .expect("the new socket is on the joint picked", isEdited)
        // A half-written file
        .act("break the model file", [modelFile](auto& editor) { return changeFile(editor, modelFile, std::string_view{ skinnedGltf }.substr(0, 1000)); })
        .expect("the editor no longer shows the skeleton, and one warning says that its edits stay", [window, isEdited](auto& editor) {
            return editor.count(window + "/Add Socket") == 0 && isEdited(editor) && logged(editor, "the unsaved socket edits of Skeleton/rig stay in the editor") == 1;
        })
        .act("restore the model file", [modelFile](auto& editor) { return changeFile(editor, modelFile, skinnedGltf); })
        .expect("the skeleton is back with its edits", [window, isEdited](auto& editor) { return editor.count(window + "/Add Socket") == 1 && isEdited(editor); })
        // An export that deletes the file first
        .act("delete the model file", [modelFile](auto& editor) { return deleteFile(editor, modelFile); })
        .expect("the editor no longer shows the skeleton, and keeps both files' edits", [window, isEdited](auto& editor) {
            return editor.count(window + "/Add Socket") == 0 && isEdited(editor) && logged(editor, "its unsaved import settings stay in the editor") == 1 &&
                   logged(editor, "the unsaved socket edits of Skeleton/rig stay in the editor") == 2;
        })
        .click("Hierarchy/Cube")
        .doubleClick("Inspector/Location/X")
        .type("5")
        .press(ImGuiKey_Enter)
        .expect("the cube is at the location typed", [](auto& editor) { return cubeLocation(editor) == moved; })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("the scene file has the cube where it is now", [sceneFile](auto& editor) {
            const auto file = core::readText(sceneFile);
            return file && *file == worldText(editor) && cubeLocation(editor) == moved && !editor.context().sceneUnsaved();
        })
        .expect("the model's edits are still unsaved, which one warning says", [isEdited](auto& editor) { return isEdited(editor) && logged(editor, "Cannot save the edits of 'models/skinned.gltf'") == 1; })
        .act("restore the model file", [modelFile](auto& editor) { return changeFile(editor, modelFile, skinnedGltf); })
        .expect("the skeleton is back with its edits", [window, isEdited](auto& editor) { return editor.count(window + "/Add Socket") == 1 && isEdited(editor); })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("the sidecar has both edits, and nothing is unsaved", [sidecarFile, edited](auto& editor) {
            const auto sidecar = readSidecar(sidecarFile);
            return sidecar && sidecar->settings.strictNames && sidecar->partSockets.contains("Skeleton/rig") &&
                   socketTexts(sidecar->partSockets.at("Skeleton/rig")) == edited && !editor.context().unsaved();
        })
        // The joint is still picked
        .act("export the model with the joint upper renamed", [modelFile](auto& editor) { return changeFile(editor, modelFile, renamedModel("upper", "abdomen")); })
        .expect("the editor shows the new joint", [window](auto& editor) { return editor.count(window + "/abdomen") == 1 && editor.count(window + "/upper") == 0; })
        .click(window + "/Add Socket")
        .expect("the new socket is on the root joint", [withRoot](auto& editor) { return openSockets(editor) == withRoot; })
        // The sidecar can be written while the model is broken
        .act("break the model file", [modelFile](auto& editor) { return changeFile(editor, modelFile, std::string_view{ skinnedGltf }.substr(0, 1000)); })
        .expect("the editor no longer shows the skeleton", [window](auto& editor) { return editor.count(window + "/Add Socket") == 0; })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("the sidecar has the new socket, and nothing is unsaved", [sidecarFile, withRoot](auto& editor) {
            const auto sidecar = readSidecar(sidecarFile);
            return sidecar && socketTexts(sidecar->partSockets.at("Skeleton/rig")) == withRoot && !editor.context().unsaved();
        })
        .act("restore the model file", [modelFile](auto& editor) { return changeFile(editor, modelFile, skinnedGltf); })
        .expect("the skeleton is back with its sockets, as saved", [window, withRoot](auto& editor) {
            return editor.count(window + "/Add Socket") == 1 && openSockets(editor) == withRoot && editor.title(window) == "skinned.gltf · Skeleton/rig";
        })
        .press(undo)
        .expect("undo takes the last socket away, unsaved", [window, edited](auto& editor) { return openSockets(editor) == edited && editor.title(window) == "skinned.gltf · Skeleton/rig*"; })
        .act("export the model with the skin renamed", [modelFile](auto& editor) { return changeFile(editor, modelFile, renamedModel("rig", "other")); })
        .expect("the skeleton is gone with its unsaved edit, and its editor's combo has the new one", [window, withRoot](auto& editor) {
            return openSockets(editor) == withRoot && editor.title(window) == "skinned.gltf · Skeleton/rig" && editor.count(window + "/Skeleton") == 1 &&
                   logged(editor, "no longer has the skeleton Skeleton/rig: its unsaved socket edits are dropped") == 1;
        })
        .act("open the new skeleton", [sidecarFile, other](auto& editor) -> std::expected<void, std::string> {
            const auto sidecar = readSidecar(sidecarFile);
            if (!sidecar || !sidecar->subAssets.contains("Skeleton/other"))
                return std::unexpected{ std::string{ "the sidecar has no Skeleton/other" } };
            const auto id = sidecar->subAssets.at("Skeleton/other").value;
            *other = editor::assetWindowTitle(id);
            editor.openAsset(id);
            return {};
        })
        .expect("its editor has no combo, as the model has no other skeleton", [other](auto& editor) { return editor.count(*other + "/Add Socket") == 1 && editor.count(*other + "/Skeleton") == 0; });
    return script;
}
}

auto editorScripts(const std::filesystem::path& content) -> std::vector<EditorScript>
{
    return { createAndRename(), editInInspector(), duplicateAndDelete(), moveAndSave(content / fixture::sceneFile), playAndStop(), inspectPass(), editMaterial(content / fixture::materialFile),
        deletedMaterial(content / fixture::materialFile, content / fixture::sceneFile), brokenExport(content / fixture::modelFile, content / fixture::sceneFile) };
}
}
