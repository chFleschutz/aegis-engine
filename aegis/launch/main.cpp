// The engine's launcher: the only main(), compiled into each game's executables by aegis_add_game. The
// runtime flavor (<Game>) runs the game in the engine's GameShell (runGame); the editor flavor (<Game>-Editor,
// AEGIS_LAUNCH_EDITOR) installs the editor's shell instead, which edits the game's scenes (editor::runGame). Both pass
// the importers (aegis.assets.importers) to the development store. It imports only aegis.game (and aegis.editor.launch)
// besides, which name neither the device nor the frame graph, so an edit to the render modules doesn't rebuild it.
// AEGIS_GAME_PROJECT_DIR is the game's project folder at configure time, defined for development builds only.

import std;
import aegis.assets.importers;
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
}

auto main(int argc, char** argv) -> int
{
#ifdef AEGIS_LAUNCH_EDITOR
    return aegis::editor::runGame(aegis::launch::gameModule(), argc, argv, configuredProject(), &aegis::assets::importer());
#else
    return aegis::runGame(aegis::launch::gameModule(), argc, argv, configuredProject(), &aegis::assets::importer());
#endif
}
