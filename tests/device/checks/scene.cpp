module;

#include <imgui.h>
#include <stb/stb_image.h>

module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.particles;
import aegis.paths;
import aegis.render_bridge;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

#ifdef AEGIS_TEST_EXAMPLES
// The Examples game's module (AEGIS_GAME_MODULE in games/examples/game.cpp), declared as checks/gameplay.cpp does: every
// scene the check loads is one of the samples, the Examples game's project, so it may use the game's scripts.
extern "C++"
{
namespace aegis::launch
{
auto gameModule() -> ::aegis::GameModule;
}
}
#endif

namespace aegis::test
{
namespace
{
// What the shell found, read once the engine (and the shell with it) is gone.
struct SceneResult
{
    std::vector<std::string> errors;
    bool softwareDevice{ false };
    std::vector<ViewTarget> lastViews; // The views the last frame rendered; none: it rendered onto the target
};

constexpr std::string_view mainView{ "Main" };

// The frames whose pass timings verifyTimings averages: the last ones read back.
constexpr std::size_t timingAverageFrames{ 100 };

// --post-process: settings far enough from the defaults that a frame rendered with the defaults fails the reference.
const PostProcess postProcessSettings{
    .toneMapping = ToneMapping::Reinhard,
    .exposure = 1.8f,
    .bloomIntensity = 0.5f,
    .bloomThreshold = 0.5f,
};

// --color-grading: --post-process's settings graded warmer, slightly magenta, flatter in color and darker at the corners.
const PostProcess colorGradingSettings = [] {
    auto settings = postProcessSettings;
    settings.temperature = 4000.0f;
    settings.tint = 0.15f;
    settings.contrast = 1.2f;
    settings.saturation = 0.6f;
    settings.vignetteIntensity = 0.85f;
    return settings;
}();

// --fog: thick enough at the helmet, 3 m away, to tint it, opaque towards the horizon and thinning above it, with a
// glow towards the sun (fogSunYaw, fogSunPitch).
constexpr HeightFog fogSettings{
    .color = { 0.25f, 0.35f, 0.5f },
    .density = 0.06f,
    .heightFalloff = 0.5f,
    .sunIntensity = 3.0f,
};

// --fog: the fog's height, half a meter below the main camera (at Z 0 in the test scene).
constexpr float fogHeight{ -0.5f };

// --fog: where the sun is, so its glow is in the frame: low, right of the helmet. Radians the directional light's
// forward axis (towards the sun) turns from the camera's (+Y) to the right, and up.
constexpr float fogSunYaw{ math::radians(25.0f) };
constexpr float fogSunPitch{ math::radians(8.0f) };

// --post-process-volume: the box volume's settings, which the frame must not show: the camera is out of its blend
// distance (postProcessBoxOffset).
const PostProcess postProcessBoxSettings{
    .bloomIntensity = 2.0f,
};

// --post-process-volume: where the box volume (1 m on each side, blending in over the default 1 m) sits from the main
// camera: 2.5 m from its face, beyond the blend distance.
constexpr math::Float3 postProcessBoxOffset{ 0.0f, 0.0f, 3.0f };

// --auto-exposure: the main camera's settings. Reinhard, unlike ACES, inverts exactly (exposedLuminance), and without
// bloom the frame holds only what the meter read. It adapts at 15 per second, not the defaults' 3 and 1, so a quarter
// second's hold (autoExposureHoldFrames) leaves e^-3.75 of what the move left: the courtyard ends within 0.02 EV of
// middle grey, where the default speed up leaves it about 0.9 EV off.
const PostProcess autoExposureSettings{
    .toneMapping = ToneMapping::Reinhard,
    .exposureMode = ExposureMode::Auto,
    .adaptationSpeedUp = 15.0f,
    .adaptationSpeedDown = 15.0f,
    .bloomIntensity = 0.0f,
};

// --auto-exposure: the sun's intensity, for a courtyard much brighter than its arcades (the scene file's is 1).
constexpr float autoExposureSunIntensity{ 16.0f };

// --auto-exposure: the EV (log2) of the luminance the frame 'pixels' (RGBA8, gamma encoded with 'gamma', Reinhard tone
// mapped) had after exposure, averaged in log2 like the meter, leaving out the darkest and the brightest
// render_passes::exposureHistogramTrim of the pixels. Converged auto exposure puts it at middle grey.
auto exposedLuminance(std::span<const std::byte> pixels, float gamma) -> float
{
    std::vector<float> evs;
    evs.reserve(pixels.size() / 4);
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        math::Float3 linear;
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            // Undo the gamma, then Reinhard (y = x / (1 + x)); a saturated channel counts as just below white.
            const float encoded = std::min(static_cast<float>(std::to_integer<int>(pixels[i + channel])), 254.5f) / 255.0f;
            const float mapped = std::pow(encoded, gamma);
            linear[channel] = mapped / (1.0f - mapped);
        }
        const float luminance = math::dot(linear, math::Float3{ 0.2126f, 0.7152f, 0.0722f });
        evs.push_back(std::log2(std::max(luminance, 1e-6f)));
    }
    std::ranges::sort(evs);
    const auto trimmed = static_cast<std::ptrdiff_t>(static_cast<float>(evs.size()) * render_passes::exposureHistogramTrim);
    const std::span kept{ evs.begin() + trimmed, evs.end() - trimmed };
    return std::accumulate(kept.begin(), kept.end(), 0.0f) / static_cast<float>(kept.size());
}

// The test's side of the app: edits the loaded scene at the safe point (--mirror, --mutate-scene, --post-process), draws the
// stats window and checks the frame graph's timings. With --check it calls the
// check's hooks instead. Failures go to the SceneResult; the run carries on.
class SceneShell final : public Shell
{
public:
    // 'check': --check's, null without one
    SceneShell(const Options& options, SceneCheck* check, SceneResult& result) :
        m_options{ options },
        m_check{ check },
        m_result{ result }
    {
    }

    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override
    {
        m_engine = &engine;
        if (m_check)
            report(m_check->onStartup(engine, first));
        first.renderViews = currentViews(); // The graph follows the view from the first frame on
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        if (m_frame == 0)
        {
            m_result.softwareDevice = frame.frameGraph.pool().device().isSoftware();
            setUp(frame.world, frame.assets);
            if (m_check)
                report(m_check->setUp(frame.world, frame.assets));
        }
        m_result.lastViews.assign(frame.views.begin(), frame.views.end());
        if (m_options.noClusteredLights && m_frame == 0)
        {
            if (auto disabled = test::disableClusteredLights(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling clustered lights failed: {}", disabled.error()));
        }
        if (m_options.noTemporalAa && m_frame == 0)
        {
            if (auto disabled = test::disableTemporalAa(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling temporal AA failed: {}", disabled.error()));
        }
        if (m_options.viewMode && m_frame == 0)
        {
            if (auto set = test::setViewMode(frame.frameGraph, *m_options.viewMode); !set)
                m_result.errors.push_back(std::format("Setting the view mode failed: {}", set.error()));
        }
        if (m_options.noAmbientOcclusion && m_frame == 0)
        {
            if (auto disabled = test::disableAmbientOcclusion(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling ambient occlusion failed: {}", disabled.error()));
        }
        if (m_options.autoExposure)
        {
            m_movingCamera = autoExposureCamera();
            if (auto checked = checkAutoExposure(); !checked)
                m_result.errors.push_back(std::format("Auto exposure check failed: {}", checked.error()));
        }
        if (m_options.movingCamera)
        {
            m_movingCamera = movingCamera();
            if (auto checked = checkCameraCut(); !checked)
                m_result.errors.push_back(std::format("Camera cut check failed: {}", checked.error()));
        }
        if (m_check)
            report(m_check->beforeUpdate(frame, m_frame));
        frame.update(frame.world, world::UpdateMode::Play);
        if (m_check)
            report(m_check->afterUpdate(frame, m_frame));

        buildUi(frame.frameGraph);
        collectTimings(frame.frameGraph);
        if (m_options.frames != 0 && m_frame + 1 == m_options.frames)
            verifyTimings(frame.frameGraph);
        ++m_frame;
        frame.reply.renderViews = currentViews();
    }

    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override
    {
        if (m_check)
            report(m_check->buildGraph(graph, desc, view, m_frame));
    }

    void onShutdown() override
    {
        if (m_check)
            m_check->onShutdown();
    }

private:
    // --check: what one of its hooks returned.
    void report(std::expected<void, std::string> hook)
    {
        if (!hook)
            m_result.errors.push_back(std::format("The check failed at frame {}: {}", m_frame, hook.error()));
    }

    // The views of the next frame's graph, from m_frame and m_movingCamera.
    [[nodiscard]] auto currentViews() const -> std::vector<RenderView>
    {
        if (m_check)
            return m_check->views(m_frame);
        // --post-process: through the main camera into a view, then onto the target, so the frame graph is rebuilt
        // halfway and the last frame shows whether the settings survived it.
        if (m_options.postProcess)
        {
            if (m_options.frames != 0 && m_frame < m_options.frames / 2)
                return { RenderView{ .extent = sceneExtent } };
            return {};
        }
        if (m_options.movingCamera || m_options.autoExposure)
            return { RenderView{ .name = std::string{ mainView }, .camera = m_movingCamera, .extent = sceneExtent } };
        return {};
    }

    // The first frame: the edits the options ask for on the scene as the file left it.
    void setUp(world::World& world, AssetLibrary& library)
    {
        m_world = &world;
        auto& registry = world.registry();

        if (m_options.postProcess || m_options.autoExposure)
        {
            if (const auto camera = world.mainCamera(); !camera)
                m_result.errors.push_back(std::format("{} has no main camera", m_options.sceneFile));
            else if (m_options.postProcessVolume)
            {
                // The settings everywhere from a volume instead of the camera, and a box of a higher priority the
                // camera is out of: the frame matches --post-process's
                const auto everywhere = registry.create("Post Process Volume");
                registry.add<PostProcessVolume>(everywhere, PostProcessVolume{ .unbounded = true });
                registry.add<PostProcess>(everywhere, m_options.colorGrading ? colorGradingSettings : postProcessSettings);
                const auto box = registry.create("Post Process Box", registry.get<Transform>(camera).location + postProcessBoxOffset);
                registry.add<PostProcessVolume>(box, PostProcessVolume{ .priority = 1.0f });
                registry.add<PostProcess>(box, postProcessBoxSettings);
                registry.markStaticDirty(box); // Once the world has begun, a new static entity needs it for its global transform
            }
            else
            {
                auto& settings = registry.add<PostProcess>(camera, m_options.autoExposure   ? autoExposureSettings
                                                                   : m_options.colorGrading ? colorGradingSettings
                                                                                            : postProcessSettings);
                if (!m_options.colorLut.empty())
                {
                    // By its path in the project's content, else in the engine's
                    const auto& store = library.store();
                    auto id = store.find(assets::AssetStore::projectRoot, m_options.colorLut);
                    if (!id)
                        id = store.find(assets::AssetStore::engineRoot, m_options.colorLut);
                    if (!id)
                        m_result.errors.push_back(std::format("--color-lut: no asset at {} in the project's or the engine's content", m_options.colorLut));
                    else
                        settings.colorLut = library.load<assets::Texture>(*id);
                }
            }
        }
        if (m_options.fog)
        {
            const auto fog = registry.create("Height Fog", math::Float3{ 0.0f, 0.0f, fogHeight });
            registry.add<HeightFog>(fog, fogSettings);
            registry.markStaticDirty(fog); // Once the world has begun, a new static entity needs it for its global transform
            if (const auto sun = world.directionalLight(); sun && registry.has<DirectionalLight>(sun))
            {
                registry.get<Transform>(sun).rotation = math::Quat::fromAxisAngle(math::world::up<float>, -fogSunYaw) *
                                                        math::Quat::fromAxisAngle(math::world::right<float>, fogSunPitch);
                registry.markStaticDirty(sun);
            }
            else
                m_result.errors.push_back(std::format("{} has no directional light", m_options.sceneFile));
        }
        if (m_options.autoExposure)
        {
            // A midday sun: the courtyard several stops brighter than the arcades it doesn't reach, so no one fixed
            // exposure puts both near middle grey.
            if (const auto sun = world.directionalLight(); sun && registry.has<DirectionalLight>(sun))
            {
                registry.get<DirectionalLight>(sun).intensity = autoExposureSunIntensity;
                // Nearly overhead, so it reaches the courtyard's floor; its forward axis points towards it.
                registry.get<Transform>(sun).rotation = math::Quat::fromAxisAngle(math::world::right<float>, math::radians(88.0f));
                registry.markStaticDirty(sun);
            }
            else
                m_result.errors.push_back(std::format("{} has no directional light", m_options.sceneFile));
        }
    }

    // --moving-camera: this frame's camera. Until cameraCutFrame it looks at the helmet from in front while moving
    // sideways past it, so the history must follow the motion; from then on it stands still behind the scene facing
    // away from it, at the sky alone, and its first frame there is a cut.
    [[nodiscard]] auto movingCamera() const -> RenderView::Camera
    {
        const auto aspect = static_cast<float>(sceneExtent.x) / static_cast<float>(sceneExtent.y);
        const auto projection = math::perspective(math::radians(60.0f), aspect, 0.1f, 1000.0f);
        const bool cut = m_frame >= cameraCutFrame;
        const math::Float3 position = cut ? math::Float3{ 0.0f, -6.0f, 0.5f }
                                          : math::Float3{ -0.6f + 0.03f * static_cast<float>(m_frame), -3.0f, 0.0f };
        const auto forward = cut ? -math::world::forward<float> : math::world::forward<float>;
        return RenderView::Camera{
            .view = math::viewMatrix(position, forward),
            .projection = projection,
            .position = position,
            .cut = m_frame == cameraCutFrame,
        };
    }

    // --moving-camera, at the safe point: the view's image of the frame of the cut (read the frame after it) must match
    // the one cameraCutSettleFrames later, once the history converged. The sky alone has no edges to accumulate, so
    // only history kept from the helmet before the cut can tell them apart.
    auto checkCameraCut() -> std::expected<void, std::string>
    {
        constexpr int tolerance{ 2 };            // Per channel, of 255: the fp16 history rounds a little differently
        constexpr double maxDiffering{ 0.0001 }; // The share of pixels allowed past it: kept history shows in ~0.1%
        if (m_frame != cameraCutFrame + 1 && m_frame != cameraCutFrame + cameraCutSettleFrames + 1)
            return {};
        auto pixels = m_engine->readView(mainView);
        if (!pixels)
            return std::unexpected{ std::format("reading the view back failed: {}", describe(pixels.error())) };
        if (m_frame == cameraCutFrame + 1)
        {
            m_afterCut = std::move(*pixels);
            return {};
        }
        if (pixels->size() != m_afterCut.size())
            return std::unexpected{ std::format("the settled frame has {} bytes, the frame after the cut {}", pixels->size(), m_afterCut.size()) };
        std::size_t differing{ 0 };
        int largest{ 0 };
        for (std::size_t i = 0; i < pixels->size(); i += 4)
        {
            int difference{ 0 };
            for (std::size_t channel = 0; channel < 3; ++channel)
                difference = std::max(difference, std::abs(std::to_integer<int>((*pixels)[i + channel]) - std::to_integer<int>(m_afterCut[i + channel])));
            largest = std::max(largest, difference);
            differing += difference > tolerance ? 1 : 0;
        }
        const auto total = pixels->size() / 4;
        if (static_cast<double>(differing) > maxDiffering * static_cast<double>(total))
            return std::unexpected{ std::format("the frame after the cut differs from the one {} frames later in {} of {} pixels by more than {} (up to {}): history from before the cut",
                cameraCutSettleFrames, differing, total, tolerance, largest) };
        std::println("Camera cut verified: the frame after the cut matches the one {} frames later ({} of {} pixels differ by more than {}, up to {})",
            cameraCutSettleFrames, differing, total, tolerance, largest);
        return {};
    }

    // --auto-exposure: this frame's camera. It holds in the arcade along +y, looking down it in the shade of its vaults,
    // for autoExposureHoldFrames, moves (no cut) into the middle of the courtyard over autoExposureMoveFrames, turning
    // down to its sunlit floor, and holds there. Rendered without auto exposure, the arcade averages about -3.7 EV and
    // the courtyard -1.2 EV: 2.5 EV apart, so no one exposure puts both within the check's half stop of middle grey.
    [[nodiscard]] auto autoExposureCamera() const -> RenderView::Camera
    {
        const math::Float3 arcade{ -8.0f, 4.8f, 1.6f };
        const math::Float3 arcadeForward{ 1.0f, 0.0f, -0.05f };
        const math::Float3 courtyard{ 0.0f, 0.0f, 1.7f };
        const math::Float3 courtyardForward{ 1.0f, 0.0f, -0.8f };
        const auto since = static_cast<float>(m_frame) - static_cast<float>(autoExposureHoldFrames);
        const float moved = std::clamp(since / static_cast<float>(autoExposureMoveFrames), 0.0f, 1.0f);
        const auto position = arcade + (courtyard - arcade) * moved;
        const auto forward = arcadeForward + (courtyardForward - arcadeForward) * moved;
        const auto aspect = static_cast<float>(sceneExtent.x) / static_cast<float>(sceneExtent.y);
        return RenderView::Camera{
            .view = math::viewMatrix(position, forward),
            .projection = math::perspective(math::radians(60.0f), aspect, 0.1f, 1000.0f),
            .position = position,
        };
    }

    // --auto-exposure, at the safe point: the view's image of the last frame of the arcade's hold (read the frame after
    // it) and of the run's last but one frame, at least autoExposureHoldFrames into the courtyard's hold, must average
    // within half a stop of middle grey (exposedLuminance) once auto exposure has had the hold to adapt.
    auto checkAutoExposure() -> std::expected<void, std::string>
    {
        constexpr float tolerance{ 0.5f }; // EV
        const bool arcadeHeld = m_frame == autoExposureHoldFrames;
        const bool courtyardHeld = m_frame + 1 == m_options.frames;
        if (!arcadeHeld && !courtyardHeld)
            return {};
        auto pixels = m_engine->readView(mainView);
        if (!pixels)
            return std::unexpected{ std::format("reading the view back failed: {}", describe(pixels.error())) };
        const auto* where = arcadeHeld ? "arcade" : "courtyard";
        const float grey = std::log2(render_passes::middleGrey);
        const float ev = exposedLuminance(*pixels, autoExposureSettings.gamma);
        if (std::abs(ev - grey) > tolerance)
            return std::unexpected{ std::format("the {} averages {:.2f} EV, {:+.2f} EV from middle grey ({:.2f} EV), more than {} EV off", where, ev, ev - grey, grey, tolerance) };
        std::println("Auto exposure verified in the {}: the frame averages {:.2f} EV, {:+.2f} EV from middle grey", where, ev, ev - grey);
        return {};
    }

    // The UI pass's input: one window, so a screenshot shows ImGui drawn over the scene.
    void buildUi(const render_graph::FrameGraph& frameGraph) const
    {
        if (m_options.noOverlay)
            return;
        ImGui::SetNextWindowPos(ImVec2{ 10.0f, 10.0f });
        ImGui::Begin("aegis-test", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::Text("Frame graph: %d passes", static_cast<int>(frameGraph.passes().size()));
        for (const auto& timing : frameGraph.timings())
            ImGui::Text("%-20s %.3f ms", timing.name.c_str(), timing.gpuMs);
        ImGui::End();
    }

    // The frame graph's timings, once per frame: those of the frame it read back last (framesInFlight frames earlier),
    // none before its first readback. Keeps the last timingAverageFrames of them.
    void collectTimings(const render_graph::FrameGraph& frameGraph)
    {
        const auto timings = frameGraph.timings();
        if (timings.empty())
            return;
        m_timings.emplace_back(timings.begin(), timings.end());
        if (m_timings.size() > timingAverageFrames)
            m_timings.pop_front();
    }

    // The frame graph's own per-pass timestamps: one entry per pass, read back once complete. Prints each pass's times
    // in the last frame read back, and averaged over the frames collectTimings kept that ran a pass of its name.
    void verifyTimings(const render_graph::FrameGraph& frameGraph)
    {
        const auto timings = frameGraph.timings();
        if (timings.size() != frameGraph.passes().size())
            m_result.errors.push_back(std::format("Pass timings failed: {} timings for {} passes", timings.size(), frameGraph.passes().size()));
        std::println("  Pass timings of the last frame read back (average of the last {} read back)", m_timings.size());
        for (const auto& [name, gpuMs, cpuMs] : timings)
        {
            double gpuSum{ 0.0 };
            double cpuSum{ 0.0 };
            std::size_t count{ 0 };
            for (const auto& frame : m_timings)
            {
                const auto pass = std::ranges::find(frame, name, &render_graph::PassTiming::name);
                if (pass == frame.end())
                    continue;
                gpuSum += pass->gpuMs;
                cpuSum += pass->cpuMs;
                ++count;
            }
            const auto samples = static_cast<double>(std::max<std::size_t>(count, 1));
            std::println("  {:<26} GPU {:7.4f} ms ({:7.4f})  CPU {:7.4f} ms ({:7.4f})", name, gpuMs, gpuSum / samples, cpuMs, cpuSum / samples);
        }
    }

    const Options& m_options;
    SceneCheck* m_check; // --check's, null without one
    SceneResult& m_result;
    Engine* m_engine{ nullptr };
    world::World* m_world{ nullptr };
    std::uint32_t m_frame{ 0 };                                  // Frames begun so far
    std::optional<RenderView::Camera> m_movingCamera;            // --moving-camera, --auto-exposure: this frame's camera
    std::vector<std::byte> m_afterCut;                           // --moving-camera: the view's image of the cut's frame
    std::deque<std::vector<render_graph::PassTiming>> m_timings; // The last frames' pass timings (collectTimings)
};

// Headless: the last frame, as the engine saved it, is drawn (not one flat color), has the size it should have, matches
// the image of --reference or --compare, if given, and passes 'check' (SceneCheck::verify), if there is one. 'what' it
// shows, the target or a view, is for the messages.
auto verifyFrame(const Options& options, SceneCheck* check, const std::filesystem::path& file, rhi::Extent2D extent, std::string_view what, bool softwareDevice)
    -> std::expected<void, std::string>
{
    int width{ 0 };
    int height{ 0 };
    int channels{ 0 };
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> image{
        stbi_load(file.string().c_str(), &width, &height, &channels, 4), &stbi_image_free
    };
    if (!image)
        return std::unexpected{ std::format("failed to read the frame '{}'", file.string()) };
    if (std::cmp_not_equal(width, extent.x) || std::cmp_not_equal(height, extent.y))
        return std::unexpected{ std::format("the frame is {}x{}, the {} {}x{}", width, height, what, extent.x, extent.y) };
    const auto pixels = std::as_bytes(std::span{ image.get(), std::size_t{ extent.x } * extent.y * 4 });

    if (!options.compare.empty())
    {
        if (auto matched = compareToReference(options, pixels, extent, softwareDevice); !matched)
            return matched;
    }

    if (check)
    {
        if (auto verified = check->verify(pixels, extent); !verified)
            return verified;
    }

    const auto texel = [&](std::uint32_t x, std::uint32_t y) {
        const auto offset = (std::size_t{ y } * extent.x + x) * 4;
        return std::array{ pixels[offset], pixels[offset + 1], pixels[offset + 2] };
    };
    if (texel(extent.x / 2, extent.y / 2) == texel(0, 0))
        return std::unexpected{ "the scene frame's centre and corner have the same color" };
    std::println("Offscreen scene frame verified: {}x{} {} read back, not uniform", extent.x, extent.y, what);
    return {};
}
}

auto disableTemporalAa(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "TemporalAaSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "enabled", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no temporal AA pass" };
}

auto disableClusteredLights(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "LightingSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "clusteredLights", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no lighting pass" };
}

auto setViewMode(render_graph::FrameGraph& graph, std::string_view mode) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "LightingSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "viewMode", mode); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no lighting pass" };
}

auto disableAmbientOcclusion(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "AmbientOcclusionSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "enabled", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no ambient occlusion pass" };
}

auto runScene(const Options& options) -> int
{
    const auto* const registered = options.check ? findSceneCheck(*options.check) : nullptr;

    // Headless, the engine saves the last frame for the checks: to --screenshot, or to a file of its own.
    std::filesystem::path frameFile;
    if (options.headless)
    {
        frameFile = options.screenshot;
        if (frameFile.empty())
            frameFile = std::filesystem::temp_directory_path() / std::format("aegis-test-{:016x}.png", std::random_device{}() * 0x100000001ull);
    }

    auto engine = createTestEngine({
        .title = "aegis-test",
        .width = sceneExtent.x,
        .height = sceneExtent.y,
        .headless = options.headless,
        .frames = options.frames,
        .screenshot = frameFile.string(),
        // Every frame sees the scene's assets, windowed too, so the checks are deterministic
        .waitForStartupAssets = !registered || !registered->info.loadsInBackground,
        .screenshotView = true,
        .gpuDriven = options.gpuDriven,
        .pipelineCache = false,
    });
    if (!engine)
    {
        std::println("Failed to create the engine\n{}", describe(engine.error()));
        return exitFailure;
    }
    if (options.gpuDriven && !(*engine)->useGpuDrivenRendering())
    {
        std::println("{}", skipMeshShaders);
        return skipExitCode;
    }

    SceneResult result;
    // Outlives the engine, for afterRun and verify
    std::unique_ptr<SceneCheck> check;
    if (registered)
    {
        check = registered->create();
        check->startRun({ .frames = options.frames, .gpuDriven = options.gpuDriven, .scene = options.sceneFile, .slotsBefore = (*engine)->assets().slotCount() });
    }
    // The game as the launcher starts it, where aegis-test has it (its samples are the project)
#ifdef AEGIS_TEST_EXAMPLES
    const auto game = aegis::launch::gameModule();
    const GameModule* const gameModule = &game;
#else
    const GameModule* const gameModule = nullptr;
#endif
    const auto started = (*engine)->start({
        .game = gameModule,
        .createShell = [&](Engine&) { return std::make_unique<SceneShell>(options, check.get(), result); },
        .scene = options.sceneFile,
    });
    if (!started)
    {
        std::println("{}", describe(started.error()));
        return exitFailure;
    }

    auto exitCode = (*engine)->run();
    engine->reset(); // The shell has finished with the result
    for (const auto& error : result.errors)
    {
        std::println("{}", error);
        exitCode = exitFailure;
    }
    if (check)
    {
        if (auto finished = check->afterRun(); !finished)
        {
            std::println("The check failed after the run: {}", finished.error());
            exitCode = exitFailure;
        }
    }
    if (options.headless && exitCode == exitSuccess)
    {
        const auto& views = result.lastViews;
        if (views.size() > 1)
        {
            // One screenshot per view, named after it.
            for (const auto& view : views)
            {
                const auto file = frameFile.parent_path() / std::format("{}-{}{}", frameFile.stem().string(), view.name, frameFile.extension().string());
                if (auto verified = verifyFrame(options, check.get(), file, view.extent, "view", result.softwareDevice); !verified)
                {
                    std::println("Offscreen frame check failed for the view '{}': {}", view.name, verified.error());
                    exitCode = exitFailure;
                }
                if (options.screenshot.empty())
                {
                    std::error_code ignored;
                    std::filesystem::remove(file, ignored);
                }
            }
        }
        else if (auto verified = verifyFrame(options, check.get(), frameFile, views.empty() ? sceneExtent : views.front().extent,
                     views.empty() ? "target" : "view", result.softwareDevice);
            !verified)
        {
            std::println("Offscreen frame check failed: {}", verified.error());
            exitCode = exitFailure;
        }
    }
    if (options.headless && options.screenshot.empty())
    {
        std::error_code ignored;
        std::filesystem::remove(frameFile, ignored);
    }
    return exitCode;
}
}
