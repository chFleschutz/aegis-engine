module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
namespace
{
constexpr std::string_view mainView{ "Main" };
// The frames the camera holds in the arcade, moves into the courtyard and holds there (60 per second headless): a quarter
// second each, as Sponza costs 0.3-0.4 s a frame on lavapipe (#602). autoExposureSettings adapts fast enough to converge
// within a hold.
constexpr std::uint32_t autoExposureHoldFrames{ 15 };
constexpr std::uint32_t autoExposureMoveFrames{ 15 };

// The main camera's settings. Reinhard, unlike ACES, inverts exactly (exposedLuminance), and without bloom the frame holds
// only what the meter read. It adapts at 15 per second, not the defaults' 3 and 1, so a quarter second's hold
// (autoExposureHoldFrames) leaves e^-3.75 of what the move left: the courtyard ends within 0.02 EV of middle grey, where
// the default speed up leaves it about 0.9 EV off.
const PostProcess autoExposureSettings{
    .toneMapping = ToneMapping::Reinhard,
    .exposureMode = ExposureMode::Auto,
    .adaptationSpeedUp = 15.0f,
    .adaptationSpeedDown = 15.0f,
    .bloomIntensity = 0.0f,
};

// The sun's intensity, for a courtyard much brighter than its arcades (the scene file's is 1).
constexpr float autoExposureSunIntensity{ 16.0f };

// The EV (log2) of the luminance the frame 'pixels' (RGBA8, gamma encoded with 'gamma', Reinhard tone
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

// Auto exposure (#499): Sponza under a midday sun, the camera held in an arcade, moved into the sunlit courtyard and held
// there.
class AutoExposureCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        m_engine = &engine;
        return {};
    }

    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        auto& registry = world.registry();
        const auto camera = world.mainCamera();
        if (!camera)
            return std::unexpected{ std::format("{} has no main camera", run().scene) };
        registry.add<PostProcess>(camera, autoExposureSettings);

        // A midday sun: the courtyard several stops brighter than the arcades it doesn't reach, so no one fixed exposure puts
        // both near middle grey.
        const auto sun = world.directionalLight();
        if (!sun || !registry.has<DirectionalLight>(sun))
            return std::unexpected{ std::format("{} has no directional light", run().scene) };
        registry.get<DirectionalLight>(sun).intensity = autoExposureSunIntensity;
        // Nearly overhead, so it reaches the courtyard's floor; its forward axis points towards it.
        registry.get<Transform>(sun).rotation = math::Quat::fromAxisAngle(math::world::right<float>, math::radians(88.0f));
        registry.markStaticDirty(sun);
        return {};
    }

    auto beforeUpdate(FrameContext& /*context*/, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        m_camera = autoExposureCamera(frame);
        return checkAutoExposure(frame);
    }

    [[nodiscard]] auto views(std::uint32_t /*frame*/) const -> std::vector<RenderView> override
    {
        return { RenderView{ .name = std::string{ mainView }, .camera = m_camera, .extent = sceneExtent } };
    }

private:
    // This frame's camera. It holds in the arcade along +y, looking down it in the shade of its vaults,
    // for autoExposureHoldFrames, moves (no cut) into the middle of the courtyard over autoExposureMoveFrames, turning
    // down to its sunlit floor, and holds there. Rendered without auto exposure, the arcade averages about -3.7 EV and
    // the courtyard -1.2 EV: 2.5 EV apart, so no one exposure puts both within the check's half stop of middle grey.
    [[nodiscard]] static auto autoExposureCamera(std::uint32_t frame) -> RenderView::Camera
    {
        const math::Float3 arcade{ -8.0f, 4.8f, 1.6f };
        const math::Float3 arcadeForward{ 1.0f, 0.0f, -0.05f };
        const math::Float3 courtyard{ 0.0f, 0.0f, 1.7f };
        const math::Float3 courtyardForward{ 1.0f, 0.0f, -0.8f };
        const auto since = static_cast<float>(frame) - static_cast<float>(autoExposureHoldFrames);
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

    // At the safe point: the view's image of the last frame of the arcade's hold (read the frame after
    // it) and of the run's last but one frame, at least autoExposureHoldFrames into the courtyard's hold, must average
    // within half a stop of middle grey (exposedLuminance) once auto exposure has had the hold to adapt.
    auto checkAutoExposure(std::uint32_t frame) -> std::expected<void, std::string>
    {
        constexpr float tolerance{ 0.5f }; // EV
        const bool arcadeHeld = frame == autoExposureHoldFrames;
        const bool courtyardHeld = frame + 1 == run().frames;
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

    Engine* m_engine{ nullptr };
    std::optional<RenderView::Camera> m_camera; // This frame's
};

const RegisterSceneCheck<AutoExposureCheck> registered{ {
    .name = "auto-exposure",
    .summary = "the frame averages near middle grey in Sponza's arcade and in its sunlit courtyard",
    .frames = 2 * autoExposureHoldFrames + autoExposureMoveFrames + 2, // The courtyard's frame, the last but one, ends a full hold
    .scene = "scenes/sponza.scene",
} };
}
}
