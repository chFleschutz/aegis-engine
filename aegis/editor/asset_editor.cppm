export module aegis.editor:asset_editor;
import std;
import aegis.editor.core;
import aegis.engine;

export namespace aegis::editor
{
/// @brief One open asset in a window of its own (the glossary's asset editor): its settings and its preview. The
///        workspace owns the open ones, one per asset (Workspace::openAsset), and begins and ends their windows; an asset
///        editor draws only the contents. Unsaved edits live in the editor context (MaterialDocuments, SkeletonDocuments, ImportSettingsDocuments,
///        EditedUiDocuments), so closing the window keeps them.
class AssetEditor
{
public:
    /// @brief The editor of the asset 'asset' (an asset ID).
    explicit AssetEditor(std::uint64_t asset) :
        m_asset{ asset }
    {
    }
    AssetEditor(const AssetEditor&) = delete;
    AssetEditor(AssetEditor&&) = delete;
    virtual ~AssetEditor() = default;

    auto operator=(const AssetEditor&) -> AssetEditor& = delete;
    auto operator=(AssetEditor&&) -> AssetEditor& = delete;

    /// @brief The asset ID of the asset it shows.
    [[nodiscard]] auto asset() const -> std::uint64_t { return m_asset; }
    /// @brief The icon its tab shows before the title (one of theme::icons).
    [[nodiscard]] virtual auto icon() const -> const char* = 0;
    /// @brief Its window's title: the file's name with its extension, as written; a part's sub-asset key follows it.
    [[nodiscard]] virtual auto title(const EditorContext& editor) const -> std::string = 0;
    /// @brief Whether the asset has unsaved edits, which the window's label marks with a `*`.
    [[nodiscard]] virtual auto dirty(const EditorContext& editor) const -> bool = 0;
    /// @brief Draws the window's contents at the frame's safe point, inside the window the workspace began for it.
    virtual void draw(EditorContext& editor, FrameContext& frame) = 0;

    /// @brief Applies what is still being typed (a name, say) and seals the undo entry of an edit still going on, its own
    ///        alone: another window's drag stays one entry. Before a save or what loses unsaved edits, also outside a frame
    ///        (the window's close request). The widget may keep the keyboard or the mouse: what follows is a new edit.
    virtual void commitEdits(EditorContext&) {}

    /// @brief Finishes the edits still going on (commitEdits), and what else needs the frame: the window closes, or is
    ///        hidden this frame, so no draw sees its widget left. Called every frame while hidden.
    virtual void finishEdits(EditorContext&, FrameContext&) {}

    /// @brief The window was closed: gives back what the editor holds of the engine (its preview's world), at the safe
    ///        point and after the frame's last draw. The workspace then destroys the editor. Not called at shutdown.
    virtual void close(FrameContext&) {}

    /// @brief Whether a draw showed the asset, not a note that it can't; for the checks of --editor-edit-asset and
    ///        --editor-edit-skeleton.
    [[nodiscard]] auto wasShown() const -> bool { return m_shown; }

protected:
    /// @brief The draw going on shows the asset.
    void markShown() { m_shown = true; }

private:
    std::uint64_t m_asset;
    bool m_shown{ false };
};

/// @brief Opens an asset of the project's database: reads what its editor shows and makes the editor, or says why the
///        asset can't be opened.
using AssetEditorFactory = std::function<std::expected<std::unique_ptr<AssetEditor>, Error>(const assets::AssetEntry&, EditorContext&, FrameContext&)>;

/// @brief What names the window of the asset 'asset' (windowName takes it as a title): "Asset/" and the asset's ID as 16
///        hex digits.
inline auto assetWindowTitle(std::uint64_t asset) -> std::string
{
    return std::format("Asset/{:016x}", asset);
}

/// @brief The label of the window of the asset 'asset': the icon, the title and a `*` while 'dirty'. ImGui identifies the
///        window by the asset (assetWindowTitle), so a rename or the `*` keeps its place. A "##" in the title is written
///        "# #", since ImGui shows a label only up to the first one.
inline auto assetEditorLabel(const char* icon, std::string_view title, bool dirty, std::uint64_t asset) -> std::string
{
    std::string shown;
    for (const char c : title)
    {
        if (c == '#' && shown.ends_with('#'))
            shown += ' ';
        shown += c;
    }
    return std::format("{} {}{}###{}", icon, shown, dirty ? "*" : "", assetWindowTitle(asset));
}
}
