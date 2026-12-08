module;
#include <cassert>

module aegis.ui.render;
import std;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.ui;

namespace aegis::ui
{
namespace
{
// Quads the buffer holds before it first grows
constexpr std::uint32_t initialQuadCapacity{ 256 };
// Each instance draws nine quads of two triangles: a nine-slice texture's slices. Every other kind collapses all but
// the first to nothing in the vertex stage.
constexpr std::uint32_t verticesPerQuad{ 9 * 6 };
}

CanvasPass::CanvasPass(render_graph::ResourceDeclarations& declarations, const CanvasSource& source, GlyphAtlasImages& atlases,
    render_passes::PipelineLibrary& pipelines, Desc desc) :
    m_source{ source },
    m_atlases{ atlases },
    m_pipelines{ pipelines },
    m_desc{ desc },
    // Read and written: the canvases blend over what post-processing left.
    m_final{ declarations.addReference(render_passes::names::finalImage, render_graph::access::colorAttachment) },
    m_quadBuffer{ declarations.addBuffer("CanvasQuads", render_graph::access::hostWrite,
        { .size = sizeof(CanvasQuad) * initialQuadCapacity, .perFrame = true }) },
    m_capacity{ initialQuadCapacity }
{
}

auto CanvasPass::name() const -> std::string_view
{
    return "Canvas";
}

auto CanvasPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const std::array attachments{ rhi::Pipeline::ColorAttachment{ .format = pool.format(m_final), .blend = rhi::BlendMode::Premultiplied } };
    auto pipeline = m_pipelines.graphics(pool.device(), "ui/canvas.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "Canvas",
            .colorAttachments = attachments,
            .depth = { .test = false, .write = false },
            .cullMode = rhi::CullMode::None,
        });
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;

    // Bilinear, for glyphs' distance fields and textures alike.
    auto sampler = m_pipelines.sampler(pool.device(), {
                                                          .name = "CanvasSampler",
                                                          .addressMode = rhi::SamplerAddressMode::ClampToEdge,
                                                          .maxAnisotropy = 1.0f,
                                                      });
    if (!sampler)
        return std::unexpected{ sampler.error() };
    m_sampler = *sampler;
    return {};
}

auto CanvasPass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    m_quads.clear();
    const CanvasFrame* frame = m_source.current();
    if (!frame)
        return {};
    const auto drawLists = frame->drawLists(m_desc.view);
    if (drawLists.empty())
        return {};

    if (auto updated = m_atlases.update(pool.device(), drawLists); !updated)
        return updated;
    detail::packCanvasQuads(drawLists, frame->textures, [this](const Font& font) { return m_atlases.find(font); }, m_quads);

    const auto count = static_cast<std::uint32_t>(m_quads.quads.size());
    if (auto grown = render_passes::detail::growBuffer(pool, m_quadBuffer, m_capacity, count, sizeof(CanvasQuad)); !grown)
        return std::unexpected{ std::move(grown.error()) };
    return {};
}

auto CanvasPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    if (m_quads.quads.empty())
        return;
    assert(m_quads.quads.size() <= m_capacity && "The quad buffer was not grown in prepare");
    pool.write(m_quadBuffer, std::as_bytes(std::span{ m_quads.quads }));

    const auto extent = pool.extent(m_final);
    const auto& cmd = frameInfo.cmd;
    std::array colorAttachments{ rhi::Attachment::colorLoad(pool.texture(m_final).view) };
    cmd.beginRendering({ .colorAttachments = colorAttachments });
    cmd.bindPipeline(*m_pipeline);
    cmd.setViewport(extent);

    const auto address = pool.bufferAddress(m_quadBuffer);
    const math::Float2 viewSize{ static_cast<float>(extent.x), static_cast<float>(extent.y) };
    for (const detail::CanvasDraw& draw : m_quads.draws)
    {
        const auto scissor = detail::scissorRect(draw.clip, extent);
        if (draw.quadCount == 0 || scissor.extent.x == 0 || scissor.extent.y == 0)
            continue;
        cmd.setScissor(scissor);
        cmd.pushConstants(CanvasConstants{
            .quads = address + rhi::DeviceAddress{ draw.firstQuad } * sizeof(CanvasQuad),
            .viewSize = viewSize,
            .sampler = m_sampler,
            .encodeSrgb = m_desc.targetEncodes ? 0u : 1u,
        });
        cmd.draw(verticesPerQuad, draw.quadCount);
    }
    cmd.endRendering();
}
}
