// aegis.editor.launch: the editor flavor's launcher call (<Game>-Editor, see aegis_add_game). Apart from aegis.editor so
// the launcher imports nothing that names the device or the frame graph: an edit to the render modules rebuilds the
// editor library, not the launcher.
export module aegis.editor.launch;

import std;
import aegis.game;

export namespace aegis::editor
{
/// @brief The editor flavor's launcher: runGame (aegis.game) with the editor's shell (EditorShell) installed before the
///        game's onStartup, its options (--editor-*) checked before the engine starts and listed by --help, and the
///        startup scene handed to the shell's scene document. It cooks the game's assets for --cook <pak>
///        (LaunchFlavor::cook).
/// @return The exit code for main.
[[nodiscard]] auto runGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int;
}
