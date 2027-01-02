export module aegis.editor:session;
import std;
import aegis.core;
import aegis.editor.core;
import aegis.engine;
import aegis.world;

export namespace aegis::editor
{
/// @brief Writes 'text' to the file of 'entry', replacing it atomically (serialize::writeFileAtomically). A file of the
///        project's content folder (root 0) is then recorded in the asset database as written (AssetLibrary::addFile,
///        which takes a path in that folder), so the next poll does not take the save for a change; a database that
///        refuses it is a warning, and the file counts as saved.
/// @return SerializeFailed, with the write's error as its cause, if the file could not be written.
[[nodiscard]] auto saveAssetFile(AssetLibrary& library, const assets::AssetEntry& entry, std::string_view text) -> std::expected<void, Error>;

/// @brief Writes 'text' to the new file 'path' of the project's content folder, atomically, and adds it to the asset
///        database (AssetLibrary::addFile). The file's folder must exist.
/// @return The ID of the file's main asset. SerializeFailed, with the write's error as its cause, if the file could not
///         be written; AssetFailed if the database refuses the file, which is written then.
[[nodiscard]] auto createAssetFile(AssetLibrary& library, std::string_view path, std::string_view text) -> std::expected<assets::AssetId, Error>;

/// @brief The editor session: what is being edited and played, without its UI. It owns the EditorContext the panels
///        share, the open scene's document (SceneDocument) with its saves, autosaves and recovery, the play session and
///        its play world, the project's recent scenes and the user's preferences, and it hot-reloads the assets that
///        change on disk. EditorShell owns it, draws the UI around it and calls it at the frame's safe point; the session
///        tells the shell's viewport and workspace about play and scenes through its Hooks. It uses no UI library.
class EditorSession
{
public:
    /// @brief What play and the scene actions tell the viewport and the workspace, and what the session asks the shell. All must
    ///        be set.
    struct Hooks
    {
        std::function<void()> playStarted;                              ///< At the end of a startPlay that started a play session
        std::function<void()> playStopped;                              ///< At the end of a stopPlay that stopped one, once the cursor is restored
        std::function<void()> sceneClosing;                             ///< Before New, Open or Restore replaces the scene
        std::function<void()> sceneOpened;                              ///< After New or Open, not after Restore
        std::function<std::vector<world::World*>()> previewSceneWorlds; ///< The worlds of the asset editors' previews
    };

    /// @brief A recent scene: its path in the project's content folder and its asset ID.
    struct RecentScene
    {
        std::string path;
        assets::AssetId scene;
    };

    /// @brief From here on the console (EditorContext::console) sees every log message, until the session is destroyed;
    ///        the log still writes to stderr.
    explicit EditorSession(Hooks hooks);
    EditorSession(const EditorSession&) = delete;
    EditorSession(EditorSession&&) = delete;
    ~EditorSession();

    auto operator=(const EditorSession&) -> EditorSession& = delete;
    auto operator=(EditorSession&&) -> EditorSession& = delete;

    [[nodiscard]] auto context() -> EditorContext& { return m_context; }
    [[nodiscard]] auto context() const -> const EditorContext& { return m_context; }
    /// @brief The open scene's document: what waits on a prompt, and the recovery it offers.
    [[nodiscard]] auto document() -> SceneDocument& { return m_document; }

    /// @brief The editing session's part of onStartup: gives the context the game's types, the asset library's hooks
    ///        and the engine's world, names 'startupScene' (the scene file Engine::start loaded; none is a new scene) as
    ///        the open document and offers its recovery. Reads the project's recent scenes and keeps its autosaves
    ///        (neither when headless or without a project) and reads the user's preferences (not when headless).
    void start(Engine& engine, std::optional<assets::AssetId> startupScene);
    /// @brief The start of a frame, before the panels draw: follows the engine's main world in edit mode, takes the
    ///        asset reloads (pollAssets), prunes the selections and autosaves when it is time.
    void beginFrame(FrameContext& frame);
    /// @brief The end of a frame, once the panels are drawn: publishes the edited UI documents and asks for the worlds'
    ///        updates (updateWorlds).
    void endFrame(FrameContext& frame);
    /// @brief Whether the panels draw now: while they do, no world may be created, replaced or destroyed (run,
    ///        startPlay, stopPlay and restoreAutosave assert it).
    void setPanelsDrawing(bool drawing);
    /// @brief Performs the actions the scene document asks for (SceneDocument::takeAction), once the panels are drawn.
    void runSceneActions(FrameContext& frame);

    /// @brief The document's scene (none for a new scene) as an asset ID.
    [[nodiscard]] auto currentScene() const -> std::optional<assets::AssetId>;
    /// @brief The file of the document's scene; empty for a new scene, or one that is not in 'database'.
    [[nodiscard]] auto currentSceneFile(const assets::AssetDatabase& database) const -> std::filesystem::path;
    /// @brief The open scene's file name ("Untitled" for a new scene).
    [[nodiscard]] auto sceneFileName() const -> std::string;
    /// @brief sceneFileName, with a '*' while the scene has unsaved changes.
    [[nodiscard]] auto sceneName() const -> std::string;
    /// @brief The project's recent scenes, the most recent first; one that is gone is dropped from the list, which is
    ///        then saved.
    [[nodiscard]] auto recentScenes(const assets::AssetDatabase& database) -> std::vector<RecentScene>;

    /// @brief Writes the edited material files, sidecars (skeletons' sockets, import settings) and UI documents, then the
    ///        edit world to the open scene file, or opens Save As without one (SceneDocument::save). A file that fails to save
    ///        stops it, dropping the pending action. One that is gone (not in the asset database, or a sidecar's model or
    ///        texture not on disk) doesn't: a warning names it, its edits stay unsaved in the editor, and the
    ///        scene is written, but the pending action is dropped all the same.
    void save(FrameContext& frame);
    /// @brief Writes the edit world to a new file at 'typed' in the project's content folder and opens that.
    auto saveAs(FrameContext& frame, std::string_view typed) -> std::expected<void, Error>;
    /// @brief The file-changed prompt's Overwrite: writes the edit world over the scene's file as it is on disk now
    ///        (SceneDocument::overwrite).
    void overwrite(FrameContext& frame);
    /// @brief Don't Save: reverts the material files, the skeletons' sockets, the import settings and the UI documents to their
    ///        files as saved, then discards the scene's changes (SceneDocument::discard), which runs the pending action.
    void discardChanges(FrameContext& frame);
    /// @brief Opens the UI document file 'asset' for its asset editor: reads and parses it against the game's types and
    ///        instantiates it (EditedUiDocuments::open; one opened before keeps its edits). The document holds its asset slot
    ///        from then on (EditedUiDocument::keepLoaded), so a change on disk reaches it with its window closed.
    /// @return Why it can't be opened: no such file, or one that can't be read or parsed (with its line)
    [[nodiscard]] auto openUiDocument(std::uint64_t asset, FrameContext& frame) -> std::expected<void, Error>;

    /// @brief Creates the play world, whose scene file is the open document's (scripting::Script::scene), after
    ///        an autosave of the edit world; a world that can't be copied is logged and nothing plays. Not while the
    ///        panels draw: play.toggle is deferred, and ends a gizmo drag still going first (Viewport::endGizmoDrag).
    void startPlay(FrameContext& frame);
    /// @brief Destroys the play world and restores the cursor. Not while the panels draw: play.toggle is deferred.
    void stopPlay(FrameContext& frame);
    /// @brief Whether a play session runs: the panels show a play world (EditorContext::playing, the one store of it).
    [[nodiscard]] auto playing() const -> bool { return m_context.playing(); }
    /// @brief Stopped, or whether the play session is playing or paused.
    [[nodiscard]] auto playState() const -> PlaySession::State { return m_play.state(); }
    /// @brief The play world while a play session runs (the world the context shows then), else null; the engine owns it.
    [[nodiscard]] auto playWorld() const -> world::World*;
    /// @brief Pauses the play session, or resumes a paused one; nothing while stopped.
    void togglePause();
    /// @brief Runs one frame of a paused play session; nothing unless paused.
    void stepPlay();

    /// @brief Selects the first entity created with that Name, or warns that there is none (--editor-select).
    void selectByName(std::string_view name);
    /// @brief Writes the user's preferences to their file when they differ from what it holds; a failure is logged once.
    void savePreferencesIfChanged();

private:
    /// @brief What became of the files besides the scene that save() writes.
    struct SaveOutcome
    {
        bool failed{ false };       // One could not be written (logged), so the scene isn't either
        std::set<std::string> gone; // The paths of those that are gone, a sidecar's model or texture: their edits stay
    };

    void run(const SceneAction& action, FrameContext& frame);
    /// @brief Hot reload: rescans the asset folders about twice a second (or at once on EditorContext::requestRescan),
    ///        walking them on a worker (AssetLibrary::beginRescan), and once a walk is done starts the reloads of the
    ///        loaded assets of the files that changed (AssetLibrary::reload). Each frame it takes the reloads that
    ///        published at the last safe point (AssetLibrary::takeReloaded), and with them what reload changed at once
    ///        (applyReloaded).
    void pollAssets(FrameContext& frame);
    /// @brief Gives the open material files, skeletons and UI documents the paths their files have in the asset database now:
    ///        a move keeps the ID, and nothing reloads for it. A document whose file is gone keeps its last path, which the
    ///        messages name. A skeleton whose model moved reads its read-only reason again, which names the sidecar.
    void followMovedFiles(FrameContext& frame);
    /// @brief What a reload changed ('reloaded', the IDs): a mesh or material that got a new object ('resync') has the
    ///        worlds, the previews' too, read their static sets again, and the documents of reloaded material files, skeletons and UI documents
    ///        read them.
    void applyReloaded(FrameContext& frame, bool resync, std::span<const assets::AssetId> reloaded);
    /// @brief The material editor's documents of the reloaded 'materials': one without unsaved edits reads its file
    ///        again; one with them keeps them, puts them back on the reloaded material and warns, or drops them with a
    ///        warning if the file names another template now (MaterialDocument::reload). One whose file left the project
    ///        stays as it is, with a warning.
    void reloadMaterialDocuments(FrameContext& frame, std::span<const assets::AssetId> materials);
    /// @brief Writes the material files with unsaved changes (MaterialDocuments::unsaved).
    void saveMaterials(FrameContext& frame, SaveOutcome& outcome);
    /// @brief Reverts the material files with unsaved changes and their loaded materials to the files as saved (Don't Save).
    void revertMaterials(FrameContext& frame);
    /// @brief The skeleton editor's documents of the reloaded 'skeletons' (a reimport, or the sidecar changed on disk): one
    ///        without unsaved edits takes the sockets of the new skeleton; one with them keeps them, puts them on the new
    ///        skeleton and warns. A skeleton its model no longer has (assets::AssetSlot::missing) leaves its document
    ///        read-only, its unsaved edits dropped with a warning; one whose model failed to load keeps them, with a
    ///        warning. Each reads its read-only reason again (sidecarReadOnlyReason).
    void reloadSkeletonDocuments(FrameContext& frame, std::span<const assets::AssetId> skeletons);
    /// @brief Writes the sockets of the skeletons with unsaved changes (SkeletonDocuments::unsaved) to their models'
    ///        sidecars, each read again first and written once through assets::ProjectStore::writeSidecar, which records
    ///        it in the database, so nothing reloads. A sidecar not in the written form fails.
    void saveSkeletons(FrameContext& frame, SaveOutcome& outcome);
    /// @brief Reverts the skeletons with unsaved changes and their loaded skeletons to the sockets as saved (Don't Save).
    void revertSkeletons(FrameContext& frame);
    /// @brief The import settings documents of the files a rescan found changed or added, whether anything of the file is
    ///        loaded or not: each reads its sidecar and its read-only reason again; one with unsaved edits keeps them and
    ///        warns if the settings changed. One whose file is gone keeps them, with a warning, while the sidecar is there;
    ///        once that is gone too it turns read-only, its unsaved edits dropped with a warning. One whose file moved takes
    ///        its new path, and reads its read-only reason again.
    void reloadImportSettings(FrameContext& frame, const assets::SourceChanges& changes);
    /// @brief Writes the files with unsaved import settings (ImportSettingsDocuments::unsaved) to their sidecars, each read
    ///        again first, and reimports them (AssetLibrary::saveSidecar): what is loaded of a file shows its settings once
    ///        the reload has published. A sidecar not in the written form fails, and Strict Names turned on for a model that
    ///        would not load with it (AssetLibrary::checkStrictNames).
    void saveImportSettings(FrameContext& frame, SaveOutcome& outcome);
    /// @brief Puts the tree of each UI document that changed this frame (an edit, undo, redo or revert, or a reload over
    ///        unsaved edits) in its asset slot (AssetLibrary::fill), once a frame: every canvas that shows the document
    ///        rebuilds its tree, in the edit and the play world (UiCanvasSystem).
    void publishUiDocuments(FrameContext& frame);
    /// @brief The open UI documents among the reloaded 'documents': one without unsaved edits takes the reloaded document
    ///        from its slot; one with them keeps them, is published over the reloaded file and warns. One whose file left
    ///        the project or can't be read again is published as it was last, with a warning. Prunes the control selection.
    void reloadUiDocuments(FrameContext& frame, std::span<const assets::AssetId> documents);
    /// @brief Writes the UI documents with unsaved changes (EditedUiDocuments::unsaved), atomically, in their canonical
    ///        layout.
    void saveUiDocuments(FrameContext& frame, SaveOutcome& outcome);
    /// @brief Reverts the UI documents with unsaved changes to their files as saved (Don't Save); publishUiDocuments
    ///        shows the reverted trees.
    void revertUiDocuments(FrameContext& frame);
    /// @brief Drops the selected controls that are no longer in their document.
    void pruneControlSelection();
    /// @brief Writes the edit world to the scene's file, which must be in the asset database (SceneDocument::save,
    ///        SceneDocument::overwrite); a failure is logged.
    void writeScene(FrameContext& frame);
    /// @brief Puts the open scene first in the recent scenes, if it is a file of the project.
    void rememberScene(const assets::AssetDatabase& database);
    void saveRecentScenes();
    /// @brief Asks for this frame's updates: the edit world in edit mode, or the play world.
    void updateWorlds(FrameContext& frame);
    /// @brief Writes the edit world to the open scene's autosave (SceneDocument::autosave); a failure is logged.
    void autosave(FrameContext& frame);
    /// @brief Shows the recovery bar when the open scene has an autosave newer than its file; hides it otherwise.
    void offerRecovery(const assets::AssetDatabase& database);
    /// @brief Opens the autosave 'file' as the open scene: its file and ID stay, it is unsaved, its history empty.
    void restoreAutosave(const std::filesystem::path& file, FrameContext& frame);

    EditorContext m_context;
    Hooks m_hooks;
    log::SinkId m_logSink{};
    Engine* m_engine{ nullptr };
    std::filesystem::path m_preferencesFile; // Empty keeps none: no config folder, or a broken file that couldn't be renamed
    EditorPreferences m_savedPreferences;
    std::filesystem::path m_recentFile; // Next to the window layout; empty keeps none
    RecentScenes m_recent;
    SceneDocument m_document{ m_context };
    PlaySession m_play;                                    // Paused or stepping; whether it runs is the context's (playing)
    bool m_drawing{ false };                               // While the shell draws the panels: no world may be swapped
    std::chrono::steady_clock::time_point m_nextAssetPoll; // pollAssets's next rescan
    bool m_assetsPolled{ false };                          // Whether a rescan finished since the start
    std::string m_assetPollError;                          // Why the last rescan failed, logged once while it fails
};
}
