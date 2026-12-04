module aegis.render_passes;
import std;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
// Spot shadow atlas ----------------------------------------------------------------------------------

auto addSpotShadowAtlasPass(render_graph::GraphBuilder& graph) -> void
{
    graph.addPass("Spot Shadow Atlas", [](render_graph::ResourceDeclarations& declarations) {
        const auto atlas = declarations.addTexture(names::spotShadowAtlas, render_graph::Usage::DepthAttachment,
            { .format = GeometryPass::depthFormat, .extent = spotShadowAtlasExtent });
        return [atlas](render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) {
            // Each spot shadow view clears its own tile too; this clears the tiles no view draws, and gives the atlas
            // its first layout.
            frameInfo.cmd.beginRendering({
                .depthAttachment = rhi::Attachment::depth(pool.texture(atlas).view, rhi::ClearDepthStencil{ 1.0f, 0 }),
            });
            frameInfo.cmd.endRendering();
        };
    });
}

// Geometry -------------------------------------------------------------------------------------------

GeometryPass::GeometryPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
    Technique technique, std::uint32_t view, std::optional<DepthTile> tile) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_technique{ technique },
    m_view{ view },
    m_tile{ std::move(tile) }
{
    if (technique == Technique::GBuffer)
    {
        m_gBuffer = std::ranges::to<std::vector>(declareGBuffer(declarations));
        m_previousModels = declarations.addBuffer(names::previousModels, render_graph::Usage::HostWrite,
            { .size = sizeof(math::Float3x4) * initialPreviousModelCapacity, .perFrame = true });
    }
    m_depth = declareDepth(declarations, m_tile);
    m_cameraData = declarations.addReference(names::cameraData, render_graph::Usage::ShaderRead);
}

auto GeometryPass::declareGBuffer(render_graph::ResourceDeclarations& declarations) -> std::array<render_graph::ResourceId, gBufferFormats.size()>
{
    return {
        declarations.addTexture(names::position, render_graph::Usage::ColorAttachment, { .format = gBufferFormats[0] }),
        declarations.addTexture(names::normal, render_graph::Usage::ColorAttachment, { .format = gBufferFormats[1] }),
        declarations.addTexture(names::albedo, render_graph::Usage::ColorAttachment, { .format = gBufferFormats[2] }),
        declarations.addTexture(names::arm, render_graph::Usage::ColorAttachment, { .format = gBufferFormats[3] }),
        declarations.addTexture(names::emissive, render_graph::Usage::ColorAttachment, { .format = gBufferFormats[4] }),
        declarations.addTexture(names::motionVectors, render_graph::Usage::ColorAttachment, { .format = gBufferFormats[5] }),
    };
}

auto GeometryPass::declareDepth(render_graph::ResourceDeclarations& declarations, const std::optional<DepthTile>& tile) -> render_graph::ResourceId
{
    if (tile)
        return declarations.addReference(tile->texture, render_graph::Usage::DepthAttachment);
    return declarations.addTexture(names::depth, render_graph::Usage::DepthAttachment, { .format = depthFormat });
}

auto GeometryPass::depthArea(const std::optional<DepthTile>& tile, rhi::Extent2D extent) -> rhi::Rect2D
{
    return tile ? tile->rect : rhi::Rect2D{ .extent = extent };
}

auto GeometryPass::name() const -> std::string_view
{
    return m_technique == Technique::Depth ? "Depth" : "Geometry";
}

auto GeometryPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    std::vector<rhi::Pipeline::ColorAttachment> attachments;
    for (const auto texture : m_gBuffer)
        attachments.push_back({ .format = pool.format(texture) });

    for (const auto& system : m_renderSystems)
    {
        if (auto created = system->createResources(m_pipelines, pool.device(), { attachments, pool.format(m_depth) }); !created)
            return created;
    }
    return {};
}

auto GeometryPass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    if (m_previousModels)
    {
        const auto count = m_scene.current().instances.instanceCount();
        if (auto grown = detail::growBuffer(pool, *m_previousModels, m_previousModelCapacity, count, sizeof(math::Float3x4)); !grown)
            return std::unexpected{ std::move(grown.error()) };
    }
    for (const auto& system : m_renderSystems)
    {
        if (auto prepared = system->prepare(m_scene.current()); !prepared)
            return prepared;
    }
    return {};
}

auto GeometryPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    std::vector<rhi::Attachment> colorAttachments;
    for (const auto texture : m_gBuffer)
        colorAttachments.push_back(rhi::Attachment::color(pool.texture(texture).view, rhi::ClearColor{}));

    const auto& cmd = frameInfo.cmd;
    const auto area = depthArea(m_tile, pool.extent(m_depth));
    cmd.beginRendering({
        .colorAttachments = colorAttachments,
        .depthAttachment = rhi::Attachment::depth(pool.texture(m_depth).view, rhi::ClearDepthStencil{ 1.0f, 0 }),
        .area = area,
    });
    cmd.setViewport(area);
    cmd.setScissor(area);
    // Without a camera (a shadow view without a directional light, or past its cascade count) the targets stay
    // cleared.
    const auto camera = m_scene.current().camera(m_view);
    m_hadCamera = camera.has_value();
    if (!camera)
    {
        cmd.endRendering();
        return;
    }

    rhi::DeviceAddress previousModels{ 0 };
    if (m_previousModels)
    {
        // This frame's copy, which no frame in flight reads; prepare grew it to the store.
        const auto& instances = m_scene.current().instances;
        m_previousModelRows.clear();
        for (const auto set : { instances.staticInstances(), instances.dynamicInstances() })
        {
            for (const auto& instance : set)
                m_previousModelRows.push_back(instance.previousModel);
        }
        if (!m_previousModelRows.empty())
            pool.write(*m_previousModels, std::as_bytes(std::span{ m_previousModelRows }));
        previousModels = pool.bufferAddress(*m_previousModels);
    }

    const RenderContext context{
        .cmd = cmd,
        .frameScene = m_scene.current(),
        .frameIndex = frameInfo.frameIndex,
        .camera = pool.bufferAddress(m_cameraData),
        .previousModels = previousModels,
        .frustum = render_graph::Frustum::extractFrom(camera->projection * camera->view),
    };
    for (const auto& system : m_renderSystems)
        system->render(context);

    cmd.endRendering();
}
}
