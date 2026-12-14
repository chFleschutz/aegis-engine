export module aegis.render_passes:skinning_pass;
import std;
import :frame_scene;
import :pipeline_library;
import aegis.assets;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Deforms each skinned instance of the frame's InstanceStore on the GPU (skinning.slang): its mesh's vertices,
///        blended by its joint palette, into this frame's output vertex buffer (InstanceStore::skinning), which both
///        geometry paths and every view then draw like a static mesh. An instance whose pose bounds
///        (InstanceStore::dynamicBounds) are outside every view's frustum this frame, shadow views included, is not
///        skinned: no view draws it. The output buffers are the store's, not the graph's, so the pass synchronizes them
///        itself: its writes wait for earlier frames' reads, and the frame's later passes read them after it.
///        One pass serves every view: addSharedPasses adds it before the views' passes.
class SkinningPass : public render_graph::RenderPass
{
public:
    /// @brief The compute shader, built into "<shaderFile>.slang.spv".
    static constexpr std::string_view shaderFile{ "skinning" };

    SkinningPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

    /// @brief The instances its last execute skinned, for checks.
    [[nodiscard]] auto skinnedCount() const noexcept -> std::uint32_t { return m_skinned; }

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    const rhi::Pipeline* m_pipeline{ nullptr };
    std::uint32_t m_skinned{ 0 };
};
}

export namespace aegis::render_passes::detail
{
/// @brief 'vertex' skinned by 'weights' with 'palette' (Instance::palette): its position moved by the weighted sum of
///        its joints' matrices, and its normal and tangent by that sum's upper 3x3, normalized; the tangent's
///        bitangent sign, uv and color stay. A weight naming a joint past the palette is left out. The C++ twin of skinning.slang's skinVertex: change them together.
[[nodiscard]] auto skinVertex(const assets::Vertex& vertex, const assets::SkinWeights& weights, std::span<const math::Float3x4> palette)
    -> assets::Vertex;

/// @brief The sphere SkinningPass tests against the views for an instance of world-space pose bounds 'bounds': slightly
///        larger, so float differences from the GPU's culling of the same bounds never skip an instance culling keeps.
[[nodiscard]] auto skinningBounds(const assets::BoundingSphere& bounds) -> assets::BoundingSphere;

/// @brief The frustum of each of 'views' that has a camera, of its unjittered view-projection, as culling uses it.
[[nodiscard]] auto viewFrusta(std::span<const FrameScene::View> views) -> std::vector<render_graph::Frustum>;

/// @brief Whether 'bounds' is inside any of 'frusta' (viewFrusta): whether a skinned instance with those pose bounds is
///        drawn by any view, so it needs skinning.
[[nodiscard]] auto insideAnyFrustum(const assets::BoundingSphere& bounds, std::span<const render_graph::Frustum> frusta) -> bool;
}
