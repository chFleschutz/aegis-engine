module aegis.render_passes;
import std;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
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
