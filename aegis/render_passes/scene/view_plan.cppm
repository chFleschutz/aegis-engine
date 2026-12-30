export module aegis.render_passes.scene:view_plan;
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
        ///        and draw into the layers of its "DirectionalShadowMap", which its lighting samples; none: it is lit
        ///        unshadowed.
        std::optional<std::uint32_t> shadow;
        /// @brief A spot or point shadow view's: the tile of "ShadowAtlas" it draws into (spotShadowTile,
        ///        pointShadowTile); none: a cascade, which draws into its layer of its main view's
        ///        "DirectionalShadowMap" (cascadeOf).
        std::optional<rhi::Rect2D> tile;
        /// @brief A main view's: it draws a world of its own (MainView::ownWorld), so it shares nothing with the others.
        bool ownWorld{ false };
    };

    /// @brief A view of the scene through a camera, as the shell asks for it.
    struct MainView
    {
        std::string name;
        /// @brief The extent its textures follow; none: the output's.
        std::optional<rhi::Extent2D> extent;
        /// @brief It draws another world than the views without it, which share theirs: its passes have instances, lights
        ///        and skinning of their own (addDefaultPasses), and it has no shadow views, so it is lit unshadowed.
        bool ownWorld{ false };
    };

    struct Desc
    {
        /// @brief The main views, in this order; none: one named names::mainView, following the output.
        std::vector<MainView> views;
        /// @brief The light budgets: maxShadowCascades shadow views (ViewKind::Shadow, shadowViewName,
        ///        shadowMapExtent) after the main views for each without a world of its own, then maxShadowedSpotLights spot shadow views
        ///        (spotShadowViewName, shadowTileExtent, spotShadowTile), then pointShadowFaces point shadow views for
        ///        each of maxShadowedPointLights (pointShadowViewName, shadowTileExtent, pointShadowTile), which those
        ///        main views share. Without them the main views are lit unshadowed.
        bool shadows{ false };
    };

    /// @brief The plan of create({}): one unshadowed main view, names::mainView, following the output.
    ViewPlan();

    [[nodiscard]] static auto create(const Desc& desc) -> ViewPlan;

    /// @brief The main views in Desc::views's order, then their shadow views, then the spot shadow views, then the
    ///        point shadow views (each light's faces one after another).
    [[nodiscard]] auto views() const noexcept -> std::span<const View> { return m_views; }
    /// @brief The view at 'index' of views().
    [[nodiscard]] auto view(std::uint32_t index) const -> const View& { return m_views[index]; }

    /// @brief The order to declare the views' passes in: the indices of views(), the spot and point shadow views
    ///        (View::tile) first, then the cascades, then the main views, each in their order. A reference is ordered after the
    ///        writes declared before it, so the shadow views must draw their tiles of the shared "ShadowAtlas" and
    ///        their layers of "<view>/DirectionalShadowMap" before the main views' lighting reads them.
    [[nodiscard]] auto declarationOrder() const noexcept -> std::span<const std::uint32_t> { return m_order; }

    /// @brief A cascade's main view and its index among that view's cascades (its layer of the view's
    ///        "DirectionalShadowMap").
    struct Cascade
    {
        std::uint32_t view;
        std::uint32_t cascade;
    };
    /// @brief Which main view's cascade the view at 'index' is; none: it is no cascade.
    [[nodiscard]] auto cascadeOf(std::uint32_t index) const -> std::optional<Cascade>;

    /// @brief Whether a view draws into "ShadowAtlas" (View::tile).
    [[nodiscard]] auto drawsShadowAtlas() const noexcept -> bool;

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
