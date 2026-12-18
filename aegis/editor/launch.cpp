module aegis.editor.launch;

import std;
import aegis.editor;
import aegis.engine;

namespace aegis::editor
{
auto runGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int
{
    return launchGame(game, argc, argv, configuredProject, importer,
        {
            .overview = std::format("The editor of {}: opens, edits and saves the scene files of its project.", game.name),
            .shellOptions = optionsHelp,
            .checkShellOptions = [](std::span<const ShellOption> options) { return parseOptions(options).transform([](const EditorOptions&) {}); },
            // Its scene document opens the startup scene (Engine::startupScene)
            .createShell = []() -> std::unique_ptr<Shell> { return std::make_unique<EditorShell>(); },
            // The editor flavor always links the importers, which a cook needs for what the import cache lacks
            .cook = true,
        });
}
}
