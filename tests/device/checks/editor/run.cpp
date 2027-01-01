module aegis.test;

import std;
import aegis.core;
import aegis.engine;
import test_support;
import :editor_driver;

// --editor: the editor's shell plays each script of scripts.cpp headless, on an engine of its own. The project is a
// temporary folder with one scene, written anew for each script, so the run needs no sample project.
namespace aegis::test
{
namespace
{
constexpr std::string_view sceneFile{ "scenes/editor.scene" };
// Large enough that the panels show what the scripts click: the viewport beside the right column.
constexpr rhi::Extent2D editorExtent{ 1280, 720 };
// Far more than a script's steps may wait: each ends its run itself.
constexpr std::uint32_t maxFrames{ 20'000 };

// A camera at the origin's front and the engine's cube at the origin, a dynamic body, so it falls in play.
constexpr std::string_view sceneText{ R"({
  "type": "Scene",
  "id": "c2f8a61d7b3e9054",
  "version": 1,
  "types": { "Camera": 1, "Collider": 1, "MainCamera": 1, "MeshRenderer": 1, "RigidBody": 1, "Transform": 1 },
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
        "MeshRenderer": { "mesh": "ebb588c4f30352a9", "material": null },
        "RigidBody": { "motionType": "Dynamic" },
        "Transform": { "location": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] }
      }
    }
  ]
}
)" };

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
    if (auto started = (*engine)->start({ .createShell = makeDriver, .scene = sceneFile }); !started)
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
    const auto file = project.path() / "content" / sceneFile;
    std::error_code ignored; // The write fails then
    std::filesystem::create_directories(file.parent_path(), ignored);

    int failed{ 0 };
    for (const auto& script : editorScripts(file))
    {
        if (auto written = core::writeFileAtomically(file, sceneText); !written)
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
