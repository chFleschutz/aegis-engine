export module aegis.editor.core:scene_document;
import std;
import aegis.reflect;
import :context;
import :error;
import :scene_file;

export namespace aegis::editor
{
/// @brief What the scene document asks the editor session to do to the edit world (SceneDocument::takeAction), and
///        what the session reports back once it did.
struct SceneAction
{
    enum class Kind
    {
        New,     // Empty the world for a new scene; then opened(none)
        Open,    // Load the scene file 'scene'; then opened(scene), or opened(none) when it fails to load
        Quit,    // Close the editor
        Restore, // Replace the world with the autosave 'autosave'; then restored(), or restoreFailed()
    };
    Kind kind;
    std::uint64_t scene{ 0 };       // Open's asset ID
    std::filesystem::path autosave; // Restore's file

    [[nodiscard]] auto operator==(const SceneAction&) const -> bool = default;
};

/// @brief An autosave newer than its scene's file, which the recovery bar offers.
struct Recovery
{
    std::filesystem::path file;
    std::filesystem::file_time_type written;
};

/// @brief The scene the editor edits, as a document: which scene file it is (the one owner of the current scene), whether
///        it has unsaved changes (the edit history's saved marker), whether something else changed the file since, the
///        action waiting for the changes to be saved or discarded, the autosave timing and the recovery of an autosave. It decides and reports; the shell draws the
///        prompts, and its editor session performs what it asks for (takeAction), writes the scene files and tells it the outcome. It
///        writes, finds and deletes the autosaves itself, in its autosave folder.
class SceneDocument
{
public:
    /// @brief What the document waits for before its pending action can run, or a save can go on.
    enum class Wait
    {
        None,
        Prompt,      // The unsaved-changes prompt: save(), discard() or cancel()
        SaveAs,      // A name for the scene's file: savedAs() or cancel()
        FileChanged, // Save found the file changed on disk: overwrite(), reload() or cancel()
    };

    explicit SceneDocument(EditorContext& context) :
        m_context{ context }
    {
    }

    /// @brief Where the autosaves go (autosaveFolder of the project); empty keeps none (headless, no project).
    void setAutosaveFolder(std::filesystem::path folder) { m_autosaveFolder = std::move(folder); }
    [[nodiscard]] auto autosaveFolder() const -> const std::filesystem::path& { return m_autosaveFolder; }

    /// @brief The scene file the edit world holds (its asset ID); none for a new scene.
    [[nodiscard]] auto scene() const -> std::optional<std::uint64_t> { return m_scene; }
    /// @brief Whether the edit world has changes that are not saved (EditorContext::unsaved).
    [[nodiscard]] auto unsaved() const -> bool { return m_context.unsaved(); }

    /// @brief The edit world now holds 'scene' as its file has it, or a new scene (none): at startup, the scene the
    ///        engine loaded (Engine::start), and after New, Open or a scene that failed to load. Forgets the selection, the history,
    ///        the autosave timing and the recovery offer (offerRecovery offers the new scene's).
    ///        'file' is the version of the scene's file, read before the scene was loaded from it (readFileVersion), so
    ///        a change in between counts as one; none (a new scene, or a file that can't be read) is no version the file
    ///        can have. At startup it is read after the load: see fileUnknown.
    void opened(std::optional<std::uint64_t> scene, std::optional<FileVersion> file);
    /// @brief The scene's file changed around its load, so the version opened() was given may not be the one loaded:
    ///        the file counts as changed (fileChanged) until the next save or open.
    void fileUnknown() { m_file.reset(); }
    /// @brief Restore replaced the edit world with the autosave: the scene keeps its file and ID, so Save writes the
    ///        restored changes there; its history is empty and it is unsaved.
    void restored();
    /// @brief Restore created nothing: takeAction then reopens the scene as its file has it (or a new one).
    void restoreFailed();

    /// @brief Asks to run 'action' (New, Open, Quit): with unsaved changes it waits for the prompt, otherwise
    ///        takeAction returns it.
    void request(SceneAction action);
    /// @brief Whether the window may close now; with unsaved changes it asks as request(Quit) does, unless the
    ///        document waits already (the prompt, or Save As with or without an action).
    [[nodiscard]] auto canClose() -> bool;
    [[nodiscard]] auto waiting() const -> Wait { return m_wait; }
    /// @brief Whether the shortcut of the action 'action' (its id) may run now. While the document waits, its dialog is
    ///        up, and an edit, a save or another request would act on the scene behind it: only releasing the game's
    ///        input ("play.release") runs then, since the game may hold the cursor the dialog needs.
    [[nodiscard]] auto takesShortcut(std::string_view action) const -> bool;
    /// @brief The action waiting for the unsaved changes to be saved or discarded; none if nothing waits.
    [[nodiscard]] auto pending() const -> const std::optional<SceneAction>& { return m_pending; }
    /// @brief The action to perform now, once; none if nothing is ready.
    [[nodiscard]] auto takeAction() -> std::optional<SceneAction> { return std::exchange(m_ready, std::nullopt); }

    /// @brief Save (File > Save, the prompt's Save), once the other edited files are written: whether to write the scene
    ///        to its file 'file' now, then saved() or saveFailed(). A scene without a file (empty, none in the asset
    ///        database) waits for Save As instead, keeping the pending action. A file changed on disk (fileChanged) waits
    ///        for the user to choose, keeping the pending action too. A scene without changes of its own
    ///        (EditorContext::sceneUnsaved) is not written, which would make its file newer than an autosave not
    ///        restored yet, and keeps its autosave; the pending action runs, whether the file changed or not. While another
    ///        file still has unsaved changes (EditorContext::documentsUnsaved: it is gone, so the save could not write
    ///        them), the pending action, which would lose them, is dropped first.
    [[nodiscard]] auto save(const std::filesystem::path& file) -> bool;
    /// @brief Whether the scene's file 'file' holds something else than the editor last read from it or wrote to it: a
    ///        git pull, another program. A file that is there but can't be read counts, one that is gone doesn't (a save
    ///        overwrites nothing).
    [[nodiscard]] auto fileChanged(const std::filesystem::path& file) const -> bool;
    /// @brief The changed-file prompt's Overwrite: whether to write the scene to 'file' now, as save() returns; one gone
    ///        from the asset database meanwhile (empty) waits for Save As.
    [[nodiscard]] auto overwrite(const std::filesystem::path& file) -> bool;
    /// @brief The changed-file prompt's Reload: takeAction returns the Open of the scene from 'file' as it is now. Its
    ///        unsaved changes are discarded with their autosave, and the pending action is dropped.
    /// @return An error, still waiting with nothing lost, when 'file' can't be read, is no scene file (a merge conflict)
    ///         or holds another scene
    [[nodiscard]] auto reload(const std::filesystem::path& file, const reflect::TypeRegistry& types) -> std::expected<void, Error>;
    /// @brief Save As (File > Save As): waits for a name.
    void requestSaveAs() { m_wait = Wait::SaveAs; }
    /// @brief The scene was written to its file, which is 'file' now (fileVersion of the text written): it is saved,
    ///        its autosave is deleted if the scene had unsaved changes, and the pending action runs.
    void saved(FileVersion file);
    /// @brief The scene was written to a new file, the scene 'scene' (its asset ID), which is the current one from now on:
    ///        it is saved, the old scene's autosave is deleted if the scene had unsaved changes, the recovery offer is
    ///        hidden (it is the old scene's), and the pending action runs.
    void savedAs(std::uint64_t scene, FileVersion file);
    /// @brief The write failed (the editor session reports why): nothing is discarded, so the pending action is dropped.
    void saveFailed();
    /// @brief The prompt's Don't Save: deletes the scene's autosave if the scene had unsaved changes, and the pending
    ///        action runs.
    void discard();
    /// @brief Cancel of the prompts and Save As: the pending action is dropped.
    void cancel();

    /// @brief The current scene's autosave (autosavePath); empty without an autosave folder.
    [[nodiscard]] auto autosaveFile() const -> std::filesystem::path;
    /// @brief Once per frame: hides the recovery offer once the scene has unsaved changes of its own
    ///        (EditorContext::sceneUnsaved; the autosave stays until the next one replaces it), and tells whether an
    ///        autosave is due: the scene has had them for the preference's minutes since they began or since the last
    ///        autosave.
    [[nodiscard]] auto update(std::chrono::steady_clock::time_point now) -> bool;
    /// @brief Writes the edit world to the scene's autosave, unless autosaving is off, there is no folder or the scene
    ///        has no unsaved changes of its own (it would replace an autosave not restored yet with nothing); the next
    ///        one is due the preference's minutes after 'now', also after a failure.
    [[nodiscard]] auto autosave(const reflect::TypeRegistry& types, std::chrono::steady_clock::time_point now)
        -> std::expected<void, Error>;

    /// @brief Offers the scene's autosave when it is newer than 'sceneFile' (empty for a new scene); hides the offer
    ///        otherwise.
    void offerRecovery(const std::filesystem::path& sceneFile);
    /// @brief The autosave offered; none while the bar is hidden.
    [[nodiscard]] auto recovery() const -> const std::optional<Recovery>& { return m_recovery; }
    /// @brief The bar's Restore: takeAction returns the Restore of the offered autosave.
    void restoreRecovery();
    /// @brief The bar's Discard: deletes the offered autosave.
    void discardRecovery();

private:
    /// @brief Deletes the autosave of 'scene' (its changes were saved or discarded), and the offer of it.
    void deleteAutosave(std::optional<std::uint64_t> scene);
    /// @brief Ends the wait; the pending action is ready to run.
    void runPending();

    EditorContext& m_context;
    std::filesystem::path m_autosaveFolder;
    std::optional<std::uint64_t> m_scene;
    std::optional<FileVersion> m_file; // The scene's file as last read or written; none: unknown, so any file differs
    std::optional<SceneAction> m_pending;
    std::optional<SceneAction> m_ready;
    Wait m_wait{ Wait::None };
    std::optional<std::chrono::steady_clock::time_point> m_autosaveFrom; // When the unsaved changes began, or the last autosave
    std::optional<Recovery> m_recovery;
};

/// @brief What the changed-file prompt (SceneDocument::Wait::FileChanged) says of the scene file 'path', and what its
///        Overwrite and Reload do; with 'unsaved' changes of the scene, that Reload loses them.
[[nodiscard]] auto fileChangedText(std::string_view path, bool unsaved) -> std::string;
}
