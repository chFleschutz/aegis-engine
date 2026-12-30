export module aegis.render_passes:geometry_pass;
import std;
import aegis.render_passes.scene;
import :names;
import :pipeline_cache;
import :pipeline_library;
import :render_system;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Where a depth-only geometry pass draws instead of a "Depth" of its own: a tile or a layer of a depth texture
///        another pass creates, such as a spot or point shadow view's tile of "ShadowAtlas" or a cascade's layer of
///        "<view>/DirectionalShadowMap". The pass clears and draws only the tile, in the layer. A layer the texture
///        doesn't have (FrameGraph::resizeTexture left fewer), or a rect outside its extent (a 1x1 "ShadowAtlas",
///        shadowAtlasSize), is not drawn: the pass records nothing.
struct DepthTile
{
    std::string texture;                // Its name, found as addReference finds it
    std::optional<rhi::Rect2D> rect;    // In texels; none: all of it
    std::optional<std::uint32_t> layer; // The layer of an array texture written (Access::layer); none: the whole image
};

/// @brief The CPU-driven geometry pass: clears and fills "Normal", "Albedo", "ARM", "Emissive",
///        "MotionVectors" and "Depth" through its render systems, or only "Depth" with Technique::Depth (a shadow
///        view's), or only a tile of another pass's depth texture (DepthTile). Its render systems draw with the same
///        technique (StaticMeshRenderSystem's). Without a camera for its view it clears its targets and draws nothing.
///
///        For the G-buffer it also writes every instance's previous model (Instance::previousModel) into
///        "PreviousModels", a per-frame buffer of math::Float3x4 holding the static instances, then the dynamic ones,
///        and passes its address on (RenderContext::previousModels): the push constants have no room for a second
///        model matrix.
class GeometryPass : public render_graph::RenderPass
{
public:
    static constexpr std::array gBufferFormats{
        rhi::Format::RGBA16_SFLOAT, // Normal
        rhi::Format::RGBA8_UNORM,   // Albedo
        rhi::Format::RGBA8_UNORM,   // ARM: ambient occlusion, roughness, metallic
        rhi::Format::RGBA16_SFLOAT, // Emissive: may be far above 1 (the materials' emissiveStrength and intensity)
        rhi::Format::RG16_SFLOAT,   // Motion vectors: screen uv moved since the last frame
    };
    /// @brief The G-buffer textures' names, in the order of gBufferFormats.
    static constexpr std::array gBufferNames{ names::normal, names::albedo, names::arm, names::emissive, names::motionVectors };
    /// @brief Instances "PreviousModels" holds before it first grows.
    static constexpr std::uint32_t initialPreviousModelCapacity{ 4096 };
    static constexpr auto depthFormat = rhi::Format::D32_SFLOAT;

    /// @param view The index of the view in FrameScene::views it draws (whose "CameraData" it reads).
    /// @param tile Where a Technique::Depth pass draws instead of its own "Depth"; none: its own.
    /// @param pipelines Where its render systems take their pipelines from.
    GeometryPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Technique technique = Technique::GBuffer, std::uint32_t view = 0, std::optional<DepthTile> tile = std::nullopt);

    /// @brief Declares the G-buffer textures, in the order of gBufferFormats. The GPU-driven geometry pass fills the
    ///        same targets, so both declare them here.
    static auto declareGBuffer(render_graph::ResourceDeclarations& declarations) -> std::array<render_graph::ResourceId, gBufferFormats.size()>;
    /// @brief Declares color attachment accesses to the G-buffer textures another pass of the scope declared
    ///        (declareGBuffer), in the order of gBufferFormats: a second pass drawing into them.
    static auto referenceGBuffer(render_graph::ResourceDeclarations& declarations) -> std::array<render_graph::ResourceId, gBufferFormats.size()>;
    /// @brief Declares the depth texture, in depthFormat; with a tile, the access to the texture it is a tile of.
    static auto declareDepth(render_graph::ResourceDeclarations& declarations, const std::optional<DepthTile>& tile = std::nullopt) -> render_graph::ResourceId;
    /// @brief The rendering area of a depth target: the tile, or all of 'extent'.
    [[nodiscard]] static auto depthArea(const std::optional<DepthTile>& tile, rhi::Extent2D extent) -> rhi::Rect2D;
    /// @brief Whether the depth target 'depth' (declareDepth's) has the tile: false for a layer past the texture's
    ///        current count or a rect outside its current extent, which a pass then doesn't draw.
    [[nodiscard]] static auto hasDepthTile(const render_graph::ResourcePool& pool, const std::optional<DepthTile>& tile,
        render_graph::ResourceId depth) -> bool;

    template<typename T, typename... Args>
        requires std::derived_from<T, RenderSystem> && std::constructible_from<T, Args...>
    auto addRenderSystem(Args&&... args) -> T&
    {
        return m_renderSystems.add<T>(std::forward<Args>(args)...);
    }

    [[nodiscard]] auto technique() const noexcept -> Technique { return m_technique; }
    [[nodiscard]] auto renderSystems() const noexcept -> std::span<const std::unique_ptr<RenderSystem>> { return m_renderSystems.systems(); }
    /// @brief Whether its last execute found a camera for its view. Without one it returns before its render systems
    ///        render, so their counts (StaticMeshRenderSystem::counts) are still an earlier frame's.
    [[nodiscard]] auto hadCamera() const noexcept -> bool { return m_hadCamera; }

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    Technique m_technique;
    std::uint32_t m_view;
    std::vector<render_graph::ResourceId> m_gBuffer; // Empty with Technique::Depth
    render_graph::ResourceId m_depth;
    std::optional<DepthTile> m_tile;
    render_graph::ResourceId m_cameraData;
    std::optional<render_graph::ResourceId> m_previousModels; // The G-buffer technique's
    std::vector<math::Float3x4> m_previousModelRows;          // This frame's "PreviousModels", kept to reuse its memory
    RenderSystems m_renderSystems;
    bool m_hadCamera{ false };
};

/// @brief Adds the callback pass "Shadow Atlas", which creates "ShadowAtlas" (shadowAtlasExtent until no shadow view
///        uses it and it is resized, shadowAtlasSize; GeometryPass::depthFormat) and clears it, before the spot and point
///        shadow views draw their tiles into it (DepthTile).
auto addShadowAtlasPass(render_graph::GraphBuilder& graph) -> void;

/// @brief Adds the callback pass "Directional Shadow Map", which creates the view's "DirectionalShadowMap"
///        (shadowMapExtent, GeometryPass::depthFormat, maxShadowCascades layers until the light resizes it,
///        directionalShadowMapSize), before the view's cascades draw their layers into it (DepthTile) and its lighting
///        samples it. Each cascade clears its own layer, so the pass records nothing. Call it inside a main view's scope.
auto addDirectionalShadowMapPass(render_graph::GraphBuilder& graph) -> void;
}
