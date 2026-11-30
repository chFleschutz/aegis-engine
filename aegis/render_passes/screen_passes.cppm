export module aegis.render_passes:screen_passes;
import std;
import :frame_scene;
import :gpu_types;
import :names;
import :pipeline_library;
import aegis.render_graph;
import aegis.math;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Draws the scene environment's sky box into "SceneColor" wherever "Depth" is still clear.
class SkyBoxPass : public render_graph::RenderPass
{
public:
    /// @param view The index of the view in FrameScene::views whose camera it draws the sky for.
    SkyBoxPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_sceneColor;
    render_graph::ResourceId m_depth;
    const rhi::Pipeline* m_pipeline{ nullptr };
};

/// @brief Tone maps "TemporalColor" (plus "Bloom", if enabled) into "Final" (RGBA16F), gamma encoded
///        unless the frame's target is an sRGB format that encodes by itself. The settings are the frame's
///        (FrameScene::PostProcess); in ExposureMode::Auto the exposure is AutoExposurePass's "Exposure".
class PostProcessingPass : public render_graph::RenderPass
{
public:
    struct Desc
    {
        /// @brief The frame's target encodes on write (an sRGB format, DefaultPassesDesc::targetEncodes): "Final"
        ///        stays linear, as gamma here would apply it twice.
        bool targetEncodes{ false };
        /// @brief Read "Bloom" (a BloomPass must be in the graph); otherwise bloom is off.
        bool bloom{ true };
        /// @brief Read "Exposure" in ExposureMode::Auto (an AutoExposurePass must be in the graph); otherwise the
        ///        exposure is always FrameScene::PostProcess::exposure.
        bool autoExposure{ true };
    };

    PostProcessingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Desc desc);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    render_graph::ResourceId m_color; // "TemporalColor"
    std::optional<render_graph::ResourceId> m_bloom;
    std::optional<render_graph::ResourceId> m_exposure;
    render_graph::ResourceId m_final;
    bool m_targetEncodes;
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

export namespace aegis::render_passes::detail
{
/// @brief The sky box's view-projection (row-major): the camera's rotation only, as the sky is infinitely
///        far away.
[[nodiscard]] auto makeSkyBoxViewProjection(const FrameScene::Camera& camera) -> math::Float4x4;
}
