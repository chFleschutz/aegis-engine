export module aegis.render_passes:skinning_pass;
import std;
import aegis.render_passes.scene;
import :pipeline_library;
import aegis.assets;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes::detail
{
/// @brief Which output vertex buffers (SkinningTarget::vertices) SkinningPass wrote in its current and its last execute,
///        by address: an instance's previous output (SkinningTarget::previousVertices) holds last frame's pose only if
///        the last execute wrote it. One whose instance was skipped was not. A buffer created since may sit at an address
///        the last execute wrote, in a buffer freed meanwhile: SkinningTarget::created says it has no pose.
class SkinOutputHistory
{
public:
    /// @brief Starts an execute: the writes recorded so far become the last execute's.
    auto beginFrame() -> void;
    /// @brief Records that this execute writes 'vertices'.
    auto record(rhi::DeviceAddress vertices) -> void;
    /// @brief Whether the last execute wrote 'vertices'.
    [[nodiscard]] auto wroteLastFrame(rhi::DeviceAddress vertices) const -> bool;

private:
    std::vector<rhi::DeviceAddress> m_current;
    std::vector<rhi::DeviceAddress> m_last; // Sorted
};
}

export namespace aegis::render_passes
{
/// @brief Deforms each skinned instance of the frame's InstanceStore on the GPU (skinning.slang): its mesh's vertices,
///        blended by its joint palette, into this frame's output vertex buffer (InstanceStore::skinning), which both
///        geometry paths and every view then draw like a static mesh. An instance whose pose bounds
///        (InstanceStore::dynamicBounds) are outside every view's frustum this frame, shadow views included, is not
///        skinned: no view draws it. The output buffers are the store's, not the graph's, so the pass synchronizes them
///        itself: its writes wait for earlier frames' reads, and the frame's later passes read them after it.
///        The other output buffer, which the geometry passes start the instance's motion vectors from, must hold last
///        frame's pose: when the pass did not write it in its last execute (new buffers, or an instance it skipped),
///        it writes this frame's pose into both, so the instance has no motion from its pose in this frame.
///        One pass serves every view that reads the same frame scene source: addSharedPasses adds it before the views'
///        passes, and a view with a world of its own adds one for its own source.
class SkinningPass : public render_graph::RenderPass
{
public:
    /// @brief The compute shader, built into "<shaderFile>.slang.spv".
    static constexpr std::string_view shaderFile{ "skinning" };

    SkinningPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

    /// @brief Where it reads the instances it skins from: what tells one world's skinning pass from another's.
    [[nodiscard]] auto scene() const noexcept -> const FrameSceneSource& { return m_scene; }
    /// @brief The instances its last execute skinned, for checks.
    [[nodiscard]] auto skinnedCount() const noexcept -> std::uint32_t { return m_skinned; }

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    const rhi::Pipeline* m_pipeline{ nullptr };
    std::uint32_t m_skinned{ 0 };
    detail::SkinOutputHistory m_history;
};
}

export namespace aegis::render_passes::detail
{
/// @brief 'vertex' skinned by 'weights' with 'palette' (Instance::palette): its position moved by the weighted sum of
///        its joints' matrices, and its normal and tangent by that sum's upper 3x3, normalized; the tangent's
///        bitangent sign is negated where that 3x3 mirrors (a negative determinant), and uv and color stay. A weight naming a joint past the palette is left out. The C++ twin of skinning.slang's skinVertex: change them together.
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
