module;
#include <cstdio>

module aegis.test;

import std;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
namespace
{
// The view the check renders through a camera of its own and reads back
constexpr std::string_view gridViewName{ "Grid" };

// The camera stands far from the origin, where the grid's lines must keep their place, looks away from it, a little down,
// and moves only in height
constexpr math::Float2 cameraPlace{ 400.5f, 300.25f };
constexpr float cameraPitch{ 15.0f }; // Degrees below the horizon

// The heights the grid is compared at: a spacing picked by the height alone would change between them, and the lines move
// by less than a tenth of a pixel
constexpr float heightBelow{ 9.999f };
constexpr float heightAbove{ 10.001f };
// The distances ahead of the camera between which the grid must show, at either height
constexpr float bandNear{ 30.0f };
constexpr float bandFar{ 60.0f };

// The frames a change takes to show in the view read back
constexpr std::uint32_t settleFrames{ 3 };
constexpr std::uint32_t gridFrames{ 5 * settleFrames };

// Strong colors, so the lines stand out from the sky behind them
constexpr render_passes::GroundGrid testGrid{
    .visible = true,
    .minorColor = { 0.0f, 1.0f, 0.0f, 0.5f },
    .majorColor = { 0.0f, 1.0f, 0.0f, 1.0f },
    .axisXColor = { 1.0f, 0.0f, 0.0f, 1.0f },
    .axisYColor = { 0.0f, 0.0f, 1.0f, 1.0f },
};

// A pixel differs from another when a channel differs by more than this (of 255)
constexpr int pixelDifference{ 24 };
// The grid changes at least this share of the pixels between bandNear and bandFar
constexpr double bandCoverage{ 0.05 };
// At most this share of the view's pixels differs between the two heights
constexpr double heightDifference{ 0.01 };

using Pixels = std::vector<std::byte>;

// The share of the pixels in the rows from 'firstRow' to before 'endRow' in which 'a' and 'b' differ (pixelDifference)
auto changedShare(const Pixels& a, const Pixels& b, std::uint32_t firstRow, std::uint32_t endRow) -> double
{
    std::size_t changed{ 0 };
    const auto rowBytes = static_cast<std::size_t>(groundGridExtent.x) * 4;
    for (std::size_t i = firstRow * rowBytes; i < endRow * rowBytes; i += 4)
    {
        int largest{ 0 };
        for (std::size_t c = 0; c < 3; ++c)
            largest = std::max(largest, std::abs(std::to_integer<int>(a[i + c]) - std::to_integer<int>(b[i + c])));
        changed += largest > pixelDifference ? 1 : 0;
    }
    return static_cast<double>(changed) / (static_cast<double>(endRow - firstRow) * groundGridExtent.x);
}

auto cameraAt(float height) -> RenderView::Camera
{
    const math::Float3 position{ cameraPlace.x, cameraPlace.y, height };
    const auto ahead = math::normalize(cameraPlace);
    const float pitch = math::radians(cameraPitch);
    const math::Float3 forward{ ahead.x * std::cos(pitch), ahead.y * std::cos(pitch), -std::sin(pitch) };
    const auto aspect = static_cast<float>(groundGridExtent.x) / static_cast<float>(groundGridExtent.y);
    return {
        .view = math::viewMatrix(position, forward),
        .projection = math::perspective(math::radians(60.0f), aspect, 0.1f, 1000.0f),
        .position = position,
    };
}

// The row of the view that shows the ground 'distance' meters ahead of the camera
auto rowAt(const RenderView::Camera& camera, float distance) -> std::uint32_t
{
    const auto ground = cameraPlace + math::normalize(cameraPlace) * distance;
    const auto clip = camera.projection * camera.view * math::Float4{ ground.x, ground.y, 0.0f, 1.0f };
    return static_cast<std::uint32_t>((clip.y / clip.w * 0.5f + 0.5f) * static_cast<float>(groundGridExtent.y));
}

// Renders an empty world into a view of its own with a GroundGridPass: without the grid, then with it from heightBelow and
// from heightAbove, which the last frame (--screenshot) shows.
class GroundGridShell final : public Shell
{
public:
    explicit GroundGridShell(std::vector<std::string>& errors) :
        m_errors{ errors }
    {
    }

    auto onStartup(Engine& /*engine*/, ShellReply& first) -> std::expected<void, EngineError> override
    {
        first.renderViews = currentViews();
        return {};
    }

    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override
    {
        graph.add<render_passes::GroundGridPass>(m_grid, desc, view);
    }

    void onFrame(FrameContext& frame) override
    {
        frame.update(frame.world, world::UpdateMode::Play);
        if (m_frame % settleFrames == 0 && !m_failed)
        {
            if (auto stepped = step(frame.engine, m_frame / settleFrames); !stepped)
            {
                m_errors.push_back(std::move(stepped.error()));
                m_failed = true;
            }
        }
        ++m_frame;
        frame.reply.renderViews = currentViews();
    }

    [[nodiscard]] auto checked() const -> bool { return m_checked; }

private:
    [[nodiscard]] auto currentViews() const -> std::vector<RenderView>
    {
        return { RenderView{ .name = std::string{ gridViewName }, .camera = m_camera, .extent = groundGridExtent } };
    }

    // Reads what the step before set up, then sets up the next
    auto step(Engine& engine, std::uint32_t index) -> std::expected<void, std::string>
    {
        if (index == 0)
            return {};
        auto pixels = engine.readView(gridViewName);
        if (!pixels)
            return std::unexpected{ describe(pixels.error()) };
        if (index == 1)
        {
            m_without = std::move(*pixels);
            m_grid = testGrid;
        }
        else if (index == 2)
        {
            if (auto shown = checkBand(*pixels); !shown)
                return shown;
            m_below = std::move(*pixels);
            m_camera = cameraAt(heightAbove);
        }
        else if (index == 3)
        {
            if (auto shown = checkBand(*pixels); !shown)
                return shown;
            const auto share = changedShare(m_below, *pixels, 0, groundGridExtent.y);
            std::println("--ground-grid: {:.2f}% of the pixels differ between {} m and {} m", share * 100.0, heightBelow, heightAbove);
            if (share > heightDifference)
                return std::unexpected{ std::format("the grid jumps between the heights {} m and {} m", heightBelow, heightAbove) };
            m_checked = true;
        }
        return {};
    }

    // The grid shows on the ground from bandNear to bandFar
    [[nodiscard]] auto checkBand(const Pixels& with) const -> std::expected<void, std::string>
    {
        const auto share = changedShare(with, m_without, rowAt(m_camera, bandFar), rowAt(m_camera, bandNear));
        std::println("--ground-grid: from {} m up the grid changes {:.1f}% of the pixels {} to {} m ahead", m_camera.position.z, share * 100.0, bandNear, bandFar);
        if (share < bandCoverage)
            return std::unexpected{ std::format("from {} m up the grid doesn't reach {} m ahead", m_camera.position.z, bandFar) };
        return {};
    }

    std::vector<std::string>& m_errors;
    std::uint32_t m_frame{ 0 };
    bool m_failed{ false };
    bool m_checked{ false };
    render_passes::GroundGrid m_grid;
    RenderView::Camera m_camera = cameraAt(heightBelow);
    Pixels m_without;
    Pixels m_below;
};
}

auto runGroundGrid(const Options& options) -> int
{
    std::vector<std::string> errors;
    bool checked{ false };
    {
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = groundGridExtent.x,
            .height = groundGridExtent.y,
            .headless = true,
            .frames = gridFrames,
            .screenshot = options.screenshot,
            .waitForStartupAssets = true,
            .screenshotView = true,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--ground-grid: failed to create the engine: {}", describe(engine.error()));
            return 1;
        }
        const GroundGridShell* gridShell{ nullptr };
        const auto started = (*engine)->start({
            .createShell = [&](Engine&) {
                auto shell = std::make_unique<GroundGridShell>(errors);
                gridShell = shell.get();
                return shell;
            },
        });
        if (!started)
        {
            std::println(stderr, "--ground-grid: {}", describe(started.error()));
            return 1;
        }
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
        checked = gridShell && gridShell->checked();
    }
    if (errors.empty() && !checked)
        errors.push_back("the run ended before the grid was checked");
    for (const auto& error : errors)
        std::println(stderr, "--ground-grid: {}", error);
    return errors.empty() ? 0 : 1;
}
}
