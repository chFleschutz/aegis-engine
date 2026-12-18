module;
#include <cstdio>

module aegis.test;

import std;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.render_passes;
import aegis.world;

#ifdef AEGIS_TEST_EXAMPLES
// The Examples game's module (AEGIS_GAME_MODULE in games/examples/game.cpp), declared as checks/gameplay.cpp does.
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
// The view the check renders through a camera of its own and reads back
constexpr std::string_view linesViewName{ "Lines" };

// The frames the shell acts in (its onFrame, which reads the frame before), in order
constexpr std::uint32_t cameraFrame{ 1 };  // Places the camera, once the first update has placed the mesh
constexpr std::uint32_t withoutFrame{ 4 }; // Reads the view without lines, then adds the probe line
constexpr std::uint32_t probeFrame{ 6 };   // Checks the probe line shown beside the mesh and dimmed behind it, then turns temporal AA on
constexpr std::uint32_t jitterFrame{ 9 };  // Checks the probe line again over the jittered depth, then draws the shapes
constexpr std::uint32_t shapesFrame{ 12 }; // Checks the shapes changed the view
constexpr std::uint32_t debugLinesFrames{ shapesFrame + 2 };

// The camera stands this many bounding radii from the mesh's center
constexpr float cameraDistance{ 3.0f };
// The probe line reaches this many radii to each side of the center, and is checked this many out, beside the mesh
constexpr float probeReach{ 2.5f };
constexpr float probeShown{ 1.8f };
// Pixels above and below a probe point searched for the line, which is moved onto the middle of a pixel row
constexpr int probeRows{ 2 };
// Pixels to each side of the mesh's center searched for the hidden line, all of them in front of the mesh
constexpr int hiddenColumns{ 16 };
// Behind the mesh the dimmed line must change some pixel's channel by at least this (of 255)
constexpr int hiddenChange{ 8 };

constexpr math::Float4 probeColor{ 0.0f, 1.0f, 0.0f, 1.0f }; // Pure green: fully drawn, it replaces the pixel
constexpr math::Float4 boxColor{ 1.0f, 0.8f, 0.0f, 1.0f };
constexpr math::Float4 sphereColor{ 0.0f, 0.8f, 1.0f, 1.0f };
constexpr math::Float4 gridColor{ 0.5f, 0.5f, 0.5f, 0.6f };
constexpr math::Float4 gridMajorColor{ 0.9f, 0.9f, 0.9f, 0.8f };

// A pixel differs from another when a channel differs by more than this (of 255)
constexpr int pixelDifference{ 24 };
// The shapes must change at least this share of the view's pixels
constexpr double shapesCoverage{ 0.005 };

using Pixels = std::vector<std::byte>;

auto channel(const Pixels& pixels, int x, int y, int c) -> int
{
    return std::to_integer<int>(pixels[(static_cast<std::size_t>(y) * debugLinesExtent.x + static_cast<std::size_t>(x)) * 4 + static_cast<std::size_t>(c)]);
}

// The probe line drawn whole over a pixel: pure green, whatever was under it
auto pureGreen(const Pixels& pixels, int x, int y) -> bool
{
    return channel(pixels, x, y, 1) >= 230 && channel(pixels, x, y, 0) <= 16 && channel(pixels, x, y, 2) <= 16;
}

// What the probe line did around 'at' (a pixel position), 'columns' to each side and probeRows above and below,
// comparing the view with it against the view without it
struct Probe
{
    bool whole{ false }; // Some pixel pure green
    int changed{ 0 };    // The most a pixel's channel changed
};

auto probe(const Pixels& with, const Pixels& without, math::Float2 at, int columns) -> Probe
{
    Probe result;
    const int x = static_cast<int>(at.x);
    const int y = static_cast<int>(at.y);
    for (int row = std::max(y - probeRows, 0); row <= std::min(y + probeRows, static_cast<int>(debugLinesExtent.y) - 1); ++row)
    {
        for (int column = std::max(x - columns, 0); column <= std::min(x + columns, static_cast<int>(debugLinesExtent.x) - 1); ++column)
        {
            result.whole = result.whole || pureGreen(with, column, row);
            for (int c = 0; c < 3; ++c)
                result.changed = std::max(result.changed, std::abs(channel(with, column, row, c) - channel(without, column, row, c)));
        }
    }
    return result;
}

// The share of the pixels in which 'a' and 'b' differ (pixelDifference)
auto changedShare(const Pixels& a, const Pixels& b) -> double
{
    std::size_t changed{ 0 };
    for (std::size_t i = 0; i + 3 < a.size(); i += 4)
    {
        int largest{ 0 };
        for (std::size_t c = 0; c < 3; ++c)
            largest = std::max(largest, std::abs(std::to_integer<int>(a[i + c]) - std::to_integer<int>(b[i + c])));
        changed += largest > pixelDifference ? 1 : 0;
    }
    return static_cast<double>(changed) / static_cast<double>(a.size() / 4);
}

// The test scene's first mesh, as its bounding sphere: in the mesh's space and its transform, and in the world
struct MeshBounds
{
    math::Float3 center;
    float radius{ 0.0f };
    math::Float4x4 transform = math::Float4x4::identity();
    math::Float3 worldCenter;
    float worldRadius{ 0.0f };
};

// Turns temporal AA, and with it the jitter of the views' depth, on or off through its pass's settings
auto setTemporalAa(render_graph::FrameGraph& graph, bool enabled) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "TemporalAaSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "enabled", enabled ? "true" : "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no temporal AA pass" };
}

auto firstMeshBounds(world::Registry& registry) -> std::optional<MeshBounds>
{
    for (auto&& [entity, renderer, global] : registry.view<MeshRenderer, GlobalTransform>().each())
    {
        const auto* mesh = renderer.mesh.get();
        if (!mesh)
            continue;
        const auto& sphere = mesh->bounds();
        const auto& matrix = global.matrix;
        const float scale = std::max({ math::length(matrix.column(0).xyz()), math::length(matrix.column(1).xyz()), math::length(matrix.column(2).xyz()) });
        return MeshBounds{
            .center = sphere.center,
            .radius = sphere.radius,
            .transform = matrix,
            .worldCenter = (matrix * math::Float4{ sphere.center, 1.0f }).xyz(),
            .worldRadius = sphere.radius * scale,
        };
    }
    return std::nullopt;
}

// Renders the test scene into a view of its own through a camera facing its first mesh, with a DebugLinePass drawing
// the shell's lines: a probe line through the mesh, checked shown beside it and dimmed behind its front, then a box and
// a sphere around the mesh and a grid under it, which the last frame (--screenshot) shows.
class DebugLinesShell final : public Shell
{
public:
    explicit DebugLinesShell(std::vector<std::string>& errors) :
        m_errors{ errors }
    {
    }

    [[nodiscard]] auto renderViews() const -> std::vector<RenderView> override
    {
        return { RenderView{ .name = std::string{ linesViewName }, .camera = m_camera, .extent = debugLinesExtent } };
    }

    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override
    {
        graph.add<render_passes::DebugLinePass>(m_lines, desc, view);
    }

    void onFrame(FrameContext& frame) override
    {
        frame.update(frame.world, world::UpdateMode::Play);
        if (!m_failed)
        {
            if (auto stepped = step(frame); !stepped)
            {
                m_errors.push_back(std::move(stepped.error()));
                m_failed = true;
            }
        }
        ++m_frame;
    }

    [[nodiscard]] auto checked() const -> bool { return m_checked; }

private:
    auto step(FrameContext& frame) -> std::expected<void, std::string>
    {
        if (m_frame == 0)
        {
            // Frames that follow one another must agree where no line draws: no jitter until the probe line was checked
            return setTemporalAa(frame.frameGraph, false);
        }
        if (m_frame == cameraFrame)
            return placeCamera(frame.world);
        if (m_frame == withoutFrame)
        {
            auto pixels = frame.engine.readView(linesViewName);
            if (!pixels)
                return std::unexpected{ std::move(pixels.error()) };
            m_without = std::move(*pixels);
            // Through the mesh's center across the view: hidden where it passes behind the mesh's front
            const auto reach = m_right * (m_bounds.worldRadius * probeReach);
            m_lines.line(probeCenter() - reach, probeCenter() + reach, probeColor);
        }
        else if (m_frame == probeFrame)
        {
            auto pixels = frame.engine.readView(linesViewName);
            if (!pixels)
                return std::unexpected{ std::move(pixels.error()) };
            if (auto probed = checkProbe(*pixels, true); !probed)
                return probed;
            // The lines are drawn unjittered; "Depth" now moves by up to a pixel, which debugLineDepthBias absorbs
            return setTemporalAa(frame.frameGraph, true);
        }
        else if (m_frame == jitterFrame)
        {
            auto pixels = frame.engine.readView(linesViewName);
            if (!pixels)
                return std::unexpected{ std::move(pixels.error()) };
            if (auto probed = checkProbe(*pixels, false); !probed)
                return std::unexpected{ std::format("with temporal AA: {}", probed.error()) };
            m_lines.clear();
            m_lines.box(m_bounds.center - math::Float3{ m_bounds.radius }, m_bounds.center + math::Float3{ m_bounds.radius }, m_bounds.transform, boxColor);
            m_lines.sphere(m_bounds.center, m_bounds.radius, m_bounds.transform, sphereColor);
            const auto r = m_bounds.worldRadius;
            m_lines.grid(m_bounds.worldCenter - math::Float3{ 0.0f, 0.0f, r }, r * 3.0f, r * 0.25f, gridColor, 4, gridMajorColor);
        }
        else if (m_frame == shapesFrame)
        {
            auto pixels = frame.engine.readView(linesViewName);
            if (!pixels)
                return std::unexpected{ std::move(pixels.error()) };
            if (const auto share = changedShare(*pixels, m_without); share < shapesCoverage)
                return std::unexpected{ std::format("the box, sphere and grid changed only {:.2f}% of the view's pixels", share * 100.0) };
            m_checked = true;
        }
        return {};
    }

    // Faces the first mesh from the side the main camera sees it from, cameraDistance radii away.
    auto placeCamera(world::World& world) -> std::expected<void, std::string>
    {
        auto& registry = world.registry();
        const auto bounds = firstMeshBounds(registry);
        if (!bounds || bounds->worldRadius <= 0.0f)
            return std::unexpected{ "the scene has no loaded mesh with bounds" };
        m_bounds = *bounds;

        auto toCamera = -math::world::forward<float>;
        if (const auto camera = world.mainCamera(); camera && registry.has<GlobalTransform>(camera))
        {
            const auto offset = registry.get<GlobalTransform>(camera).location() - m_bounds.worldCenter;
            if (math::length(offset) > 1e-3f)
                toCamera = math::normalize(offset);
        }
        const auto position = m_bounds.worldCenter + toCamera * (m_bounds.worldRadius * cameraDistance);
        const auto view = math::viewMatrix(position, -toCamera);
        const auto aspect = static_cast<float>(debugLinesExtent.x) / static_cast<float>(debugLinesExtent.y);
        const auto projection = math::perspective(math::radians(60.0f), aspect, m_bounds.worldRadius * 0.05f, m_bounds.worldRadius * 100.0f);
        m_camera = RenderView::Camera{ .view = view, .projection = projection, .position = position };
        m_viewProjection = projection * view;
        m_right = view.row(0).xyz(); // The camera's x axis in the world: the probe line runs across the view
        // Half a pixel along the camera's y axis at the mesh's distance: the center projects onto the edge between two
        // pixel rows, where a line under two pixels wide covers neither whole
        const float pixel = 2.0f * m_bounds.worldRadius * cameraDistance * std::tan(math::radians(30.0f)) / static_cast<float>(debugLinesExtent.y);
        m_halfPixel = view.row(1).xyz() * (pixel * 0.5f);
        return {};
    }

    // The probe line's center: the mesh's, moved onto the middle of a pixel row
    [[nodiscard]] auto probeCenter() const -> math::Float3
    {
        return m_bounds.worldCenter + m_halfPixel;
    }

    // Where 'point' lands in the view, in pixels
    [[nodiscard]] auto toPixel(math::Float3 point) const -> math::Float2
    {
        const auto clip = m_viewProjection * math::Float4{ point, 1.0f };
        const auto ndc = clip.xy() / clip.w; // y down, as the pixels'
        return { (ndc.x * 0.5f + 0.5f) * static_cast<float>(debugLinesExtent.x), (ndc.y * 0.5f + 0.5f) * static_cast<float>(debugLinesExtent.y) };
    }

    // Beside the mesh the probe line draws whole; around the mesh's center, behind its front, dimmed: none of the pixels
    // turns its own pure green, and (with 'changes', comparing with the unjittered view without it) some change.
    auto checkProbe(const Pixels& with, bool changes) const -> std::expected<void, std::string>
    {
        const auto shown = m_right * (m_bounds.worldRadius * probeShown);
        for (const auto side : { -1.0f, 1.0f })
        {
            const auto at = toPixel(probeCenter() + shown * side);
            if (const auto result = probe(with, m_without, at, 0); !result.whole)
                return std::unexpected{ std::format("beside the mesh, at ({:.1f}, {:.1f}), the probe line is not drawn whole (a channel changed by up to {})",
                    at.x, at.y, result.changed) };
        }
        const auto at = toPixel(probeCenter());
        const auto hidden = probe(with, m_without, at, hiddenColumns);
        if (hidden.whole)
            return std::unexpected{ std::format("behind the mesh, around ({:.1f}, {:.1f}), the probe line is drawn whole: the depth test did not dim it", at.x, at.y) };
        if (!changes)
            return {};
        if (hidden.changed < hiddenChange)
            return std::unexpected{ std::format("behind the mesh, around ({:.1f}, {:.1f}), the probe line does not show (a channel changed by up to {})", at.x, at.y, hidden.changed) };
        std::println("--debug-lines: the probe line is whole beside the mesh and dimmed behind it (a channel changed by up to {} there)", hidden.changed);
        return {};
    }

    std::vector<std::string>& m_errors;
    std::uint32_t m_frame{ 0 };
    bool m_failed{ false };
    bool m_checked{ false };
    render_passes::DebugLines m_lines;
    std::optional<RenderView::Camera> m_camera; // From cameraFrame; the main camera's before
    math::Float4x4 m_viewProjection = math::Float4x4::identity();
    math::Float3 m_right;
    math::Float3 m_halfPixel; // Moves the probe line onto the middle of a pixel row
    MeshBounds m_bounds;
    Pixels m_without;
};
}

auto runDebugLines(const Options& options) -> int
{
    std::vector<std::string> errors;
    bool checked{ false };
    {
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = debugLinesExtent.x,
            .height = debugLinesExtent.y,
            .headless = true,
            .frames = debugLinesFrames,
            .screenshot = options.screenshot,
            .screenshotView = true,
            .gpuDriven = options.gpuDriven,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--debug-lines: failed to create the engine: {}", describe(engine.error()));
            return 1;
        }
        if (options.gpuDriven && !(*engine)->useGpuDrivenRendering())
        {
            std::println("{}", skipMeshShaders);
            return skipExitCode;
        }
#ifdef AEGIS_TEST_EXAMPLES
        // The game's types before its scene loads, as the launcher registers them (as runScene does)
        const auto game = aegis::launch::gameModule();
        if (game.registerTypes)
        {
            auto& types = (*engine)->types();
            if (auto registered = game.registerTypes(types).and_then([&types] { return types.validate(); }); !registered)
            {
                std::println(stderr, "--debug-lines: registering the {} game's types failed: {}", game.name, reflect::describe(registered.error()));
                return 1;
            }
        }
#endif
        auto shell = std::make_unique<DebugLinesShell>(errors);
        const auto& linesShell = *shell;
        (*engine)->setShell(std::move(shell));

        const auto scene = (*engine)->assets().find(testSceneFile);
        if (!scene)
        {
            std::println(stderr, "--debug-lines: '{}' is not in the sample project", testSceneFile);
            return 1;
        }
        if (auto loaded = (*engine)->loadScene(*scene); !loaded)
        {
            std::println(stderr, "--debug-lines: {}", describe(loaded.error()));
            return 1;
        }
        (*engine)->waitForAssets();
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
        checked = linesShell.checked();
    }
    if (errors.empty() && !checked)
        errors.push_back("the run ended before the shapes were checked");
    for (const auto& error : errors)
        std::println(stderr, "--debug-lines: {}", error);
    if (!errors.empty())
        return 1;
    std::println("--debug-lines: the probe line drew whole beside the mesh and dimmed behind it, with and without temporal AA, and the box, sphere and grid changed the view");
    return 0;
}
}
