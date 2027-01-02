module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
GroundGridPass::GroundGridPass(render_graph::ResourceDeclarations& declarations, const GroundGrid& grid, const DefaultPassesDesc& desc,
    const ViewContext& view) :
    m_grid{ grid },
    m_scene{ desc.scene },
    m_pipelines{ desc.pipelines },
    m_view{ view.index },
    m_targetEncodes{ desc.targetEncodes() },
    // Read and written: the grid blends over what the view's passes left.
    m_final{ declarations.addReference(names::finalImage, render_graph::access::colorAttachment) },
    // Fetched texel by texel in the fragment shader, which dims a line behind it
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledFragment) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) }
{
}

auto GroundGridPass::name() const -> std::string_view
{
    return "Ground Grid";
}

auto GroundGridPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const std::array attachments{ rhi::Pipeline::ColorAttachment{ .format = pool.format(m_final), .blend = rhi::BlendMode::Premultiplied } };
    auto pipeline = m_pipelines.graphics(pool.device(), "ground_grid.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "GroundGrid",
            .colorAttachments = attachments,
            .depth = { .test = false, .write = false }, // The fragment shader compares with "Depth" itself
            .cullMode = rhi::CullMode::None,
        });
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto GroundGridPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // Without a camera the view's "CameraData" holds no camera of this frame
    if (!m_grid.visible || !m_scene.current().camera(m_view))
        return;

    const auto extent = pool.extent(m_final);
    assert(pool.extent(m_depth).x == extent.x && pool.extent(m_depth).y == extent.y && "A view's \"Depth\" and \"Final\" share its extent");
    const auto& cmd = frameInfo.cmd;
    std::array colorAttachments{ rhi::Attachment::colorLoad(pool.texture(m_final).view) };
    cmd.beginRendering({ .colorAttachments = colorAttachments });
    cmd.bindPipeline(*m_pipeline);
    cmd.setViewport(extent);
    cmd.setScissor(extent);
    cmd.pushConstants(GroundGridConstants{
        .camera = pool.bufferAddress(m_cameraData),
        .depth = pool.sampledDescriptor(m_depth),
        .viewSize = { static_cast<float>(extent.x), static_cast<float>(extent.y) },
        .minorColor = m_grid.minorColor,
        .majorColor = m_grid.majorColor,
        .axisXColor = m_grid.axisXColor,
        .axisYColor = m_grid.axisYColor,
        .width = debugLineWidth,
        .hiddenAlpha = debugLineHiddenAlpha,
        .depthBias = debugLineDepthBias,
        .encodeSrgb = m_targetEncodes ? 0u : 1u,
    });
    cmd.draw(3); // One triangle over the view
    cmd.endRendering();
}
}
