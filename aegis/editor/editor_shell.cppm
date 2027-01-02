export module aegis.editor:editor_shell;
import std;
import aegis.editor.core;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;
import :actions;
import :palette;
import :panel;
import :preview_scene;
import :session;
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
///        read and edit it at the frame's safe point. The shell is the UI: the menus, bars, popups and panels around
///        its EditorSession, which holds what is edited and played and does the saves, play and hot reload. Play runs a copy
///        of the edit world in a world of its own (the play world),
///        which the panels then show and edit, until Stop discards it; the UI is tinted meanwhile. The command palette
///        (Ctrl+K) finds the actions, panels, entities, assets and scenes (its recent picks kept in
///        `<project>/.aegis/editor/recent_picks.json`). The File menu creates, opens (through the palette) and saves scene files (Save also writes the material files edited in the material editor, the sockets edited in the skeleton editor, the import settings edited in the texture and the model editor and the UI documents edited in the UI document editor and the inspector), and reopens the project's recent ones (kept in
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
///        `--editor-edit-skeleton <id>` opens that skeleton in its asset editor on the first frame (and logs an error
///        unless the editor showed it with its joints),
///        `--editor-edit-asset <path or id>` opens that asset in its asset editor on the first frame (and logs an error unless
///        the editor showed it),
///        and `--editor-inspect <name>` previews that frame-graph texture in the Renderer panel, pinned in front (and logs
///        an error unless the preview showed it).
///        A canvas's Edit button opens its UI document and enters the viewport's UI mode on that canvas.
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
    /// @brief On the viewport's view: the grid (Viewport::groundGrid) in a GroundGridPass, its shapes in the world
    ///        (Viewport::drawShapes) in a DebugLinePass over it, then the Renderer panel's texture preview
    ///        (TexturePreview::declare), so it shows the texture as the view's passes leave it.
    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override;
    /// @brief With unsaved changes, one still being typed in an asset editor too, asks whether to save them first and keeps
    ///        the window open until answered.
    [[nodiscard]] auto canClose() -> bool override;
    void onShutdown() override;

    [[nodiscard]] auto context() -> EditorContext& { return m_session.context(); }
    /// @brief Where the viewport's image is on screen (Viewport::imageRect); none while the panel is hidden.
    [[nodiscard]] auto viewportImage() const -> std::optional<Viewport::Rect> { return m_viewport.imageRect(); }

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
    ///        - renderViews: the viewport's view, the editor camera at the panel's settled size, always the first; then the
    ///          asset editors' previews' (PreviewViews::renderViews);
    ///        - graphRevision: the texture preview's (TexturePreview::revision), in every reply, onStartup's too.
    void reply(ShellReply& reply) const;
    /// @brief The frame's UI: the menus, the panels, the viewport and the popups, timed as "Editor UI" in the profiler.
    void drawUi(FrameContext& frame);
    void drawFileMenu(FrameContext& frame);
    void drawOpenRecentMenu(FrameContext& frame);
    /// @brief Asks for a New or an Open (SceneDocument::request), which takes an edit still being typed in an asset editor
    ///        for unsaved too (Workspace::commitAssetEdits).
    void requestScene(SceneAction action);
    /// @brief Opens the command palette with 'query' typed; while the game has the input, it releases it first.
    void openPalette(FrameContext& frame, std::string_view query = {});
    void drawSaveAsPopup(FrameContext& frame);
    void drawUnsavedPrompt(FrameContext& frame);
    void drawFileChangedPrompt(FrameContext& frame);
    /// @brief Opens or focuses the window of the selected control's document, whose row takes the rename requested
    ///        (EditorContext::requestControlRename); one that can't open drops the request.
    void showControlRename(FrameContext& frame);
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
    /// @brief --editor-edit-ui: asks to edit the UI document at that path in UI mode, which drawUi enters as it opens its window;
    ///        false, logging the failure, for a path that is no UI document of the project.
    auto requestEditUi(FrameContext& frame) -> bool;
    /// @brief --editor-edit-ui: whether the canvas UI mode edits has a laid out tree, as the canvases it draws have.
    [[nodiscard]] auto uiModeCanvasLaidOut() const -> bool;
    /// @brief --editor-edit-skeleton: opens that skeleton in its asset editor; false, logging the failure, for an ID that
    ///        is no skeleton of the project or one that can't be opened.
    auto requestEditSkeleton(FrameContext& frame) -> bool;
    /// @brief Whether the open asset editor of the asset 'asset' has shown it (AssetEditor::wasShown).
    [[nodiscard]] auto assetShown(std::uint64_t asset) const -> bool;
    /// @brief --editor-edit-asset: opens the asset at that path, or with that ID, in its editor and waits for the assets it asks for
    ///        (Engine::waitForAssets), so a short run shows them; keeps why it can't open it in m_editAssetError.
    void openEditAsset(FrameContext& frame);
    /// @brief --editor-edit-asset: logs whether the asset's editor showed it.
    void logEditAssetCheck() const;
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
    /// @brief The recovery bar's text, Restore and Discard; the viewport draws it above its image.
    void drawRecoveryBar();

    EditorSession m_session; // First: the context the members below show and edit
    ActionRegistry m_actions;
    float m_contentScale{ 0.0f }; // As of the last style
    float m_uiScale{ 0.0f };
    bool m_styleEditor{ false }; // ImGui's style editor window, in the Debug menu
    bool m_demoWindow{ false };  // ImGui's demo window, in the Debug menu
    std::string m_layoutFile;    // UTF-8; ImGui reads and writes the layout there. Empty keeps none.
    Viewport m_viewport;
    render_passes::GroundGrid m_groundGrid;                   // The viewport's grid, as of this frame; outlives the frame graph
    render_passes::DebugLines m_debugLines;                   // The viewport's shapes, refilled each frame; outlives the frame graph
    TexturePreview m_preview;                                 // The Renderer panel's; outlives the frame graph and the panel
    PreviewViews m_previewViews;                              // The asset editors' previews'; outlives the workspace, which holds them
    Workspace m_workspace{ m_session.context(), m_viewport }; // After the viewport it places
    Engine* m_engine{ nullptr };
    CommandPalette m_palette{ m_session.context(), m_actions, m_workspace, [this](std::uint64_t scene) {
                                 requestScene({ .kind = SceneAction::Kind::Open, .scene = scene });
                             } };
    std::string m_saveAsPath;                           // What Save As shows
    std::string m_fileError;                            // Why the last Save As or Reload failed, in its popup
    std::string m_title;                                // The window's, as last set
    bool m_playAfterFirstFrame{ false };                // --editor-play
    std::optional<int> m_stopAfter;                     // --editor-stop
    int m_playedFrames{ 0 };                            // Of the play session, for --editor-stop
    int m_stops{ 0 };                                   // Play sessions stopped, for --editor-stop
    bool m_clickPlay{ false };                          // drawPlayButtons clicks Play or Stop at its next draw
    bool m_foldOnFirstFrame{ false };                   // --editor-fold
    std::unique_ptr<StatisticsCheck> m_statisticsCheck; // --editor-check-stats
    std::string m_editUi;                               // --editor-edit-ui's path; empty for none
    std::optional<std::uint64_t> m_editUiAsset;         // Its asset ID, once the first frame asked to open it
    bool m_editUiFailed{ false };                       // Its failure was logged
    std::optional<std::uint64_t> m_editSkeleton;        // --editor-edit-skeleton's asset ID
    bool m_editSkeletonRequested{ false };              // The first frame opened it, or failed to
    bool m_editSkeletonFailed{ false };                 // Its failure was logged
    std::string m_editAsset;                            // --editor-edit-asset's path or ID, as typed; empty for none
    std::optional<std::uint64_t> m_editAssetGivenId;    // The asset ID it is; none for a path
    std::optional<std::uint64_t> m_editAssetId;         // The asset's ID, once the first frame opened it
    bool m_editAssetShown{ false };                     // Its editor showed it, also if closed since
    std::string m_editAssetError;                       // Why it could not be opened
    bool m_inspectCheck{ false };                       // --editor-inspect: the preview must have shown its texture
    std::optional<std::uint32_t> m_graphBuilds;         // --editor-check-graph: the frame graphs built, as of the last frame
    bool m_showTimings{ true };                         // Off with --editor-no-timings
    std::vector<PassTime> m_passTimes;                  // recordFrameTimes's, kept for its capacity
    std::string m_clipboardText;                        // As clipboardHoldsSubtrees last read it
    bool m_clipboardSubtrees{ false };                  // Whether it holds subtrees
};
}
