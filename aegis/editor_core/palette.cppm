export module aegis.editor.core:palette;
import std;

export namespace aegis::editor
{
/// @brief What a command palette entry is, and so what picking it does: run an action, open a panel, select an entity,
///        reveal an asset in the Content panel, open a scene.
enum class PaletteKind
{
    Action,
    Panel,
    Entity,
    Asset,
    Scene,
};

/// @brief A source of the palette, named by the prefix typed before the query: '>' actions and panels, '@' the
///        world's entities, '#' assets, ':' the project's scenes.
enum class PaletteSource
{
    Commands,
    Entities,
    Assets,
    Scenes,
};

/// @brief The source 'kind' is listed in (panels share the actions').
[[nodiscard]] auto paletteSource(PaletteKind kind) -> PaletteSource;
/// @brief The prefix that names 'source': '>', '@', '#' or ':'.
[[nodiscard]] auto palettePrefix(PaletteSource source) -> char;

/// @brief A query as typed into the palette: the source its prefix names, and the text after it.
struct PaletteQuery
{
    /// @brief The source the prefix names; none (no prefix) searches all of them.
    std::optional<PaletteSource> source;
    /// @brief What to match, without the prefix and the spaces after it.
    std::string text;

    /// @brief Whether entries of 'kind' are searched.
    [[nodiscard]] auto includes(PaletteKind kind) const -> bool { return !source || *source == paletteSource(kind); }
};

/// @brief Splits a typed query into its prefix's source and the text after it.
[[nodiscard]] auto parsePaletteQuery(std::string_view query) -> PaletteQuery;

/// @brief How well 'pattern' matches 'text': its characters in order, not necessarily next to each other, ignoring
///        ASCII case. Characters at a word's start (after a space, '_', '-', '.', '/', or a capital after a lower case
///        letter) and runs of contiguous ones score higher; gaps between them lower. None if 'text' does not hold
///        'pattern' as a subsequence; 0 for the empty pattern.
[[nodiscard]] auto paletteMatch(std::string_view pattern, std::string_view text) -> std::optional<int>;

/// @brief An entry the palette picked, by its kind and stable identity: what the recent picks keep.
struct PalettePick
{
    PaletteKind kind{ PaletteKind::Action };
    /// @brief The action's id, the panel's name, the scene's path, or the asset's ID or the entity's StableId in decimal.
    std::string key;

    [[nodiscard]] auto operator==(const PalettePick&) const -> bool = default;
};

/// @brief One entry the palette can list: its identity and the text matched and shown (the action's or panel's label,
///        the entity's name, the asset's or scene's path).
struct PaletteEntry
{
    PalettePick pick;
    std::string text;
};

/// @brief The most rows the palette lists.
inline constexpr std::size_t paletteLimit = 50;

/// @brief The entries to list for the typed 'query', as indices into 'entries', at most 'limit'. A query with text lists
///        the entries of its source that match it (paletteMatch), the best first; ties go to the more recent pick, then
///        the shorter text. A prefix alone lists every entry of its source in that order. The empty query lists the
///        'recent' picks (the most recent first) that are among 'entries'.
[[nodiscard]] auto rankPalette(std::span<const PaletteEntry> entries, std::string_view query, std::span<const PalettePick> recent,
    std::size_t limit = paletteLimit) -> std::vector<std::size_t>;
}
