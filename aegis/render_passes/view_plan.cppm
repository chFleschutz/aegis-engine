export module aegis.render_passes:view_plan;
import std;
import :frame_scene;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief The frame's views, built each time the frame graph is built from the shell's views and the light budgets:
///        each view's name, kind, extent, shadow views and tile, and the order their scene passes are declared in. A
///        view's index in views() is its index everywhere: ViewContext::index, the frame scene's views (sceneViews)
///        and the views' shadow references. The cameras are not in it; they change every frame (fitShadowViews).
class ViewPlan
{
public:
    /// @brief A view the graph renders: its scene passes are declared in a frame graph scope of its name, so its
    ///        resources are "<name>/Depth" and so on (scopedName).
    struct View
    {
        std::string name;
        /// @brief The extent its textures follow (the scope's); none: the output's.
        std::optional<rhi::Extent2D> extent;
        /// @brief Which passes render it (addScenePasses): the lit scene, or a light's depth.
        ViewKind kind{ ViewKind::Main };
        /// @brief A main view's: the index of the first of its maxShadowCascades shadow views, which follow one another
        ///        and its lighting samples; none: it is lit unshadowed.
        std::optional<std::uint32_t> shadow;
        /// @brief A spot shadow view's: the tile of "SpotShadowAtlas" it draws into (spotShadowTile); none: it draws
        ///        into its own "Depth".
        std::optional<rhi::Rect2D> tile;
    };

    /// @brief A view of the scene through a camera, as the shell asks for it.
    struct MainView
    {
        std::string name;
        /// @brief The extent its textures follow; none: the output's.
        std::optional<rhi::Extent2D> extent;
    };

    struct Desc
    {
        /// @brief The main views, in this order; none: one named names::mainView, following the output.
        std::vector<MainView> views;
        /// @brief The light budgets: maxShadowCascades shadow views (ViewKind::Shadow, shadowViewName,
        ///        shadowMapExtent) after the main views for each, then maxShadowedSpotLights spot shadow views
        ///        (spotShadowViewName, spotShadowTileExtent, spotShadowTile), which all main views share. Without them
        ///        the main views are lit unshadowed.
        bool shadows{ false };
    };

    /// @brief The plan of create({}): one unshadowed main view, names::mainView, following the output.
    ViewPlan();

    [[nodiscard]] static auto create(const Desc& desc) -> ViewPlan;

    /// @brief The main views in Desc::views's order, then their shadow views, then the spot shadow views.
    [[nodiscard]] auto views() const noexcept -> std::span<const View> { return m_views; }
    /// @brief The view at 'index' of views().
    [[nodiscard]] auto view(std::uint32_t index) const -> const View& { return m_views[index]; }

    /// @brief The order to declare the views' passes in: the indices of views(), the spot shadow views (View::tile)
    ///        first, then the others in their order. A reference is ordered after the writes declared before it, so the
    ///        spot shadow views must draw their tiles of the shared "SpotShadowAtlas" before the main views' lighting
    ///        reads it.
    [[nodiscard]] auto declarationOrder() const noexcept -> std::span<const std::uint32_t> { return m_order; }

    /// @brief Whether a view draws into "SpotShadowAtlas" (View::tile).
    [[nodiscard]] auto drawsSpotShadows() const noexcept -> bool;

    /// @brief The frame scene's views (FrameScene::views): one for each of views(), with its name, extent, kind,
    ///        shadow views and tile, and no camera. Give the main views their cameras, then the shadow views theirs
    ///        (fitShadowViews).
    [[nodiscard]] auto sceneViews() const -> std::vector<FrameScene::View>;

private:
    explicit ViewPlan(std::vector<View> views);

    std::vector<View> m_views;
    std::vector<std::uint32_t> m_order;
};
}
