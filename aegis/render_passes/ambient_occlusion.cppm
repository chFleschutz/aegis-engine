export module aegis.render_passes:ambient_occlusion;
import std;
import aegis.render_passes.scene;
import :pipeline_library;
import :scene_update_pass;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Screen-space ambient occlusion of a main view: GTAO in the style of Intel's XeGTAO. For each pixel of the
///        view's "Depth", with its position unprojected through its "CameraData" (modules/depth.slang) and the
///        G-buffer's "Normal", a few screen-space slices are searched both ways for the highest horizon within the
///        radius, and the arc between the horizons is integrated cosine-weighted about the normal
///        (ambient_occlusion/horizons.slang) into "NoisyAmbientOcclusion"; an edge-aware spatial denoise
///        (ambient_occlusion/denoise.slang) filters it into "AmbientOcclusion" (R8, visibility: 1 where nothing
///        occludes, at the view's extent). The view's LightingPass multiplies the material's ambient occlusion by
///        it. The noise rotates every frame while the camera jitters (Temporal AA on), in step with the jitter
///        sequence (jitterSequenceLength frames), so Temporal AA averages it further; otherwise it stays put. Records nothing but the layout change of "NoisyAmbientOcclusion" while
///        the settings' enabled is off; the lighting pass then reads no AO texture.
class AmbientOcclusionPass : public render_graph::RenderPass
{
public:
    /// @brief Tuning knobs, not scene data: registered with aegis.reflect (passSettingsTypes), so the editor's renderer
    ///        panel shows them. The pass reads them from its caller's object (RenderSettings::ambientOcclusion), and so
    ///        does the view's LightingPass.
    struct Settings
    {
        /// @brief Off: the pass records nothing and the lighting uses the material's ambient occlusion alone (the
        ///        pass stays in the graph, so toggling it rebuilds nothing).
        bool enabled{ true };
        /// @brief Meters: the farthest a surface occludes a point from. Occluders fade out over the outer part of it.
        float radius{ 0.75f };
        /// @brief The power the visibility is raised to: above 1 darkens the occlusion, below 1 lightens it.
        float intensity{ 1.0f };
        /// @brief Screen-space directions searched per pixel; each takes ambientOcclusionSteps samples both ways.
        std::uint32_t sliceCount{ 3 };
    };

    /// @param settings Read while recording, never copied; it must outlive the pass.
    /// @param view The index of the view in FrameScene::views whose depth it occludes.
    AmbientOcclusionPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Settings& settings, std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;
    [[nodiscard]] auto settings() -> std::optional<render_graph::PassSettings> override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    Settings& m_settings;
    std::uint32_t m_view;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_normal;
    render_graph::ResourceId m_noisy;  // "NoisyAmbientOcclusion"
    render_graph::ResourceId m_output; // "AmbientOcclusion"
    std::uint32_t m_frame{ 0 };        // Where the view is in the jitter sequence (jitterSequenceLength), which rotates the noise
    const rhi::Pipeline* m_horizons{ nullptr };
    const rhi::Pipeline* m_denoise{ nullptr };
};

/// @brief Samples per slice direction of the horizon search: STEPS_PER_SLICE in ambient_occlusion/horizons.slang.
inline constexpr std::uint32_t ambientOcclusionSteps{ 4 };
/// @brief The most slices AmbientOcclusionPass::Settings::sliceCount gives the shader; more are clamped to it.
inline constexpr std::uint32_t maxAmbientOcclusionSlices{ 8 };
}

export namespace aegis::render_passes::detail
{
/// @brief Whether the AmbientOcclusionPass of the view 'view' writes "AmbientOcclusion" this frame, and so whether its
///        LightingPass reads it: while 'settings' is enabled and the view has a camera.
[[nodiscard]] auto ambientOcclusionRuns(const AmbientOcclusionPass::Settings& settings, const FrameScene& scene, std::uint32_t view) -> bool;
}
