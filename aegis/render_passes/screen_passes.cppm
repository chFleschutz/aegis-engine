export module aegis.render_passes:screen_passes;
import std;
import aegis.render_passes.scene;
import :gpu_types;
import :lighting_pass;
import :names;
import :pipeline_library;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief The white balance of FrameScene::PostProcess::temperature and tint, for linear Rec. 709 colors: the von Kries
///        adaptation in CAT02's LMS cone space from D65 to the white of that temperature (the black body's, by
///        Krystek's approximation, offset by D65's own distance from it at 6500 K) moved across the black body's locus
///        by 'tint' (0.05 per unit in CIE 1960 uv; positive: towards magenta). D65 maps to that white, so a temperature
///        below 6500 K warms the frame and one above cools it; 6500 K with no tint is the identity.
[[nodiscard]] auto whiteBalance(float temperature, float tint) -> math::Float3x3;

/// @brief The color grading steps that change a frame of 'settings': each one whose settings differ from their
///        neutral values (the defaults), so the defaults run none.
[[nodiscard]] auto colorGradingSteps(const FrameScene::PostProcess& settings) -> ColorGradingSteps;

/// @brief Tone maps "TemporalColor" (plus "Bloom", if enabled) into "Final" (RGBA16F), gamma encoded
///        unless the frame's target is an sRGB format that encodes by itself. The settings are the view's
///        (FrameScene::View::postProcess); in ExposureMode::Auto the exposure is AutoExposurePass's "Exposure". Between
///        exposure and tone mapping it grades the colors in linear HDR, running the colorGradingSteps only: the white
///        balance and the color filter, the contrast, the saturation and the vignette; after tone mapping, the color
///        lookup table, in sRGB-encoded display space. While the lighting settings show
///        a channel (a LightingViewMode other than SceneColor), it writes "TemporalColor" without bloom, exposure,
///        grading or tone mapping, only gamma encoded as above, so the channel's values reach the image.
class PostProcessingPass : public render_graph::RenderPass
{
public:
    struct Desc
    {
        /// @brief The index of the view in FrameScene::views whose post-processing settings it reads.
        std::uint32_t view{ 0 };
        /// @brief The frame's target encodes on write (an sRGB format, DefaultPassesDesc::targetEncodes): "Final"
        ///        stays linear, as gamma here would apply it twice.
        bool targetEncodes{ false };
        /// @brief Read "Bloom" (a BloomPass must be in the graph); otherwise bloom is off.
        bool bloom{ true };
        /// @brief Read "Exposure" in ExposureMode::Auto (an AutoExposurePass must be in the graph); otherwise the
        ///        exposure is always FrameScene::PostProcess::exposure.
        bool autoExposure{ true };
        /// @brief The settings of the view's LightingPass (RenderSettings::lighting), read while recording for their view
        ///        mode; null: always the scene color.
        const LightingPass::Settings* lighting{ nullptr };
    };

    PostProcessingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Desc desc);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_color; // "TemporalColor"
    std::optional<render_graph::ResourceId> m_bloom;
    std::optional<render_graph::ResourceId> m_exposure;
    render_graph::ResourceId m_final;
    bool m_targetEncodes;
    const LightingPass::Settings* m_lighting;
    const rhi::Pipeline* m_pipeline{ nullptr };
};

/// @brief Copies a finished image (by default "Final") onto the frame's target (names::target): the swapchain image
///        or the renderer's offscreen target.
class PresentPass : public render_graph::RenderPass
{
public:
    /// @param targetFormat The format of the frame's target (renderer::Renderer::targetFormat()).
    PresentPass(render_graph::ResourceDeclarations& declarations, rhi::Format targetFormat, std::string_view source = names::finalImage);

    [[nodiscard]] auto name() const -> std::string_view override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    render_graph::ResourceId m_source;
    render_graph::ResourceId m_target;
};
}
