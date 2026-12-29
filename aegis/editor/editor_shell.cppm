export module aegis.editor:editor_shell;
import std;
import aegis.core;
import aegis.editor.core;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;
import :actions;
import :palette;
import :panel;
import :texture_preview;
import :viewport;
import :workspace;

namespace aegis::editor
{
class StatisticsCheck; // :statistics
}

export namespace aegis::editor
{
/// @brief The editor flavor's shell: the world stays in edit mode (no scripts run), and the editor's panels
///        read and edit it at the frame's safe point. Play runs a copy of it in a world of its own (the play world),
///        which the panels then show and edit, until Stop discards it; the UI is tinted meanwhile. The command palette
///        (Ctrl+K) finds the actions, panels, entities, assets and scenes (its recent picks kept in
///        `<project>/.aegis/editor/recent_picks.json`). The File menu creates, opens (through the palette) and saves scene files (Save also writes the material files edited in the Material panel and the UI documents edited in the UI Document panel and the inspector), and reopens the project's recent ones (kept in
///        `<project>/.aegis/editor/recent_scenes.json`); the window title and the menu bar name the scene and mark unsaved changes, and
///        closing the window, New or Open ask about them first. A save replaces the file atomically, and asks first if it changed on disk since it was opened or saved. While the scene has
///        unsaved changes, the edit world is autosaved every few minutes (a preference) and on entering Play, to
///        `<project>/.aegis/editor/autosave/` (never the scene's file); saving or discarding them deletes the autosave.
///        At startup and when a scene opens, a bar above the viewport offers an autosave newer than the scene's file:
///        Restore opens it as the scene, unsaved; Discard deletes it; an edit hides the bar. The window layout is kept in
///        `<project>/.aegis/editor/imgui.ini` (none, like the autosaves, when headless or without a project). Log messages fill the
///        console next to stderr, and the user's preferences are read at startup and saved when they change
///        (`<config>/Aegis/editor.json`, none when headless). `--editor-panels all` opens every panel at startup but the floating ones,
///        `--editor-panels <names>` pins the drawer panels named (an unknown name fails the start),
///        `--editor-select <name>` selects the first entity of that name, `--editor-play` clicks Play after the first frame,
///        `--editor-stop <n>` clicks Stop once play has run n frames (and logs an error if it never stopped),
///        `--editor-fold` starts with the right column folded and the Inspector in the flyout, and `--editor-edit-ui <path>`
///        opens that UI document in UI mode on the first frame (and logs an error unless it stays in UI mode to the end),
///        `--editor-edit-skeleton <id>` opens that skeleton in the Skeleton panel on the first frame (and logs an error
///        unless the panel showed it with its joints),
///        and `--editor-inspect <name>` previews that frame-graph texture in the Renderer panel, pinned in front (and logs
///        an error unless the preview showed it).
///        Opening a UI document that a canvas of the edit world shows enters the viewport's UI mode on that canvas.
///        The panels start docked in the layout of docs/editor.md (View > Reset Layout restores it), in the look of
///        `ui/theme.h` scaled by the monitor's content scale and the UI-scale preference; the menus and shortcuts
///        come from one ActionRegistry. The drawer panels (Content, Console, the debug panels) open in the drawer, a
///        window over the bottom of the viewport, from the status bar's buttons or their chords, or dock below the
///        viewport while pinned; `--editor-panels all` pins them. Full viewport (F11) gives the viewport the whole
///        window, with play controls in a bar at its top; the panels stay in the layout below it, and
///        `--editor-full-viewport` starts in it. Ctrl+B folds the right column into the side rail, whose buttons open
///        the Hierarchy and the Inspector in a flyout over the viewport's right edge; the layout file keeps it folded.
class EditorShell final : public Shell
{
public:
    EditorShell();
    EditorShell(const EditorShell&) = delete;
    EditorShell(EditorShell&&) = delete;
    ~EditorShell() override;

    auto operator=(const EditorShell&) -> EditorShell& = delete;
    auto operator=(EditorShell&&) -> EditorShell& = delete;

    /// @brief Reads the editor's options (parseOptions) and fails on a bad one, and the layout file. The first frame's
    ///        reply names the viewport's view (Viewport::firstView) at the size the layout file kept, else the window's,
    ///        so the frame graph is built for it once, before the first frame; the panel's size then resizes it.
    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override;
    /// @brief The editor's UI and edits; the main world updates in edit mode (no script runs). Replies last (reply).
    void onFrame(FrameContext& frame) override;
    /// @brief A quit from the play world stops play; the editor stays open.
    void onQuitRequested(FrameContext& frame, world::World& world) override;
    /// @brief On the editor's one view: the viewport's shapes in the world (Viewport::drawShapes), one DebugLinePass,
    ///        then the Renderer panel's texture preview (TexturePreview::declare), so it shows the texture as the view's
    ///        passes leave it.
    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override;
    /// @brief With unsaved changes, asks whether to save them first and keeps the window open until answered.
    [[nodiscard]] auto canClose() -> bool override;
    void onShutdown() override;

    [[nodiscard]] auto context() -> EditorContext& { return m_context; }

private:
    /// @brief Fills the frame's reply, at the end of onFrame, once the UI is built:
    ///        - capture: the input the editor's UI or the viewport's camera uses, which the game doesn't see. While the
    ///          game has the input (the focused viewport, in play), only an editor chord's key until it is released; in
    ///          play without it, all of it, so neither the scripts nor the canvases get any;
    ///        - gameCursor: while the game has the input, the cursor on the viewport's image in the pixels of the view
    ///          it shows (Viewport::viewCursor); otherwise none, so the canvases get no pointer, as the game gets no input;
    ///        - shownCanvases: the visible canvases in play mode. In edit mode the canvas UI mode edits
    ///          (Viewport::uiModeCanvas), even a hidden one, and no other; outside UI mode the visible canvases while the
    ///          viewport's "Show UI" is on, and none while it is off;
    ///        - renderViews: the viewport's view while it is open, the editor camera at the panel's settled size;
    ///        - graphRevision: the texture preview's (TexturePreview::revision), in every reply, onStartup's too.
    void reply(ShellReply& reply) const;
    /// @brief The frame's UI: the menus, the panels, the viewport and the popups, timed as "Editor UI" in the profiler.
    void drawUi(FrameContext& frame);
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
    void run(const SceneAction& action, FrameContext& frame);
    /// @brief The document's scene (none for a new scene) as an asset ID.
    [[nodiscard]] auto currentScene() const -> std::optional<assets::AssetId>;
    /// @brief The file of the document's scene; empty for a new scene, or one that is not in 'database'.
    [[nodiscard]] auto currentSceneFile(const assets::AssetDatabase& database) const -> std::filesystem::path;
    /// @brief Writes the edited material files and skeletons' sidecars, then the edit world to the open scene file, or
    ///        opens Save As without one (SceneDocument::save). A file that fails to save stops it, dropping the pending
    ///        action.
    void save(FrameContext& frame);
    /// @brief The file-changed prompt's Overwrite: writes the edit world over the scene's file as it is on disk now
    ///        (SceneDocument::overwrite).
    void overwrite(FrameContext& frame);
    /// @brief Don't Save: reverts the material files, the skeletons' sockets and the UI documents to their files as
    ///        saved, then discards the scene's changes (SceneDocument::discard), which runs the pending action.
    void discardChanges(FrameContext& frame);
    /// @brief Hot reload: rescans the asset folders about twice a second (or at once on EditorContext::requestRescan),
    ///        walking them on a worker (AssetLibrary::beginRescan), and once a walk is done starts the reloads of the
    ///        loaded assets of the files that changed (AssetLibrary::reload). Each frame it takes the reloads that
    ///        published at the last safe point (AssetLibrary::takeReloaded), and with them what reload changed at once
    ///        (applyReloaded).
    void pollAssets(FrameContext& frame);
    /// @brief What a reload changed ('reloaded', the IDs): a mesh or material that got a new object ('resync') has the
    ///        worlds read their static sets again, and the documents of reloaded material files, skeletons and UI documents
    ///        read them.
    void applyReloaded(FrameContext& frame, bool resync, std::span<const assets::AssetId> reloaded);
    /// @brief The Material panel's documents of the reloaded 'materials': one without unsaved edits reads its file
    ///        again; one with them keeps them, puts them back on the reloaded material and warns.
    void reloadMaterialDocuments(FrameContext& frame, std::span<const assets::AssetId> materials);
    /// @brief Writes the material files with unsaved changes (MaterialDocuments::unsaved); false if one failed (logged).
    [[nodiscard]] auto saveMaterials(FrameContext& frame) -> bool;
    /// @brief Reverts the material files with unsaved changes and their loaded materials to the files as saved (Don't Save).
    void revertMaterials(FrameContext& frame);
    /// @brief The Skeleton panel's documents of the reloaded 'skeletons' (a reimport, or the sidecar changed on disk): one
    ///        without unsaved edits takes the sockets of the new skeleton; one with them keeps them, puts them on the new
    ///        skeleton and warns. A skeleton the reload removed (it failed to load) leaves its document read-only, its
    ///        unsaved edits dropped with a warning. Each reads its read-only reason again (skeletonReadOnlyReason).
    void reloadSkeletonDocuments(FrameContext& frame, std::span<const assets::AssetId> skeletons);
    /// @brief Writes the sockets of the skeletons with unsaved changes (SkeletonDocuments::unsaved) to their models'
    ///        sidecars, each read again first and written once through assets::ProjectStore::writeSidecar, which records
    ///        it in the database, so nothing reloads; false if one failed (logged), as for a sidecar not in the written
    ///        form.
    [[nodiscard]] auto saveSkeletons(FrameContext& frame) -> bool;
    /// @brief Reverts the skeletons with unsaved changes and their loaded skeletons to the sockets as saved (Don't Save).
    void revertSkeletons(FrameContext& frame);
    /// @brief Opens the UI document file 'asset' (EditorContext::requestOpenUiDocument): reads and parses it against the
    ///        game's types and instantiates it (EditedUiDocuments::open; one opened before keeps its edits), and names it
    ///        as the one the UI Document panel shows. False for a file that can't be read or parsed, which is logged (with
    ///        its line) and not opened.
    [[nodiscard]] auto openUiDocument(std::uint64_t asset, FrameContext& frame) -> bool;
    /// @brief Puts the tree of each UI document that changed this frame (an edit, undo, redo or revert, or a reload over
    ///        unsaved edits) in its asset slot (AssetLibrary::fill), once a frame: every canvas that shows the document
    ///        rebuilds its tree, in the edit and the play world (UiCanvasSystem).
    void publishUiDocuments(FrameContext& frame);
    /// @brief The open UI documents among the reloaded 'documents': one without unsaved edits takes the reloaded document
    ///        from its slot; one with them keeps them, is published over the reloaded file and warns. Prunes the control
    ///        selection.
    void reloadUiDocuments(FrameContext& frame, std::span<const assets::AssetId> documents);
    /// @brief Writes the UI documents with unsaved changes (EditedUiDocuments::unsaved), atomically, in their canonical
    ///        layout; false if one failed (logged; it stays dirty).
    [[nodiscard]] auto saveUiDocuments(FrameContext& frame) -> bool;
    /// @brief Reverts the UI documents with unsaved changes to their files as saved (Don't Save); publishUiDocuments
    ///        shows the reverted trees.
    void revertUiDocuments(FrameContext& frame);
    /// @brief Drops the selected controls that are no longer in their document.
    void pruneControlSelection();
    /// @brief Writes the edit world to the scene's file, which must be in the asset database (SceneDocument::save,
    ///        SceneDocument::overwrite); a failure is logged.
    void writeScene(FrameContext& frame);
    /// @brief Writes the edit world to a new file at 'typed' in the project's content folder and opens that.
    auto saveAs(FrameContext& frame, std::string_view typed) -> std::expected<void, Error>;
    void drawFileMenu(FrameContext& frame);
    void drawOpenRecentMenu(FrameContext& frame);
    /// @brief A recent scene: its path in the project's content folder and its asset ID.
    struct RecentScene
    {
        std::string path;
        assets::AssetId scene;
    };
    /// @brief The project's recent scenes, the most recent first; one that is gone is dropped from the list, which is
    ///        then saved.
    [[nodiscard]] auto recentScenes(const assets::AssetDatabase& database) -> std::vector<RecentScene>;
    /// @brief Puts the open scene first in the recent scenes, if it is a file of the project.
    void rememberScene(const assets::AssetDatabase& database);
    void saveRecentScenes();
    /// @brief Opens the command palette with 'query' typed; while the game has the input, it releases it first.
    void openPalette(FrameContext& frame, std::string_view query = {});
    void drawSaveAsPopup(FrameContext& frame);
    void drawUnsavedPrompt(FrameContext& frame);
    void drawFileChangedPrompt(FrameContext& frame);
    /// @brief The open scene's file name ("Untitled" for a new scene).
    [[nodiscard]] auto sceneFileName() const -> std::string;
    /// @brief sceneFileName, with a '*' while the scene has unsaved changes.
    [[nodiscard]] auto sceneName() const -> std::string;
    /// @brief The window title: the scene's name and the editor's.
    void updateTitle();
    void buildActions();
    /// @brief Full viewport's top bar: the play controls and the button that leaves it, with its shortcut.
    void drawFullViewportBar(FrameContext& frame);
    /// @brief Rebuilds the style when the monitor's content scale or the UI-scale preference changed.
    void updateStyle();
    /// @brief The Debug menu's ImGui windows: the demo and the style editor, while open.
    void drawStyleEditor();
    void drawMenuBar(FrameContext& frame);
    /// @brief Whether the system clipboard holds copied entities (holdsSubtrees), for Paste.
    [[nodiscard]] auto clipboardHoldsSubtrees() -> bool;
    /// @brief "Undo Move 'Helmet'": 'verb' and the title of the entry it would take (its edits and group title), or
    ///        'verb' alone without one.
    [[nodiscard]] auto editLabel(std::string_view verb, std::span<const Edit> edits, std::string_view title) const -> std::string;
    /// @brief The play controls in the middle of the menu bar.
    void drawPlayControls(FrameContext& frame);
    /// @brief Play or Stop, Pause and Step, and "Playing" or "Paused" while a session runs.
    void drawPlayButtons(FrameContext& frame);
    /// @brief The fold and full viewport buttons and the scene's name left of them at the right of the menu bar, each when
    ///        it fits.
    void drawSceneName(FrameContext& frame);
    /// @brief Runs the action 'id' if it can run now; a deferred one once the panels have drawn (ActionRegistry::run).
    void runAction(std::string_view id, FrameContext& frame);
    /// @brief Creates the play world, whose scene file is the open document's (scripting::ScriptContext::scene), after
    ///        an autosave of the edit world; a world that can't be copied is logged and nothing plays. Not while the
    ///        panels draw: play.toggle is deferred. A gizmo drag still going is ended before it (Viewport::endGizmoDrag).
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
    /// @brief --editor-edit-ui: asks to open the UI document at that path, whose UI mode follows as drawUi opens it;
    ///        false, logging the failure, for a path that is no UI document of the project.
    auto requestEditUi(FrameContext& frame) -> bool;
    /// @brief --editor-edit-ui: whether the canvas UI mode edits has a laid out tree, as the canvases it draws have.
    [[nodiscard]] auto uiModeCanvasLaidOut() const -> bool;
    /// @brief --editor-edit-skeleton: asks the Skeleton panel to show that skeleton; false, logging the failure, for an
    ///        ID that is no skeleton of the project.
    auto requestEditSkeleton(FrameContext& frame) -> bool;
    /// @brief Selects the first entity created with that Name, or warns that there is none (--editor-select).
    void selectByName(std::string_view name);
    /// @brief Asks for this frame's updates: the edit world in edit mode, or the play world.
    void updateWorlds(FrameContext& frame);
    /// @brief The drawer buttons and the selection at the left, the keys for what the cursor is over in the middle, the
    ///        average CPU and GPU times and the frame rate at the right (none with --editor-no-timings).
    void drawStatusBar(FrameContext& frame);
    /// @brief The CPU time, the GPU time and the frame rate, ending at 'right' on the bar's line, each in a slot of the
    ///        width its widest usual value takes, so neither they nor what is laid out left of them move as they change.
    ///        Returns where they start.
    auto drawTimings(float right) -> float;
    /// @brief Adds the last frame's frame, CPU and GPU times and the frame graph's pass times to the history
    ///        (EditorContext::frameTimes), whether or not a panel shows them.
    void recordFrameTimes(const FrameContext& frame);
    /// @brief The active entity's name ("No selection" without one), and how many more are selected.
    [[nodiscard]] auto selectionLabel() const -> std::string;
    /// @brief A button per panel that asks for one (Panel::statusButton: Content, Console): its icon, name and counts, lit
    ///        while the drawer shows it.
    void drawPanelButtons();
    // A key and what it does there, for the status bar.
    struct KeyHint
    {
        std::string keys;
        std::string_view does;
    };
    /// @brief The keys for what the cursor is over: the viewport's camera and gizmo, flying, the hierarchy's rows.
    [[nodiscard]] auto keyHints() const -> std::vector<KeyHint>;
    /// @brief 'hints' between 'left' and 'right' (window x), centered; none when they don't fit.
    static void drawKeyHints(const std::vector<KeyHint>& hints, float left, float right);
    void savePreferencesIfChanged();
    /// @brief Writes the edit world to the open scene's autosave (SceneDocument::autosave); a failure is logged.
    void autosave(FrameContext& frame);
    /// @brief Shows the recovery bar when the open scene has an autosave newer than its file; hides it otherwise.
    void offerRecovery(const assets::AssetDatabase& database);
    /// @brief The recovery bar's text, Restore and Discard; the viewport draws it above its image.
    void drawRecoveryBar();
    /// @brief Opens the autosave 'file' as the open scene: its file and ID stay, it is unsaved, its history empty.
    void restoreAutosave(const std::filesystem::path& file, FrameContext& frame);

    /// @brief What play and the scene actions tell the viewport and the workspace.
    struct Hooks
    {
        std::function<void()> playStarted;  ///< At the end of a startPlay that started a play session
        std::function<void()> playStopped;  ///< At the end of a stopPlay that stopped one, once the cursor is restored
        std::function<void()> sceneClosing; ///< Before New, Open or Restore replaces the scene
        std::function<void()> sceneOpened;  ///< After New or Open, not after Restore
    };

    EditorContext m_context;
    Hooks m_hooks;
    log::SinkId m_logSink{};
    std::filesystem::path m_preferencesFile; // Empty keeps none
    EditorPreferences m_savedPreferences;
    ActionRegistry m_actions;
    float m_contentScale{ 0.0f }; // As of the last style
    float m_uiScale{ 0.0f };
    bool m_styleEditor{ false };        // ImGui's style editor window, in the Debug menu
    bool m_demoWindow{ false };         // ImGui's demo window, in the Debug menu
    std::string m_layoutFile;           // UTF-8; ImGui reads and writes the layout there. Empty keeps none.
    std::filesystem::path m_recentFile; // Next to the layout; empty keeps none
    RecentScenes m_recent;
    Viewport m_viewport;
    render_passes::DebugLines m_debugLines;         // The viewport's shapes, refilled each frame; outlives the frame graph
    TexturePreview m_preview;                       // The Renderer panel's; outlives the frame graph and the panel
    Workspace m_workspace{ m_context, m_viewport }; // After the viewport it places
    Engine* m_engine{ nullptr };
    SceneDocument m_document{ m_context };
    CommandPalette m_palette{ m_context, m_actions, m_workspace, [this](std::uint64_t scene) {
                                 m_document.request({ .kind = SceneAction::Kind::Open, .scene = scene });
                             } };
    std::string m_saveAsPath;                              // What Save As shows
    std::string m_fileError;                               // Why the last Save As or Reload failed, in its popup
    std::string m_title;                                   // The window's, as last set
    PlaySession m_play;                                    // Paused or stepping; whether it runs is the context's (playing)
    bool m_playAfterFirstFrame{ false };                   // --editor-play
    std::optional<int> m_stopAfter;                        // --editor-stop
    int m_playedFrames{ 0 };                               // Of the play session, for --editor-stop
    int m_stops{ 0 };                                      // Play sessions stopped, for --editor-stop
    bool m_clickPlay{ false };                             // drawPlayButtons clicks Play or Stop at its next draw
    bool m_drawing{ false };                               // While drawUi draws the panels: no world may be swapped
    bool m_foldOnFirstFrame{ false };                      // --editor-fold
    std::unique_ptr<StatisticsCheck> m_statisticsCheck;    // --editor-check-stats
    std::string m_editUi;                                  // --editor-edit-ui's path; empty for none
    std::optional<std::uint64_t> m_editUiAsset;            // Its asset ID, once the first frame asked to open it
    bool m_editUiFailed{ false };                          // Its failure was logged
    std::optional<std::uint64_t> m_editSkeleton;           // --editor-edit-skeleton's asset ID
    bool m_editSkeletonRequested{ false };                 // The first frame asked the Skeleton panel to show it
    bool m_editSkeletonFailed{ false };                    // Its failure was logged
    bool m_inspectCheck{ false };                          // --editor-inspect: the preview must have shown its texture
    std::optional<std::uint32_t> m_graphBuilds;            // --editor-check-graph: the frame graphs built, as of the last frame
    bool m_showTimings{ true };                            // Off with --editor-no-timings
    std::vector<PassTime> m_passTimes;                     // recordFrameTimes's, kept for its capacity
    std::chrono::steady_clock::time_point m_nextAssetPoll; // pollAssets's next rescan
    bool m_assetsPolled{ false };                          // Whether a rescan finished since the start
    std::string m_clipboardText;                           // As clipboardHoldsSubtrees last read it
    bool m_clipboardSubtrees{ false };                     // Whether it holds subtrees
    std::string m_assetPollError;                          // Why the last rescan failed, logged once while it fails
};
}
