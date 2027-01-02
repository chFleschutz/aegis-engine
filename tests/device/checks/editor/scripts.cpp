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
import aegis.ui;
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

// Where the cube of the world that is saved is, also while playing; none when it has no cube.
auto editCubeLocation(EditorDriver& editor) -> std::optional<math::Float3>
{
    auto& registry = editor.context().editWorld()->registry();
    const auto cube = findByName(registry, "Cube");
    return cube ? std::optional{ registry.get<Transform>(cube).location } : std::nullopt;
}

// For holdAt: the middle of the viewport's image, where the gizmo of the entity is that F framed last.
auto viewportMiddle(EditorDriver& editor) -> std::optional<math::Float2>
{
    return editor.viewportImage().transform([](const editor::Viewport::Rect& image) { return math::Float2{ image.x + image.width * 0.5f, image.y + image.height * 0.5f }; });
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

// Whether 'tree', of a canvas that shows the fixture's UI document, has laid out its control Start at 'rect', in UI units;
// false for a null one.
auto showsStartAt(const ui::ControlTree* tree, const ui::Rect& rect) -> bool
{
    constexpr float tolerance{ 0.01f };
    const auto* start = tree ? tree->find("Start") : nullptr;
    if (!start)
        return false;
    const auto& shown = start->rect();
    const auto near = [scale = tree->scale()](float pixels, float units) { return std::abs(pixels / scale - units) < tolerance; };
    return near(shown.left(), rect.left()) && near(shown.top(), rect.top()) && near(shown.right(), rect.right()) && near(shown.bottom(), rect.bottom());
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

// Moves the cube, edits its material while playing and stops: undo takes back first the material's edit and then the move.
auto undoAfterPlay() -> EditorScript
{
    static constexpr math::Float3 moved{ 5.0f, 0.0f, 0.0f };
    const auto window = editor::assetWindowTitle(fixture::material);
    const auto before = std::make_shared<std::optional<double>>();
    const auto edited = std::make_shared<std::optional<double>>();

    EditorScript script{ "undo-after-play" };
    script
        .act("open red.material", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::material);
            return {};
        })
        .expect("its editor is open", [window, before](auto& editor) {
            *before = openRoughness(editor);
            return *before && editor.title(window) == "red.material";
        })
        .click("Hierarchy/Cube")
        .doubleClick("Inspector/Location/X")
        .type("5")
        .press(ImGuiKey_Enter)
        .expect("the cube is at the location typed", [](auto& editor) { return cubeLocation(editor) == moved; })
        .press(play)
        .expect("the scene plays", [](auto& editor) { return editor.context().playing(); })
        .drag(window + "/Roughness", "Hierarchy/Cube")
        .expect("the drag raises the roughness", [window, before, edited](auto& editor) {
            *edited = openRoughness(editor);
            return *edited > *before && editor.title(window) == "red.material*";
        })
        .press(play)
        .expect("play has stopped, and the material keeps its edit", [edited](auto& editor) { return !editor.context().playing() && openRoughness(editor) == *edited && cubeLocation(editor) == moved; })
        .press(undo)
        .expect("undo takes the material's edit back, not the move", [window, before](auto& editor) {
            return openRoughness(editor) == *before && editor.title(window) == "red.material" && cubeLocation(editor) == moved;
        })
        .press(undo)
        .expect("undo puts the cube back", [](auto& editor) { return cubeLocation(editor) == math::Float3{ 0.0f } && !editor.context().unsaved(); })
        .press(redo)
        .press(redo)
        .expect("redo makes both again", [edited](auto& editor) { return cubeLocation(editor) == moved && openRoughness(editor) == *edited; });
    return script;
}

// Plays while the gizmo drags the cube, and releases the button in play: the drag ends with the start of play, as one
// undo entry, and doesn't go on after Stop, where the mouse is elsewhere.
auto gizmoDragIntoPlay() -> EditorScript
{
    const auto dragged = std::make_shared<std::optional<math::Float3>>();

    EditorScript script{ "gizmo-drag-into-play" };
    script.click("Hierarchy/Cube")
        .press(ImGuiKey_F)
        .holdAt("the cube's gizmo", viewportMiddle, math::Float2{ 80.0f, -40.0f })
        .expect("the gizmo moves the cube, and the drag goes on", [](auto& editor) {
            const auto at = cubeLocation(editor);
            return at && at->x > 0.0f && at->z > 0.0f && !editor.context().undoStack().canUndo();
        })
        .press(play)
        .expect("the scene plays, and the edited one has the cube where the drag left it", [dragged](auto& editor) {
            *dragged = editCubeLocation(editor); // Only now: the Ctrl of the key inverted the snapping of the drag's last frame
            return editor.context().playing() && *dragged && **dragged != math::Float3{ 0.0f };
        })
        .release()
        .click("MainMenuBar/play") // Not the key: the mouse must move, or ImGuizmo has no change to report
        .expect("play has stopped, and the cube is where the drag left it", [dragged](auto& editor) { return !editor.context().playing() && cubeLocation(editor) == *dragged; })
        .press(undo)
        .expect("undo takes the one drag back", [](auto& editor) { return cubeLocation(editor) == math::Float3{ 0.0f } && !editor.context().undoStack().canUndo(); });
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

// Renames the files of an open material, model and UI document, as a file manager does: the open documents take the new
// names, and Save writes to them. Then another program changes the UI document while no window or scene shows it.
auto movedFiles(const std::filesystem::path& content) -> EditorScript
{
    static constexpr std::string_view newMaterialFile{ "materials/crimson.material" };
    static constexpr std::string_view newModelFile{ "models/rigged.gltf" };
    static constexpr std::string_view newUiDocumentFile{ "ui/menu.ui" };
    const auto sidecarFile = assets::sidecarPath(content / fixture::modelFile);
    const auto materialWindow = editor::assetWindowTitle(fixture::material);
    const auto modelWindow = editor::assetWindowTitle(fixture::model);
    const auto skeletonWindow = editor::assetWindowTitle(fixture::skeleton);
    const auto uiWindow = editor::assetWindowTitle(fixture::uiDocument);
    const auto before = std::make_shared<std::optional<double>>();
    const auto edited = std::make_shared<std::optional<double>>();
    const auto open = [](std::uint64_t asset) {
        return [asset](EditorDriver& editor) -> std::expected<void, std::string> {
            editor.openAsset(asset);
            return {};
        };
    };
    // The skeleton and the import settings are read-only, for a reason that names 'sidecar'
    const auto readOnlyBy = [](EditorDriver& editor, std::string_view sidecar) {
        const auto* skeleton = editor.context().skeletons().find(fixture::skeleton);
        const auto* settings = editor.context().importSettings().find(fixture::model);
        return skeleton && skeleton->readOnlyReason().contains(sidecar) && settings && settings->readOnlyReason().contains(sidecar);
    };
    // The UI document has a control called 'name', and nothing unsaved
    const auto hasControl = [](EditorDriver& editor, std::string_view name) {
        const auto* document = editor.context().uiDocuments().find(fixture::uiDocument);
        const auto text = document ? document->text(editor.types()).value_or(std::string{}) : std::string{};
        return text.contains(std::format("\"name\": \"{}\"", name)) && !document->dirty(editor.types());
    };

    EditorScript script{ "moved-files" };
    script.act("open red.material", open(fixture::material))
        .expect("its editor is open", [materialWindow, before](auto& editor) {
            *before = openRoughness(editor);
            return *before && editor.title(materialWindow) == "red.material";
        })
        .drag(materialWindow + "/Roughness", "Hierarchy/Cube")
        .expect("the drag raises the roughness", [materialWindow, before, edited](auto& editor) {
            *edited = openRoughness(editor);
            return *edited > *before && editor.title(materialWindow) == "red.material*";
        })
        .act("open skinned.gltf", open(fixture::model))
        .expect("its import settings are open", [modelWindow](auto& editor) { return editor.title(modelWindow) == "skinned.gltf" && editor.context().importSettings().find(fixture::model); })
        .act("open its skeleton", open(fixture::skeleton))
        .expect("the skeleton's editor is open", [skeletonWindow](auto& editor) { return editor.title(skeletonWindow) == "skinned.gltf · Skeleton/rig" && !openSockets(editor).empty(); })
        .act("open hud.ui", open(fixture::uiDocument))
        .expect("its editor is open", [uiWindow, hasControl](auto& editor) { return editor.title(uiWindow) == "hud.ui" && hasControl(editor, "Start"); })
        // Not in the written form, so the editor leaves it alone
        .act("edit the sidecar by hand", [sidecarFile](auto& editor) -> std::expected<void, std::string> {
            const auto text = core::readText(sidecarFile);
            return text ? changeFile(editor, sidecarFile, *text + "\n") : std::unexpected{ text.error() };
        })
        .expect("the skeleton and the import settings are read-only", [readOnlyBy](auto& editor) { return readOnlyBy(editor, "'skinned.gltf.meta'"); })
        .act("rename the files", [content](auto& editor) -> std::expected<void, std::string> {
            // The model before its sidecar: a rescan between the two writes no new one for it
            for (const auto& [from, to] : std::initializer_list<std::pair<std::filesystem::path, std::filesystem::path>>{
                     { fixture::materialFile, newMaterialFile },
                     { fixture::modelFile, newModelFile },
                     { assets::sidecarPath(fixture::modelFile), assets::sidecarPath(newModelFile) },
                     { fixture::uiDocumentFile, newUiDocumentFile },
                 })
            {
                std::error_code error;
                std::filesystem::rename(content / from, content / to, error);
                if (error)
                    return std::unexpected{ std::format("cannot rename '{}': {}", from.string(), error.message()) };
            }
            editor.rescan();
            return {};
        })
        .expect("the open documents have the new paths", [](auto& editor) {
            auto& context = editor.context();
            return context.materials().find(fixture::material)->path() == newMaterialFile && context.skeletons().find(fixture::skeleton)->path() == newModelFile &&
                   context.importSettings().find(fixture::model)->path() == newModelFile && context.uiDocuments().find(fixture::uiDocument)->path() == newUiDocumentFile;
        })
        .expect("their windows have the new names", [materialWindow, skeletonWindow, uiWindow](auto& editor) {
            return editor.title(materialWindow) == "crimson.material*" && editor.title(skeletonWindow) == "rigged.gltf · Skeleton/rig" &&
                   editor.title(uiWindow) == "menu.ui";
        })
        .expect("the read-only notes name the new sidecar", [readOnlyBy](auto& editor) { return readOnlyBy(editor, "'rigged.gltf.meta'"); })
        .press(undo)
        .expect("undo takes back the edit made before the move", [before](auto& editor) { return openRoughness(editor) == *before; })
        .press(redo)
        .expect("redo makes it again", [edited](auto& editor) { return openRoughness(editor) == *edited; })
        .press(ImGuiMod_Ctrl | ImGuiKey_S)
        .expect("the moved material file has the edit, nothing is unsaved, and the old file is not back", [content, edited](auto& editor) {
            return fileRoughness(content / newMaterialFile) == *edited && !editor.context().unsaved() && !std::filesystem::exists(content / fixture::materialFile);
        })
        .click(uiWindow + "/#CLOSE")
        .expect("the UI document's window is closed", [uiWindow](auto& editor) { return editor.title(uiWindow).empty(); })
        .press(ImGuiMod_Ctrl | ImGuiKey_N)
        .expect("a new scene is open", [](auto& editor) { return !editor.context().scene() && has(editor, "Cube", 0) && has(editor, "Hud", 0); })
        .act("rename a control in menu.ui", [content](auto& editor) -> std::expected<void, std::string> {
            static constexpr std::string_view from{ "\"name\": \"Start\"" };
            auto text = core::readText(content / newUiDocumentFile);
            if (!text)
                return std::unexpected{ text.error() };
            const auto at = text->find(from);
            if (at == std::string::npos)
                return std::unexpected{ std::string{ "it has no control Start" } };
            return changeFile(editor, content / newUiDocumentFile, text->replace(at, from.size(), "\"name\": \"Begin\""));
        })
        // Before it opens again: a window would load the changed file itself
        .expect("the closed document has the change", [hasControl](auto& editor) { return hasControl(editor, "Begin"); })
        .act("open menu.ui again", open(fixture::uiDocument))
        .expect("its editor shows the document with the change", [uiWindow, hasControl](auto& editor) { return editor.title(uiWindow) == "menu.ui" && hasControl(editor, "Begin"); });
    return script;
}

// Saves, asks to close and asks for a new scene with a name still in its field: a socket's, then a control's in its row.
auto saveWhileTyping(const std::filesystem::path& content) -> EditorScript
{
    static constexpr int save{ ImGuiMod_Ctrl | ImGuiKey_S };
    const auto sidecarFile = assets::sidecarPath(content / fixture::modelFile);
    const auto uiFile = content / fixture::uiDocumentFile;
    const auto window = editor::assetWindowTitle(fixture::skeleton);
    const auto uiWindow = editor::assetWindowTitle(fixture::uiDocument);
    // The skeleton's one socket has the name 'name'
    const auto isNamed = [](EditorDriver& editor, std::string_view name) { return openSockets(editor) == std::vector{ std::format("{} on tip", name) }; };
    const auto isSaved = [sidecarFile, isNamed](EditorDriver& editor, std::string_view name) {
        const auto sidecar = readSidecar(sidecarFile);
        return isNamed(editor, name) && !editor.context().unsaved() && sidecar && sidecar->partSockets.contains("Skeleton/rig") &&
               socketTexts(sidecar->partSockets.at("Skeleton/rig")) == openSockets(editor);
    };
    const auto hasControl = [](std::string_view text, std::string_view name) { return text.contains(std::format("\"name\": \"{}\"", name)); };

    EditorScript script{ "save-while-typing" };
    script
        .act("open the skeleton", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::skeleton);
            return {};
        })
        .click(window + "/name")
        .type("Helm")
        .expect("the socket has its old name while the new one is typed", [isNamed](auto& editor) { return isNamed(editor, "Hat") && editor.typing(); })
        .press(save)
        .expect("the sidecar has the name typed, and the field keeps the keyboard", [isSaved](auto& editor) { return isSaved(editor, "Helm") && editor.typing(); })
        .type("et")
        .act("ask to close the editor", [](auto& editor) -> std::expected<void, std::string> {
            if (editor.canClose())
                return std::unexpected{ std::string{ "it closes, without the name typed" } };
            return {};
        })
        .expect("the prompt asks about the new name", [isNamed](auto& editor) { return isNamed(editor, "Helmet") && editor.count("Unsaved Changes/Cancel") == 1; })
        .click("Unsaved Changes/Cancel")
        .press(undo)
        .expect("undo takes back what was typed after the save", [isSaved](auto& editor) { return isSaved(editor, "Helm"); })
        .press(undo)
        .expect("undo takes back what was typed before it", [isNamed](auto& editor) { return isNamed(editor, "Hat") && editor.context().unsaved(); })
        // Escape drops what was typed since the save, not what was saved
        .click(window + "/name")
        .type("Cap")
        .press(save)
        .expect("the sidecar has the name typed", [isSaved](auto& editor) { return isSaved(editor, "Cap"); })
        .type("s")
        .press(ImGuiKey_Escape)
        .expect("Escape leaves the socket as it was saved", [isSaved](auto& editor) { return isSaved(editor, "Cap") && !editor.typing(); })
        .click(window + "/name")
        .press(ImGuiKey_Delete)
        .press(save)
        .expect("a socket without a name is refused, and keeps the old one", [isSaved](auto& editor) { return isSaved(editor, "Cap") && logged(editor, "Cannot rename the socket 'Cap'") == 1; })
        .press(ImGuiKey_Escape)
        .act("open hud.ui", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::uiDocument);
            return {};
        })
        .expect("its editor is open", [uiWindow](auto& editor) { return editor.title(uiWindow) == "hud.ui"; })
        .act("rename the control Start", [](auto& editor) -> std::expected<void, std::string> {
            auto& context = editor.context();
            const auto* document = context.uiDocuments().find(fixture::uiDocument);
            const auto* control = document ? document->tree().find("Start") : nullptr;
            if (!control)
                return std::unexpected{ std::string{ "the document has no control Start" } };
            context.controlSelection().select(fixture::uiDocument, control->id());
            context.requestControlRename();
            return {};
        })
        .type("Begin")
        .press(save)
        .expect("the document's file has the name typed, and the rename has ended", [uiFile, hasControl](auto& editor) {
            return hasControl(core::readText(uiFile).value_or(std::string{}), "Begin") && !editor.context().unsaved() && !editor.typing();
        })
        .press(ImGuiKey_F2)
        .type("Go")
        .press(ImGuiMod_Ctrl | ImGuiKey_N)
        .click("Unsaved Changes/Save")
        .expect("the new scene is open, and the document's file has the name typed", [uiFile, hasControl](auto& editor) {
            return !editor.context().scene() && !editor.context().unsaved() && hasControl(core::readText(uiFile).value_or(std::string{}), "Go");
        });
    return script;
}

// Hides the window of a material while its roughness is dragged, and drags it again once it shows: two undo entries.
auto hideWhileDragging() -> EditorScript
{
    const auto window = editor::assetWindowTitle(fixture::material);
    const auto before = std::make_shared<std::optional<double>>();
    const auto first = std::make_shared<std::optional<double>>(); // After the first drag
    const auto openMaterialWindow = [](EditorDriver& editor) -> std::expected<void, std::string> {
        editor.openAsset(fixture::material);
        return {};
    };

    EditorScript script{ "hide-while-dragging" };
    script.act("open red.material", openMaterialWindow)
        .expect("its editor is open", [window, before](auto& editor) {
            *before = openRoughness(editor);
            return *before && editor.count(window + "/Roughness") == 1;
        })
        .hold(window + "/Roughness", "Hierarchy/Cube")
        .expect("the drag raises the roughness", [before, first](auto& editor) {
            *first = openRoughness(editor);
            return *first > *before;
        })
        .act("open skinned.gltf in front of it", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::model);
            return {};
        })
        .expect("the material's window is hidden", [window](auto& editor) { return editor.count(window + "/Roughness") == 0; })
        .release()
        .act("show red.material again", openMaterialWindow)
        .expect("it has the roughness of the drag", [window, first](auto& editor) { return editor.count(window + "/Roughness") == 1 && openRoughness(editor) == *first; })
        .drag(window + "/Roughness", window + "/Sphere")
        .expect("the second drag lowers the roughness", [first](auto& editor) { return openRoughness(editor) < *first; })
        .press(undo)
        .expect("undo takes back the second drag alone", [first](auto& editor) { return openRoughness(editor) == *first; })
        .press(undo)
        .expect("undo takes back the first drag", [before](auto& editor) { return openRoughness(editor) == *before; });
    return script;
}

// Moves a control by its offsets while playing and gives it an anchor preset: it stays where it was moved to, not where
// the edit world's canvas showed it before Play.
auto anchorInPlay() -> EditorScript
{
    static constexpr ui::Rect before{ .position = { 80.0f, 80.0f }, .size = { 160.0f, 60.0f } }; // As the file has it
    static constexpr ui::Rect moved{ .position = { 120.0f, 80.0f }, .size = { 180.0f, 60.0f } };

    EditorScript script{ "anchor-in-play" };
    script
        .act("open hud.ui", [](auto& editor) -> std::expected<void, std::string> {
            editor.openAsset(fixture::uiDocument);
            return {};
        })
        .expect("its window and the scene's canvas show the control Start", [](EditorDriver& editor) {
            auto& registry = editor.context().editWorld()->registry();
            const auto hud = findByName(registry, "Hud");
            return hud && showsStartAt(registry.get<UiCanvas>(hud).tree(), before) && showsStartAt(editor.context().windowCanvas(fixture::uiDocument), before);
        })
        .press(play)
        .expect("the scene plays", [](auto& editor) { return editor.context().playing(); })
        .act("select Start", [](auto& editor) -> std::expected<void, std::string> {
            const auto* document = editor.context().uiDocuments().find(fixture::uiDocument);
            const auto* start = document ? document->tree().find("Start") : nullptr;
            if (!start)
                return std::unexpected{ std::string{ "the document has no control Start" } };
            editor.context().controlSelection().select(fixture::uiDocument, start->id());
            return {};
        })
        .doubleClick("Inspector/Anchor Bottom") // The offsets are below it, out of view: Tab goes on to them
        .press(ImGuiKey_Tab)
        .type("120") // Offset Left
        .press(ImGuiKey_Tab)
        .press(ImGuiKey_Tab)
        .type("300") // Offset Right
        .press(ImGuiKey_Enter)
        .expect("the window shows Start at the offsets typed", [](auto& editor) { return showsStartAt(editor.context().windowCanvas(fixture::uiDocument), moved); })
        .click("Inspector/Anchors")
        .click("Popup/Bottom Right")
        .expect("the window shows Start with the preset's anchors, where it was moved to", [](auto& editor) {
            const auto* tree = editor.context().windowCanvas(fixture::uiDocument);
            const auto* start = tree ? tree->find("Start") : nullptr;
            return start && start->anchors() == ui::presetAnchors(ui::AnchorPreset::BottomRight) && showsStartAt(tree, moved);
        });
    return script;
}
}

auto editorScripts(const std::filesystem::path& content) -> std::vector<EditorScript>
{
    return { createAndRename(), editInInspector(), duplicateAndDelete(), moveAndSave(content / fixture::sceneFile), playAndStop(), undoAfterPlay(), gizmoDragIntoPlay(), inspectPass(), editMaterial(content / fixture::materialFile),
        deletedMaterial(content / fixture::materialFile, content / fixture::sceneFile), brokenExport(content / fixture::modelFile, content / fixture::sceneFile),
        movedFiles(content), saveWhileTyping(content), hideWhileDragging(), anchorInPlay() };
}
}
