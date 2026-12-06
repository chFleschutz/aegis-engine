module aegis.render_passes;
import std;
import aegis.rhi;

namespace aegis::render_passes
{
ForwardPass::ForwardPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
    std::uint32_t view, const std::optional<LightingPass::ShadowMaps>& shadow) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ view },
    m_sceneColor{ declarations.addReference(names::sceneColor, render_graph::access::colorAttachment) },
    m_depth{ declarations.addReference(names::depth, render_graph::access::depthRead) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_lighting{ declarations.addReference(names::lightingUniforms, render_graph::access::shaderRead) },
    m_lights{ declarations.addReference(names::lights, render_graph::access::shaderRead) },
    m_lightClusters{ declarations.addReference(names::lightClusters, render_graph::access::shaderRead) },
    m_lightIndices{ declarations.addReference(names::lightIndices, render_graph::access::shaderRead) }
{
    // Declared only so the graph orders and transitions them: the shaders find them through the lighting block.
    if (shadow)
    {
        for (const auto& map : shadow->maps)
            m_shadowMaps.push_back(declarations.addReference(map, render_graph::access::sampledFragment));
        if (shadow->spotAtlas)
            m_shadowMaps.push_back(declarations.addReference(*shadow->spotAtlas, render_graph::access::sampledFragment));
    }
}

auto ForwardPass::name() const -> std::string_view
{
    return "Forward";
}

auto ForwardPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const std::array colorAttachments{ rhi::Pipeline::ColorAttachment{ .format = pool.format(m_sceneColor) } };
    for (const auto& system : m_renderSystems)
    {
        if (auto created = system->createResources(m_pipelines, pool.device(), { colorAttachments, pool.format(m_depth) }); !created)
            return created;
    }
    return {};
}

auto ForwardPass::prepare(render_graph::ResourcePool& /*pool*/) -> std::expected<void, render_graph::Error>
{
    for (const auto& system : m_renderSystems)
    {
        if (auto prepared = system->prepare(m_scene.current()); !prepared)
            return prepared;
    }
    return {};
}

auto ForwardPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // Without an environment the lighting pass wrote no lighting block to shade with (its prepare warned).
    const auto& scene = m_scene.current();
    const auto camera = scene.camera(m_view);
    if (!camera || !scene.environment.irradiance || !scene.environment.prefiltered)
        return;

    const auto& cmd = frameInfo.cmd;
    std::array colorAttachments{ rhi::Attachment::colorLoad(pool.texture(m_sceneColor).view) };
    cmd.beginRendering({
        .colorAttachments = colorAttachments,
        .depthAttachment = rhi::Attachment::depthReadOnly(pool.texture(m_depth).view),
    });
    cmd.setViewport(pool.extent(m_depth));
    cmd.setScissor(pool.extent(m_depth));

    const RenderContext context{
        .cmd = cmd,
        .frameScene = scene,
        .frameIndex = frameInfo.frameIndex,
        .camera = pool.bufferAddress(m_cameraData),
        .lighting = pool.bufferAddress(m_lighting),
        .view = camera->view,
        .frustum = render_graph::Frustum::extractFrom(camera->projection * camera->view),
    };
    for (const auto& system : m_renderSystems)
        system->render(context);

    cmd.endRendering();
}
}
