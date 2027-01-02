export module aegis.editor.core:undo_stack;
import std;
import :edits;

export namespace aegis::editor
{
/// @brief The history of edits: undo and redo walk it, a new edit drops what was undone, and a continuous edit (one
///        drag of a field or the gizmo, typing a name) is one entry. An entry holds one edit, or every edit recorded
///        while a group was open (beginGroup). Pure data; applyEdits writes an entry to the world.
class UndoStack
{
public:
    /// @brief The most entries kept; the oldest are dropped past it.
    static constexpr std::size_t maxDepth = 1000;

    /// @brief Records an edit that is already applied. With 'continuous' (the widget is still being dragged or typed
    ///        in) the next edit of the same target extends this one, keeping its old side, until seal() or an edit
    ///        that is not continuous; only field, component, override, rename, material, control field and control
    ///        rename edits merge, and only within one entry. An edit that changes nothing is ignored. While a group is open the edit joins the group's entry.
    void record(Edit edit, bool continuous = false);

    /// @brief Ends the continuous edit, if any: the next edit starts an entry of its own.
    void seal();

    /// @brief Opens a group: what is recorded until the matching endGroup() is one entry, titled 'title' for the Edit
    ///        menu ("Delete 5 entities"). A group opened inside an open group joins it (its title is ignored). A group
    ///        that records nothing adds no entry. Prefer UndoGroup, which ends it.
    ///        A 'continuous' group (one frame of a drag that edits several entities) extends the entry the previous
    ///        continuous group of the same title recorded, if nothing was recorded or sealed since: the whole drag is
    ///        one entry, until seal().
    void beginGroup(std::string title, bool continuous = false);
    /// @brief Closes the group beginGroup() opened; the outermost one ends its entry, sealing its continuous edit
    ///        unless the group was continuous.
    void endGroup();

    [[nodiscard]] auto canUndo() const -> bool { return m_applied > 0; }
    [[nodiscard]] auto canRedo() const -> bool { return m_applied < m_entries.size(); }

    /// @brief The edits of the entry undo (or redo) would revert (or reapply) next, in the order they were recorded;
    ///        empty if there is none. Valid until the next change.
    [[nodiscard]] auto nextUndo() const -> std::span<const Edit> { return canUndo() ? std::span<const Edit>{ m_entries[m_applied - 1].edits } : std::span<const Edit>{}; }
    [[nodiscard]] auto nextRedo() const -> std::span<const Edit> { return canRedo() ? std::span<const Edit>{ m_entries[m_applied].edits } : std::span<const Edit>{}; }
    /// @brief The title of the group that recorded that entry; empty for an entry of one edit recorded outside a group.
    [[nodiscard]] auto nextUndoTitle() const -> std::string_view { return canUndo() ? std::string_view{ m_entries[m_applied - 1].title } : std::string_view{}; }
    [[nodiscard]] auto nextRedoTitle() const -> std::string_view { return canRedo() ? std::string_view{ m_entries[m_applied].title } : std::string_view{}; }

    /// @brief Steps back and returns the entry's edits to revert (write their old sides, the last first), or none.
    ///        Valid until the next change.
    [[nodiscard]] auto undo() -> std::span<const Edit>;
    /// @brief Steps forward and returns the entry's edits to reapply (write their new sides, the first first), or
    ///        none. Valid until the next change.
    [[nodiscard]] auto redo() -> std::span<const Edit>;

    /// @brief Removes every entry that can be undone, after an undo that could not apply (its entry can never apply
    ///        again, and nothing before it can be reached past it); what can be redone stays. A saved marker at the
    ///        position or on the redo side stays with its state; one among the removed entries is gone, dirty until
    ///        the next markSaved. Ends every continuous edit.
    void dropUndoSide();
    /// @brief Removes every entry that can be redone, after a redo that could not apply, with the same rule for the
    ///        saved marker. Ends every continuous edit.
    void dropRedoSide();

    /// @brief Appends the document edits of 'other' that are in effect: each of its entries that can be undone, in
    ///        order, without its edits of the world, under its title; one that edits only the world is left out. What
    ///        'other' could redo is left out too. Nothing extends an appended entry. As with record(), what can be
    ///        redone here is dropped (only if something is appended), at most maxDepth entries stay, and worldDirty()
    ///        answers as before.
    void appendDocumentEdits(UndoStack&& other);

    /// @brief Marks the current state as the saved one (the scene was written).
    void markSaved();
    /// @brief Marks the current state as unsaved, with the saved state outside the history (a scene restored from
    ///        its autosave): dirty until the next markSaved, whatever undo and redo do.
    void markUnsaved();
    /// @brief Whether the state differs from the saved one: false right after markSaved, and again after undoing or
    ///        redoing back to it; always true once the saved state was dropped from the history.
    [[nodiscard]] auto dirty() const -> bool { return m_saved != m_applied; }
    /// @brief Whether the world differs from the saved one: as dirty(), but false while only edits of material files,
    ///        skeletons, import settings and UI documents, which have files of their own, lie between the two states, also once such
    ///        entries left the history.
    [[nodiscard]] auto worldDirty() const -> bool;

    /// @brief Forgets the history (another world); the current state counts as saved.
    void clear();

private:
    /// @brief One step of the history
    struct Entry
    {
        std::vector<Edit> edits; ///< In the order they were recorded
        std::string title;       ///< The group's; empty for an edit recorded outside a group
    };

    /// @brief Whether an entry from 'first' up to 'last' edits the world
    [[nodiscard]] auto editsWorld(std::size_t first, std::size_t last) const -> bool;
    /// @brief The saved markers before the entries that can be redone leave the history
    void unmarkRedoSide();
    void push(Entry entry);
    void sealAll();

    std::vector<Entry> m_entries;
    std::size_t m_applied{ 0 };                   ///< The entries in effect; the rest can be redone
    std::optional<std::size_t> m_saved{ 0 };      ///< m_applied when the scene was saved, or none once it left the history
    std::optional<std::size_t> m_worldSaved{ 0 }; ///< An m_applied the world was, or would be, as saved at; none once it left the history
    std::size_t m_groupDepth{ 0 };                ///< The groups open
    std::string m_groupTitle;                     ///< The outermost open group's
    bool m_groupRecorded{ false };                ///< The open group has its entry, the last one
    bool m_groupContinuous{ false };              ///< The open group is continuous
    bool m_groupContinues{ false };               ///< The last entry is a continuous group's, which the next one of its title extends
};

/// @brief Keeps a group of the stack open for its lifetime (UndoStack::beginGroup): what it records is one entry, or
///        with 'continuous' extends the previous continuous group's.
class UndoGroup
{
public:
    UndoGroup(UndoStack& stack, std::string title, bool continuous = false) :
        m_stack{ stack }
    {
        m_stack.beginGroup(std::move(title), continuous);
    }
    ~UndoGroup() { m_stack.endGroup(); }

    UndoGroup(const UndoGroup&) = delete;
    UndoGroup(UndoGroup&&) = delete;
    auto operator=(const UndoGroup&) -> UndoGroup& = delete;
    auto operator=(UndoGroup&&) -> UndoGroup& = delete;

private:
    UndoStack& m_stack;
};
}
