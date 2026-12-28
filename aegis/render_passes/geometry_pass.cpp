module aegis.render_passes;
import std;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
// Shadow atlas ---------------------------------------------------------------------------------------

auto addShadowAtlasPass(render_graph::GraphBuilder& graph) -> void
{
    graph.addPass("Shadow Atlas", [](render_graph::ResourceDeclarations& declarations) {
        const auto atlas = declarations.addTexture(names::shadowAtlas, render_graph::access::depthAttachment,
            { .format = GeometryPass::depthFormat, .extent = shadowAtlasExtent });
        return [atlas](render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) {
            // Each spot and point shadow view clears its own tile too; this clears the tiles no view draws, and gives the atlas
            // its first layout.
            frameInfo.cmd.beginRendering({
                .depthAttachment = rhi::Attachment::depth(pool.texture(atlas).view, rhi::ClearDepthStencil{ math::farDepth, 0 }),
            });
            frameInfo.cmd.endRendering();
        };
    });
}

// Directional shadow map ----------------------------------------------------------------------------

auto addDirectionalShadowMapPass(render_graph::GraphBuilder& graph) -> void
{
    graph.addPass("Directional Shadow Map", [](render_graph::ResourceDeclarations& declarations) {
        declarations.addTexture(names::directionalShadowMap, render_graph::access::depthAttachment,
            { .format = GeometryPass::depthFormat, .extent = shadowMapExtent, .arrayLayers = maxShadowCascades });
        // Each cascade clears its layer; this pass only creates the texture, which gives it its first layout.
        return [](render_graph::ResourcePool& /*pool*/, const render_graph::FrameInfo& /*frameInfo*/) {};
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
        m_previousModels = declarations.addBuffer(names::previousModels, render_graph::access::hostWrite,
            { .size = sizeof(math::Float3x4) * initialPreviousModelCapacity, .perFrame = true });
    }
    m_depth = declareDepth(declarations, m_tile);
    m_cameraData = declarations.addReference(names::cameraData, render_graph::access::shaderRead);
}

auto GeometryPass::declareGBuffer(render_graph::ResourceDeclarations& declarations) -> std::array<render_graph::ResourceId, gBufferFormats.size()>
{
    std::array<render_graph::ResourceId, gBufferFormats.size()> textures;
    for (std::size_t i = 0; i < textures.size(); ++i)
        textures[i] = declarations.addTexture(gBufferNames[i], render_graph::access::colorAttachment, { .format = gBufferFormats[i] });
    return textures;
}

auto GeometryPass::referenceGBuffer(render_graph::ResourceDeclarations& declarations) -> std::array<render_graph::ResourceId, gBufferFormats.size()>
{
    std::array<render_graph::ResourceId, gBufferFormats.size()> textures;
    for (std::size_t i = 0; i < textures.size(); ++i)
        textures[i] = declarations.addReference(gBufferNames[i], render_graph::access::colorAttachment);
    return textures;
}

auto GeometryPass::declareDepth(render_graph::ResourceDeclarations& declarations, const std::optional<DepthTile>& tile) -> render_graph::ResourceId
{
    if (tile)
    {
        const auto access = tile->layer ? render_graph::access::depthAttachment.onLayer(*tile->layer) : render_graph::access::depthAttachment;
        return declarations.addReference(tile->texture, access);
    }
    return declarations.addTexture(names::depth, render_graph::access::depthAttachment, { .format = depthFormat });
}

auto GeometryPass::depthArea(const std::optional<DepthTile>& tile, rhi::Extent2D extent) -> rhi::Rect2D
{
    return tile && tile->rect ? *tile->rect : rhi::Rect2D{ .extent = extent };
}

auto GeometryPass::hasDepthTile(const render_graph::ResourcePool& pool, const std::optional<DepthTile>& tile, render_graph::ResourceId depth) -> bool
{
    if (!tile)
        return true;
    if (tile->layer && *tile->layer >= pool.device().get(pool.texture(depth).image).arrayLayers())
        return false;
    if (!tile->rect)
        return true;
    const auto extent = pool.extent(depth);
    return tile->rect->x + tile->rect->extent.x <= extent.x && tile->rect->y + tile->rect->extent.y <= extent.y;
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

    return m_renderSystems.createResources(m_pipelines, pool.device(), { attachments, pool.format(m_depth) });
}

auto GeometryPass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    if (m_previousModels)
    {
        const auto count = m_scene.current().instances.instanceCount();
        if (auto grown = pool.reserveBuffer(*m_previousModels, count, sizeof(math::Float3x4)); !grown)
            return std::unexpected{ std::move(grown.error()) };
    }
    return m_renderSystems.prepare(m_scene.current());
}

auto GeometryPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // A cascade past the light's count, or a tile of a 1x1 atlas: its layer or tile doesn't exist, and the view has no
    // camera.
    if (!hasDepthTile(pool, m_tile, m_depth))
    {
        m_hadCamera = false;
        return;
    }

    std::vector<rhi::Attachment> colorAttachments;
    for (const auto texture : m_gBuffer)
        colorAttachments.push_back(rhi::Attachment::color(pool.texture(texture).view, rhi::ClearColor{}));

    const auto& cmd = frameInfo.cmd;
    const auto area = depthArea(m_tile, pool.extent(m_depth));
    cmd.beginRendering({
        .colorAttachments = colorAttachments,
        .depthAttachment = rhi::Attachment::depth(pool.attachmentView(m_depth), rhi::ClearDepthStencil{ math::farDepth, 0 }),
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
        .viewCamera = camera,
        .frustum = render_graph::Frustum::extractFrom(camera->projection * camera->view),
    };
    m_renderSystems.render(context);

    cmd.endRendering();
}
}
