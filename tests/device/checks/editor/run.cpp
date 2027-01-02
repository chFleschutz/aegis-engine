module;

#include "../../../assets/skinned_gltf.h"

module aegis.test;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.engine;
import test_support;
import :editor_driver;

// --editor: the editor's shell plays each script of scripts.cpp headless, on an engine of its own. The project is a
// temporary folder with the files of 'fixture', written anew for each script, so the run needs no sample project.
namespace aegis::test
{
namespace
{
// Large enough that the panels show what the scripts click: the viewport beside the right column.
constexpr rhi::Extent2D editorExtent{ 1280, 720 };
// Far more than a script's steps take, which may each wait EditorDriver::maxWaitTime: each script ends its run itself.
constexpr std::uint32_t maxFrames{ 1'000'000 };

// fixture::sceneFile: a camera at the origin's front, the engine's cube at the origin, a dynamic body with
// fixture::material, and a canvas with fixture::uiDocument.
constexpr std::string_view sceneText{ R"({
  "type": "Scene",
  "id": "c2f8a61d7b3e9054",
  "version": 1,
  "types": { "Camera": 1, "Collider": 1, "MainCamera": 1, "MeshRenderer": 1, "RigidBody": 1, "Transform": 1, "UiCanvas": 1 },
  "entities": [
    {
      "id": "2b7d90e4c15fa836",
      "name": "Camera",
      "children": [],
      "components": {
        "Camera": { "fov": 1.0471976, "near": 0.1, "far": 100 },
        "MainCamera": {},
        "Transform": { "location": [0, -3, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] }
      }
    },
    {
      "id": "7e04c9b2f6a1d358",
      "name": "Cube",
      "children": [],
      "components": {
        "Collider": { "shape": "Box", "halfExtents": [0.5, 0.5, 0.5] },
        "MeshRenderer": { "mesh": "ebb588c4f30352a9", "material": "3f9a51c7e20b8d64" },
        "RigidBody": { "motionType": "Dynamic" },
        "Transform": { "location": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] }
      }
    },
    {
      "id": "94c3f71e5ad0b826",
      "name": "Hud",
      "children": [],
      "components": {
        "Transform": { "location": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] },
        "UiCanvas": { "document": "1be8d3705f6ac942", "referenceResolution": [640, 360] }
      }
    }
  ]
}
)" };

// fixture::materialFile, with the ID fixture::material and the engine's PBR template.
constexpr std::string_view materialText{ R"({
  "type": "Material",
  "id": "3f9a51c7e20b8d64",
  "version": 1,
  "template": "d569ac68e5f612cb",
  "parameters": {
    "albedo": [0.8, 0.05, 0.05],
    "roughness": 0.5
  }
}
)" };

// fixture::uiDocumentFile, with the ID fixture::uiDocument: the fields it leaves out keep their defaults.
constexpr std::string_view uiDocumentText{ R"({
  "type": "UiDocument",
  "id": "1be8d3705f6ac942",
  "version": 1,
  "types": { "Button": 1, "Control": 1 },
  "root": {
    "id": "6d20a8f4c91b7e53",
    "name": "Root",
    "type": "Control",
    "fields": { "anchorRight": 1, "anchorBottom": 1 },
    "children": [
      {
        "id": "b85f163ce7d2940a",
        "name": "Start",
        "type": "Button",
        "fields": { "offsetLeft": 80, "offsetTop": 80, "offsetRight": 240, "offsetBottom": 140, "text": "Start" },
        "children": []
      }
    ]
  }
}
)" };

// The sidecar of fixture::modelFile as the asset library writes it, or the editor would keep it read-only.
auto modelSidecar() -> std::string
{
    assets::Sidecar sidecar;
    sidecar.id = assets::AssetId{ fixture::model };
    sidecar.importer = "model";
    sidecar.subAssets.emplace("Skeleton/rig", assets::AssetId{ fixture::skeleton });
    sidecar.subAssets.emplace("StaticMesh/body/0", assets::AssetId{ fixture::mesh });
    // Its mesh names no material: recorded now, or the import would add it to the file
    (void)sidecar.subAssetId(std::string{ assets::SubAssetKeys::defaultMaterial });
    sidecar.partSockets.emplace("Skeleton/rig", std::vector{ assets::Socket{ .name = "Hat", .joint = "tip" } });
    return assets::writeSidecar(sidecar);
}

// Makes the project in 'project' the files of 'fixture' and nothing else: no file and no asset index of the script before.
auto writeProject(const std::filesystem::path& project) -> std::expected<void, std::string>
{
    const auto content = project / "content";
    for (const auto& folder : { content, project / ".aegis" })
    {
        std::error_code error;
        if (std::filesystem::remove_all(folder, error); error)
            return std::unexpected{ std::format("cannot empty '{}': {}", folder.string(), error.message()) };
    }
    const std::string sidecar = modelSidecar();
    for (const auto& [name, text] : std::initializer_list<std::pair<std::filesystem::path, std::string_view>>{
             { fixture::sceneFile, sceneText },
             { fixture::materialFile, materialText },
             { fixture::modelFile, skinnedGltf },
             { assets::sidecarPath(fixture::modelFile), sidecar },
             { fixture::uiDocumentFile, uiDocumentText },
         })
    {
        const auto file = content / name;
        std::error_code ignored; // The write fails then
        std::filesystem::create_directories(file.parent_path(), ignored);
        if (auto written = core::writeFileAtomically(file, text); !written)
            return std::unexpected{ written.error() };
    }
    return {};
}

// Plays 'script' on a fresh engine with the project in 'project'. The last frame goes to --screenshot, with the script's
// name after the file's.
auto playScript(const Options& options, const EditorScript& script, const std::filesystem::path& project) -> std::expected<void, std::string>
{
    std::filesystem::path screenshot{ options.screenshot };
    if (!screenshot.empty())
        screenshot.replace_filename(std::format("{}-{}{}", screenshot.stem().string(), script.name(), screenshot.extension().string()));

    std::expected<void, std::string> outcome;
    auto engine = createTestEngine({
        .title = "aegis-test",
        .width = editorExtent.x,
        .height = editorExtent.y,
        .headless = true,
        .frames = maxFrames,
        .screenshot = screenshot.string(),
        .waitForStartupAssets = true,
        .gpuDriven = false,
        .pipelineCache = false,
        .project = project,
    });
    if (!engine)
        return std::unexpected{ std::format("failed to create the engine: {}", describe(engine.error())) };
    const auto makeDriver = [&](Engine&) { return std::make_unique<EditorDriver>(script, outcome); };
    if (auto started = (*engine)->start({ .createShell = makeDriver, .scene = std::string{ fixture::sceneFile } }); !started)
        return std::unexpected{ std::format("failed to start: {}", describe(started.error())) };
    if ((*engine)->run() != exitSuccess && outcome)
        return std::unexpected{ "the run failed (see the errors above)" };
    return outcome;
}
}

auto runEditor(const Options& options) -> int
{
    if (!EditorDriver::available())
    {
        std::println("Skipped: --editor needs a Debug or Development build, whose ImGui reports its items");
        return skipExitCode;
    }

    const test_support::TempFolder project{ "aegis-test-editor" };
    int failed{ 0 };
    for (const auto& script : editorScripts(project.path() / "content"))
    {
        if (auto written = writeProject(project.path()); !written)
        {
            std::println("Editor script check failed: {}", written.error());
            return exitFailure;
        }
        if (auto played = playScript(options, script, project.path()); played)
        {
            std::println("Editor script '{}' passed its {} steps", script.name(), script.steps().size());
        }
        else
        {
            std::println("Editor script '{}' failed: {}", script.name(), played.error());
            ++failed;
        }
    }
    return failed == 0 ? exitSuccess : exitFailure;
}
}
