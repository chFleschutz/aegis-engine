export module aegis.editor.core:context;
import std;
import aegis.reflect;
import aegis.ui;
import aegis.world;
import :console;
import :edits;
import :frame_time_history;
import :import_settings_document;
import :inspector;
import :material_document;
import :preferences;
import :selection;
import :skeleton_document;
import :ui_document;
import :undo_stack;

export namespace aegis::editor
{
/// @brief What the inspector shows: the selection that changed last (EditorContext::inspected).
enum class Inspected
{
    Entities, ///< The selected entities (Selection)
    Controls, ///< The selected controls of a UI document (ControlSelection)
};

/// @brief What the editor's panels share: the world they show and edit, and the selection. Panels never
///        call each other; they read and change this.
class EditorContext
{
public:
    /// @brief The world the panels show and edit, or null before the first frame.
    [[nodiscard]] auto world() const -> world::World* { return m_world; }
    /// @brief Switches to 'world'; a selection and an undo history made in another world are cleared. Not while
    ///        playing (exitPlay first).
    void setWorld(world::World& world);

    /// @brief Switches the panels to 'play', a copy of the edit world: the selection stays (the copy keeps the
    ///        StableIds), the edit world's history is set aside and edits made while playing get one of their own.
    void enterPlay(world::World& play);
    /// @brief Back to the edit world from before enterPlay, with its history. The edits of documents (materials, sockets,
    ///        import settings, UI documents) made while playing are added to it, as the documents keep them
    ///        (UndoStack::appendDocumentEdits); the rest of the play history is dropped.
    void exitPlay();
    /// @brief Whether the panels show a play world (enterPlay).
    [[nodiscard]] auto playing() const -> bool { return m_editWorld != nullptr; }
    /// @brief The world that is saved: the edit world, also while playing; null before the first frame.
    [[nodiscard]] auto editWorld() const -> world::World* { return m_editWorld ? m_editWorld : m_world; }

    [[nodiscard]] auto selection() -> Selection& { return m_selection; }
    [[nodiscard]] auto selection() const -> const Selection& { return m_selection; }

    /// @brief The selected controls of the open UI documents (the UI document editors' rows).
    [[nodiscard]] auto controlSelection() -> ControlSelection& { return m_controlSelection; }
    [[nodiscard]] auto controlSelection() const -> const ControlSelection& { return m_controlSelection; }
    /// @brief Which selection the inspector shows: the one changed last (Selection::stamp, ControlSelection::stamp), the
    ///        entities while neither changed yet. Pruning changes neither.
    [[nodiscard]] auto inspected() const -> Inspected
    {
        return m_controlSelection.stamp() > m_selection.stamp() ? Inspected::Controls : Inspected::Entities;
    }

    /// @brief The history of edits of the world the panels show (while playing, the play world's); the edit world's
    ///        saved marker is the scene's dirty flag (unsaved).
    [[nodiscard]] auto undoStack() -> UndoStack& { return m_undo; }
    [[nodiscard]] auto undoStack() const -> const UndoStack& { return m_undo; }

    [[nodiscard]] auto console() -> ConsoleBuffer& { return m_console; }
    [[nodiscard]] auto console() const -> const ConsoleBuffer& { return m_console; }

    /// @brief The last frames' times, which the shell adds once a frame (the Profiler panel's graph and tables, the status
    ///        bar's times).
    [[nodiscard]] auto frameTimes() -> FrameTimeHistory& { return m_frameTimes; }
    [[nodiscard]] auto frameTimes() const -> const FrameTimeHistory& { return m_frameTimes; }

    [[nodiscard]] auto preferences() -> EditorPreferences& { return m_preferences; }
    [[nodiscard]] auto preferences() const -> const EditorPreferences& { return m_preferences; }

    /// @brief The material files opened in the material editor, with their edits; closing its window keeps them.
    [[nodiscard]] auto materials() -> MaterialDocuments& { return m_materials; }
    [[nodiscard]] auto materials() const -> const MaterialDocuments& { return m_materials; }

    /// @brief The skeletons whose sockets were opened in the skeleton editor, with their edits; closing its window keeps
    ///        them.
    [[nodiscard]] auto skeletons() -> SkeletonDocuments& { return m_skeletons; }
    [[nodiscard]] auto skeletons() const -> const SkeletonDocuments& { return m_skeletons; }

    /// @brief The files whose import settings were opened in the texture or the model editor, with their edits; closing the
    ///        window keeps them.
    [[nodiscard]] auto importSettings() -> ImportSettingsDocuments& { return m_importSettings; }
    [[nodiscard]] auto importSettings() const -> const ImportSettingsDocuments& { return m_importSettings; }

    /// @brief The UI document files opened in the editor, with their edits.
    [[nodiscard]] auto uiDocuments() -> EditedUiDocuments& { return m_uiDocuments; }
    [[nodiscard]] auto uiDocuments() const -> const EditedUiDocuments& { return m_uiDocuments; }
    /// @brief The asset ID of the UI document whose window had the focus last, which the viewport's UI tool button edits;
    ///        0 for none. The windows set it.
    [[nodiscard]] auto shownUiDocument() const -> std::uint64_t { return m_shownUiDocument; }
    void showUiDocument(std::uint64_t document) { m_shownUiDocument = document; }

    /// @brief Finds the control tree a window draws for a document; null while it draws none.
    using FindDrawnTree = std::function<const ui::ControlTree*()>;
    /// @brief The window of the UI document 'document' is open and draws it on a canvas of its own, whose tree 'find'
    ///        gives while it shows the document as last published; none as the window closes.
    void setWindowCanvas(std::uint64_t document, FindDrawnTree find)
    {
        if (find)
            m_windowCanvases.insert_or_assign(document, std::move(find));
        else
            m_windowCanvases.erase(document);
    }
    /// @brief The control tree the window of the UI document 'document' draws: where the controls are when no canvas of
    ///        the edit world shows them, and while playing. Null while the window is closed or draws none.
    [[nodiscard]] auto windowCanvas(std::uint64_t document) const -> const ui::ControlTree*
    {
        const auto found = m_windowCanvases.find(document);
        return found == m_windowCanvases.end() ? nullptr : found->second();
    }

    /// @brief The game's type registry, which the edits are recorded through (edits()) and the UI documents are captured
    ///        and compared through; the editor session sets it at startup. Without it, unsaved() leaves the UI documents out and
    ///        edits() asserts.
    void setTypes(const reflect::TypeRegistry& types) { m_types = &types; }
    [[nodiscard]] auto types() const -> const reflect::TypeRegistry* { return m_types; }

    /// @brief What the edits need of the asset library, which this module cannot name; the editor session sets them at
    ///        startup.
    ///        'prepare' resolves the asset references of a written component (AssetLibrary::resolve), 'applyMaterial'
    ///        shows an edited material file in its loaded material (AssetLibrary::applyMaterialFile) and 'applySockets'
    ///        an edited skeleton's sockets in the loaded skeleton (AssetLibrary::setSkeletonSockets). Unset ones (the
    ///        tests) leave EditWorld's defaults.
    void setAssetHooks(PrepareField prepare, ApplyMaterial applyMaterial, ApplySockets applySockets);
    /// @brief The world the panels show (world(): the play world while playing) as the edits see it, with the asset
    ///        hooks, the material files, skeletons, import settings and UI documents opened here and the scene the edit world is saved
    ///        as. Built at each call, as Play, Stop, New and Open swap the world during a frame: never keep it across them.
    /// @note The types (setTypes) and the world (setWorld) must be set.
    [[nodiscard]] auto edits() -> EditWorld;

    /// @brief Whether there are changes that are not saved: the edit world's (sceneUnsaved) or another file's
    ///        (documentsUnsaved), which Save writes too.
    [[nodiscard]] auto unsaved() const -> bool { return sceneUnsaved() || documentsUnsaved(); }
    /// @brief Whether a file besides the scene has changes that are not saved: a material file's
    ///        (MaterialDocuments::dirty), a skeleton's sockets (SkeletonDocuments::dirty), a file's import settings
    ///        (ImportSettingsDocuments::dirty) or a UI document's (uiDocumentsUnsaved).
    [[nodiscard]] auto documentsUnsaved() const -> bool { return m_materials.dirty() || m_skeletons.dirty() || m_importSettings.dirty() || uiDocumentsUnsaved(); }
    /// @brief Whether a UI document has unsaved changes (EditedUiDocuments::dirty); false before setTypes.
    [[nodiscard]] auto uiDocumentsUnsaved() const -> bool { return m_types && m_uiDocuments.dirty(*m_types); }
    /// @brief Whether the edit world itself differs from the saved scene (UndoStack::worldDirty, also while playing),
    ///        so Save has a scene to write: the edits of the other files are on the same history.
    [[nodiscard]] auto sceneUnsaved() const -> bool { return (playing() ? m_editUndo : m_undo).worldDirty(); }
    /// @brief Marks the edit world as saved (its history's saved marker), also while playing.
    void markSaved() { (playing() ? m_editUndo : m_undo).markSaved(); }
    /// @brief Forgets the selection and the edit history, for another scene in the same world. Not while playing.
    void resetScene();
    /// @brief The scene asset the edit world is saved as (no instance in it may hold that scene); none for a new scene.
    [[nodiscard]] auto scene() const -> std::optional<std::uint64_t> { return m_scene; }
    /// @brief Names the scene asset the edit world is saved as (SceneDocument does, as it opens and saves scenes).
    void setScene(std::optional<std::uint64_t> scene) { m_scene = scene; }

    /// @brief Asks the shell to open the scene file 'scene' (an asset ID) once the panels are drawn: replacing the
    ///        world while they walk it would break them. A later request this frame replaces it.
    void requestOpenScene(std::uint64_t scene) { m_sceneRequest = scene; }
    /// @brief The requested scene, once; none if nothing was requested since.
    [[nodiscard]] auto takeSceneRequest() -> std::optional<std::uint64_t> { return std::exchange(m_sceneRequest, std::nullopt); }

    /// @brief Asks the shell to open the asset 'asset' (an asset ID) in its asset editor, or to focus the one open for it:
    ///        a double click in the content browser, a new material, or another skeleton picked in a skeleton editor. A
    ///        later request this frame replaces it.
    void requestOpenAsset(std::uint64_t asset) { m_assetRequest = asset; }
    /// @brief The requested asset, once; none if nothing was requested since.
    [[nodiscard]] auto takeAssetRequest() -> std::optional<std::uint64_t> { return std::exchange(m_assetRequest, std::nullopt); }

    /// @brief Asks the shell to open the UI document 'document' (an asset ID) in its asset editor and to enter the
    ///        viewport's UI mode on the canvas that shows it, if one does (a canvas's Edit button). requestOpenAsset only
    ///        opens the window. A later request this frame replaces it.
    void requestUiMode(std::uint64_t document) { m_uiModeRequest = document; }
    /// @brief The document UI mode was requested on, once; none if nothing was requested since.
    [[nodiscard]] auto takeUiModeRequest() -> std::optional<std::uint64_t> { return std::exchange(m_uiModeRequest, std::nullopt); }

    /// @brief Asks the Content panel to show the asset 'asset' (an asset ID) at its next draw: the shell opens its drawer,
    ///        and the panel goes to the asset's folder, selects its line and scrolls to it (the command palette's '#'). A
    ///        later request this frame replaces it.
    void requestReveal(std::uint64_t asset) { m_revealRequest = asset; }
    /// @brief Whether a reveal was requested and not taken yet.
    [[nodiscard]] auto revealRequested() const -> bool { return m_revealRequest.has_value(); }
    /// @brief The asset to reveal, once; none if nothing was requested since.
    [[nodiscard]] auto takeRevealRequest() -> std::optional<std::uint64_t> { return std::exchange(m_revealRequest, std::nullopt); }

    /// @brief Asks the editor session to look for changed asset files now (the content browser's Rescan) instead of at
    ///        its next poll, and to reload what changed (hot reload).
    void requestRescan() { m_rescanRequest = true; }
    /// @brief Whether a rescan was requested since; once.
    [[nodiscard]] auto takeRescanRequest() -> bool { return std::exchange(m_rescanRequest, false); }
    /// @brief Counts the rescans that found changed, added or removed asset files, so a panel that lists the assets
    ///        knows to read the database again.
    [[nodiscard]] auto assetsVersion() const -> std::uint64_t { return m_assetsVersion; }
    /// @brief A rescan found changes (the editor session calls it).
    void assetsChanged() { ++m_assetsVersion; }

    /// @brief Asks the inspector to put the keyboard in the selected entity's name field (F2) at its next draw.
    void requestRename() { m_renameRequest = true; }
    /// @brief Whether a rename was requested and not taken yet.
    [[nodiscard]] auto renameRequested() const -> bool { return m_renameRequest; }
    /// @brief Whether a rename was requested since; once.
    [[nodiscard]] auto takeRenameRequest() -> bool { return std::exchange(m_renameRequest, false); }

    /// @brief Asks the window of the control selection's document to put the active control's row into its in-place rename
    ///        (F2 while the inspector shows controls) at its next draw: the shell opens or focuses it, and no other
    ///        document's window takes the request.
    void requestControlRename() { m_controlRenameRequest = true; }
    /// @brief Whether a control rename was requested and not taken yet.
    [[nodiscard]] auto controlRenameRequested() const -> bool { return m_controlRenameRequest; }
    /// @brief Whether a control rename was requested since; once.
    [[nodiscard]] auto takeControlRenameRequest() -> bool { return std::exchange(m_controlRenameRequest, false); }

    /// @brief Asks the viewport to frame the selected entity with its camera (F, a double click on a hierarchy row) at its next draw.
    void requestFocus() { m_focusRequest = true; }
    /// @brief Whether a focus was requested since; once.
    [[nodiscard]] auto takeFocusRequest() -> bool { return std::exchange(m_focusRequest, false); }

    /// @brief The active selected entity, or null (nothing selected, no world, or the entity is gone).
    [[nodiscard]] auto selectedEntity() const -> world::Entity;
    /// @brief Whether 'entity' is selected.
    [[nodiscard]] auto isSelected(world::Entity entity) const -> bool;
    /// @brief Selects only 'entity', by its StableId; null or an entity of no world clears the selection.
    void select(world::Entity entity);

private:
    [[nodiscard]] auto idOf(world::Entity entity) const -> std::optional<StableId>;

    world::World* m_world{ nullptr };
    world::World* m_editWorld{ nullptr }; // While playing; m_world is the play world then
    Selection m_selection;
    UndoStack m_undo;
    UndoStack m_editUndo; // The edit world's history while playing
    ConsoleBuffer m_console;
    FrameTimeHistory m_frameTimes;
    EditorPreferences m_preferences;
    MaterialDocuments m_materials;
    SkeletonDocuments m_skeletons;
    ImportSettingsDocuments m_importSettings;
    EditedUiDocuments m_uiDocuments;
    ControlSelection m_controlSelection;
    std::uint64_t m_shownUiDocument{ 0 };
    std::map<std::uint64_t, FindDrawnTree> m_windowCanvases;
    const reflect::TypeRegistry* m_types{ nullptr };
    PrepareField m_prepare;
    ApplyMaterial m_applyMaterial;
    ApplySockets m_applySockets;
    std::optional<std::uint64_t> m_scene;
    std::optional<std::uint64_t> m_sceneRequest;
    std::optional<std::uint64_t> m_assetRequest;
    std::optional<std::uint64_t> m_uiModeRequest;
    std::optional<std::uint64_t> m_revealRequest;
    bool m_renameRequest{ false };
    bool m_controlRenameRequest{ false };
    bool m_focusRequest{ false };
    bool m_rescanRequest{ false };
    std::uint64_t m_assetsVersion{ 0 };
};
}
