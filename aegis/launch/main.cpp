// The engine's launcher: the only main(), compiled into each game's executables by aegis_add_game. The
// runtime flavor (<Game>) runs the game in the engine's GameShell (runGame); the editor flavor (<Game>-Editor,
// AEGIS_LAUNCH_EDITOR) installs the editor's shell instead, which edits the game's scenes (editor::runGame); the cook
// flavor (<Game>-Cook, AEGIS_LAUNCH_COOK) writes the game's pak and exits (runCook). All pass the importers
// (aegis.assets.importers) to the development store, except the runtime flavor of a Shipping build
// (AEGIS_SHIPPING), which runs on its pak and links no importer. It imports only aegis.game (and aegis.editor.launch)
// besides, which name neither the device nor the frame graph, so an edit to the render modules doesn't rebuild it.
// AEGIS_GAME_PROJECT_DIR is the game's project folder at configure time, defined in every build but the runtime flavor of a Shipping build.

#if defined(AEGIS_LAUNCH_EDITOR) || defined(AEGIS_LAUNCH_COOK) || !defined(AEGIS_SHIPPING)
#define AEGIS_LAUNCH_IMPORTS
#endif

import std;
#ifdef AEGIS_LAUNCH_IMPORTS
import aegis.assets.importers;
#endif
import aegis.game;
#ifdef AEGIS_LAUNCH_EDITOR
import aegis.editor.launch;
#endif

namespace aegis::launch
{
/// @brief Defined by the game's AEGIS_GAME_MODULE.
auto gameModule() -> GameModule;
}

namespace
{
auto configuredProject() -> std::filesystem::path
{
#ifdef AEGIS_GAME_PROJECT_DIR
    return std::filesystem::path{ std::u8string_view{ u8"" AEGIS_GAME_PROJECT_DIR } };
#else
    return {};
#endif
}

// A Shipping build, whose runtime flavor is the shipped game and whose editor saves no games and keeps no pipeline cache
#ifdef AEGIS_SHIPPING
[[maybe_unused]] constexpr bool shippingBuild{ true };
#else
[[maybe_unused]] constexpr bool shippingBuild{ false };
#endif

auto importer() -> const aegis::assets::Importer*
{
#ifdef AEGIS_LAUNCH_IMPORTS
    return &aegis::assets::importer();
#else
    return nullptr;
#endif
}
}

auto main(int argc, char** argv) -> int
{
#ifdef AEGIS_LAUNCH_EDITOR
    return aegis::editor::runGame(aegis::launch::gameModule(), argc, argv, configuredProject(), importer(), !shippingBuild);
#elifdef AEGIS_LAUNCH_COOK
    return aegis::runCook(aegis::launch::gameModule(), argc, argv, configuredProject(), importer());
#else
    return aegis::runGame(aegis::launch::gameModule(), argc, argv, configuredProject(), importer(), shippingBuild);
#endif
}
