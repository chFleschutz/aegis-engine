export module aegis.project_file;

import std;
import aegis.physics;
import aegis.platform;
import aegis.reflect;
import aegis.serialize;

export namespace aegis
{
/// @brief The project file's name in a project folder.
inline constexpr std::string_view PROJECT_FILE_NAME{ "project.aegis" };

/// @brief The project file, `<project>/project.aegis`: the project's settings. So far the game's name, version and icon,
///        its input map, collision layers, what the cook takes besides what the scenes reach, and which scenes it leaves
///        out.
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
///     "include": ["dialogue/", "levels/bonus.json"],
///     "exclude": ["levels/test/", "levels/draft.scene"] } }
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
/// 'include' names assets the cook (`<Name>-Cook`) puts into the pak though no scene reaches them, those code loads by path,
/// by their paths in the project's content; a folder means every asset under it. The cook takes the icon too
/// (cookIncludes). 'exclude' names the scenes that don't ship, a folder meaning every file under it. The cook starts from
/// none of them, nor takes them with a folder of 'include'; a file that 'include' names itself, and the icon, still ship
/// from an excluded folder. It breaks no reference: what the game still reaches is cooked, with a warning (cookRoots,
/// cookPak). The same path in both lists is an error, and so is the icon in 'exclude'. The paths of 'icon', 'include' and
/// 'exclude' are kept as contentPath gives them.
struct ProjectFile
{
    /// @brief Empty when not set, as are 'version' and 'icon'.
    std::string name;
    std::string version;
    /// @brief The icon's path in the project's content, e.g. "ui/icon.png".
    std::string icon;
    platform::InputMap input;
    physics::CollisionLayers physics;
    /// @brief The paths of cook.include, in the file's order.
    std::vector<std::string> cookInclude;
    /// @brief The paths of cook.exclude, in the file's order.
    std::vector<std::string> cookExclude;
};

/// @brief 'path', a path in the project's content as someone wrote it, as the asset database spells it: '/' for '\', and
///        no "." or empty part ("./levels//a.scene" is "levels/a.scene"). A '/' at the end, which marks a folder, stays.
/// @return None for a path that names nothing inside the content: an empty or absolute one (a drive letter or any ':'
///         too, on every platform), the content folder itself, or one with a "..".
[[nodiscard]] auto contentPath(std::string_view path) -> std::optional<std::string>;

/// @brief Reads a project file's text. serialize::ErrorCode::Syntax for text that is not JSON, InvalidData for JSON of
///        the wrong shape (an unknown key, input name or layer name, a name taken twice, a dead zone outside [0, 1),
///        an axis scale that is 0 or not finite, more than 16 layers, a name, version or icon that is not a string, an
///        icon, a cook.include or a cook.exclude entry that is no path inside the content, contentPath, or a path the
///        cook is to take and to leave out), with its line.
[[nodiscard]] auto parseProjectFile(std::string_view text) -> std::expected<ProjectFile, serialize::Error>;

/// @brief An input action or axis of a player's bindings that was left out, and why.
struct SkippedBindings
{
    std::string name;
    std::string reason;
    std::uint32_t line{ 0 }; // In the file; 0 for one the project lacks (layInputBindings)

    auto operator==(const SkippedBindings&) const -> bool = default;
};

/// @brief Reads a project file's 'input' object, the whole of `input.json` too (writeInputBindings).
/// @param skipped With it, an action or axis that names an input this build doesn't know is left out and added here, in
///        the file's order; without it that is an error, as in a project file.
/// @return serialize::ErrorCode::InvalidData for JSON of the wrong shape, with its line (parseProjectFile).
[[nodiscard]] auto readInput(const reflect::Node& input, std::vector<SkippedBindings>* skipped = nullptr)
    -> std::expected<platform::InputMap, serialize::Error>;

/// @brief The text of an 'input' object that readInput reads back as 'bindings': the actions and axes in the order they
///        were added, and the dead zone if it isn't the default. The same bindings give the same bytes.
/// @return serialize::ErrorCode::InvalidValue for what no such object can hold, naming the action or axis: an input
///         without a name (platform::inputSourceName), a gamepad axis in a pair, a scale that is 0 or not finite, or a
///         name that is not UTF-8; and for a dead zone outside [0, 1).
[[nodiscard]] auto writeInputBindings(const platform::InputMap& bindings) -> std::expected<std::string, serialize::Error>;

/// @brief Replaces the bindings of the actions and axes of 'map' that 'bindings' has too. The dead zone stays the map's.
/// @return Those the map has no action or axis for, which change nothing: the project dropped or renamed them.
[[nodiscard]] auto layInputBindings(platform::InputMap& map, const platform::InputMap& bindings) -> std::vector<SkippedBindings>;

/// @brief The actions and axes of 'map' whose bindings differ from those 'project' has, a map of the same names: what a
///        player changed. Without the dead zone.
[[nodiscard]] auto changedInputBindings(const platform::InputMap& map, const platform::InputMap& project) -> platform::InputMap;

/// @brief What the cook puts into the pak though no scene reaches it: cook.include's paths, then the icon when it is set
///        and not already listed, so a shipped game finds its window icon.
[[nodiscard]] auto cookIncludes(const ProjectFile& file) -> std::vector<std::string>;

/// @brief Reads the project file of the folder 'project'. A folder without one has the default settings (an empty
///        input map, Default the only layer), and so does an empty 'project'.
/// @return The file's path and what is wrong with it, or why it could not be read.
[[nodiscard]] auto loadProjectFile(const std::filesystem::path& project) -> std::expected<ProjectFile, std::string>;
}
