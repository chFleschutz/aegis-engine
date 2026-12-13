export module aegis.editor.core:ui_document;
import std;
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
    /// @brief The file's name without its folder ("hud.ui").
    [[nodiscard]] auto fileName() const -> std::string_view;

    /// @brief The document's controls. Whoever changes them through the mutable tree calls markChanged() after.
    [[nodiscard]] auto tree() const -> const ui::ControlTree& { return m_tree; }
    [[nodiscard]] auto tree() -> ui::ControlTree& { return m_tree; }
    /// @brief The tree changed: text() and dirty() write the file again the next time they are asked.
    void markChanged() { m_text.reset(); }

    /// @brief The file of the tree as it is now (serialize::saveUiDocument, writeUiDocument); written once per change.
    /// @return SerializeFailed if the tree can't be captured (a name or control ID saveUiDocument refuses)
    [[nodiscard]] auto text(const reflect::TypeRegistry& types) const -> std::expected<std::string, Error>;
    /// @brief The text of the file as last read or saved.
    [[nodiscard]] auto savedText() const -> const std::string& { return m_saved; }
    /// @brief Whether text() differs from the saved text, by value; true for a tree that can't be captured.
    [[nodiscard]] auto dirty(const reflect::TypeRegistry& types) const -> bool;
    /// @brief 'text' was written to the file: it is the saved text from now on.
    void markSaved(std::string text);
    /// @brief The file changed on disk and was read again as 'document' (a hot reload): its tree and its canonical text
    ///        are the tree and the saved text from now on. Edits not saved are lost, so the editor keeps a dirty
    ///        document as it is instead. On a failure nothing changes.
    auto reload(const serialize::UiDocument& document, const reflect::TypeRegistry& types) -> std::expected<void, Error>;
    /// @brief Back to the saved text (the unsaved-changes prompt's Don't Save): the tree is instantiated from it again.
    /// @return Whether the tree changed; SerializeFailed if the saved text no longer reads (nothing changes then)
    auto revert(const reflect::TypeRegistry& types) -> std::expected<bool, Error>;

private:
    EditedUiDocument(std::uint64_t asset, std::string path, ui::ControlTree tree, std::string saved);

    std::uint64_t m_asset;
    std::string m_path;
    ui::ControlTree m_tree;
    std::string m_saved;
    mutable std::optional<std::string> m_text; ///< text() of the tree, until it changes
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

    /// @brief Drops the controls that are no longer in 'tree', the document's control tree.
    void prune(const ui::ControlTree& tree);

private:
    std::uint64_t m_document{ 0 };
    std::vector<ui::ControlId> m_controls;
};

/// @brief Checks 'name' as the new name of 'control': not empty, no '/', and no sibling of that name (the rules
///        serialize::parseUiDocument checks).
/// @return InvalidName with the rule it breaks
[[nodiscard]] auto checkControlName(const ui::Control& control, std::string_view name) -> std::expected<void, Error>;
}
