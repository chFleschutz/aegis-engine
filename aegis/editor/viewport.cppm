export module aegis.editor:viewport;
import std;
import aegis.editor.core;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.render_passes;
import aegis.ui;
import aegis.world;
import :actions;

namespace aegis::editor
{
struct ControlImage; // :control_image

/// @brief The bounds of the entity's mesh in world space, where it is drawn (viewModelTransform): a skinned mesh's, as
///        its Pose moves it, or the unposed mesh's until the Pose is built. None without a loaded mesh.
[[nodiscard]] auto meshBounds(const world::Registry& registry, world::Entity entity) -> std::optional<Sphere>;
}

export namespace aegis::editor
{
/// @brief The scene view: the world renders into a texture of the panel's size, through the editor camera, which
///        the viewport moves (RMB + WASD/QE fly, Alt + LMB orbit, MMB pan, wheel dolly; F, the focus action, frames the selection). A click
///        selects the mesh or the light or camera icon under the cursor, Ctrl+click adds it to the selection or removes it; the gizmo
///        sits on the active entity and moves every selected root with it (W/E/R/Q while the viewport has focus). Corner brackets mark
///        what a click picks by (a mesh's bounding sphere, else an icon; a skinned mesh's sphere too, though only the hierarchy picks it): around the selected entities, strongest on the active one, and dim
///        around the one under the cursor. A right click (a right press released with no drag or fly input, FlyClick) picks too and opens the
///        entity's menu (drawEntityMenu), keeping a selection the entity belongs to, or the Create menu on empty space. A scene or model dragged from the content browser is instantiated on the ground under the cursor.
///        Overlays sit on the image: the tool buttons top left; top right the camera speed and the stats toggle, the navigation
///        gizmo below them, and the stats box below that while it is on; none of them in the game view. The "Show UI" tool button
///        hides the game's canvases in edit mode (showsCanvases), and turning it off leaves UI mode; in play mode they always show.
///        In UI mode (edit mode only) the viewport edits the controls of one UI document on the canvas of the edit world that
///        shows it, instead of entities; that canvas is the only one drawn, even one that is hidden (uiModeCanvas). A click
///        picks the control under the cursor (pickControl), outlines mark the hovered and the selected controls, and
///        dragging a selected control or the active one's handles moves or resizes them, each drag one undo entry; a
///        control type dragged from a UI document editor's Add list lands where it is dropped,
///        and the Anchors popup gives the selected controls an anchor preset that keeps their rectangles. The camera still
///        moves. The toolbar's Show menu picks what it draws over the scene: the icons, and as depth-tested lines in
///        the world (drawShapes) the grid, the selected meshes' culling spheres, the lights' ranges, the cameras'
///        frusta, the post-process volumes' boxes and the decals' boxes. EditorShell owns it.
class Viewport
{
public:
    // The panel's image in screen pixels.
    struct Rect
    {
        float x{ 0.0f };
        float y{ 0.0f };
        float width{ 1.0f };
        float height{ 1.0f };
    };

    /// @brief Draws the panel and applies this frame's camera moves, gizmo edits and clicks; an entity's menu shows the
    ///        actions of 'actions'. With 'bar', a row above the image holds what it draws (the recovery bar's text and
    ///        buttons), and the image is that much shorter. With 'topBar', a small bar centered at the top of the image
    ///        holds what it draws (full viewport's play controls).
    void draw(ActionRegistry& actions, EditorContext& editor, FrameContext& frame, const std::function<void()>& bar = {}, const std::function<void()>& topBar = {});

    /// @brief Refills 'lines' (clearing them first) with the shapes the Show menu turns on, from the editor camera and
    ///        the world the panels show: the culling sphere of each selected entity's mesh in its own axes; the
    ///        selected lights' ranges (a point light's sphere, a spot light's cones, a directional light's arrow), the selected cameras' frusta at the viewport's aspect and the selected
    ///        decals' boxes, each with an arrow along its projection, or every light's, camera's and decal's ("for all", the
    ///        others dimmer). Empty in the game view and in UI mode.
    void drawShapes(const EditorContext& editor, render_passes::DebugLines& lines) const;

    /// @brief The grid on Z = 0 and the axes in the theme's colors, visible while the Show menu turns them on; not in the
    ///        game view or in UI mode.
    [[nodiscard]] auto groundGrid(const EditorContext& editor) const -> render_passes::GroundGrid;

    /// @brief The view the world renders through: the editor camera (in the game view, the world's main camera) at the
    ///        settled panel size; none until the panel has a size.
    [[nodiscard]] auto renderView() const -> std::optional<RenderView>;
    /// @brief The view the frame graph is first built for (the shell's first reply), before the panel has a size: at
    ///        the size the layout file kept, else at 'fallback' (the window's). renderView gives it at that size until
    ///        the panel's size settles at another (SettledExtent::start): in the first frames the panel's size is not yet
    ///        the docked layout's.
    [[nodiscard]] auto firstView(PixelSize fallback) -> RenderView;
    /// @brief The render size as the layout file keeps it ("[Aegis][Viewport]", SettledExtent::settingsLine).
    [[nodiscard]] auto settingsLine() const -> std::string { return m_extent.settingsLine(); }
    void readSettingsLine(std::string_view line) { m_extent.readSettingsLine(line); }
    /// @brief Whether the viewport takes the mouse and keyboard: it is hovered, or the camera is being dragged.
    [[nodiscard]] auto capturesInput() const -> bool { return m_hovered || cameraDragged(); }
    /// @brief Whether the game gets the input: the game view has focus.
    [[nodiscard]] auto givesInputToGame() const -> bool { return m_gameView && m_focused; }
    /// @brief Whether the cursor is on the image, with no window over it (as of this frame's draw).
    [[nodiscard]] auto hovered() const -> bool { return m_hovered; }
    /// @brief Whether the camera flies: the right mouse button went down on the image and is still held.
    [[nodiscard]] auto flying() const -> bool { return m_flying; }
    /// @brief Whether a camera drag goes on: flying, orbiting or panning.
    [[nodiscard]] auto cameraDragged() const -> bool { return m_flying || m_orbiting || m_panning; }
    [[nodiscard]] auto gameView() const -> bool { return m_gameView; }
    /// @brief Where the image is on screen, as of this frame's draw; none while the panel is hidden.
    [[nodiscard]] auto imageRect() const -> std::optional<Rect> { return m_imageRect; }
    /// @brief The cursor in the pixels of the view the image shows, as of this frame's draw: what the game's canvases
    ///        point with while the game has the input (EditorShell's ShellReply::gameCursor). None while the cursor is
    ///        off the image, under a window over it, or on a button drawn on it.
    [[nodiscard]] auto viewCursor() const -> std::optional<math::Float2> { return m_viewCursor; }
    /// @brief Whether the "Show UI" tool button is on (it is at startup, and not saved): the game's canvases show in
    ///        edit mode.
    [[nodiscard]] auto showsCanvases() const -> bool { return m_showCanvases; }
    /// @brief Takes the input back from the game: the viewport loses its focus until it is clicked again.
    void releaseInput();
    /// @brief Records the gizmo drag still going, if any, as one undo entry: when the gizmo is released, or before the
    ///        world the panels show is switched (play).
    void endGizmoDrag(EditorContext& editor);
    /// @brief What the viewport shows in a corner while the game has the input: how to take it back.
    void setReleaseHint(std::string hint) { m_releaseHint = std::move(hint); }

    /// @brief Shows the world through its main camera (while playing) instead of the editor camera, which then stays
    ///        where it is; there is no gizmo, icon or picking in it.
    void setGameView(bool gameView);

    /// @brief Draws the image into a window over the whole display instead of the docked panel (full viewport). The
    ///        docked panel stays submitted, empty: a docked window that isn't submitted leaves its dock node, and the
    ///        layout would change. The focus moves along: the new window gets it if the old one had it.
    void setFullWindow(bool fullWindow);
    [[nodiscard]] auto fullWindow() const -> bool { return m_fullWindow; }

    /// @brief Places the camera at the world's main camera again next frame (a scene was opened).
    void resetCamera() { m_cameraPlaced = false; }

    /// @brief Enters UI mode on the canvas of the edit world that shows the UI document 'document' (uiCanvasShowing,
    ///        preferring the selected entity) and turns "Show UI" on; the inspector shows that document's selected
    ///        controls. False, changing nothing, while playing or without such a canvas.
    auto enterUiMode(EditorContext& editor, std::uint64_t document) -> bool;
    /// @brief Leaves UI mode, ending a control drag still going as its undo entry; the document stays open with its edits.
    ///        Esc, the UI tool button, turning "Show UI" off, Play and another scene leave it, and so does its canvas's
    ///        entity or UiCanvas going away or showing another document.
    void leaveUiMode(EditorContext& editor);
    [[nodiscard]] auto uiMode() const -> bool { return m_uiMode.has_value(); }
    /// @brief The asset ID of the UI document UI mode edits; 0 outside UI mode.
    [[nodiscard]] auto uiModeDocument() const -> std::uint64_t { return m_uiMode ? m_uiMode->document : 0; }
    /// @brief The entity of the edit world whose canvas UI mode edits: the only canvas that draws in UI mode, even while
    ///        it is hidden (EditorShell's ShellReply::shownCanvases). None outside UI mode, or once the entity or its
    ///        UiCanvas is gone.
    [[nodiscard]] auto uiModeCanvas(const EditorContext& editor) const -> world::Entity;

private:
    enum class GizmoMode
    {
        None,
        Translate,
        Rotate,
        Scale,
    };

    enum class GizmoSpace
    {
        Local,
        World,
    };

    [[nodiscard]] auto aspect() const -> float;
    // Whether the viewport shows a world to draw the grid and the shapes in: not in the game view or in UI mode.
    [[nodiscard]] auto showsShapes(const EditorContext& editor) const -> bool;
    // The view renderView gives at 'extent'.
    [[nodiscard]] auto viewAt(PixelSize extent) const -> RenderView;
    // Whether snapping is in effect: the snap button's state, inverted while Ctrl is held.
    [[nodiscard]] auto snapping() const -> bool;
    void placeCamera(world::World& world);
    void updateCamera(EditorContext& editor, float deltaSeconds);
    void focusSelection(const EditorContext& editor);
    void updateGizmoMode();
    // Whether a gizmo was drawn: the selection can be moved.
    auto drawGizmo(EditorContext& editor, const Rect& rect) -> bool;
    // A gizmo drag starts with the active entity's world matrix 'start': it keeps the selected roots' as they are now.
    void beginGizmoDrag(EditorContext& editor, const math::Float4x4& start);
    void drawToolbar(EditorContext& editor, FrameContext& frame, const Rect& rect);
    // The Show menu's button (lit while any entry is on) and its popup of the preferences' show... entries.
    static void drawShowMenu(EditorContext& editor);
    // The view-mode button (lit while a channel shows) and its popup of the lighting view modes, which sets the
    // lighting settings the viewport's passes read (lightingSettings).
    static void drawViewModeMenu(FrameContext& frame);
    // The top right cluster: the camera speed and the stats toggle, the navigation gizmo below them, and the stats box
    // below that while it is on.
    void drawOverlayCluster(EditorContext& editor, const FrameContext& frame, const Rect& rect);
    // The world axes in the camera's orientation, in a circle of 'size' whose top right corner is at 'corner'; a click
    // on an axis end views the pivot from that side.
    void drawNavigationGizmo(const math::Float2& corner, float size);
    // The Statistics panel's summary in a box at least 'minWidth' wide whose top right corner is at 'corner'.
    void drawStatsOverlay(const EditorContext& editor, const FrameContext& frame, const math::Float2& corner, float minWidth) const;
    // A row across the panel at the cursor, on its own background, holding what 'bar' draws; the cursor ends below it.
    static void drawBar(const std::function<void()>& bar);
    // Begins the window over the whole display that holds the image in full viewport; whether it is visible.
    auto beginFullWindow() -> bool;
    // A small bar centered at the top of the image, on its own background, holding what 'topBar' draws.
    void drawTopBar(const Rect& rect, const std::function<void()>& topBar);
    // 'text' in the bottom left corner, 'row' labels above the bottom one (0): how to take the input back from the game,
    // and above it the view mode while it isn't Scene color.
    void drawCornerLabel(const Rect& rect, const std::string& text, int row) const;
    [[nodiscard]] auto drawIcons(const EditorContext& editor, const Rect& rect) -> std::vector<PickIcon>;
    // Whether a left click now would pick: the cursor is on the image, not on this frame's gizmo or the toolbar, and Alt (orbit) is up.
    [[nodiscard]] auto canPick(bool gizmo) const -> bool;
    // The entity a click at 'cursor' picks: an icon there, else the nearest mesh along the ray.
    [[nodiscard]] auto pickAt(const EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons, const math::Float2& cursor) const -> std::optional<StableId>;
    void pick(EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons, bool gizmo);
    // A right click this frame (m_rightClicked): picks under the cursor and opens the entity's menu, or the Create menu.
    void openContextMenu(EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons);
    // The menus a right click opened.
    void drawContextMenus(ActionRegistry& actions, EditorContext& editor, FrameContext& frame);
    // Picks again what is under the cursor when it moved with no button held.
    void updateHover(const EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons, bool gizmo);
    // The brackets around the selected entities and the hovered one.
    void drawBrackets(const EditorContext& editor, const Rect& rect, std::span<const PickIcon> icons) const;
    // A scene or model dropped from the content browser: instantiated where the cursor points.
    void acceptDrop(EditorContext& editor, FrameContext& frame, const Rect& rect);

    // UI mode (viewport_ui_mode.cpp). The canvas it edits, or null after leaving UI mode because the canvas is gone,
    // shows another document, or play started.
    auto uiCanvas(EditorContext& editor) -> UiCanvas*;
    // The UI tool button: lit in UI mode, which it leaves; else enters it on EditorContext::shownUiDocument, enabled
    // while that has a canvas.
    void drawUiModeButton(EditorContext& editor);
    // What the toolbar says in UI mode: the document's name and the tree's scale, or why no outlines show.
    void drawUiModeLabel(EditorContext& editor);
    // UI mode's Anchors button: its popup gives the selected roots that no container places an anchor preset, keeping
    // their rectangles on the canvas (anchorControls).
    void drawAnchorsButton(EditorContext& editor, FrameContext& frame);
    // The outlines of the hovered and the selected controls (drawSelectionOutlines), the active one's handles and its
    // anchors (small triangles on its parent's rectangle), on 'image', the canvas in the viewport's.
    void drawControlOutlines(const EditorContext& editor, const ControlImage& image) const;
    // Inside the image's open drop target in UI mode: a control type dragged from a UI document editor's Add list
    // (of the document it edits; another's is refused with a tooltip) outlines the control under the cursor it would go under (or the root), and once dropped is added there with its
    // top left corner at the cursor (dropControl), selected, and its row in the document's window renamed.
    void acceptControlDrop(EditorContext& editor, FrameContext& frame, const ui::Rect& rect);
    // A left press picks a control or starts a drag; the drag goes on while the button is held.
    void editControls(EditorContext& editor, const ControlImage& image);
    // Ends the control drag, if any: the next one is an undo entry of its own.
    void endControlDrag(EditorContext& editor);

    struct UiMode
    {
        std::uint64_t document{ 0 };
        StableId canvas; // The UiCanvas's entity, in the edit world
    };
    // A drag of selected controls' bodies (all four edges) or of the active control's handle, from where it began.
    struct ControlDrag
    {
        ControlEdges edges{ ControlEdges::All };
        math::Float2 pressed;                       // The cursor at the press, in screen pixels
        std::vector<ControlOffsets> start;          // The dragged controls' offsets at the press
        std::string title;                          // Of its undo entry
        std::optional<ui::ControlId> selectOnClick; // A press on a selected control that ends as a click selects only it
        bool started{ false };                      // The cursor moved past ImGui's drag threshold
    };
    std::optional<UiMode> m_uiMode;
    std::optional<ui::ControlId> m_hoveredControl; // As of the last draw
    std::optional<ControlDrag> m_controlDrag;

    EditorCamera m_camera;
    SettledExtent m_extent;
    GizmoMode m_gizmoMode{ GizmoMode::Translate };
    GizmoSpace m_gizmoSpace{ GizmoSpace::Local };
    bool m_snap{ false };        // Ctrl inverts it
    bool m_showCanvases{ true }; // Per session: not saved
    bool m_gameView{ false };
    bool m_fullWindow{ false };
    bool m_moveFocus{ false };   // The window the image is drawn in takes the focus next frame
    float m_topBarWidth{ 0.0f }; // As of the last frame, to center it
    bool m_cameraPlaced{ false };
    bool m_hovered{ false };
    bool m_focused{ false };
    bool m_flying{ false };
    FlyClick m_flyClick;                  // Tells the right press that flies from a right click
    bool m_rightClicked{ false };         // The right button was released this frame as a click
    std::optional<StableId> m_menuEntity; // The entity the open context menu is for
    bool m_orbiting{ false };
    bool m_panning{ false };
    // What a click would pick, from the last time the cursor moved; picked again when it moves while 'm_hoverCurrent' is false
    std::optional<StableId> m_hoveredId;
    bool m_hoverCurrent{ false };
    // A drag of the gizmo: it sits on the active entity and moves every selected root (selectedRoots) with it.
    struct GizmoRoot
    {
        StableId id;
        math::Float4x4 start = math::Float4x4::identity(); // Its world matrix when the drag began
    };
    struct GizmoDrag
    {
        math::Float4x4 start = math::Float4x4::identity(); // The active entity's world matrix when it began
        DragKind kind{ DragKind::Move };
        std::vector<GizmoRoot> roots;
        TransformDrag transforms; // Writes the roots' Transforms and records them as one undo entry
    };
    std::optional<GizmoDrag> m_gizmoDrag;     // Recorded when the gizmo is released
    std::optional<Rect> m_imageRect;          // As of the last draw
    std::optional<math::Float2> m_viewCursor; // As of the last draw
    std::string m_releaseHint;
};
}
