export module aegis.editor:preview_scene;
import std;
import aegis.editor.core;
import aegis.engine;
import aegis.math;
import aegis.world;

export namespace aegis::editor
{
class PreviewScene;

/// @brief Which preview scene each preview view of the frame graph shows (by the rules of PreviewViewPool), and the views
///        the shell's reply names for them. EditorShell owns it and hands it to the asset editors' factories. A view that a
///        preview gets at the end of frame N shows it from frame N+1 on.
class PreviewViews
{
public:
    PreviewViews() = default;
    PreviewViews(const PreviewViews&) = delete;
    PreviewViews(PreviewViews&&) = delete;
    ~PreviewViews() = default;

    auto operator=(const PreviewViews&) -> PreviewViews& = delete;
    auto operator=(PreviewViews&&) -> PreviewViews& = delete;

    /// @brief Whether full viewport covers the windows drawn from here on, before the panels draw: a preview whose docked
    ///        window is still submitted below it is then not drawn.
    void setCovered(bool covered) { m_covered = covered; }
    [[nodiscard]] auto covered() const -> bool { return m_covered; }

    /// @brief Gives out the views for the previews drawn this frame, and makes the empty worlds the free ones draw. At the
    ///        end of the shell's frame, before renderViews. 'covered' says whether full viewport is on by now.
    void endFrame(Engine& engine, bool covered);
    /// @brief The preview views of this frame's reply: each with its preview's world, camera and render extent, or, free,
    ///        with an empty world at the extent it had.
    [[nodiscard]] auto renderViews() const -> std::vector<RenderView>;
    /// @brief The worlds of the open preview scenes, drawn or not.
    [[nodiscard]] auto worlds() const -> std::vector<world::World*>;
    /// @brief Whether a preview ever got a view: the frame graph was built again for it (--editor-check-graph).
    [[nodiscard]] auto gaveView() const -> bool { return m_gaveView; }

private:
    friend class PreviewScene;

    [[nodiscard]] auto add(PreviewScene& scene) -> PreviewViewPool::PreviewId;
    void remove(PreviewViewPool::PreviewId preview);

    PreviewViewPool m_pool;
    std::map<PreviewViewPool::PreviewId, PreviewScene*> m_scenes; // The open ones
    PreviewViewPool::PreviewId m_nextId{ 1 };
    std::map<std::string, PixelSize> m_extents; // Each view's last one, by its name
    // What the free views draw, a world each, since a world is drawn in one view only. The engine's; kept for later ones.
    std::vector<world::World*> m_emptyWorlds;
    bool m_covered{ false };
    bool m_gaveView{ false };
};

/// @brief The preview of an asset editor: a world of its own beside the edited one, seen through a camera of its own and
///        shown as an image in the asset editor's window. Its owner puts into the world what it previews. The world is never
///        the EditorContext's: no panel shows it, nothing saves it and play doesn't copy it.
class PreviewScene
{
public:
    struct Desc
    {
        /// @brief Whether the previews' sky (assets::engine::previewSky) and one directional light, unshadowed, light it.
        bool lit{ true };
        /// @brief Whether the mouse on the image moves the camera.
        bool cameraInput{ true };
        /// @brief The size it renders at, whatever the image's size on screen; none: the image's, once that settled.
        std::optional<PixelSize> extent;
    };

    /// @brief Makes the world, at the safe point; 'views' must outlive the preview.
    PreviewScene(PreviewViews& views, FrameContext& frame, const Desc& desc);
    PreviewScene(const PreviewScene&) = delete;
    PreviewScene(PreviewScene&&) = delete;
    /// @brief Leaves its world to the engine, which frees its worlds at shutdown: before that, close it first.
    ~PreviewScene();

    auto operator=(const PreviewScene&) -> PreviewScene& = delete;
    auto operator=(PreviewScene&&) -> PreviewScene& = delete;

    [[nodiscard]] auto world() -> world::World& { return *m_world; }
    [[nodiscard]] auto camera() -> EditorCamera& { return m_camera; }
    /// @brief Where the contents are: frames them, keeping the camera's direction, as a double click on the image does.
    void setBounds(const Sphere& bounds);
    /// @brief Where the contents are now that they changed: the camera stays, its planes and the double click follow.
    void updateBounds(const Sphere& bounds);

    /// @brief Draws the image, 'size' large on screen, as an ImGui item at the cursor, and moves the camera: a left drag
    ///        orbits, a middle drag pans, the wheel dollies, a double click frames the contents. In a window that shows, it
    ///        also updates the world (UpdateMode::Edit) and asks for a view; until it has one, the window's background shows.
    /// @return Whether the image shows its contents: its view rendered the world with at least one instance.
    auto draw(FrameContext& frame, const math::Float2& size) -> bool;

    /// @brief Renders at 'extent' from the next frame on, whatever the image's size on screen (Desc::extent).
    void setExtent(PixelSize extent) { m_fixedExtent = extent; }
    /// @brief The size in pixels of the view whose image the last draw showed; none when it showed none.
    [[nodiscard]] auto shownExtent() const -> std::optional<PixelSize> { return m_shownExtent; }

    /// @brief Gives up its view and destroys the world, at the safe point, also in a frame that drew it. It can't be drawn
    ///        any more after it.
    void close(FrameContext& frame);

private:
    friend class PreviewViews;

    /// @brief Follows the mouse on the image, the last ImGui item.
    void moveCamera(float deltaSeconds);
    [[nodiscard]] auto renderExtent() const -> PixelSize;
    /// @brief The view of its world for this frame's reply, called 'name'.
    [[nodiscard]] auto renderView(const std::string& name) const -> RenderView;

    PreviewViews& m_views;
    PreviewViewPool::PreviewId m_id;
    world::World* m_world; // The engine's; null once closed
    bool m_cameraInput;
    std::optional<PixelSize> m_fixedExtent;
    std::optional<PixelSize> m_shownExtent;
    SettledExtent m_extent;
    EditorCamera m_camera;
    Sphere m_bounds;
};

/// @brief Lays out an asset editor's window with a preview: 'preview' draws it, a square of the side it is given at the
///        cursor, above the contents, or beside them in a window wider than high, with up to 45% of that length. 'contents'
///        draws the rest in a child window that scrolls by itself, so the preview stays in sight.
void layOutPreview(const std::function<void(float side)>& preview, const std::function<void()>& contents);
}
