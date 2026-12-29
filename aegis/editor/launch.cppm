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
///        startup scene handed to the shell's scene document. With 'developmentFolders' a play saves its games into the
///        project and the pipeline cache is kept in the build tree (LaunchFlavor::developmentFolders): the launcher's
///        main passes it in every build but Shipping, whose editor keeps neither.
/// @return The exit code for main.
[[nodiscard]] auto runGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, bool developmentFolders) -> int;
}
