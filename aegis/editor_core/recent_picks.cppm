export module aegis.editor.core:recent_picks;
import std;
import :error;
import :palette;

export namespace aegis::editor
{
/// @brief The command palette's last picks, which its empty query lists and which break its ties. Kept per project, not in
///        the user's preferences (`<project>/.aegis/editor/recent_picks.json`, recentPicksPath). A pick that doesn't resolve
///        now (an entity of another scene, a deleted asset) stays: the palette skips it.
struct RecentPicks
{
    /// @brief The most picks kept; the oldest are dropped past it.
    static constexpr std::size_t limit = 20;

    /// @brief The most recent first.
    std::vector<PalettePick> picks;

    /// @brief Moves 'pick' to the front, dropping the oldest beyond the limit.
    void add(PalettePick pick);

    [[nodiscard]] auto operator==(const RecentPicks&) const -> bool = default;
};

/// @brief `<project>/.aegis/editor/recent_picks.json`, next to the recent scenes.
[[nodiscard]] auto recentPicksPath(const std::filesystem::path& project) -> std::filesystem::path;

/// @brief Reads 'file'. A missing file gives an empty list; more picks than the limit are cut, duplicates and picks of an
///        unknown kind dropped.
/// @return FileFailed when the file exists but cannot be read, JsonFailed when it does not parse.
[[nodiscard]] auto loadRecentPicks(const std::filesystem::path& file) -> std::expected<RecentPicks, Error>;

/// @brief Writes 'file', creating its folder.
[[nodiscard]] auto saveRecentPicks(const RecentPicks& picks, const std::filesystem::path& file) -> std::expected<void, Error>;
}
