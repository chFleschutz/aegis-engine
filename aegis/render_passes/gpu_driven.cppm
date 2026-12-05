export module aegis.render_passes:gpu_driven;
import std;
import :frame_scene;
import :geometry_pass;
import :instance_store;
import :gpu_types;
import :pipeline_cache;
import :pipeline_library;
import :static_mesh_render_system;
import aegis.render_graph;
import aegis.assets;
import aegis.rhi;
import aegis.math;

export namespace aegis::render_passes::detail
{
/// @brief The capacity a growable buffer moves to so that 'required' entries fit: 'current' when they
///        already do, else the next power of two (or 'required' itself beyond 2^31). Never shrinks.
[[nodiscard]] constexpr auto grownCapacity(std::uint32_t current, std::uint32_t required) noexcept -> std::uint32_t
{
    if (required <= current)
        return current;
    constexpr std::uint32_t largestPowerOfTwo{ 1u << 31 };
    return required > largestPowerOfTwo ? required : std::bit_ceil(required);
}

/// @brief Grows 'buffer', which holds 'capacity' entries of 'entrySize' bytes, until 'required' entries fit
///        (grownCapacity); its contents are not kept. For a pass's prepare: execute then records into a buffer
///        that holds the frame.
/// @return Whether the buffer grew, or the pool's error with the sizes; the old buffer and 'capacity' stay then.
[[nodiscard]] auto growBuffer(render_graph::ResourcePool& pool, render_graph::ResourceId buffer, std::uint32_t& capacity, std::uint32_t required,
    std::size_t entrySize) -> std::expected<bool, render_graph::Error>;

/// @brief The extent of each mip of the depth pyramid of a "Depth" of 'depth' texels, mip 0 first: half of it, rounded
///        down and at least one texel (as an outputScale of 0.5), then halved the same way down to 1x1, as the mips of
///        an image with a full chain. The texels an odd extent leaves over fold into the edge texels of the next mip.
[[nodiscard]] auto depthPyramidExtents(rhi::Extent2D depth) -> std::vector<rhi::Extent2D>;
}

export namespace aegis::render_passes
{
/// @brief Writes the frame's InstanceStore into "StaticInstances" and "DynamicInstances", and its draw batches
///        into "DrawBatches". Instance IDs count static instances first, then dynamic ones.
///
///        Both instance buffers have a copy per frame in flight, which differ only in the material blocks they
///        address. A frame rewrites only the positions of its copy that changed since that copy was last
///        written (the store's dirty ranges, collected for each copy), so a frame still in flight never sees
///        a write. The buffers grow to the store's counts in prepare (detail::growBuffer), and a grown buffer is
///        written whole. Each frame also updates the store's materials' blocks for that frame.
class InstanceUpdatePass : public render_graph::RenderPass
{
public:
    /// @brief Instances the buffers hold before they first grow.
    static constexpr std::uint32_t initialStaticCapacity{ 65536 };
    static constexpr std::uint32_t initialDynamicCapacity{ 4096 };

    InstanceUpdatePass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene);

    [[nodiscard]] auto name() const -> std::string_view override;
    /// @brief Starts each frame copy's dirty range at all positions.
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    /// @brief Grows the instance buffers to the frame's store.
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

    /// @brief The static instances last written, for checks: prepare grew the buffer to the store, so its count.
    [[nodiscard]] auto staticCount() const noexcept -> std::uint32_t { return m_static.written; }

private:
    struct InstanceBuffer
    {
        render_graph::ResourceId buffer;
        std::uint32_t capacity;
        // Per frame copy (ResourcePool::framesInFlight): the positions changed since it was last written; all of them
        // at first.
        std::vector<DirtyRange> pending;
        std::uint32_t written{ 0 }; // Instances in the copy last written
    };

    [[nodiscard]] static auto grow(render_graph::ResourcePool& pool, InstanceBuffer& buffer, std::uint32_t count)
        -> std::expected<void, render_graph::Error>;
    static auto write(render_graph::ResourcePool& pool, InstanceBuffer& buffer, std::span<const Instance> instances,
        std::span<const detail::GpuTransform> transforms, DirtyRange dirty, std::uint32_t frameIndex) -> void;

    const FrameSceneSource& m_scene;
    InstanceBuffer m_static;
    InstanceBuffer m_dynamic;
    render_graph::ResourceId m_drawBatchData;
};

/// @brief Frustum-culls every instance on the GPU, writing each at its slot in its draw batch (Instance::batchSlot) to
///        "VisibleInstances", with its "IndirectDrawCommands" entry, which launches nothing for a culled one. Both
///        buffers hold one entry per instance of the frame's InstanceStore, and grow with it; DrawCompactionPass then
///        packs them. Without a camera for its view it culls nothing, and the geometry pass draws nothing.
///
///        It also counts the instances of the batches the view's geometry pass draws (DrawBatchData::drawsGeometry) into
///        its view's "CullCounts" (CullCountsData), a per-frame buffer it zeroes on the GPU at the start of every frame
///        and reads back from the CPU (Usage::HostRead) when its frame slot comes round again.
class CullingPass : public render_graph::RenderPass
{
public:
    /// @param view The index of the view in FrameScene::views it culls for (whose "CameraData" it reads).
    CullingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    /// @brief Grows the visibility and command buffers to the frame's store.
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

    /// @brief The instances drawn and culled as it read them back at the start of its last execute: those of the frame
    ///        that ran in the same frame slot, framesInFlight frames earlier. None before that frame, or when the view
    ///        had no camera in it. Blended instances (ForwardPass's) count as neither, as on the CPU-driven path.
    [[nodiscard]] auto counts() const noexcept -> std::optional<DrawCounts> { return m_counts; }

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_staticInstances;
    render_graph::ResourceId m_dynamicInstances;
    render_graph::ResourceId m_drawBatchData;
    render_graph::ResourceId m_visibility;
    render_graph::ResourceId m_commands;
    render_graph::ResourceId m_cullCounts;
    render_graph::ResourceId m_cullCountsReadback; // The same buffer, read from the CPU
    std::uint32_t m_visibilityCapacity;
    std::uint32_t m_commandCapacity;
    const rhi::Pipeline* m_pipeline{ nullptr };
    const rhi::Pipeline* m_clearPipeline{ nullptr };
    std::vector<bool> m_hadCamera; // Per frame slot: the view had a camera when the slot last ran, so its counts hold
    std::optional<DrawCounts> m_counts;
};

/// @brief Packs each draw batch's visible instances, which culling left at their slots in "VisibleInstances" and
///        "IndirectDrawCommands", to the front of the batch's range, in slot order, and writes the batch's draw count
///        to "IndirectDrawCounts". Slot order makes the draws the same on every run: an atomic append would order them
///        as the culling invocations happen to run, and of two surfaces at the same depth the one drawn first wins.
///        Without a camera for its view it does nothing, as culling does.
class DrawCompactionPass : public render_graph::RenderPass
{
public:
    /// @param view The index of the view in FrameScene::views whose culling it follows.
    DrawCompactionPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_drawBatchData;
    render_graph::ResourceId m_visibility;
    render_graph::ResourceId m_commands;
    render_graph::ResourceId m_counts;
    const rhi::Pipeline* m_pipeline{ nullptr };
};

/// @brief The GPU-driven geometry pass (mesh shaders): one indirect-count draw per opaque draw batch, with that
///        batch's pipeline for its technique, fills the same G-buffer GeometryPass does, or only "Depth" with
///        Technique::Depth (a shadow view's), from the instances StaticMeshRenderSystem draws on the CPU path. Without
///        a camera for its view it clears its targets and draws nothing. Needs rhi::Device::Capabilities::meshShaders.
class GpuDrivenGeometryPass : public render_graph::RenderPass
{
public:
    /// @brief The shader file both techniques' mesh and fragment stages are in (techniqueShader).
    static constexpr std::string_view shaderFile{ "gpu_driven/geometry" };

    /// @param view The index of the view in FrameScene::views it draws (whose "CameraData" it reads).
    /// @param tile Where a Technique::Depth pass draws instead of its own "Depth" (GeometryPass's); none: its own.
    GpuDrivenGeometryPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Technique technique = Technique::GBuffer, std::uint32_t view = 0, std::optional<DepthTile> tile = std::nullopt);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    /// @brief Takes the pipelines of the frame's draw batches it draws from its PipelineLibrary.
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

    [[nodiscard]] auto technique() const noexcept -> Technique { return m_technique; }
    [[nodiscard]] auto pipelines() const noexcept -> const PipelineCache<>& { return m_pipelines; }

private:
    [[nodiscard]] auto findPipeline(const PipelineKey& key) const -> std::expected<const rhi::Pipeline*, render_graph::Error>;

    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelineLibrary;
    Technique m_technique;
    std::uint32_t m_view;
    std::vector<render_graph::ResourceId> m_gBuffer; // Empty with Technique::Depth
    std::optional<DepthTile> m_tile;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_staticInstances;
    render_graph::ResourceId m_dynamicInstances;
    render_graph::ResourceId m_visibility;
    render_graph::ResourceId m_commands;
    render_graph::ResourceId m_counts;
    rhi::Device* m_device{ nullptr };
    std::vector<rhi::Pipeline::ColorAttachment> m_colorAttachments;
    rhi::Format m_depthAttachment{ rhi::Format::Unknown };
    PipelineCache<> m_pipelines;
};

/// @brief Reduces a main view's "Depth" into its depth pyramid "DepthPyramid" (R32F, a frame texture of half the view's
///        extent with a full mip chain, detail::depthPyramidExtents), which occlusion culling tests bounds against. Each
///        texel holds the largest depth (the farthest: depth is 0 near) of the texels it covers in the level below,
///        "Depth" for mip 0; an odd last row or column folds into the edge texels, so no texel is left out. One dispatch
///        per mip; it moves each mip between storage write and shader read itself and ends with the whole image in the
///        storage-write state it declares, so the graph's barrier to the next access covers every mip.
class DepthPyramidPass : public render_graph::RenderPass
{
public:
    DepthPyramidPass(render_graph::ResourceDeclarations& declarations, PipelineLibrary& pipelines);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    PipelineLibrary& m_pipelines;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_pyramid;
    const rhi::Pipeline* m_pipeline{ nullptr };
};
}
