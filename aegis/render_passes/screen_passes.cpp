module aegis.render_passes;
import std;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
// Linear Rec. 709 (D65) to CIE XYZ
constexpr auto xyzFromRec709 = math::Double3x3::fromRows(
    math::Double3{ 0.4124564, 0.3575761, 0.1804375 },
    math::Double3{ 0.2126729, 0.7151522, 0.0721750 },
    math::Double3{ 0.0193339, 0.1191920, 0.9503041 });
// CIE XYZ to the LMS cone space of CIECAM02's chromatic adaptation (CAT02)
constexpr auto lmsFromXyz = math::Double3x3::fromRows(
    math::Double3{ 0.7328, 0.4296, -0.1624 },
    math::Double3{ -0.7036, 1.6975, 0.0061 },
    math::Double3{ 0.0030, 0.0136, 0.9834 });
// D65's chromaticity, in CIE 1931 xy
constexpr math::Double2 d65Xy{ 0.31270, 0.32900 };
// The tint's distance across the black body's locus, in CIE 1960 uv: as far as a correlated color temperature means
// something
constexpr double tintScale{ 0.05 };

// CIE 1931 xy to CIE 1960 uv
auto uvOfXy(math::Double2 xy) -> math::Double2
{
    const double d = -2.0 * xy.x + 12.0 * xy.y + 3.0;
    return math::Double2{ 4.0 * xy.x / d, 6.0 * xy.y / d };
}

// The XYZ of the white of CIE 1960 chromaticity 'uv', of luminance (Y) 1
auto xyzOfUv(math::Double2 uv) -> math::Double3
{
    const double d = 2.0 * uv.x - 8.0 * uv.y + 4.0;
    const double x = 3.0 * uv.x / d;
    const double y = 2.0 * uv.y / d;
    return math::Double3{ x / y, 1.0, (1.0 - x - y) / y };
}

// The black body's chromaticity at 'kelvin', in CIE 1960 uv: Krystek's rational approximation (1985), accurate from
// 1000 to 15000 K
auto planckianUv(double kelvin) -> math::Double2
{
    const double t = kelvin;
    const double u = (0.860117757 + 1.54118254e-4 * t + 1.28641212e-7 * t * t) / (1.0 + 8.42420235e-4 * t + 7.08145163e-7 * t * t);
    const double v = (0.317398726 + 4.22806245e-5 * t + 4.20481691e-8 * t * t) / (1.0 - 2.89741816e-5 * t + 1.61456053e-7 * t * t);
    return math::Double2{ u, v };
}

// The white of 'kelvin' and 'tint' in CIE 1960 uv (whiteBalance)
auto whiteUv(double kelvin, double tint) -> math::Double2
{
    const auto bluer = math::normalize(planckianUv(kelvin + 1.0) - planckianUv(kelvin - 1.0)); // Along the locus
    const math::Double2 magenta{ -bluer.y, bluer.x };                                          // Below the locus
    const auto daylight = uvOfXy(d65Xy) - planckianUv(6500.0);                                 // D65 is above it
    return planckianUv(kelvin) + daylight + magenta * (tint * tintScale);
}
}

auto whiteBalance(float temperature, float tint) -> math::Float3x3
{
    const auto lmsOf = [](math::Double2 uv) { return lmsFromXyz * xyzOfUv(uv); };
    const auto scale = lmsOf(whiteUv(temperature, tint)) / lmsOf(uvOfXy(d65Xy));
    auto adaptation = math::Double3x3::identity();
    for (std::size_t i = 0; i < 3; ++i)
        adaptation[i, i] = scale[i];
    const auto lmsFromRec709 = lmsFromXyz * xyzFromRec709;
    return math::Float3x3{ math::inverse(lmsFromRec709) * adaptation * lmsFromRec709 };
}

auto colorGradingSteps(const FrameScene::PostProcess& settings) -> ColorGradingSteps
{
    const FrameScene::PostProcess neutral;
    auto steps = ColorGradingSteps::None;
    if (settings.temperature != neutral.temperature || settings.tint != neutral.tint || settings.colorFilter != neutral.colorFilter)
        steps |= ColorGradingSteps::WhiteBalance;
    if (settings.contrast != neutral.contrast)
        steps |= ColorGradingSteps::Contrast;
    if (settings.saturation != neutral.saturation)
        steps |= ColorGradingSteps::Saturation;
    if (settings.vignetteIntensity != neutral.vignetteIntensity)
        steps |= ColorGradingSteps::Vignette;
    if (settings.colorLut && settings.colorLutSize != 0 && settings.colorLutIntensity > 0.0f)
        steps |= ColorGradingSteps::ColorLut;
    return steps;
}

// Post-processing -----------------------------------------------------------------------------------

PostProcessingPass::PostProcessingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, Desc desc) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_view{ desc.view },
    m_color{ declarations.addReference(names::temporalColor, render_graph::access::storageReadCompute) },
    m_bloom{ desc.bloom ? std::optional{ declarations.addReference(names::bloom, render_graph::access::storageReadCompute) } : std::nullopt },
    m_exposure{ desc.autoExposure ? std::optional{ declarations.addReference(names::exposure, render_graph::access::storageReadCompute) } : std::nullopt },
    // 16-bit: the image may stay linear until the blit onto an sRGB target encodes it (see execute). As a
    // view's target it is also copied out, for a screenshot.
    m_final{ declarations.addTexture(names::finalImage, render_graph::access::storageWriteCompute, { .format = rhi::Format::RGBA16_SFLOAT, .usage = rhi::ImageUsage::TransferSrc }) },
    m_targetEncodes{ desc.targetEncodes },
    m_lighting{ desc.lighting }
{
}

auto PostProcessingPass::name() const -> std::string_view
{
    return "Post Processing";
}

auto PostProcessingPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "PostProcessing", "post_process.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto PostProcessingPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& settings = m_scene.current().views[m_view].postProcess;
    const auto color = pool.storageDescriptor(m_color);
    const bool autoExposure = m_exposure && settings.exposureMode == ExposureMode::Auto;
    const bool viewChannel = m_lighting && m_lighting->viewMode != LightingViewMode::SceneColor;
    const auto grading = viewChannel ? ColorGradingSteps::None : colorGradingSteps(settings);
    // The color filter after the white balance: each row scaled by its channel of the filter
    auto balance = math::Float3x3::identity();
    if (core::hasFlag(grading, ColorGradingSteps::WhiteBalance))
    {
        balance = whiteBalance(settings.temperature, settings.tint);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t column = 0; column < 3; ++column)
                balance[row, column] *= settings.colorFilter[row];
        }
    }
    const auto& cmd = frameInfo.cmd;
    cmd.bindPipeline(*m_pipeline);
    cmd.pushConstants(PostProcessConstants{
        .final = pool.storageDescriptor(m_final),
        .color = color,
        .bloom = m_bloom ? pool.storageDescriptor(*m_bloom) : color,
        .toneMapping = settings.toneMapping,
        .bloomIntensity = m_bloom ? settings.bloomIntensity : 0.0f,
        .exposure = settings.exposure,
        // An sRGB target (the swapchain prefers one) encodes on write. A view's "Final" reaches the same target
        // through the UI, so the same holds for it.
        .gamma = m_targetEncodes ? 1.0f : settings.gamma,
        .exposureImage = autoExposure ? pool.storageDescriptor(*m_exposure) : color,
        .autoExposure = autoExposure ? 1u : 0u,
        .viewChannel = viewChannel ? 1u : 0u,
        .whiteBalance = balance,
        .contrast = settings.contrast,
        .saturation = settings.saturation,
        .vignetteIntensity = settings.vignetteIntensity,
        .vignetteSmoothness = settings.vignetteSmoothness,
        .grading = grading,
        .colorLut = settings.colorLut.value_or(rhi::TextureDescriptor{}),
        .colorLutSize = settings.colorLutSize,
        .colorLutIntensity = settings.colorLutIntensity,
    });
    const auto extent = pool.extent(m_final);
    cmd.dispatch(groupCount(extent.x, computeGroupSize), groupCount(extent.y, computeGroupSize));
}

// Present -------------------------------------------------------------------------------------------

PresentPass::PresentPass(render_graph::ResourceDeclarations& declarations, rhi::Format targetFormat, std::string_view source) :
    m_source{ declarations.addReference(source, render_graph::access::transferSrc) },
    m_target{ render_graph::declareFrameTarget(declarations, render_graph::access::transferDst, targetFormat) }
{
}

auto PresentPass::name() const -> std::string_view
{
    return "Present";
}

auto PresentPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    frameInfo.cmd.blit(pool.texture(m_source).view, pool.texture(m_target).view);
}
}
