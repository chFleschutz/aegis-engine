export module aegis.editor:palette;
import std;
import aegis.editor.core;
import aegis.engine;
import :actions;
import :workspace;

export namespace aegis::editor
{
/// @brief The command palette (Ctrl+K): a search field over a list at the top center of the main viewport, a popup that
///        Escape or a click outside closes. It lists the actions and panels ('>'), the world's entities ('@', the play
///        world's while playing), the assets ('#') and the project's scenes (':'); an unprefixed query searches them all
///        and the empty one lists the recent picks (RecentPicks). The arrow keys move, Enter or a click picks: an action
///        runs (a disabled one is dimmed and doesn't), a panel opens and takes the focus, an entity is selected and
///        framed, an asset is revealed in the Content panel, a scene opens (through the unsaved-changes prompt).
class CommandPalette
{
public:
    /// @brief The palette over 'actions' and the panels of 'workspace', which with 'editor' must outlive it; picking a
    ///        scene calls 'openScene' with its asset ID.
    CommandPalette(EditorContext& editor, ActionRegistry& actions, Workspace& workspace, std::function<void(std::uint64_t scene)> openScene);

    /// @brief Opens the palette at its next draw with 'query' typed (":" for File > Open...).
    void open(std::string_view query = {});

    /// @brief Keeps the recent picks in 'file' (recentPicksPath), reading them now; an empty path keeps none.
    void setRecentFile(std::filesystem::path file);

    /// @brief The popup while open. Call it once per frame inside the main window, with the other popups.
    void draw(FrameContext& frame);

private:
    // How an entry's row looks: its icon and the icon's color (an ImU32), the muted text at its right (an action's shortcut,
    // what picking a scene or an asset does, so the two rows of a scene file differ) and whether it can run.
    struct RowLook
    {
        const char* icon{ nullptr };
        std::uint32_t iconColor{ 0 };
        std::string trailing;
        bool enabled{ true };
    };

    /// @brief Reads the entries from the actions, the panels, the world and the asset database again, and ranks them for
    ///        the query. On opening and when the query changes, not every frame.
    void refresh(FrameContext& frame);
    /// @brief The list's rows and their keyboard selection; returns the row clicked, if any.
    [[nodiscard]] auto drawRows() -> std::optional<std::size_t>;
    /// @brief Does what picking the entry 'index' does and remembers it; false (nothing done) for a disabled action or an
    ///        entry that is gone.
    auto pick(std::size_t index, FrameContext& frame) -> bool;
    void saveRecent();

    EditorContext& m_editor;
    ActionRegistry& m_actions;
    Workspace& m_workspace;
    std::function<void(std::uint64_t)> m_openScene;
    std::optional<std::string> m_openRequest; // open's query, until the next draw
    std::string m_query;
    std::vector<PaletteEntry> m_entries;
    std::vector<RowLook> m_looks;         // By entry
    std::vector<std::uint64_t> m_targets; // By entry: the asset ID of an asset or a scene, the StableId of an entity
    std::vector<std::size_t> m_rows;      // The listed entries, by index
    std::size_t m_selected{ 0 };          // Into m_rows
    bool m_scrollToSelected{ false };     // The list scrolls the selected row into view at its next draw
    bool m_focusField{ false };           // The search field takes the keyboard at the next draw
    std::string m_focusWindow;            // A picked panel's window, which takes the focus at the next draw
    RecentPicks m_recent;
    std::filesystem::path m_recentFile; // Empty keeps none
};
}
