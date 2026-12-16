module aegis.editor.launch;

import std;
import aegis.editor;
import aegis.engine;

namespace aegis::editor
{
auto runGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int
{
    EditorShell* shell = nullptr; // The engine owns it once created
    return launchGame(game, argc, argv, configuredProject, importer,
        {
            .overview = std::format("The editor of {}: opens, edits and saves the scene files of its project.", game.name),
            .shellOptions = optionsHelp,
            .checkShellOptions = [](std::span<const ShellOption> options) { return parseOptions(options).transform([](const EditorOptions&) {}); },
            .createShell = [&shell]() -> std::unique_ptr<Shell> {
                auto created = std::make_unique<EditorShell>();
                shell = created.get();
                return created;
            },
            // The editor's scene document owns the current scene
            .onStartupScene = [&shell](assets::AssetId scene) { shell->setStartupScene(scene); },
            // The editor flavor always links the importers, which a cook needs for what the import cache lacks
            .cook = true,
        });
}
}
