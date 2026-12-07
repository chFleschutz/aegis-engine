export module aegis.render_passes:post_effects;
import std;
import :draw_order;
import :frame_scene;
import :gpu_types;
import :pipeline_library;
import :render_system;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Temporal anti-aliasing: accumulates the view's jittered frames (SceneUpdatePass jitters while it is enabled)
///        into this frame's image of the history pair "TemporalColor" (RGBA16F, the view's extent), which bloom and
///        post-processing read instead of "SceneColor". Each pixel reprojects the previous image by the motion
///        ("MotionVectors") of its closest-depth neighbour ("Depth") in a 3x3 window, samples it with Catmull-Rom,
///        clips it to the current frame's 3x3 neighbourhood (variance clipping in YCoCg) and blends it with the
///        current colour, weighted by luminance. History that reprojects off-screen is dropped, and the history weight
///        is zero (detail::historyWeight) while "TemporalColor" is fresh, on the view's camera cut and while disabled.
class TemporalAaPass : public render_graph::RenderPass
{
public:
    /// @brief Tuning knobs of the resolve, not scene data: registered with aegis.reflect (passSettingsTypes), so the
    ///        editor's renderer panel shows them. The pass reads them from its caller's object
    ///        (RenderSettings::temporalAa), and so does the view's SceneUpdatePass, which jitters while it is enabled.
    struct Settings
    {
        /// @brief Off: no jitter, and the pass resolves with a history weight of zero (it stays in the graph, so
        ///        toggling it rebuilds nothing).
        bool enabled{ true };
        /// @brief The weight of the current frame in the blend, from 0 (history only) to 1 (no accumulation).
        float currentWeight{ 0.1f };
    };

    /// @param settings Read while recording, never copied; it must outlive the pass.
    /// @param view The index of the view in FrameScene::views whose camera cut resets its history.
    TemporalAaPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Settings& settings, std::uint32_t view = 0);
    ~TemporalAaPass() override;

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;
    [[nodiscard]] auto settings() -> std::optional<render_graph::PassSettings> override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    Settings& m_settings;
    std::uint32_t m_view;
    render_graph::ResourceId m_sceneColor;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_motion;
    render_graph::ResourceId m_temporalColor;
    render_graph::ResourceId m_history;      // The previous frame's "TemporalColor"
    rhi::Device* m_samplerDevice{ nullptr }; // Frees m_sampler
    std::optional<rhi::SamplerHandle> m_sampler;
    const rhi::Pipeline* m_pipeline{ nullptr };
};

/// @brief Auto exposure: meters the luminance of "TemporalColor" and adapts the exposure towards middle grey over time,
///        into the persistent texture "Exposure" (R32F, 1x1), which PostProcessingPass multiplies the frame by in
///        ExposureMode::Auto. Three dispatches: one clears "ExposureHistogram", one counts the pixels into its
///        exposureHistogramBins bins of log2 luminance (from FrameScene::PostProcess::minExposure to maxExposure; in
///        workgroup-shared memory, then with atomics into the buffer), and one workgroup averages the bins, leaving out
///        the darkest and brightest exposureHistogramTrim of the pixels (detail::meteredExposure), turns the average into
///        a target exposure (detail::targetExposure) and moves last frame's "Exposure" towards it by the frame's delta
///        time (detail::exposureAdaptation). It snaps to the target while "Exposure" is fresh, on the view's camera cut
///        and in the first frame in Auto; in ExposureMode::Manual it records nothing.
class AutoExposurePass : public render_graph::RenderPass
{
public:
    /// @param view The index of the view in FrameScene::views whose camera cut snaps its exposure.
    AutoExposurePass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_temporalColor;
    render_graph::ResourceId m_histogram;
    render_graph::ResourceId m_exposure;
    bool m_adapted{ false }; // The last frame wrote "Exposure" (it was in Auto)
    const rhi::Pipeline* m_clear{ nullptr };
    const rhi::Pipeline* m_count{ nullptr };
    const rhi::Pipeline* m_average{ nullptr };
};

/// @brief Extracts the bright parts of "TemporalColor" and blurs them through a mip chain into
///        "Bloom" (mip 0 holds the result), which PostProcessingPass adds back. The threshold is the frame's
///        (FrameScene::PostProcess).
class BloomPass : public render_graph::RenderPass
{
public:
    static constexpr std::uint32_t mipLevels{ 6 };

    /// @brief Tuning knobs of the blur, not scene data: registered with aegis.reflect (passSettingsTypes), so the
    ///        editor's renderer panel shows them. The pass reads them from its caller's object (RenderSettings::bloom).
    struct Settings
    {
        float downsampleScale{ 1.0f };
        float upsampleScale{ 1.0f };
    };

    /// @param settings Read while recording, never copied; it must outlive the pass.
    BloomPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Settings& settings);
    ~BloomPass() override;

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;
    [[nodiscard]] auto settings() -> std::optional<render_graph::PassSettings> override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    Settings& m_settings;
    render_graph::ResourceId m_temporalColor;
    render_graph::ResourceId m_bloom;
    rhi::Device* m_samplerDevice{ nullptr }; // Frees m_sampler
    std::optional<rhi::SamplerHandle> m_sampler;
    const rhi::Pipeline* m_threshold{ nullptr };
    const rhi::Pipeline* m_downsample{ nullptr };
    const rhi::Pipeline* m_upsample{ nullptr };
};

/// @brief Renders into "SceneColor" after lighting, depth tested against "Depth" without writing it:
///        whatever its render systems draw (e.g. PointLightRenderSystem).
class TransparentPass : public render_graph::RenderPass
{
public:
    /// @param pipelines Where its render systems take their pipelines from.
    /// @param view The index of the view in FrameScene::views it draws (its camera), whose view matrix its render
    ///        systems sort their blended draws by.
    TransparentPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        std::uint32_t view = 0);

    template<typename T, typename... Args>
        requires std::derived_from<T, RenderSystem> && std::constructible_from<T, Args...>
    auto addRenderSystem(Args&&... args) -> T&
    {
        return m_renderSystems.add<T>(std::forward<Args>(args)...);
    }

    [[nodiscard]] auto renderSystems() const noexcept -> std::span<const std::unique_ptr<RenderSystem>> { return m_renderSystems.systems(); }

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    render_graph::ResourceId m_sceneColor;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_cameraData;
    RenderSystems m_renderSystems;
};

/// @brief Draws each of the frame's point lights as a glowing, alpha-blended billboard, back to front in the view of
///        its pass.
class PointLightRenderSystem : public RenderSystem
{
public:
    [[nodiscard]] auto createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
        -> std::expected<void, render_graph::Error> override;
    auto render(const RenderContext& context) -> void override;

private:
    const rhi::Pipeline* m_pipeline{ nullptr };
    std::vector<detail::DepthSortedDraw> m_order; // This frame's billboards, back to front: indices into pointLights
};
}

export namespace aegis::render_passes::detail
{
/// @brief The weight of the reprojected history in TemporalAaPass's blend: none while the history is fresh
///        (ResourcePool::isFresh: the first frame, a resize, a graph rebuild), on the view's camera cut
///        (FrameScene::Camera::cut) and while the pass is disabled; otherwise what the current frame's weight leaves.
[[nodiscard]] auto historyWeight(bool fresh, bool cut, const TemporalAaPass::Settings& settings) -> float;

// The C++ twins of auto_exposure/histogram.slang and average.slang, so tests can pin them. Change them together. EV is
// log2 of a luminance; a range whose maximum isn't above its minimum counts as minExposureRange wide.

/// @brief The narrowest EV range the histogram spans.
inline constexpr float minExposureRange{ 0.001f };

/// @brief The bin of "ExposureHistogram" a pixel of 'luminance' counts in: the exposureHistogramBins bins split the
///        EV range evenly, a luminance below it (black included) counts in the first and one above it in the last.
[[nodiscard]] auto exposureHistogramBin(float luminance, float minExposure, float maxExposure) -> std::uint32_t;

/// @brief The EV of the pixels counted in 'bins' (exposureHistogramBins of them): the average of their bin centres,
///        leaving out the darkest and the brightest exposureHistogramTrim of the pixels (a bin on the edge counts in
///        part). An empty histogram meters the middle of the range.
[[nodiscard]] auto meteredExposure(std::span<const std::uint32_t> bins, float minExposure, float maxExposure) -> float;

/// @brief The exposure that maps a scene metered at 'metered' EV to middle grey, times 2^exposureCompensation; the
///        metered EV is clamped to the settings' range first.
[[nodiscard]] auto targetExposure(float metered, const FrameScene::PostProcess& settings) -> float;

/// @brief How far one frame moves the exposure towards its target, in log2: 0 keeps it, 1 snaps to the target.
struct ExposureAdaptation
{
    float brighter; // When the scene got brighter (the target exposure is lower)
    float darker;   // When it got darker
};

/// @brief One frame's ExposureAdaptation: exponential by 'deltaSeconds' at the settings' speeds (1 - e^(-speed * dt)),
///        or 1 for both when it snaps (a fresh "Exposure", a camera cut, the first frame in Auto).
[[nodiscard]] auto exposureAdaptation(float deltaSeconds, const FrameScene::PostProcess& settings, bool snap)
    -> ExposureAdaptation;

/// @brief The exposure after one frame: 'current' moved towards 'target' in log2 space by 'adaptation'. A step of 1
///        is the target, whatever 'current' holds.
[[nodiscard]] auto adaptExposure(float current, float target, ExposureAdaptation adaptation) -> float;

/// @brief The billboard of one point light: its size grows with intensity and scale.
[[nodiscard]] auto makePointLightConstants(const FrameScene::PointLight& light, rhi::DeviceAddress camera)
    -> PointLightConstants;
}
