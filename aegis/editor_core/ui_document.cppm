export module aegis.editor.core:ui_document;
import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import :error;

export namespace aegis::editor
{
/// @brief A UI document file (`.ui`) the editor edits: its controls as a live control tree, and the text of the file as
///        last read or saved. The tree is never laid out or drawn; a canvas draws the document.
class EditedUiDocument
{
public:
    /// @brief Instantiates 'document', the file of 'asset' read from 'path' (its path in its asset root, with '/').
    ///        The saved text is the canonical text of that file, so a sparse, hand-written one doesn't open dirty.
    /// @return SerializeFailed if the document can't be instantiated or captured again
    [[nodiscard]] static auto create(std::uint64_t asset, std::string path, const serialize::UiDocument& document, const reflect::TypeRegistry& types)
        -> std::expected<EditedUiDocument, Error>;

    /// @brief The document's asset ID.
    [[nodiscard]] auto asset() const -> std::uint64_t { return m_asset; }
    [[nodiscard]] auto path() const -> const std::string& { return m_path; }
    /// @brief The file moved.
    void setPath(std::string path) { m_path = std::move(path); }
    /// @brief The file's name without its folder ("hud.ui").
    [[nodiscard]] auto fileName() const -> std::string_view;

    /// @brief The document's controls. Whoever changes them through the mutable tree calls markChanged() after.
    [[nodiscard]] auto tree() const -> const ui::ControlTree& { return m_tree; }
    [[nodiscard]] auto tree() -> ui::ControlTree& { return m_tree; }
    /// @brief The tree changed: capture(), text() and dirty() capture it again the next time they are asked, and it is
    ///        unpublished.
    void markChanged();

    /// @brief The document of the tree as it is now (serialize::saveUiDocument): what the asset slot gets when the
    ///        tree is published. Captured once per change; the object is never changed after, so a slot may share it.
    /// @return SerializeFailed if the tree can't be captured (a name or control ID saveUiDocument refuses)
    [[nodiscard]] auto capture(const reflect::TypeRegistry& types) const -> std::expected<std::shared_ptr<serialize::UiDocument>, Error>;
    /// @brief The file of the tree as it is now (writeUiDocument of capture()); written once per change.
    /// @return SerializeFailed if the tree can't be captured
    [[nodiscard]] auto text(const reflect::TypeRegistry& types) const -> std::expected<std::string, Error>;
    /// @brief Whether the tree changed (an edit, a revert) since the document's asset slot last got it (markPublished),
    ///        so the canvases that show it don't show it yet.
    [[nodiscard]] auto unpublished() const -> bool { return m_unpublished; }
    /// @brief The asset slot got capture() of the tree as it is now.
    void markPublished() { m_unpublished = false; }
    /// @brief The text of the file as last read or saved.
    [[nodiscard]] auto savedText() const -> const std::string& { return m_saved; }
    /// @brief Whether text() differs from the saved text, by value; true for a tree that can't be captured.
    [[nodiscard]] auto dirty(const reflect::TypeRegistry& types) const -> bool;
    /// @brief 'text' was written to the file: it is the saved text from now on.
    void markSaved(std::string text);
    /// @brief The file changed on disk and was read again as 'document' (a hot reload): its tree and its canonical text
    ///        are the tree and the saved text from now on, and it counts as published (the slot holds the reloaded
    ///        document). Edits not saved are lost, so the editor keeps a dirty document as it is instead. On a failure
    ///        nothing changes.
    auto reload(const serialize::UiDocument& document, const reflect::TypeRegistry& types) -> std::expected<void, Error>;
    /// @brief Back to the saved text (the unsaved-changes prompt's Don't Save): the tree is instantiated from it again,
    ///        unpublished.
    /// @return Whether the tree changed; SerializeFailed if the saved text no longer reads (nothing changes then)
    auto revert(const reflect::TypeRegistry& types) -> std::expected<bool, Error>;

    /// @brief Holds the document's asset slot for as long as the document lives, also while no window or scene uses it: the
    ///        asset library reloads only assets in use, so a file changed on disk reaches the document (reload), and
    ///        unsaved edits stay in the slot.
    void keepLoaded(assets::AssetRef<serialize::UiDocument> slot) { m_loaded = std::move(slot); }

private:
    EditedUiDocument(std::uint64_t asset, std::string path, ui::ControlTree tree, std::string saved);

    std::uint64_t m_asset;
    std::string m_path;
    ui::ControlTree m_tree;
    std::string m_saved;
    mutable std::shared_ptr<serialize::UiDocument> m_captured; ///< capture() of the tree, until it changes
    mutable std::optional<std::string> m_text;                 ///< text() of the tree, until it changes
    bool m_unpublished{ false };
    assets::AssetRef<serialize::UiDocument> m_loaded;
};

/// @brief The UI document files the editor has opened in this session, each with its edits, by asset ID. They outlive
///        the scenes, as material files do.
class EditedUiDocuments
{
public:
    /// @brief Adds the file of 'asset' as read from 'path' (EditedUiDocument::create), or returns the one opened before,
    ///        which keeps its edits.
    [[nodiscard]] auto open(std::uint64_t asset, std::string path, const serialize::UiDocument& document, const reflect::TypeRegistry& types)
        -> std::expected<EditedUiDocument*, Error>;
    /// @return Null if 'asset' was not opened.
    [[nodiscard]] auto find(std::uint64_t asset) -> EditedUiDocument*;
    [[nodiscard]] auto find(std::uint64_t asset) const -> const EditedUiDocument*;
    /// @brief Every open file, by asset ID.
    [[nodiscard]] auto all() -> std::vector<EditedUiDocument*>;

    /// @brief Whether any file has unsaved changes (EditedUiDocument::dirty).
    [[nodiscard]] auto dirty(const reflect::TypeRegistry& types) const -> bool;
    /// @brief The files with unsaved changes, by asset ID.
    [[nodiscard]] auto unsaved(const reflect::TypeRegistry& types) -> std::vector<EditedUiDocument*>;
    /// @brief Reverts every file with unsaved changes (EditedUiDocument::revert).
    /// @return The asset IDs of the files that changed; the first failure, after which the others are not reverted
    auto revert(const reflect::TypeRegistry& types) -> std::expected<std::vector<std::uint64_t>, Error>;

private:
    std::map<std::uint64_t, EditedUiDocument> m_documents;
};

/// @brief The selected controls of one UI document, by control ID, and the active one (the last selected). Selecting
///        a control of another document starts a new selection.
class ControlSelection
{
public:
    /// @brief Selects only 'control' of 'document', which becomes the active one.
    void select(std::uint64_t document, ui::ControlId control);
    /// @brief Adds 'control' to the selection and makes it the active one; a control of another document replaces it.
    void add(std::uint64_t document, ui::ControlId control);
    /// @brief Removes 'control' of 'document', if it is selected.
    void remove(std::uint64_t document, ui::ControlId control);
    /// @brief Removes 'control' if it is selected, else adds it as the active one (a Ctrl+click).
    void toggle(std::uint64_t document, ui::ControlId control);
    /// @brief Selects only 'controls' of 'document', in their order: the last becomes the active one.
    void assign(std::uint64_t document, std::span<const ui::ControlId> controls);
    /// @brief Selects nothing, in no document.
    void clear();

    /// @brief The asset ID of the document the selected controls belong to; 0 after clear().
    [[nodiscard]] auto document() const -> std::uint64_t { return m_document; }
    [[nodiscard]] auto contains(std::uint64_t document, ui::ControlId control) const -> bool;
    [[nodiscard]] auto empty() const -> bool { return m_controls.empty(); }
    /// @brief The selected controls in the order they were selected; the active one is last.
    [[nodiscard]] auto controls() const -> std::span<const ui::ControlId> { return m_controls; }
    /// @brief The last selected control, or none.
    [[nodiscard]] auto active() const -> std::optional<ui::ControlId>;

    /// @brief Drops the controls that are no longer in 'tree', the document's control tree. Not a change stamp()
    ///        counts: nobody selected.
    void prune(const ui::ControlTree& tree);

    /// @brief When select, add, remove, toggle, assign or clear last changed the selection, on the clock it shares with
    ///        the entities' Selection (Selection::stamp); 0 if none of them ran yet.
    [[nodiscard]] auto stamp() const -> std::uint64_t { return m_stamp; }

private:
    std::uint64_t m_document{ 0 };
    std::vector<ui::ControlId> m_controls;
    std::uint64_t m_stamp{ 0 };
};

/// @brief Checks 'name' as the new name of 'control': not empty, no '/', and no sibling of that name (the rules
///        serialize::parseUiDocument checks).
/// @return InvalidName with the rule it breaks
[[nodiscard]] auto checkControlName(const ui::Control& control, std::string_view name) -> std::expected<void, Error>;

/// @brief A random control ID that is not zero and that no control of 'tree' has (64 bits, as an asset ID's).
[[nodiscard]] auto newControlId(const ui::ControlTree& tree) -> ui::ControlId;

/// @brief A name for a new child of 'parent': 'base', or "base 2", "base 3" and up while a child of 'parent' has the
///        name. A trailing number on 'base' ("Button 2") is dropped first, so a copy of "Button 2" next to "Button"
///        is "Button 3".
[[nodiscard]] auto uniqueChildName(const ui::Control& parent, std::string_view base) -> std::string;

/// @brief The selected controls of 'tree' none of whose ancestors is selected, in tree order (depth first, a parent
///        before its children): what Delete, Duplicate and a drag act on (a selected control's subtree goes with it).
///        IDs of no control of the tree are skipped.
[[nodiscard]] auto selectedRoots(const ui::ControlTree& tree, const ControlSelection& selection) -> std::vector<ui::ControlId>;

/// @brief The control types the UI document editor's Add menus offer: the registered controls (reflect::TypeCategory::Control)
///        that have a ui::ControlFactory, sorted by name (the built-in controls register no category).
[[nodiscard]] auto creatableControls(const reflect::TypeRegistry& types) -> std::vector<const reflect::TypeInfo*>;

/// @brief Where controls dragged onto a row of the UI document editor go, by the part of the row they are dropped on.
enum class ControlDrop
{
    Before, ///< Before the row's control, among its siblings (the row's upper edge)
    Into,   ///< Into the row's control, as its last children (the row's middle)
    After,  ///< After the row's control, among its siblings (the row's lower edge)
};

/// @brief The part of a row a drop at 'y' falls on, 'y' being the fraction of the row's height from its top: the upper
///        and lower quarters put the controls before or after the row's control, the middle into it.
[[nodiscard]] auto controlDropAt(float y) -> ControlDrop;

/// @brief The selected controls of 'tree' that Delete, Duplicate and a drag act on: selectedRoots of the selection
///        without the root, which stays where it is (so a selected root doesn't hide the other selected controls).
[[nodiscard]] auto selectedRootsBelowRoot(const ui::ControlTree& tree, const ControlSelection& selection) -> std::vector<ui::ControlId>;

/// @brief Checks a drop of 'controls' (selectedRoots: in tree order, none inside another) on 'target' in 'zone'.
/// @return The control they become children of; RootControl for the root among 'controls' or a drop before or after
///         the root; UiFailed (ui::ErrorCode::InvalidMove) for a target that is one of 'controls' or inside one;
///         InvalidName when two of the new parent's children would share a name; MissingControl for a control or target
///         that is not in 'tree'
[[nodiscard]] auto checkControlDrop(const ui::ControlTree& tree, std::span<const ui::ControlId> controls, ui::ControlId target, ControlDrop zone)
    -> std::expected<ui::ControlId, Error>;

/// @brief The offsets in UI units that place a control with 'anchors' at 'rect' inside 'parentRect' (the inverse of the
///        anchors-and-offsets layout). Both rectangles are in pixels, with 'scale' pixels per UI unit, as the last
///        layout left them; a scale at or below zero counts as 1.
[[nodiscard]] auto offsetsKeepingRect(const ui::Sides& anchors, const ui::Rect& rect, const ui::Rect& parentRect, float scale) -> ui::Sides;

/// @brief The path of a new UI document file in 'folder' (with '/', empty for the root): "New UI Document.ui", or
///        "New UI Document 2.ui" and up while 'taken' says the path is in use.
[[nodiscard]] auto newUiDocumentPath(std::string_view folder, const std::function<bool(std::string_view path)>& taken) -> std::string;

/// @brief The text of a new UI document file with the asset ID 'asset': its root is a Control named "Root" with
///        FullRect anchors and a new random control ID.
/// @return SerializeFailed if 'types' has no Control type (ui::registerControls)
[[nodiscard]] auto newUiDocumentText(std::uint64_t asset, const reflect::TypeRegistry& types) -> std::expected<std::string, Error>;
}
