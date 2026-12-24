module aegis.render_passes;
import std;
import aegis.rhi;
import aegis.math;

namespace aegis::render_passes
{
ForwardPass::ForwardPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
    std::uint32_t view, const std::optional<LightingPass::ShadowMaps>& shadow, const LightingPass::Settings* lighting) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ view },
    m_sceneColor{ declarations.addReference(names::sceneColor, render_graph::access::colorAttachment) },
    m_depth{ declarations.addReference(names::depth, render_graph::access::depthRead) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_lighting{ declarations.addReference(names::lightingUniforms, render_graph::access::shaderRead) },
    m_lights{ declarations.addReference(names::lights, render_graph::access::shaderRead) },
    m_lightClusters{ declarations.addReference(names::lightClusters, render_graph::access::shaderRead) },
    m_lightIndices{ declarations.addReference(names::lightIndices, render_graph::access::shaderRead) },
    m_sprites{ declarations.addBuffer(names::sprites, render_graph::access::hostWrite,
        { .size = sizeof(SpriteData) * initialSpriteCapacity, .perFrame = true }) },
    m_lightingSettings{ lighting }
{
    // Declared only so the graph orders and transitions them: the shaders find them through the lighting block.
    if (shadow)
    {
        m_shadowMaps.push_back(declarations.addReference(shadow->map, render_graph::access::sampledFragment));
        if (shadow->atlas)
            m_shadowMaps.push_back(declarations.addReference(*shadow->atlas, render_graph::access::sampledFragment));
    }
}

auto ForwardPass::name() const -> std::string_view
{
    return "Forward";
}

auto ForwardPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const std::array colorAttachments{ rhi::Pipeline::ColorAttachment{ .format = pool.format(m_sceneColor) } };
    return m_renderSystems.createResources(m_pipelines, pool.device(), { colorAttachments, pool.format(m_depth) });
}

auto ForwardPass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    if (auto prepared = m_renderSystems.prepare(m_scene.current()); !prepared)
        return prepared;
    if (const auto sprites = preparedSprites(); !sprites.empty())
    {
        if (auto grown = pool.reserveBuffer(m_sprites, static_cast<std::uint32_t>(sprites.size()), sizeof(SpriteData)); !grown)
            return std::unexpected{ std::move(grown.error()) };
    }
    return {};
}

auto ForwardPass::preparedSprites() const -> std::span<const SpriteData>
{
    for (const auto& system : m_renderSystems.systems())
    {
        if (const auto* sprites = dynamic_cast<const SpriteRenderSystem*>(system.get()))
            return sprites->sprites();
    }
    return {};
}

auto ForwardPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // A view mode's channel shows the G-buffer alone: no sky, blended surfaces, billboards or sprites over it
    if (m_lightingSettings && m_lightingSettings->viewMode != LightingViewMode::SceneColor)
        return;

    // This frame's copy, which no frame in flight reads; prepare grew it to the sprites.
    if (const auto sprites = preparedSprites(); !sprites.empty())
        pool.write(m_sprites, std::as_bytes(sprites));

    const auto& cmd = frameInfo.cmd;
    std::array colorAttachments{ rhi::Attachment::colorLoad(pool.texture(m_sceneColor).view) };
    cmd.beginRendering({
        .colorAttachments = colorAttachments,
        .depthAttachment = rhi::Attachment::depthReadOnly(pool.texture(m_depth).view),
    });
    cmd.setViewport(pool.extent(m_depth));
    cmd.setScissor(pool.extent(m_depth));

    const auto& scene = m_scene.current();
    const auto camera = scene.camera(m_view);
    const RenderContext context{
        .cmd = cmd,
        .frameScene = scene,
        .frameIndex = frameInfo.frameIndex,
        .camera = pool.bufferAddress(m_cameraData),
        .lighting = pool.bufferAddress(m_lighting),
        .sprites = pool.bufferAddress(m_sprites),
        .viewCamera = camera,
        .view = camera ? camera->view : math::Float4x4::identity(),
        .frustum = camera ? std::optional{ render_graph::Frustum::extractFrom(camera->projection * camera->view) } : std::nullopt,
    };
    m_renderSystems.render(context);

    cmd.endRendering();
}

// Sky box -------------------------------------------------------------------------------------------

auto SkyBoxRenderSystem::createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
    -> std::expected<void, render_graph::Error>
{
    auto pipeline = pipelines.graphics(device, "sky_box.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "SkyBox",
            .colorAttachments = targets.colorAttachments,
            .depthAttachment = targets.depthAttachment,
            .depth = { .test = true, .write = false, .compareOp = rhi::CompareOp::LessOrEqual },
            .cullMode = rhi::CullMode::Front, // Seen from inside
        });
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto SkyBoxRenderSystem::render(const RenderContext& context) -> void
{
    const auto& skybox = context.frameScene.environment.skybox;
    if (!context.viewCamera || !skybox)
        return;

    context.cmd.bindPipeline(*m_pipeline);
    context.cmd.pushConstants(SkyBoxConstants{
        .viewProjection = detail::makeSkyBoxViewProjection(*context.viewCamera),
        .skybox = *skybox,
        .lighting = context.lighting,
    });
    context.cmd.draw(36);
}
}

namespace aegis::render_passes::detail
{
auto makeSkyBoxViewProjection(const FrameScene::Camera& camera) -> math::Float4x4
{
    const auto viewRotation = math::Float4x4{ math::Float3x3{ camera.view } };
    return camera.projection * viewRotation;
}
}
