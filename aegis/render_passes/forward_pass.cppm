export module aegis.render_passes:forward_pass;
import std;
import aegis.render_passes.scene;
import :gpu_types;
import :lighting_pass;
import :pipeline_library;
import :render_system;
import :sprite_render_system;
import aegis.render_graph;
import aegis.math;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Draws into "SceneColor" after lighting, depth tested against "Depth" without writing it, whatever its render
///        systems draw, in the order they were added: in the default graph the sky (SkyBoxRenderSystem), the blended
///        surfaces (StaticMeshRenderSystem with the forward technique, on both geometry paths), the point-light
///        billboards (PointLightRenderSystem) and the sprites (SpriteRenderSystem). The pass writes the sprites that
///        system prepared into its "Sprites", a per-frame buffer of SpriteData, and passes its address on
///        (RenderContext::sprites). The blended surfaces shade with the view's lighting block, which its
///        LightingPass wrote this frame ("LightingUniforms", RenderContext::lighting), so the pass reads the lights, light
///        clusters and shadow maps that block names. Each system decides by itself what it draws without a camera for
///        the pass's view (RenderContext::viewCamera). While its lighting settings show a channel (a LightingViewMode
///        other than SceneColor), it records nothing, so the image shows the G-buffer alone.
class ForwardPass : public render_graph::RenderPass
{
public:
    /// @param pipelines Where its render systems take their pipelines from.
    /// @param view The index of the view in FrameScene::views it draws (its camera).
    /// @param shadow The shadow maps the view's LightingPass samples; none: it has none.
    /// @param lighting The settings of the view's LightingPass (RenderSettings::lighting), read while recording for their
    ///        view mode; null: it always draws.
    ForwardPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        std::uint32_t view = 0, const std::optional<LightingPass::ShadowMaps>& shadow = std::nullopt,
        const LightingPass::Settings* lighting = nullptr);

    template<typename T, typename... Args>
        requires std::derived_from<T, RenderSystem> && std::constructible_from<T, Args...>
    auto addRenderSystem(Args&&... args) -> T&
    {
        return m_renderSystems.add<T>(std::forward<Args>(args)...);
    }

    /// @brief Sprites "Sprites" holds before it first grows.
    static constexpr std::uint32_t initialSpriteCapacity{ 256 };

    [[nodiscard]] auto renderSystems() const noexcept -> std::span<const std::unique_ptr<RenderSystem>> { return m_renderSystems.systems(); }

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    /// @brief The sprites its SpriteRenderSystem prepared; empty without one.
    [[nodiscard]] auto preparedSprites() const -> std::span<const SpriteData>;

    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_sceneColor;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_lighting;
    render_graph::ResourceId m_lights;
    render_graph::ResourceId m_lightClusters;
    render_graph::ResourceId m_lightIndices;
    render_graph::ResourceId m_sprites;
    std::vector<render_graph::ResourceId> m_shadowMaps; // "DirectionalShadowMap" and "ShadowAtlas", as the view has them
    const LightingPass::Settings* m_lightingSettings;
    RenderSystems m_renderSystems;
};

/// @brief Draws the frame's sky box (FrameScene::environment) wherever "Depth" is still clear, behind everything its
///        pass draws later, seen through the view's fog at its camera's far plane (its pass's lighting block,
///        RenderContext::lighting). It draws nothing without a camera or a sky box.
class SkyBoxRenderSystem : public RenderSystem
{
public:
    [[nodiscard]] auto createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
        -> std::expected<void, render_graph::Error> override;
    auto render(const RenderContext& context) -> void override;

private:
    const rhi::Pipeline* m_pipeline{ nullptr };
};
}

export namespace aegis::render_passes::detail
{
/// @brief The sky box's view-projection (row-major): the camera's rotation only, as the sky is infinitely
///        far away.
[[nodiscard]] auto makeSkyBoxViewProjection(const FrameScene::Camera& camera) -> math::Float4x4;
}
