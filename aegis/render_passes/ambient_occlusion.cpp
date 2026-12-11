module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
// The states of "NoisyAmbientOcclusion" around the hand-written transition between the two dispatches.
constexpr auto computeStorage = rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute);
constexpr auto computeRead = rhi::ResourceState::shaderRead(rhi::ShaderStage::Compute);
}

AmbientOcclusionPass::AmbientOcclusionPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, Settings& settings, std::uint32_t view) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_settings{ settings },
    m_view{ view },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    // Depth is fetched texel by texel (Texture2D::Load): a depth format has no storage view.
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledCompute) },
    m_normal{ declarations.addReference(names::normal, render_graph::access::storageReadCompute) },
    // Written by the horizon search, then fetched by the denoise: left sampled.
    m_noisy{ declarations.addTexture(names::noisyAmbientOcclusion, render_graph::access::storageWriteCompute,
        { .format = rhi::Format::R8_UNORM }, render_graph::access::sampledCompute) },
    m_output{ declarations.addTexture(names::ambientOcclusion, render_graph::access::storageWriteCompute, { .format = rhi::Format::R8_UNORM }) }
{
}

auto AmbientOcclusionPass::name() const -> std::string_view
{
    return "Ambient Occlusion";
}

auto AmbientOcclusionPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto horizons = m_pipelines.compute(pool.device(), "AmbientOcclusion", "ambient_occlusion/horizons.slang.spv");
    if (!horizons)
        return std::unexpected{ horizons.error() };
    m_horizons = *horizons;

    auto denoise = m_pipelines.compute(pool.device(), "AmbientOcclusionDenoise", "ambient_occlusion/denoise.slang.spv");
    if (!denoise)
        return std::unexpected{ denoise.error() };
    m_denoise = *denoise;
    return {};
}

auto AmbientOcclusionPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& device = pool.device();
    const auto& cmd = frameInfo.cmd;
    const auto noisyView = pool.texture(m_noisy).view;
    const auto& scene = m_scene.current();
    // In step with the view's SceneUpdatePass, which moves its jitter on every frame the view has a camera: the noise
    // and the jitter repeat together, so a frame's image depends only on where it is in their sequence.
    const auto frame = m_frame;
    if (scene.camera(m_view))
        m_frame = (m_frame + 1) % jitterSequenceLength;
    // The graph leaves "NoisyAmbientOcclusion" sampled after the pass, whether it ran or not.
    if (!detail::ambientOcclusionRuns(m_settings, scene, m_view))
    {
        cmd.transitionImageLayout(noisyView, computeStorage, computeRead);
        return;
    }

    const auto depth = *device.get(pool.texture(m_depth).view).sampledDescriptor();
    const auto extent = pool.extent(m_output);
    const auto dispatch = [&] { cmd.dispatch(groupCount(extent.x, computeGroupSize), groupCount(extent.y, computeGroupSize)); };

    cmd.bindPipeline(*m_horizons);
    cmd.pushConstants(AmbientOcclusionConstants{
        .camera = pool.bufferAddress(m_cameraData),
        .output = pool.storageDescriptor(m_noisy),
        .depth = depth,
        .normal = pool.storageDescriptor(m_normal),
        .radius = std::max(m_settings.radius, 1e-3f),
        .intensity = std::max(m_settings.intensity, 0.0f),
        .sliceCount = std::clamp(m_settings.sliceCount, 1u, maxAmbientOcclusionSlices),
        .frame = frame,
    });
    dispatch();

    cmd.transitionImageLayout(noisyView, computeStorage, computeRead);
    cmd.bindPipeline(*m_denoise);
    cmd.pushConstants(AmbientOcclusionDenoiseConstants{
        .camera = pool.bufferAddress(m_cameraData),
        .output = pool.storageDescriptor(m_output),
        .input = *device.get(noisyView).sampledDescriptor(),
        .depth = depth,
        .normal = pool.storageDescriptor(m_normal),
    });
    dispatch();
}

auto AmbientOcclusionPass::settings() -> std::optional<render_graph::PassSettings>
{
    const auto* type = passSettingsTypes().find<Settings>();
    assert(type && "AmbientOcclusionPass::Settings is registered in passSettingsTypes");
    return render_graph::PassSettings{ .type = *type, .object = &m_settings };
}

namespace detail
{
auto ambientOcclusionRuns(const AmbientOcclusionPass::Settings& settings, const FrameScene& scene, std::uint32_t view) -> bool
{
    return settings.enabled && scene.camera(view).has_value();
}
}
}
