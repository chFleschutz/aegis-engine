module aegis.game;

import std;
import aegis.engine;

namespace aegis
{
auto describe(const EngineError& error) -> std::string
{
    return error.message;
}

auto runGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int
{
    return launchGame(game, argc, argv, configuredProject, importer, { .overview = std::format("Runs {}.", game.name) });
}
}
