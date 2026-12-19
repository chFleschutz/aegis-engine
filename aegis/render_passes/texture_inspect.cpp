module aegis.render_passes;
import std;
import aegis.render_graph;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
constexpr std::string_view shaderPath{ "texture_inspect.slang.spv" };
}

TextureInspectPass::TextureInspectPass(render_graph::ResourceDeclarations& declarations, const TextureInspection& inspection,
    const DefaultPassesDesc& desc) :
    m_inspection{ inspection },
    m_pipelines{ desc.pipelines },
    // Fetched texel by texel: a depth format has no storage view, and the fetch needs no sampler
    m_source{ declarations.addReference(inspection.name, render_graph::access::sampledCompute) },
    // Left ready for a UI's fragment shader, by the barrier at the end of execute; copied from by a check's readback
    // (Engine::readTexture), as a view's "Final" is
    m_inspect{ declarations.addTexture(names::inspect, render_graph::access::storageWriteCompute,
        { .format = rhi::Format::RGBA16_SFLOAT, .usage = rhi::ImageUsage::TransferSrc }, render_graph::access::sampledFragment) }
{
}

auto TextureInspectPass::inspectable(rhi::Format format) -> bool
{
    switch (format)
    {
    case rhi::Format::Unknown:
    case rhi::Format::D24_UNORM_S8_UINT:
    case rhi::Format::D32_SFLOAT_S8_UINT:
        return false;
    default:
        return true;
    }
}

auto TextureInspectPass::canInspect(const render_graph::ResourceDeclarations& declarations, std::string_view name) -> bool
{
    const auto found = declarations.find(name);
    if (!found)
        return false;
    const auto* texture = std::get_if<render_graph::TextureDesc>(&declarations.entries()[found->index].info);
    return texture && inspectable(texture->format);
}

auto TextureInspectPass::name() const -> std::string_view
{
    return "Texture Inspect";
}

auto TextureInspectPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    if (const auto format = pool.format(m_source); !inspectable(format))
        return render_graph::makeError(render_graph::ErrorCode::InvalidGraph,
            std::format("'{}' is {}, which the texture inspection can't show", m_inspection.name, rhi::formatName(format)));
    for (auto [pipeline, name, entryPoint] : {
             std::tuple{ &m_flat, "TextureInspect", "inspect2D" },
             std::tuple{ &m_array, "TextureInspectArray", "inspectArray" },
         })
    {
        auto found = m_pipelines.compute(pool.device(), name, shaderPath, entryPoint);
        if (!found)
            return std::unexpected{ found.error() };
        *pipeline = *found;
    }
    return {};
}

auto TextureInspectPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // The image's own counts: a resize can leave fewer mips than declared, and resizeTexture changes the layers
    const auto& source = pool.device().get(pool.texture(m_source).image);
    const auto& cmd = frameInfo.cmd;
    // Its view's type, not its layer count, picks the variant: an array texture stays one at a single layer
    cmd.bindPipeline(pool.isArray(m_source) ? *m_array : *m_flat);
    cmd.pushConstants(TextureInspectConstants{
        .output = pool.storageDescriptor(m_inspect),
        .source = pool.sampledDescriptor(m_source),
        .mip = std::min(m_inspection.mip, source.mipLevels() - 1),
        .layer = std::min(m_inspection.layer, source.arrayLayers() - 1),
        .channels = std::to_underlying(m_inspection.channels),
        .rangeMin = m_inspection.rangeMin,
        .rangeMax = m_inspection.rangeMax,
    });
    const auto extent = pool.extent(m_inspect);
    cmd.dispatch(groupCount(extent.x, computeGroupSize), groupCount(extent.y, computeGroupSize));
    // The access "Inspect" is declared to be left as
    cmd.transitionImageLayout(pool.texture(m_inspect).view, computeStorage, rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment));
}
}
