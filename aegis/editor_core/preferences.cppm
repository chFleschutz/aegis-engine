export module aegis.editor.core:preferences;
import std;
import :error;

export namespace aegis::editor
{
/// @brief The editor's settings that belong to the user, not to a project or scene. Kept in the user config
///        folder (preferencesPath) as JSON.
struct EditorPreferences
{
    /// @brief The viewport camera's speed, in units per second.
    float cameraSpeed{ 5.0f };
    /// @brief The gizmo's snap steps, used while snapping is on (the viewport toolbar's toggle, which Ctrl inverts): units, degrees and a scale factor.
    float snapTranslate{ 0.5f };
    float snapRotate{ 15.0f };
    float snapScale{ 0.1f };
    /// @brief Whether the viewport shows the icons of lights, cameras, emitters, decals, billboards and audio sources (the
    ///        Show menu's Icons); hidden ones can't be clicked.
    bool showIcons{ true };
    /// @brief The viewport's Show menu: the grid on the ground (Z = 0), the selected meshes' culling spheres, the lights'
    ///        ranges, the cameras' frusta, the post-process volumes' boxes and the decals' boxes, the last four for the
    ///        selected entities only or, with ...ForAll, for every one.
    bool showGrid{ true };
    bool showBounds{ false };
    bool showLightRanges{ true };
    bool showLightRangesForAll{ false };
    bool showCameraFrusta{ true };
    bool showCameraFrustaForAll{ false };
    bool showPostProcessVolumes{ true };
    bool showPostProcessVolumesForAll{ false };
    bool showDecalBoxes{ true };
    bool showDecalBoxesForAll{ false };
    /// @brief Whether the viewport shows the stats overlay (the toggle in its top right corner).
    bool showStats{ false };
    /// @brief Scales the whole UI (fonts and sizes), 1 is unscaled.
    float uiScale{ 1.0f };
    /// @brief How often the edited scene is autosaved while it has unsaved changes, in minutes (it also is on entering
    ///        Play); 0 turns autosaving off.
    int autosaveMinutes{ 2 };
    /// @brief The drawer's height (Content, Console), as a share of the viewport's; dragging its top edge changes it.
    float drawerHeight{ 0.4f };
    /// @brief Whether Play enters full viewport (the viewport over the whole window); Stop then leaves it.
    bool fullViewportOnPlay{ false };
    /// @brief Project folders as UTF-8, the most recent first.
    std::vector<std::string> recentProjects;

    /// @brief Moves 'project' to the front of recentProjects, dropping the oldest beyond 'limit'.
    void addRecentProject(const std::filesystem::path& project, std::size_t limit = 10);
    /// @brief Puts values a hand-edited file may get wrong back into range.
    void clamp();

    [[nodiscard]] auto operator==(const EditorPreferences&) const -> bool = default;
};

/// @brief The longest autosave interval, in minutes (EditorPreferences::clamp keeps it).
inline constexpr int maxAutosaveMinutes = 60;

/// @brief The range EditorPreferences::clamp keeps the camera speed in, in units per second.
inline constexpr float minCameraSpeed = 0.01f;
inline constexpr float maxCameraSpeed = 1000.0f;

/// @brief The range EditorPreferences::clamp keeps the drawer's height in, as shares of the viewport's.
inline constexpr float minDrawerHeight = 0.1f;
inline constexpr float maxDrawerHeight = 0.9f;

/// @brief The UI scales the preferences offer, the steps of the "UI scale" combo. A hand-edited file may hold any
///        other value in range (EditorPreferences::clamp keeps it).
inline constexpr std::array<float, 6> uiScaleSteps{ 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };

/// @brief The index in uiScaleSteps of 'scale'; empty when it is none of them.
[[nodiscard]] auto uiScaleStep(float scale) -> std::optional<std::size_t>;

/// @brief 'scale' as the combo shows it: "125%" for a step, "Custom (1.30)" for any other value.
[[nodiscard]] auto uiScaleLabel(float scale) -> std::string;

/// @brief The scale the UI ends up at, from the monitor's content scale and the user's UI scale: "\u00D7 1.5 monitor = 225%".
[[nodiscard]] auto effectiveScaleLabel(float contentScale, float uiScale) -> std::string;

/// @brief `<config>/Aegis/editor.json`: %APPDATA% on Windows, $XDG_CONFIG_HOME or ~/.config (as `aegis`) on
///        Linux. Empty if the platform names no config folder.
[[nodiscard]] auto preferencesPath() -> std::filesystem::path;

/// @brief Reads 'file'. A missing file gives the defaults; missing keys keep theirs.
/// @return FileFailed when the file exists but cannot be read, JsonFailed when it does not parse.
[[nodiscard]] auto loadPreferences(const std::filesystem::path& file) -> std::expected<EditorPreferences, Error>;

/// @brief Keeps a preferences file that loadPreferences can't use, so the next save doesn't overwrite it: renames it to
///        `<name>.bad` beside it, replacing the one kept before.
/// @return The `.bad` file, or FileFailed when 'file' can't be renamed; it stays as it is then, so don't save over it.
[[nodiscard]] auto keepBrokenPreferences(const std::filesystem::path& file) -> std::expected<std::filesystem::path, Error>;

/// @brief Writes 'file', creating its folder. A failed write leaves the file as it was.
[[nodiscard]] auto savePreferences(const EditorPreferences& preferences, const std::filesystem::path& file) -> std::expected<void, Error>;
}
