module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.assets;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
PipelineLibrary::PipelineLibrary(core::JobSystem* jobs) :
    m_jobs{ jobs }
{
}

PipelineLibrary::~PipelineLibrary()
{
    for (const auto& [key, sampler] : m_samplers)
        m_device->free(sampler);
}

auto PipelineLibrary::bind(rhi::Device& device) -> void
{
    assert((!m_device || m_device == &device) && "A pipeline library serves one device");
    m_device = &device;
}

auto PipelineLibrary::compute(rhi::Device& device, std::string_view name, std::string_view shaderPath,
    std::string_view entryPoint) -> std::expected<const rhi::Pipeline*, render_graph::Error>
{
    bind(device);
    auto key = detail::computePipelineKey(shaderPath, entryPoint);
    if (const auto found = m_pipelines.find(key); found != m_pipelines.end())
        return &found->second;

    auto pipeline = createComputePipeline(device, name, shaderPath, entryPoint);
    if (!pipeline)
        return std::unexpected{ std::move(pipeline.error()) };
    return &m_pipelines.emplace(std::move(key), std::move(*pipeline)).first->second;
}

auto PipelineLibrary::graphics(rhi::Device& device, const rhi::Pipeline::GraphicsDesc& desc,
    std::span<const ShaderEntry> stages) -> std::expected<const rhi::Pipeline*, render_graph::Error>
{
    bind(device);
    auto key = detail::graphicsPipelineKey(desc, stages);
    if (const auto found = m_pipelines.find(key); found != m_pipelines.end())
        return &found->second;

    auto pipeline = createGraphicsPipeline(device, desc, stages);
    if (!pipeline)
        return std::unexpected{ std::move(pipeline.error()) };
    return &m_pipelines.emplace(std::move(key), std::move(*pipeline)).first->second;
}

auto PipelineLibrary::startGraphics(rhi::Device& device, const rhi::Pipeline::GraphicsDesc& desc,
    std::span<const ShaderEntry> stages) -> std::expected<const rhi::Pipeline*, render_graph::Error>
{
    if (!m_jobs)
        return graphics(device, desc, stages);

    bind(device);
    auto key = detail::graphicsPipelineKey(desc, stages);
    if (const auto found = m_pipelines.find(key); found != m_pipelines.end())
        return &found->second;

    auto creation = m_creations.find(key);
    if (creation == m_creations.end())
    {
        auto started = startGraphicsPipeline(device, m_jobs, desc, stages);
        if (!started)
            return std::unexpected{ std::move(started.error()) };
        creation = m_creations.emplace(key, std::move(*started)).first;
    }
    if (!m_waitForCreations && !creation->second.done())
        return nullptr;

    auto pipeline = creation->second.take();
    m_creations.erase(creation);
    if (!pipeline)
        return render_graph::makeError(render_graph::ErrorCode::ShaderLoadFailed, std::format("Failed to create pipeline '{}'", desc.name), pipeline.error());
    return &m_pipelines.emplace(std::move(key), std::move(*pipeline)).first->second;
}

auto PipelineLibrary::waitForCreations() const -> void
{
    for (const auto& [key, creation] : m_creations)
        creation.wait();
}

auto PipelineLibrary::graphics(rhi::Device& device, std::string_view shaderPath, const rhi::Pipeline::GraphicsDesc& desc)
    -> std::expected<const rhi::Pipeline*, render_graph::Error>
{
    const std::array stages{
        ShaderEntry{ rhi::ShaderStage::Vertex, shaderPath, "vertexMain" },
        ShaderEntry{ rhi::ShaderStage::Fragment, shaderPath, "fragmentMain" },
    };
    return graphics(device, desc, stages);
}

auto PipelineLibrary::sampler(rhi::Device& device, const rhi::Sampler::Desc& desc)
    -> std::expected<rhi::SamplerDescriptor, render_graph::Error>
{
    bind(device);
    auto key = detail::samplerKey(desc);
    if (const auto found = m_samplers.find(key); found != m_samplers.end())
        return device.get(found->second).descriptor();

    auto sampler = device.createSampler(desc);
    if (!sampler)
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed,
            std::format("Failed to create the sampler {}", desc.name), sampler.error());
    m_samplers.emplace(std::move(key), *sampler);
    return device.get(*sampler).descriptor();
}

auto PipelineLibrary::brdfLut(rhi::Device& device) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>
{
    bind(device);
    if (m_brdfLut)
        return m_brdfLut;

    if (!m_ibl)
    {
        auto ibl = Ibl::create(device);
        if (!ibl)
            return std::unexpected{ std::move(ibl.error()) };
        m_ibl.emplace(std::move(*ibl));
    }
    auto lut = m_ibl->brdfLut();
    if (!lut)
        return std::unexpected{ std::move(lut.error()) };
    m_brdfLut = std::move(*lut);
    return m_brdfLut;
}

auto PipelineLibrary::blackCube(rhi::Device& device) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>
{
    bind(device);
    if (m_blackCube)
        return m_blackCube;

    auto cube = assets::Texture::solidColorCube(device, math::Float4{ 0.0f }, "BlackCube");
    if (!cube)
        return std::unexpected{ render_graph::Error{ .code = render_graph::ErrorCode::ResourceCreationFailed,
            .message = std::format("Failed to create the black cube: {}", cube.error().message),
            .rhi = cube.error().rhi } };
    m_blackCube = std::move(*cube);
    return m_blackCube;
}
}

namespace aegis::render_passes::detail
{
auto computePipelineKey(std::string_view shaderPath, std::string_view entryPoint) -> std::string
{
    return std::format("compute|{}:{}", shaderPath, entryPoint);
}

auto graphicsPipelineKey(const rhi::Pipeline::GraphicsDesc& desc, std::span<const ShaderEntry> stages) -> std::string
{
    std::string key{ "graphics" };
    auto out = std::back_inserter(key);
    for (const auto& [stage, shaderPath, entryPoint] : stages)
        std::format_to(out, "|stage {}:{}:{}", std::to_underlying(stage), shaderPath, entryPoint);
    for (const auto& attachment : desc.colorAttachments)
        std::format_to(out, "|color {}:{}:{}", std::to_underlying(attachment.format), std::to_underlying(attachment.blend), attachment.writeAlpha);
    std::format_to(out, "|depth {}:{}|test {}:{}:{}|raster {}:{}", std::to_underlying(desc.depthAttachment),
        std::to_underlying(desc.stencilAttachment), desc.depth.test, desc.depth.write,
        std::to_underlying(desc.depth.compareOp), std::to_underlying(desc.cullMode), std::to_underlying(desc.frontFace));
    return key;
}

auto samplerKey(const rhi::Sampler::Desc& desc) -> std::string
{
    // Floats print round-trip exact, so two descs share a key only if every field is equal.
    return std::format("sampler|filter {}:{}:{}|address {}|anisotropy {}|lod {}:{}|compare {}",
        std::to_underlying(desc.magFilter), std::to_underlying(desc.minFilter), std::to_underlying(desc.mipmapMode),
        std::to_underlying(desc.addressMode), desc.maxAnisotropy, desc.minLod, desc.maxLod,
        desc.compare ? std::format("{}", std::to_underlying(*desc.compare)) : std::string{ "none" });
}
}
