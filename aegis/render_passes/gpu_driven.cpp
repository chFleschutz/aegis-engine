module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.assets;
import aegis.core;
import aegis.rhi;
import aegis.math;

namespace aegis::render_passes
{
namespace
{
constexpr std::uint32_t initialCapacity = InstanceUpdatePass::initialStaticCapacity + InstanceUpdatePass::initialDynamicCapacity;
constexpr std::size_t indirectCommandSize{ 3 * sizeof(std::uint32_t) }; // VkDrawMeshTasksIndirectCommandEXT
constexpr auto computeStorage = rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute);
constexpr auto computeRead = rhi::ResourceState::shaderRead(rhi::ShaderStage::Compute);

// A pass of phase None or First creates its view's culling buffers; the phase-2 pass references them.
auto createsBuffers(OcclusionPhase phase) -> bool
{
    return phase != OcclusionPhase::Second;
}

auto declareBuffer(render_graph::ResourceDeclarations& declarations, OcclusionPhase phase, std::string_view name, render_graph::Access access,
    const render_graph::BufferDesc& desc) -> render_graph::ResourceId
{
    return createsBuffers(phase) ? declarations.addBuffer(name, access, desc) : declarations.addReference(name, access);
}

// The pass's name, with the phase of its view's culling it belongs to.
auto phaseName(OcclusionPhase phase, std::string_view none, std::string_view first, std::string_view second) -> std::string_view
{
    switch (phase)
    {
    case OcclusionPhase::None: return none;
    case OcclusionPhase::First: return first;
    case OcclusionPhase::Second: return second;
    }
    return none;
}

auto sampledDescriptor(const render_graph::ResourcePool& pool, render_graph::ResourceId texture) -> rhi::SampledImageDescriptor
{
    return *pool.device().get(pool.texture(texture).view).sampledDescriptor();
}

auto gpuKey(Technique technique, const assets::MaterialVariant& variant) -> PipelineKey
{
    // Mirrored instances keep the counter-clockwise front face: the mesh shader flips their winding.
    return { .technique = technique, .variant = variant, .path = GeometryPath::GpuDriven };
}

// 'gpuTransform' is the instance's, as the store keeps it (InstanceStore::staticTransforms), 'mesh' the address of the mesh
// block it draws (InstanceStore::meshAddress) and 'material' the address of its material's parameter block
// (InstanceStore::parameterAddress). 'skinned': the mesh block is its skinning one, which SkinningPass deforms.
auto makeInstance(const Instance& instance, const detail::GpuTransform& gpuTransform, rhi::DeviceAddress mesh, rhi::DeviceAddress material,
    bool skinned) -> InstanceData
{
    assert(instance.mesh && instance.material && "The GPU-driven path draws only instances with a mesh and a material");
    return {
        .model = gpuTransform.model,
        .normalRow0 = gpuTransform.normalRow0,
        .normalRow1 = gpuTransform.normalRow1,
        .normalRow2 = gpuTransform.normalRow2,
        .batchSlot = instance.batchSlot,
        .mesh = mesh,
        .material = material,
        .drawBatch = instance.drawBatch,
        .flags = skinned ? gpuTransform.flags | InstanceFlags::Skinned : gpuTransform.flags,
        .previousModel = instance.previousModel,
    };
}
}

namespace detail
{
auto growBuffer(render_graph::ResourcePool& pool, render_graph::ResourceId buffer, std::uint32_t& capacity, std::uint32_t required,
    std::size_t entrySize) -> std::expected<bool, render_graph::Error>
{
    const auto grown = render_graph::detail::grownCapacity(capacity, required);
    if (grown == capacity)
        return false;
    if (auto resized = pool.resizeBuffer(buffer, entrySize * grown); !resized)
    {
        auto error = resized.error();
        error.message = std::format("{} entries need {} bytes, the buffer holds {}: {}", required, entrySize * grown,
            entrySize * capacity, error.message);
        return std::unexpected{ std::move(error) };
    }
    capacity = grown;
    return true;
}

auto depthPyramidExtents(rhi::Extent2D depth) -> std::vector<rhi::Extent2D>
{
    const auto half = [](rhi::Extent2D extent) { return rhi::Extent2D{ std::max(1u, extent.x / 2), std::max(1u, extent.y / 2) }; };
    std::vector extents{ half(depth) };
    while (extents.back() != rhi::Extent2D{ 1, 1 })
        extents.push_back(half(extents.back()));
    return extents;
}

auto projectSphere(const math::Float3& center, float radius, const math::Float4x4& viewProjection) -> std::optional<ScreenBounds>
{
    ScreenBounds bounds{ .uvMin = math::Float2{ 1.0f }, .uvMax = math::Float2{ 0.0f }, .nearestDepth = 1.0f };
    for (std::uint32_t corner = 0; corner < 8; ++corner)
    {
        const math::Float3 offset{ (corner & 1) != 0 ? 1.0f : -1.0f, (corner & 2) != 0 ? 1.0f : -1.0f, (corner & 4) != 0 ? 1.0f : -1.0f };
        const auto point = center + offset * radius;
        const auto clip = viewProjection * math::Float4{ point.x, point.y, point.z, 1.0f };
        if (clip.w <= 0.0f || clip.z < 0.0f)
            return std::nullopt;
        // Normalized device coordinates and uv both have y down (math::perspective flips it).
        const math::Float2 uv{ clip.x / clip.w * 0.5f + 0.5f, clip.y / clip.w * 0.5f + 0.5f };
        bounds.uvMin = math::min(bounds.uvMin, uv);
        bounds.uvMax = math::max(bounds.uvMax, uv);
        bounds.nearestDepth = std::min(bounds.nearestDepth, clip.z / clip.w);
    }
    return bounds;
}

auto pyramidTexels(const ScreenBounds& bounds, rhi::Extent2D depth) -> std::optional<PyramidTexels>
{
    const math::Float2 size{ static_cast<float>(depth.x), static_cast<float>(depth.y) };
    const auto lastPixel = size - math::Float2{ 1.0f };
    const auto pixelMin = math::clamp(bounds.uvMin * size - math::Float2{ 1.0f }, math::Float2{ 0.0f }, lastPixel);
    const auto pixelMax = math::clamp(bounds.uvMax * size + math::Float2{ 1.0f }, math::Float2{ 0.0f }, lastPixel);
    const float span = std::max(pixelMax.x - pixelMin.x, pixelMax.y - pixelMin.y);

    // A range no longer than a texel covers at most two texels.
    std::uint32_t mip{ 0 };
    while (static_cast<float>(2u << mip) < span)
        ++mip;
    const auto extents = depthPyramidExtents(depth);
    if (mip >= extents.size())
        return std::nullopt;

    const auto texel = [&](float pixel, std::uint32_t extent) { return std::min(static_cast<std::uint32_t>(pixel) >> (mip + 1), extent - 1); };
    const auto extent = extents[mip];
    return PyramidTexels{
        .mip = mip,
        .first = { texel(pixelMin.x, extent.x), texel(pixelMin.y, extent.y) },
        .last = { texel(pixelMax.x, extent.x), texel(pixelMax.y, extent.y) },
    };
}
}

// Instance update ------------------------------------------------------------------------------------

InstanceUpdatePass::InstanceUpdatePass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene) :
    m_scene{ scene },
    m_static{
        .buffer = declarations.addBuffer(names::staticInstances, render_graph::access::hostWrite,
            { .size = sizeof(InstanceData) * initialStaticCapacity, .perFrame = true }),
        .capacity = initialStaticCapacity,
    },
    m_dynamic{
        .buffer = declarations.addBuffer(names::dynamicInstances, render_graph::access::hostWrite,
            { .size = sizeof(InstanceData) * initialDynamicCapacity, .perFrame = true }),
        .capacity = initialDynamicCapacity,
    },
    m_drawBatchData{ declarations.addBuffer(names::drawBatches, render_graph::access::hostWrite,
        { .size = sizeof(DrawBatchData) * InstanceStore::maxDrawBatches, .perFrame = true }) }
{
}

auto InstanceUpdatePass::name() const -> std::string_view
{
    return "Instance Update";
}

auto InstanceUpdatePass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    m_static.pending.assign(pool.framesInFlight(), DirtyRange::all());
    m_dynamic.pending.assign(pool.framesInFlight(), DirtyRange::all());
    return {};
}

auto InstanceUpdatePass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const auto& store = m_scene.current().instances;
    if (auto grown = grow(pool, m_static, static_cast<std::uint32_t>(store.staticInstances().size())); !grown)
        return grown;
    return grow(pool, m_dynamic, static_cast<std::uint32_t>(store.dynamicInstances().size()));
}

auto InstanceUpdatePass::grow(render_graph::ResourcePool& pool, InstanceBuffer& buffer, std::uint32_t count)
    -> std::expected<void, render_graph::Error>
{
    auto grown = detail::growBuffer(pool, buffer.buffer, buffer.capacity, count, sizeof(InstanceData));
    if (!grown)
        return std::unexpected{ std::move(grown.error()) };
    // A new buffer starts empty in every copy.
    if (*grown)
        std::ranges::fill(buffer.pending, DirtyRange::all());
    return {};
}

// Writes the positions of frame 'frameIndex's copy that changed since it was last written. prepare grew the
// buffer to hold every instance.
auto InstanceUpdatePass::write(render_graph::ResourcePool& pool, InstanceBuffer& buffer, const InstanceStore& store,
    std::span<const Instance> instances, std::span<const InstanceId> ids, std::span<const detail::GpuTransform> transforms, DirtyRange dirty,
    std::uint32_t frameIndex) -> void
{
    for (auto& pending : buffer.pending)
        pending = pending.merged(dirty);

    buffer.written = static_cast<std::uint32_t>(instances.size());
    assert(buffer.written <= buffer.capacity && "The instance buffer was not grown in prepare");
    const auto range = buffer.pending[frameIndex].clipped(buffer.written);
    buffer.pending[frameIndex] = {};
    if (range.empty())
        return;

    std::vector<InstanceData> data;
    data.reserve(range.size());
    for (auto position = range.begin; position < range.end; ++position)
    {
        const auto& instance = instances[position];
        assert(instance.material && "The GPU-driven path draws only instances with a mesh and a material");
        const auto id = ids[position];
        data.push_back(makeInstance(instance, transforms[position], store.meshAddress(id, frameIndex), store.parameterAddress(*instance.material, frameIndex),
            store.skinning(id, frameIndex).has_value()));
    }
    pool.write(buffer.buffer, std::as_bytes(std::span{ data }), sizeof(InstanceData) * range.begin);
}

auto InstanceUpdatePass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& store = m_scene.current().instances;
    write(pool, m_static, store, store.staticInstances(), store.staticIds(), store.staticTransforms(), store.staticDirty(), frameInfo.frameIndex);
    write(pool, m_dynamic, store, store.dynamicInstances(), store.dynamicIds(), store.dynamicTransforms(), store.dynamicDirty(), frameInfo.frameIndex);

    std::vector<DrawBatchData> batches;
    batches.reserve(store.batches().size());
    for (const auto& batch : store.batches())
    {
        // The G-buffer and depth techniques draw the same batches, so one flag serves main and shadow views.
        batches.push_back({ .offset = batch.firstInstance, .count = batch.instanceCount, .drawsGeometry = drawsInGBuffer(batch) ? 1u : 0u });
    }
    pool.write(m_drawBatchData, std::as_bytes(std::span{ batches }));
}

// Culling --------------------------------------------------------------------------------------------

CullingPass::CullingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
    std::uint32_t view, OcclusionPhase phase, Settings* settings) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ view },
    m_phase{ phase },
    m_settings{ settings },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_staticInstances{ declarations.addReference(names::staticInstances, render_graph::access::shaderRead) },
    m_dynamicInstances{ declarations.addReference(names::dynamicInstances, render_graph::access::shaderRead) },
    m_drawBatchData{ declarations.addReference(names::drawBatches, render_graph::access::shaderRead) },
    m_visibility{ declareBuffer(declarations, phase, names::visibleInstances, render_graph::access::storageWriteCompute, { .size = sizeof(std::uint32_t) * initialCapacity }) },
    m_commands{ declareBuffer(declarations, phase, names::indirectDrawCommands, render_graph::access::storageWriteCompute, { .size = indirectCommandSize * initialCapacity }) },
    m_cullCounts{ declareBuffer(declarations, phase, names::cullCounts, render_graph::access::storageWriteCompute, { .size = sizeof(CullCountsData), .perFrame = true }) },
    // Declared after the GPU access, by the pass that counts: the graph makes the buffer visible to the host at the end
    // of the frame.
    m_cullCountsReadback{ phase != OcclusionPhase::First ? declarations.addReference(names::cullCounts, render_graph::access::hostRead) : render_graph::ResourceId{} },
    // Phase 1 fills it with zeros (a transfer) when it holds garbage, then reads it; phase 2 reads and writes it.
    m_visibleLastFrame{ phase == OcclusionPhase::First    ? declarations.addBuffer(names::visibleLastFrame, render_graph::access::transferDst, { .size = sizeof(std::uint32_t) * initialCapacity })
                        : phase == OcclusionPhase::Second ? declarations.addReference(names::visibleLastFrame, render_graph::access::storageWriteCompute)
                                                          : render_graph::ResourceId{} },
    m_pyramid{ phase == OcclusionPhase::Second ? declarations.addReference(names::depthPyramid, render_graph::access::sampledCompute) : render_graph::ResourceId{} },
    m_visibilityCapacity{ initialCapacity },
    m_commandCapacity{ initialCapacity },
    m_visibleLastFrameCapacity{ initialCapacity }
{
}

auto CullingPass::name() const -> std::string_view
{
    return phaseName(m_phase, "Culling", "Culling Phase 1", "Culling Phase 2");
}

auto CullingPass::settings() -> std::optional<render_graph::PassSettings>
{
    if (!m_settings)
        return std::nullopt;
    const auto* type = passSettingsTypes().find<Settings>();
    assert(type && "CullingPass::Settings is registered in passSettingsTypes");
    return render_graph::PassSettings{ .type = *type, .object = m_settings };
}

auto CullingPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "Culling", "gpu_driven/culling.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    auto clear = m_pipelines.compute(pool.device(), "CullCountsClear", "gpu_driven/cull_counts_clear.slang.spv");
    if (!clear)
        return std::unexpected{ clear.error() };
    m_clearPipeline = *clear;
    m_hadCamera.assign(pool.framesInFlight(), false);
    m_counts.reset();
    m_fillVisibleLastFrame = true;
    return {};
}

auto CullingPass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    // The phase-2 pass uses the buffers its view's phase-1 pass grows.
    if (!createsBuffers(m_phase))
        return {};
    // Culling writes each instance at its batch's offset plus its slot, so both buffers need an entry per instance in
    // the store; "VisibleLastFrame" one per instance ID.
    const auto registered = m_scene.current().instances.instanceCount();
    if (auto grown = detail::growBuffer(pool, m_visibility, m_visibilityCapacity, registered, sizeof(std::uint32_t)); !grown)
        return std::unexpected{ std::move(grown.error()) };
    if (auto grown = detail::growBuffer(pool, m_commands, m_commandCapacity, registered, indirectCommandSize); !grown)
        return std::unexpected{ std::move(grown.error()) };
    if (m_phase == OcclusionPhase::First)
    {
        auto grown = detail::growBuffer(pool, m_visibleLastFrame, m_visibleLastFrameCapacity, registered, sizeof(std::uint32_t));
        if (!grown)
            return std::unexpected{ std::move(grown.error()) };
        // A grown buffer does not keep its contents.
        m_fillVisibleLastFrame = m_fillVisibleLastFrame || *grown;
    }
    return {};
}

auto CullingPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto camera = m_scene.current().camera(m_view);
    const auto& cmd = frameInfo.cmd;
    const auto counts = pool.bufferAddress(m_cullCounts);
    m_counts.reset();
    if (m_phase != OcclusionPhase::First)
    {
        // The counts of the frame that last ran in this slot, which the renderer has waited for, before this frame's
        // commands zero them.
        const auto slot = frameInfo.frameIndex;
        if (m_hadCamera[slot])
        {
            CullCountsData read{};
            std::memcpy(&read, pool.read(m_cullCountsReadback).data(), sizeof(read));
            m_counts = DrawCounts{ .drawn = read.drawn, .culled = read.culled, .occluded = read.occluded };
        }
        m_hadCamera[slot] = camera.has_value();
    }
    if (createsBuffers(m_phase))
    {
        // Zeroed every frame, also when nothing is culled: an empty store then reads back as nothing drawn.
        cmd.bindPipeline(*m_clearPipeline);
        cmd.pushConstants(CullCountsClearConstants{ .counts = counts });
        cmd.dispatch(1);
    }

    // The InstanceUpdatePass's prepare grew the instance buffers to the store, so they hold all its instances.
    const auto& store = m_scene.current().instances;
    const auto instanceCount = store.instanceCount();
    if (instanceCount == 0 || !camera)
        return;

    if (m_phase == OcclusionPhase::First)
    {
        // Zeros make phase 1 draw nothing and phase 2 test everything: for a buffer that holds garbage, and on a cut,
        // after which last frame's visibility says nothing about this one.
        if (m_fillVisibleLastFrame || camera->cut)
        {
            cmd.fillBuffer(pool.buffer(m_visibleLastFrame), 0, 0, pool.bufferSize(m_visibleLastFrame));
            m_fillVisibleLastFrame = false;
        }
        // The graph synchronized the buffer for the transfer it is declared with; culling reads it.
        cmd.memoryBarrier(rhi::ResourceState::copyDst, computeRead);
    }
    // The graph synchronized the counts for compute storage before the pass; culling adds to what the clear wrote.
    if (createsBuffers(m_phase))
        cmd.memoryBarrier(computeStorage, computeStorage);

    const bool second = m_phase == OcclusionPhase::Second;
    cmd.bindPipeline(*m_pipeline);
    cmd.pushConstants(CullingConstants{
        .camera = pool.bufferAddress(m_cameraData),
        .staticInstances = pool.bufferAddress(m_staticInstances),
        .dynamicInstances = pool.bufferAddress(m_dynamicInstances),
        .drawBatches = pool.bufferAddress(m_drawBatchData),
        .visibility = pool.bufferAddress(m_visibility),
        .commands = pool.bufferAddress(m_commands),
        .counts = counts,
        .visibleLastFrame = m_phase != OcclusionPhase::None ? pool.bufferAddress(m_visibleLastFrame) : rhi::DeviceAddress{ 0 },
        .staticCount = store.staticInstanceCount(),
        .dynamicCount = store.dynamicInstanceCount(),
        .phase = m_phase,
        .occlusion = second && occlusion() ? 1u : 0u,
        .pyramid = second ? sampledDescriptor(pool, m_pyramid) : rhi::SampledImageDescriptor{},
        // "Depth" follows the scope, which the pyramid reduces.
        .depthSize = math::Uint2{ frameInfo.extent.x, frameInfo.extent.y },
    });
    cmd.dispatch(groupCount(instanceCount, cullingGroupSize));
}

// Draw compaction ------------------------------------------------------------------------------------

DrawCompactionPass::DrawCompactionPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, std::uint32_t view, OcclusionPhase phase) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ view },
    m_phase{ phase },
    m_drawBatchData{ declarations.addReference(names::drawBatches, render_graph::access::shaderRead) },
    m_visibility{ declarations.addReference(names::visibleInstances, render_graph::access::storageWriteCompute) },
    m_commands{ declarations.addReference(names::indirectDrawCommands, render_graph::access::storageWriteCompute) },
    m_counts{ declareBuffer(declarations, phase, names::indirectDrawCounts, render_graph::access::storageWriteCompute,
        { .size = sizeof(std::uint32_t) * InstanceStore::maxDrawBatches }) }
{
}

auto DrawCompactionPass::name() const -> std::string_view
{
    return phaseName(m_phase, "Draw Compaction", "Draw Compaction Phase 1", "Draw Compaction Phase 2");
}

auto DrawCompactionPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "DrawCompaction", "gpu_driven/compaction.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto DrawCompactionPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // The geometry pass draws nothing in the cases culling skips, so their counts need no writing.
    const auto& store = m_scene.current().instances;
    if (store.instanceCount() == 0 || !m_scene.current().camera(m_view))
        return;

    // A workgroup per batch id, freed ones too: each writes its batch's count, 0 for a freed one.
    const auto& cmd = frameInfo.cmd;
    cmd.bindPipeline(*m_pipeline);
    cmd.pushConstants(CompactionConstants{
        .drawBatches = pool.bufferAddress(m_drawBatchData),
        .visibility = pool.bufferAddress(m_visibility),
        .commands = pool.bufferAddress(m_commands),
        .counts = pool.bufferAddress(m_counts),
    });
    cmd.dispatch(static_cast<std::uint32_t>(store.batches().size()));
}

// GPU-driven geometry --------------------------------------------------------------------------------

namespace
{
// The G-buffer a GPU-driven geometry pass draws into: its own, or with phase 2 the one phase 1 created.
auto gpuDrivenGBuffer(render_graph::ResourceDeclarations& declarations, Technique technique, OcclusionPhase phase) -> std::vector<render_graph::ResourceId>
{
    if (technique != Technique::GBuffer)
        return {};
    if (phase == OcclusionPhase::Second)
        return std::ranges::to<std::vector>(GeometryPass::referenceGBuffer(declarations));
    return std::ranges::to<std::vector>(GeometryPass::declareGBuffer(declarations));
}
}

GpuDrivenGeometryPass::GpuDrivenGeometryPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, Technique technique, std::uint32_t view, std::optional<DepthTile> tile, OcclusionPhase phase,
    const CullingPass::Settings* occlusion) :
    m_scene{ scene },
    m_pipelineLibrary{ pipelines },
    m_technique{ technique },
    m_view{ view },
    m_phase{ phase },
    m_occlusion{ occlusion },
    m_gBuffer{ gpuDrivenGBuffer(declarations, technique, phase) },
    m_tile{ std::move(tile) },
    m_depth{ phase == OcclusionPhase::Second ? declarations.addReference(names::depth, render_graph::access::depthAttachment)
                                             : GeometryPass::declareDepth(declarations, m_tile) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_staticInstances{ declarations.addReference(names::staticInstances, render_graph::access::shaderRead) },
    m_dynamicInstances{ declarations.addReference(names::dynamicInstances, render_graph::access::shaderRead) },
    m_visibility{ declarations.addReference(names::visibleInstances, render_graph::access::shaderRead) },
    m_commands{ declarations.addReference(names::indirectDrawCommands, render_graph::access::indirectRead) },
    m_counts{ declarations.addReference(names::indirectDrawCounts, render_graph::access::indirectRead) },
    m_pyramid{ phase == OcclusionPhase::Second ? declarations.addReference(names::depthPyramid, render_graph::access::sampledTask) : render_graph::ResourceId{} },
    m_pipelines{ [this](const PipelineKey& key) { return findPipeline(key); } }
{
    assert((phase == OcclusionPhase::None || (technique == Technique::GBuffer && !m_tile)) &&
           "Only a main view's G-buffer pass culls in two phases");
}

auto GpuDrivenGeometryPass::name() const -> std::string_view
{
    if (m_technique == Technique::Depth)
        return "GPU Driven Depth";
    return phaseName(m_phase, "GPU Driven Geometry", "GPU Driven Geometry Phase 1", "GPU Driven Geometry Phase 2");
}

auto GpuDrivenGeometryPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    if (!pool.device().capabilities().meshShaders)
        return render_graph::makeError(render_graph::ErrorCode::Unsupported, "The GPU-driven path needs mesh shaders, which this device lacks");

    m_device = &pool.device();
    m_colorAttachments.clear();
    for (const auto texture : m_gBuffer)
        m_colorAttachments.push_back({ .format = pool.format(texture) });
    m_depthAttachment = pool.format(m_depth);
    return {};
}

auto GpuDrivenGeometryPass::prepare(render_graph::ResourcePool& /*pool*/) -> std::expected<void, render_graph::Error>
{
    for (const auto& batch : m_scene.current().instances.batches())
    {
        if (!drawsInGBuffer(batch))
            continue;
        if (auto prepared = m_pipelines.prepare(gpuKey(m_technique, batch.variant)); !prepared)
            return prepared;
    }
    return {};
}

auto GpuDrivenGeometryPass::findPipeline(const PipelineKey& key) const -> std::expected<const rhi::Pipeline*, render_graph::Error>
{
    const auto state = pipelineState(key);
    auto attachments = m_colorAttachments;
    for (auto& attachment : attachments)
        attachment.blend = state.blend;

    // The task shader is a separate module: sharing one, the mesh stage would also declare the
    // task stage's DrawIndex, which a mesh shader with a task stage must not.
    const auto geometry = techniqueShader(shaderFile, key.variant);
    std::vector stages{
        ShaderEntry{ rhi::ShaderStage::Task, "gpu_driven/task.slang.spv", "taskMain" },
        ShaderEntry{ rhi::ShaderStage::Mesh, geometry, "meshMain" },
    };
    if (const auto fragment = fragmentEntry(key.technique, key.variant))
        stages.push_back(ShaderEntry{ rhi::ShaderStage::Fragment, geometry, *fragment });
    return m_pipelineLibrary.graphics(*m_device,
        rhi::Pipeline::GraphicsDesc{
            .name = key.technique == Technique::Depth ? "GpuDrivenDepth" : "GpuDrivenGeometry",
            .colorAttachments = attachments,
            .depthAttachment = m_depthAttachment,
            .cullMode = state.cullMode,
            .frontFace = state.frontFace,
        },
        stages);
}

auto GpuDrivenGeometryPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // Phase 2 draws on top of phase 1's targets; without a camera there is nothing to add.
    const bool second = m_phase == OcclusionPhase::Second;
    const bool hasCamera = m_scene.current().camera(m_view).has_value();
    if (second && !hasCamera)
        return;
    // A cascade past the light's count: its layer of the shadow map doesn't exist, and the view has no camera.
    if (!GeometryPass::hasDepthLayer(pool, m_tile, m_depth))
        return;

    std::vector<rhi::Attachment> colorAttachments;
    for (const auto texture : m_gBuffer)
    {
        const auto view = pool.texture(texture).view;
        colorAttachments.push_back(second ? rhi::Attachment::colorLoad(view) : rhi::Attachment::color(view, rhi::ClearColor{}));
    }
    const auto depthView = pool.attachmentView(m_depth);
    // No factory makes a loaded depth attachment that is written.
    const auto depthAttachment = second ? rhi::Attachment{
        .imageView = depthView,
        .loadOp = rhi::AttachmentLoadOp::Load,
        .storeOp = rhi::AttachmentStoreOp::Store,
        .state = rhi::ResourceState::depthWrite,
    }
                                        : rhi::Attachment::depth(depthView, rhi::ClearDepthStencil{ 1.0f, 0 });

    const auto& cmd = frameInfo.cmd;
    const auto area = GeometryPass::depthArea(m_tile, pool.extent(m_depth));
    cmd.beginRendering({
        .colorAttachments = colorAttachments,
        .depthAttachment = depthAttachment,
        .area = area,
    });
    cmd.setViewport(area);
    cmd.setScissor(area);
    // Without a camera (a shadow view without a directional light, or past its cascade count) the targets stay
    // cleared.
    if (!hasCamera)
    {
        cmd.endRendering();
        return;
    }

    // Phase 2 culls the meshlets of what it draws against the depth pyramid too, while occlusion is on.
    const bool occlusion = second && (!m_occlusion || m_occlusion->occlusion);
    const auto occlusionFlags = occlusion ? GeometryFlags::Occlusion : GeometryFlags::None;
    const auto pyramid = second ? sampledDescriptor(pool, m_pyramid) : rhi::SampledImageDescriptor{};
    const auto depthExtent = pool.extent(m_depth);

    const auto& commands = pool.buffer(m_commands);
    const auto& counts = pool.buffer(m_counts);
    // Culling's prepare grew the command buffer to every batch's maximum draw count.
    const auto& store = m_scene.current().instances;
    assert(store.instanceCount() <= pool.bufferSize(m_commands) / indirectCommandSize &&
           "The indirect command buffer was not grown in prepare");
    const rhi::Pipeline* bound{ nullptr };
    for (const auto& batch : store.batches())
    {
        // The G-buffer holds opaque surfaces only, as on the CPU path (StaticMeshRenderSystem). A batch that was
        // not prepared has no pipeline and is skipped.
        if (!drawsInGBuffer(batch))
            continue;
        const auto key = gpuKey(m_technique, batch.variant);
        const auto* found = m_pipelines.find(key);
        if (!found)
            continue;
        const auto* pipeline = *found;
        if (pipeline != bound)
        {
            cmd.bindPipeline(*pipeline);
            bound = pipeline;
        }
        cmd.pushConstants(GpuDrivenGeometryConstants{
            .camera = pool.bufferAddress(m_cameraData),
            .staticInstances = pool.bufferAddress(m_staticInstances),
            .dynamicInstances = pool.bufferAddress(m_dynamicInstances),
            .visibility = pool.bufferAddress(m_visibility),
            .batchFirst = batch.firstInstance,
            .batchSize = batch.instanceCount,
            .staticCount = store.staticInstanceCount(),
            .dynamicCount = store.dynamicInstanceCount(),
            .flags = geometryFlags(pipelineState(key)) | occlusionFlags,
            .pyramid = pyramid,
            .depthSize = math::Uint2{ depthExtent.x, depthExtent.y },
        });
        cmd.drawMeshTasksIndirectCount(commands, indirectCommandSize * batch.firstInstance, counts,
            sizeof(std::uint32_t) * batch.id, batch.instanceCount);
    }
    cmd.endRendering();
}

// Depth pyramid --------------------------------------------------------------------------------------

DepthPyramidPass::DepthPyramidPass(render_graph::ResourceDeclarations& declarations, PipelineLibrary& pipelines) :
    m_pipelines{ pipelines },
    // Fetched texel by texel (Texture2D::Load): a depth format has no storage view.
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledCompute) },
    m_pyramid{ declarations.addTexture(names::depthPyramid, render_graph::access::storageWriteCompute,
        {
            .format = rhi::Format::R32_SFLOAT,
            .outputScale = 0.5f,
            .mipLevels = rhi::Image::fullMipChain,
            .usage = rhi::ImageUsage::Sampled, // Each mip is read back for the next
            .lifetime = render_graph::Lifetime::Frame,
        }) }
{
}

auto DepthPyramidPass::name() const -> std::string_view
{
    return "Depth Pyramid";
}

auto DepthPyramidPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "DepthPyramid", "gpu_driven/depth_pyramid.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto DepthPyramidPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& device = pool.device();
    const auto view = [&](std::uint32_t mip) { return pool.mipView(m_pyramid, mip); };
    const auto sampled = [&](rhi::ImageViewHandle handle) { return *device.get(handle).sampledDescriptor(); };

    const auto extents = detail::depthPyramidExtents(pool.extent(m_depth));
    // The image may have fewer mips than declared (the chain clamps to its extent).
    const auto mipCount = device.get(pool.texture(m_pyramid).image).mipLevels();
    assert(extents.front() == pool.extent(m_pyramid) && mipCount <= extents.size() &&
           "DepthPyramid's mips are the extents depthPyramidExtents gives for Depth");

    // The graph left every mip in computeStorage. Each mip is read (sampled) once the next one is written from it.
    const auto& cmd = frameInfo.cmd;
    cmd.bindPipeline(*m_pipeline);
    for (std::uint32_t mip = 0; mip < mipCount; ++mip)
    {
        if (mip > 0)
            cmd.transitionImageLayout(view(mip - 1), computeStorage, computeRead);
        cmd.pushConstants(DepthPyramidConstants{
            .output = *device.get(view(mip)).storageDescriptor(),
            .input = mip == 0 ? sampled(pool.texture(m_depth).view) : sampled(view(mip - 1)),
        });
        cmd.dispatch(groupCount(extents[mip].x, computeGroupSize), groupCount(extents[mip].y, computeGroupSize));
    }

    // Every mip into computeRead, then the whole image back to the computeStorage the graph expects after a
    // StorageWrite, so its barrier to the next access covers every mip.
    cmd.transitionImageLayout(view(mipCount - 1), computeStorage, computeRead);
    cmd.transitionImageLayout(pool.texture(m_pyramid).image, computeRead, computeStorage);
}
}
