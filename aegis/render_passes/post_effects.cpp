module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.rhi;
import aegis.math;

namespace aegis::render_passes
{
namespace
{
// The states of the bloom chain's hand-written transitions between its compute dispatches.
constexpr auto computeStorage = rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute);
constexpr auto computeRead = rhi::ResourceState::shaderRead(rhi::ShaderStage::Compute);
}

// Temporal anti-aliasing -----------------------------------------------------------------------------

TemporalAaPass::TemporalAaPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, Settings& settings, std::uint32_t view) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_settings{ settings },
    m_view{ view },
    m_sceneColor{ declarations.addReference(names::sceneColor, render_graph::access::storageReadCompute) },
    // Depth and motion are fetched texel by texel (Texture2D::Load): a depth format has no storage view.
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledCompute) },
    m_motion{ declarations.addReference(names::motionVectors, render_graph::access::sampledCompute) },
    m_temporalColor{ declarations.addTexture(names::temporalColor, render_graph::access::storageWriteCompute,
        { .format = rhi::Format::RGBA16_SFLOAT, .lifetime = render_graph::Lifetime::History }) },
    m_history{ declarations.addHistoryReference(names::temporalColor, render_graph::access::sampledCompute) }
{
}

TemporalAaPass::~TemporalAaPass()
{
    if (m_sampler)
        m_samplerDevice->free(*m_sampler);
}

auto TemporalAaPass::name() const -> std::string_view
{
    return "Temporal AA";
}

auto TemporalAaPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto& device = pool.device();
    auto pipeline = m_pipelines.compute(device, "TemporalAa", "temporal_aa.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;

    // Bilinear, for the Catmull-Rom filter's taps between texels.
    auto sampler = device.createSampler({
        .name = "TemporalAaSampler",
        .addressMode = rhi::SamplerAddressMode::ClampToEdge,
        .maxAnisotropy = 1.0f,
    });
    if (!sampler)
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed, "Failed to create the temporal AA sampler", sampler.error());
    m_sampler = *sampler;
    m_samplerDevice = &device;
    return {};
}

auto TemporalAaPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& device = pool.device();
    const auto sampled = [&](render_graph::ResourceId id) { return *device.get(pool.texture(id).view).sampledDescriptor(); };
    const auto camera = m_scene.current().camera(m_view);
    // Without a camera the view draws nothing worth keeping: start over once it has one.
    const bool cut = !camera || camera->cut;

    const auto& cmd = frameInfo.cmd;
    cmd.bindPipeline(*m_pipeline);
    cmd.pushConstants(TemporalAaConstants{
        .output = pool.storageDescriptor(m_temporalColor),
        .sceneColor = pool.storageDescriptor(m_sceneColor),
        .depth = sampled(m_depth),
        .motion = sampled(m_motion),
        .history = { sampled(m_history), device.get(*m_sampler).descriptor() },
        .historyWeight = detail::historyWeight(pool.isFresh(m_temporalColor), cut, m_settings),
    });
    const auto extent = pool.extent(m_temporalColor);
    cmd.dispatch(groupCount(extent.x, computeGroupSize), groupCount(extent.y, computeGroupSize));
}

auto TemporalAaPass::settings() -> std::optional<render_graph::PassSettings>
{
    const auto* type = passSettingsTypes().find<Settings>();
    assert(type && "TemporalAaPass::Settings is registered in passSettingsTypes");
    return render_graph::PassSettings{ .type = *type, .object = &m_settings };
}

// Auto exposure --------------------------------------------------------------------------------------

AutoExposurePass::AutoExposurePass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, std::uint32_t view) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ view },
    m_temporalColor{ declarations.addReference(names::temporalColor, render_graph::access::storageReadCompute) },
    m_histogram{ declarations.addBuffer(names::exposureHistogram, render_graph::access::storageWriteCompute,
        { .size = sizeof(std::uint32_t) * exposureHistogramBins }) },
    m_exposure{ declarations.addTexture(names::exposure, render_graph::access::storageWriteCompute,
        { .format = rhi::Format::R32_SFLOAT, .extent = { 1, 1 }, .lifetime = render_graph::Lifetime::Persistent }) }
{
}

auto AutoExposurePass::name() const -> std::string_view
{
    return "Auto Exposure";
}

auto AutoExposurePass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    for (auto [pipeline, name, path] : {
             std::tuple{ &m_clear, "ExposureClear", "auto_exposure/clear.slang.spv" },
             std::tuple{ &m_count, "ExposureHistogram", "auto_exposure/histogram.slang.spv" },
             std::tuple{ &m_average, "ExposureAverage", "auto_exposure/average.slang.spv" },
         })
    {
        auto found = m_pipelines.compute(pool.device(), name, path);
        if (!found)
            return std::unexpected{ found.error() };
        *pipeline = *found;
    }
    return {};
}

auto AutoExposurePass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& scene = m_scene.current();
    const auto& settings = scene.postProcess;
    if (settings.exposureMode != ExposureMode::Auto)
    {
        m_adapted = false;
        return;
    }
    const auto camera = scene.camera(m_view);
    const bool snap = pool.isFresh(m_exposure) || !m_adapted || !camera || camera->cut;
    m_adapted = true;

    const auto& cmd = frameInfo.cmd;
    const auto histogram = pool.bufferAddress(m_histogram);
    // The graph synchronized the buffer for compute storage; the three dispatches run one after another.
    cmd.bindPipeline(*m_clear);
    cmd.pushConstants(ExposureClearConstants{ .histogram = histogram });
    cmd.dispatch(1);
    cmd.memoryBarrier(computeStorage, computeStorage);

    cmd.bindPipeline(*m_count);
    cmd.pushConstants(ExposureHistogramConstants{
        .histogram = histogram,
        .color = pool.storageDescriptor(m_temporalColor),
        .minExposure = settings.minExposure,
        .maxExposure = settings.maxExposure,
    });
    const auto extent = pool.extent(m_temporalColor);
    cmd.dispatch(groupCount(extent.x, computeGroupSize), groupCount(extent.y, computeGroupSize));
    cmd.memoryBarrier(computeStorage, computeStorage);

    const auto adaptation = detail::exposureAdaptation(scene.deltaSeconds, settings, snap);
    cmd.bindPipeline(*m_average);
    cmd.pushConstants(ExposureAverageConstants{
        .histogram = histogram,
        .exposure = pool.storageDescriptor(m_exposure),
        .minExposure = settings.minExposure,
        .maxExposure = settings.maxExposure,
        .compensation = settings.exposureCompensation,
        .brighter = adaptation.brighter,
        .darker = adaptation.darker,
    });
    cmd.dispatch(1);
}

// Bloom ----------------------------------------------------------------------------------------------

BloomPass::BloomPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
    Settings& settings) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_settings{ settings },
    m_temporalColor{ declarations.addReference(names::temporalColor, render_graph::access::storageReadCompute) },
    m_bloom{ declarations.addTexture(names::bloom, render_graph::access::storageWriteCompute,
        { .format = rhi::Format::RGBA16_SFLOAT, .mipLevels = mipLevels, .usage = rhi::ImageUsage::Sampled }) }
{
}

BloomPass::~BloomPass()
{
    if (m_sampler)
        m_samplerDevice->free(*m_sampler);
}

auto BloomPass::name() const -> std::string_view
{
    return "Bloom";
}

auto BloomPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto& device = pool.device();
    for (auto [pipeline, name, path] : {
             std::tuple{ &m_threshold, "BloomThreshold", "bloom/threshold.slang.spv" },
             std::tuple{ &m_downsample, "BloomDownsample", "bloom/downsample.slang.spv" },
             std::tuple{ &m_upsample, "BloomUpsample", "bloom/upsample.slang.spv" },
         })
    {
        auto found = m_pipelines.compute(device, name, path);
        if (!found)
            return std::unexpected{ found.error() };
        *pipeline = *found;
    }

    auto sampler = device.createSampler({
        .name = "BloomSampler",
        .addressMode = rhi::SamplerAddressMode::ClampToEdge,
        .maxAnisotropy = 1.0f,
    });
    if (!sampler)
        return render_graph::makeError(render_graph::ErrorCode::ResourceCreationFailed, "Failed to create the bloom sampler", sampler.error());
    m_sampler = *sampler;
    m_samplerDevice = &device;
    return {};
}

auto BloomPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& device = pool.device();
    const auto view = [&](std::uint32_t mip) { return pool.mipView(m_bloom, mip); };
    const auto storage = [&](std::uint32_t mip) { return *device.get(view(mip)).storageDescriptor(); };
    const auto sampled = [&](std::uint32_t mip) {
        return rhi::TextureDescriptor{ *device.get(view(mip)).sampledDescriptor(), device.get(*m_sampler).descriptor() };
    };
    const auto mipExtent = [&](std::uint32_t mip) { return device.get(view(mip)).extent(); };
    const auto dispatchMip = [&](std::uint32_t mip) {
        frameInfo.cmd.dispatch(groupCount(mipExtent(mip).x, computeGroupSize), groupCount(mipExtent(mip).y, computeGroupSize));
    };

    const auto& cmd = frameInfo.cmd;
    const auto& settings = m_scene.current().postProcess;

    // Bright regions into mip 0. The graph left every mip in computeStorage.
    cmd.bindPipeline(*m_threshold);
    cmd.pushConstants(BloomThresholdConstants{
        .input = pool.storageDescriptor(m_temporalColor),
        .output = storage(0),
        .threshold = settings.bloomThreshold,
        .softThreshold = settings.bloomSoftThreshold,
    });
    dispatchMip(0);

    // Down the chain: each mip is read (sampled) once the next one is written from it.
    cmd.bindPipeline(*m_downsample);
    // The image has fewer mips than requested when the window is tiny.
    const auto mipCount = device.get(pool.texture(m_bloom).image).mipLevels();
    for (std::uint32_t mip = 1; mip < mipCount; ++mip)
    {
        cmd.transitionImageLayout(view(mip - 1), computeStorage, computeRead);
        cmd.pushConstants(BloomDownsampleConstants{
            .output = storage(mip),
            .input = sampled(mip - 1),
            .mipLevel = static_cast<std::int32_t>(mip - 1),
            .filterScale = m_settings.downsampleScale,
        });
        dispatchMip(mip);
    }
    cmd.transitionImageLayout(view(mipCount - 1), computeStorage, computeRead);

    // Back up: each mip is rewritten from the one below.
    cmd.bindPipeline(*m_upsample);
    for (auto mip = mipCount - 1; mip > 0; --mip)
    {
        cmd.transitionImageLayout(view(mip - 1), computeRead, computeStorage);
        cmd.pushConstants(BloomUpsampleConstants{
            .output = storage(mip - 1),
            .input = sampled(mip),
            .filterScale = m_settings.upsampleScale,
        });
        dispatchMip(mip - 1);
        cmd.transitionImageLayout(view(mip - 1), computeStorage, computeRead);
    }

    // Leave the state the graph expects after a StorageWrite.
    cmd.transitionImageLayout(pool.texture(m_bloom).image, computeRead, computeStorage);
}

auto BloomPass::settings() -> std::optional<render_graph::PassSettings>
{
    const auto* type = passSettingsTypes().find<Settings>();
    assert(type && "BloomPass::Settings is registered in passSettingsTypes");
    return render_graph::PassSettings{ .type = *type, .object = &m_settings };
}

// Transparent ----------------------------------------------------------------------------------------

TransparentPass::TransparentPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, std::uint32_t view) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ view },
    m_sceneColor{ declarations.addReference(names::sceneColor, render_graph::access::colorAttachment) },
    m_depth{ declarations.addReference(names::depth, render_graph::access::depthRead) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) }
{
}

auto TransparentPass::name() const -> std::string_view
{
    return "Transparent";
}

auto TransparentPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const std::array colorAttachments{ rhi::Pipeline::ColorAttachment{ .format = pool.format(m_sceneColor) } };
    for (const auto& system : m_renderSystems)
    {
        if (auto created = system->createResources(m_pipelines, pool.device(), { colorAttachments, pool.format(m_depth) }); !created)
            return created;
    }
    return {};
}

auto TransparentPass::prepare(render_graph::ResourcePool& /*pool*/) -> std::expected<void, render_graph::Error>
{
    for (const auto& system : m_renderSystems)
    {
        if (auto prepared = system->prepare(m_scene.current()); !prepared)
            return prepared;
    }
    return {};
}

auto TransparentPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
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
        .view = camera ? camera->view : math::Float4x4::identity(),
    };
    for (const auto& system : m_renderSystems)
        system->render(context);

    cmd.endRendering();
}

// Point lights ---------------------------------------------------------------------------------------

auto PointLightRenderSystem::createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
    -> std::expected<void, render_graph::Error>
{
    std::vector<rhi::Pipeline::ColorAttachment> blended(targets.colorAttachments.begin(), targets.colorAttachments.end());
    for (auto& attachment : blended)
        attachment.blend = rhi::BlendMode::Alpha;

    auto pipeline = pipelines.graphics(device, "point_light.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "PointLights",
            .colorAttachments = blended,
            .depthAttachment = targets.depthAttachment,
            .depth = { .test = true, .write = false },
            .cullMode = rhi::CullMode::None,
        });
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto PointLightRenderSystem::render(const RenderContext& context) -> void
{
    // The billboards blend, so the farthest draws first.
    const auto& lights = context.frameScene.pointLights;
    m_order.clear();
    for (std::uint32_t i = 0; i < lights.size(); ++i)
        m_order.push_back({ .depth = detail::viewDepth(context.view, lights[i].position), .index = i });
    detail::sortBackToFront(m_order);

    context.cmd.bindPipeline(*m_pipeline);
    for (const auto& draw : m_order)
    {
        context.cmd.pushConstants(detail::makePointLightConstants(lights[draw.index], context.camera));
        context.cmd.draw(6);
    }
}
}

namespace aegis::render_passes::detail
{
auto historyWeight(bool fresh, bool cut, const TemporalAaPass::Settings& settings) -> float
{
    if (fresh || cut || !settings.enabled)
        return 0.0f;
    return 1.0f - std::clamp(settings.currentWeight, 0.0f, 1.0f);
}

auto exposureHistogramBin(float luminance, float minExposure, float maxExposure) -> std::uint32_t
{
    const float range = std::max(maxExposure - minExposure, minExposureRange);
    // A floor above zero keeps log2 finite; black lands below any range worth metering.
    const float ev = std::log2(std::max(luminance, 1e-10f));
    const float position = std::clamp((ev - minExposure) / range, 0.0f, 1.0f);
    return std::min(static_cast<std::uint32_t>(position * static_cast<float>(exposureHistogramBins)), exposureHistogramBins - 1);
}

auto meteredExposure(std::span<const std::uint32_t> bins, float minExposure, float maxExposure) -> float
{
    assert(bins.size() == exposureHistogramBins && "One count per bin");
    const float range = std::max(maxExposure - minExposure, minExposureRange);
    float total{ 0.0f };
    for (const auto count : bins)
        total += static_cast<float>(count);
    const float low = total * exposureHistogramTrim;
    const float high = total * (1.0f - exposureHistogramTrim);

    float counted{ 0.0f };
    float weighted{ 0.0f };
    float weights{ 0.0f };
    for (std::uint32_t bin = 0; bin < bins.size(); ++bin)
    {
        const float count = static_cast<float>(bins[bin]);
        const float weight = std::max(std::min(counted + count, high) - std::max(counted, low), 0.0f);
        const float centre = minExposure + (static_cast<float>(bin) + 0.5f) / static_cast<float>(exposureHistogramBins) * range;
        weighted += weight * centre;
        weights += weight;
        counted += count;
    }
    return weights > 0.0f ? weighted / weights : minExposure + 0.5f * range;
}

auto targetExposure(float metered, const FrameScene::PostProcess& settings) -> float
{
    const float ev = std::clamp(metered, settings.minExposure, std::max(settings.maxExposure, settings.minExposure));
    return std::exp2(std::log2(middleGrey) - ev + settings.exposureCompensation);
}

auto exposureAdaptation(float deltaSeconds, const FrameScene::PostProcess& settings, bool snap) -> ExposureAdaptation
{
    if (snap)
        return { .brighter = 1.0f, .darker = 1.0f };
    const auto step = [&](float speed) { return 1.0f - std::exp(-std::max(speed, 0.0f) * std::max(deltaSeconds, 0.0f)); };
    return { .brighter = step(settings.adaptationSpeedUp), .darker = step(settings.adaptationSpeedDown) };
}

auto adaptExposure(float current, float target, ExposureAdaptation adaptation) -> float
{
    // A brighter scene asks for less exposure.
    const float step = target < current ? adaptation.brighter : adaptation.darker;
    if (step >= 1.0f)
        return target;
    return std::exp2(std::lerp(std::log2(current), std::log2(target), step));
}

auto makePointLightConstants(const FrameScene::PointLight& light, rhi::DeviceAddress camera) -> PointLightConstants
{
    constexpr float pointLightScale{ 0.002f };
    return {
        .worldPosition = math::Float4{ light.position, 1.0f },
        .color = math::Float4{ light.color, 1.0f },
        .radius = light.intensity * light.scale * pointLightScale,
        .camera = camera,
    };
}
}
