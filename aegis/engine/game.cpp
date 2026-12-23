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
#ifdef AEGIS_SHIPPING
    constexpr bool shipped = true;
#else
    constexpr bool shipped = false;
#endif
    return launchGame(game, argc, argv, configuredProject, importer, { .overview = std::format("Runs {}.", game.name), .playerSettings = true, .pak = !shipped, .shipped = shipped });
}

auto runCook(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int
{
    return cookMain(game, argc, argv, configuredProject, importer);
}
}
