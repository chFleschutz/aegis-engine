module aegis.render_passes;
import std;
import aegis.core;
import aegis.assets;
import aegis.rhi;
import aegis.math;

namespace aegis::render_passes
{
namespace
{
auto cpuKey(Technique technique, const assets::MaterialVariant& variant, bool mirrored) -> PipelineKey
{
    // A mirrored model matrix reverses the winding of every triangle, so its front faces are clockwise.
    return {
        .technique = technique,
        .variant = variant,
        .path = GeometryPath::CpuDriven,
        .frontFace = mirrored ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise,
    };
}
}

StaticMeshRenderSystem::StaticMeshRenderSystem(Technique technique, assets::MaterialType type) :
    m_technique{ technique },
    m_type{ type },
    m_pipelines{ [this](const PipelineKey& key) { return findPipeline(key); } }
{
}

auto StaticMeshRenderSystem::createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
    -> std::expected<void, render_graph::Error>
{
    m_pipelineLibrary = &pipelines;
    m_device = &device;
    m_colorAttachments.assign(targets.colorAttachments.begin(), targets.colorAttachments.end());
    m_depthAttachment = targets.depthAttachment;
    return {};
}

auto StaticMeshRenderSystem::prepare(const FrameScene& frameScene) -> std::expected<void, render_graph::Error>
{
    for (const auto& batch : frameScene.instances.batches())
    {
        if (!drawsBatch(m_technique, batch, m_type))
            continue;
        for (const bool mirrored : { false, true })
        {
            if (auto prepared = m_pipelines.prepare(cpuKey(m_technique, batch.variant, mirrored)); !prepared)
                return std::unexpected{ std::move(prepared.error()) };
        }
    }
    return {};
}

auto StaticMeshRenderSystem::render(const RenderContext& context) -> void
{
    // The forward technique shades with the view's lights: without a camera or a lighting block it draws nothing.
    if (m_technique == Technique::Forward && (!context.viewCamera || context.lighting == 0))
    {
        m_counts = {};
        return;
    }

    const auto& instances = context.frameScene.instances;

    // Per draw batch, its pipelines (normal, mirrored); null for a batch this system skips, that was not prepared or
    // whose pipeline is still in creation.
    const auto find = [&](const assets::MaterialVariant& variant, bool mirrored) -> const rhi::Pipeline* {
        const auto* found = m_pipelines.find(cpuKey(m_technique, variant, mirrored));
        return found ? *found : nullptr;
    };
    std::vector<std::array<const rhi::Pipeline*, 2>> batchPipelines;
    batchPipelines.reserve(instances.batches().size());
    for (const auto& batch : instances.batches())
    {
        if (!drawsBatch(m_technique, batch, m_type))
            batchPipelines.push_back({ nullptr, nullptr });
        else
            batchPipelines.push_back({ find(batch.variant, false), find(batch.variant, true) });
    }

    // 'index' counts the static instances, then the dynamic ones, as "PreviousModels" holds them.
    const auto staticCount = instances.staticInstanceCount();
    const auto count = instances.instanceCount();
    const auto instanceAt = [&](std::uint32_t index) -> const Instance& {
        return index < staticCount ? instances.staticInstances()[index] : instances.dynamicInstances()[index - staticCount];
    };
    const auto transformAt = [&](std::uint32_t index) -> const detail::GpuTransform& {
        return index < staticCount ? instances.staticTransforms()[index] : instances.dynamicTransforms()[index - staticCount];
    };
    const auto idAt = [&](std::uint32_t index) -> InstanceId {
        return index < staticCount ? instances.staticIds()[index] : instances.dynamicIds()[index - staticCount];
    };
    const auto boundsAt = [&](std::uint32_t index) -> const assets::BoundingSphere& {
        return index < staticCount ? instances.staticBounds()[index] : instances.dynamicBounds()[index - staticCount];
    };
    // The pipeline the instance draws with; null if this system doesn't draw it.
    const auto pipelineOf = [&](std::uint32_t index) -> const rhi::Pipeline* {
        const auto& instance = instanceAt(index);
        if (!instance.mesh || !instance.material)
            return nullptr;
        const bool mirrored = core::hasFlag(transformAt(index).flags, InstanceFlags::Mirrored);
        return batchPipelines[instance.drawBatch][mirrored ? 1 : 0];
    };
    // Whether the system draws the instance and its bounding sphere is in the view, counting it culled if it is not.
    m_counts = {};
    const auto visible = [&](std::uint32_t index) -> bool {
        if (!pipelineOf(index))
            return false;
        const auto& bounds = boundsAt(index);
        if (context.frustum && !context.frustum->intersects(bounds.center, bounds.radius))
        {
            ++m_counts.culled;
            return false;
        }
        return true;
    };

    const auto& cmd = context.cmd;
    const rhi::Pipeline* bound{ nullptr };
    const auto draw = [&](std::uint32_t index) {
        const auto& instance = instanceAt(index);
        const auto& gpuTransform = transformAt(index);
        const auto* pipeline = pipelineOf(index);
        ++m_counts.drawn;
        if (pipeline != bound)
        {
            cmd.bindPipeline(*pipeline);
            bound = pipeline;
        }
        const StaticMeshConstants constants{
            .model = gpuTransform.model,
            .normalRow0 = gpuTransform.normalRow0,
            .normalRow1 = gpuTransform.normalRow1,
            .normalRow2 = gpuTransform.normalRow2,
            // A skinned instance's mesh block carries last frame's vertices, for its motion vectors.
            .flags = instances.skinning(idAt(index), context.frameIndex) ? gpuTransform.flags | InstanceFlags::Skinned : gpuTransform.flags,
            .camera = context.camera,
            .mesh = instances.meshAddress(idAt(index), context.frameIndex),
            .material = instances.parameterAddress(*instance.material, context.frameIndex),
            .previousModel = context.previousModels != 0 ? context.previousModels + sizeof(math::Float3x4) * index : 0,
            .tint = instance.tint,
        };
        if (m_technique == Technique::Forward)
        {
            cmd.pushConstants(ForwardConstants{
                .model = constants.model,
                .normalRow0 = constants.normalRow0,
                .normalRow1 = constants.normalRow1,
                .normalRow2 = constants.normalRow2,
                .flags = forwardFlags(constants.flags, instances.batches()[instance.drawBatch].variant.alphaMode),
                .camera = constants.camera,
                .mesh = constants.mesh,
                .material = constants.material,
                .lighting = context.lighting,
                .tint = constants.tint,
            });
        }
        else
        {
            cmd.pushConstants(constants);
        }

        cmd.bindIndexBuffer(m_device->get(instance.mesh->indexBuffer()));
        cmd.drawIndexed(instance.mesh->indexCount());
    };
    if (m_technique != Technique::Forward)
    {
        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (visible(i))
                draw(i);
        }
        return;
    }

    // Blended draws compose only back to front: sort the ones this system draws by their bounding sphere's view depth.
    m_order.clear();
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (visible(i))
            m_order.push_back({ .depth = detail::viewDepth(context.view, boundsAt(i).center), .index = i });
    }
    detail::sortBackToFront(m_order);
    for (const auto& entry : m_order)
        draw(entry.index);
}

auto StaticMeshRenderSystem::findPipeline(const PipelineKey& key) const -> std::expected<std::optional<const rhi::Pipeline*>, render_graph::Error>
{
    const auto state = pipelineState(key);
    auto attachments = m_colorAttachments;
    for (auto& attachment : attachments)
        attachment.blend = state.blend;

    const auto shader = techniqueShader(key.technique == Technique::Forward ? forwardShaderFile : shaderFile, key.variant);
    std::vector stages{ ShaderEntry{ rhi::ShaderStage::Vertex, shader, "vertexMain" } };
    if (const auto fragment = fragmentEntry(key.technique, key.variant))
        stages.push_back(ShaderEntry{ rhi::ShaderStage::Fragment, shader, *fragment });

    const bool mirrored = key.frontFace == rhi::FrontFace::Clockwise;
    std::string_view name{ mirrored ? "StaticMeshesMirrored" : "StaticMeshes" };
    if (key.technique == Technique::Depth)
        name = mirrored ? "StaticMeshDepthMirrored" : "StaticMeshDepth";
    else if (key.technique == Technique::Forward)
        name = mirrored ? "StaticMeshForwardMirrored" : "StaticMeshForward";
    // On a job: the batches of a new variant draw from the frame its pipeline is done.
    return cacheEntry(m_pipelineLibrary->startGraphics(*m_device,
        rhi::Pipeline::GraphicsDesc{
            .name = name,
            .colorAttachments = attachments,
            .depthAttachment = m_depthAttachment,
            .depth = { .test = true, .write = state.depthWrite, .compareOp = nearerDepth },
            .cullMode = state.cullMode,
            .frontFace = state.frontFace,
        },
        stages));
}
}
