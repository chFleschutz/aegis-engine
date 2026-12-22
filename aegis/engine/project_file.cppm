export module aegis.project_file;

import std;
import aegis.physics;
import aegis.platform;
import aegis.serialize;

export namespace aegis
{
/// @brief The project file's name in a project folder.
inline constexpr std::string_view PROJECT_FILE_NAME{ "project.aegis" };

/// @brief The project file, `<project>/project.aegis`: the project's settings. So far the game's name, version and icon,
///        its input map, collision layers and what the cook takes besides what the scenes reach.
///
/// JSON (comments allowed), every key optional, an unknown key an error:
/// @code
/// { "name": "Marble Run",
///   "version": "1.2.0",
///   "icon": "ui/icon.png",
///   "input": {
///     "actions": { "Jump": ["Space", "GamepadA"] },
///     "axes": { "MoveY": [ { "negative": "S", "positive": "W" }, { "axis": "GamepadLeftY", "scale": -1 } ] },
///     "deadZone": 0.15 },
///   "physics": {
///     "layers": ["Player", "Debris"],
///     "ignore": [["Player", "Debris"]] },
///   "cook": {
///     "include": ["dialogue/", "levels/bonus.json"] } }
/// @endcode
/// 'name' is the window title (the game can still change it) and, with 'version', the Windows executable's product
/// name and version. 'version' is free text that nothing compares; where it is "a.b.c" or "a.b.c.d" it is also the
/// executable's file version. 'icon' names a PNG in the project's content by its path there: the window icon, and on
/// Windows the executable's icon, which aegis_add_game builds from it (`cmake/AegisGame.cmake`).
/// Inputs are named as platform::parseInputSource reads them; an action or axis name is taken once. A pair's
/// 'negative' and 'positive' are keys, mouse buttons or gamepad buttons; a gamepad axis is bound with 'axis'. Either
/// takes a 'scale', 1 without one: -1 inverts the binding, 0.5 halves it (platform::AxisBinding).
/// 'layers' names the collision layers after Default, which comes first without being listed, up to 16 in all; each
/// pair in 'ignore' names two layers (Default too, or one twice) whose bodies don't collide.
/// 'include' names assets the cook (`--cook`) puts into the pak though no scene reaches them, those code loads by path,
/// by their paths in the project's content; a folder means every asset under it. The cook takes the icon too
/// (cookIncludes).
struct ProjectFile
{
    /// @brief Empty when not set, as are 'version' and 'icon'.
    std::string name;
    std::string version;
    /// @brief The icon's path in the project's content, e.g. "ui/icon.png".
    std::string icon;
    platform::InputMap input;
    physics::CollisionLayers physics;
    /// @brief The paths of cook.include, as the file lists them.
    std::vector<std::string> cookInclude;
};

/// @brief Reads a project file's text. serialize::ErrorCode::Syntax for text that is not JSON, InvalidData for JSON of
///        the wrong shape (an unknown key, input name or layer name, a name taken twice, a dead zone outside [0, 1),
///        an axis scale that is 0 or not finite, more than 16 layers, a name, version or icon that is not a string, an empty icon path, a cook.include entry
///        that is not a path), with its line.
[[nodiscard]] auto parseProjectFile(std::string_view text) -> std::expected<ProjectFile, serialize::Error>;

/// @brief What the cook puts into the pak though no scene reaches it: cook.include's paths, then the icon when it is set
///        and not already listed, so a shipped game finds its window icon.
[[nodiscard]] auto cookIncludes(const ProjectFile& file) -> std::vector<std::string>;

/// @brief Reads the project file of the folder 'project'. A folder without one has the default settings (an empty
///        input map, Default the only layer), and so does an empty 'project'.
/// @return The file's path and what is wrong with it, or why it could not be read.
[[nodiscard]] auto loadProjectFile(const std::filesystem::path& project) -> std::expected<ProjectFile, std::string>;
}
