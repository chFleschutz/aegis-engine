module;
#include <cstdio>

module aegis.test;

import std;
import aegis.core;
import aegis.engine;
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
// The frame whose onFrame reads "Main/Inspect" back: the last frame's, once the scene has settled
constexpr std::uint32_t inspectFrame{ 60 };
constexpr std::uint32_t inspectFrames{ inspectFrame + 1 };

// The full name of the main view's "Inspect"
auto inspectName() -> std::string
{
    return render_graph::scopedName(render_passes::names::mainView, render_passes::names::inspect);
}

// The distinct RGBA8 texels of 'pixels', up to 'limit'
auto distinctTexels(std::span<const std::byte> pixels, std::size_t limit) -> std::size_t
{
    std::set<std::uint32_t> seen;
    for (std::size_t i = 0; i + 3 < pixels.size() && seen.size() < limit; i += 4)
    {
        std::uint32_t texel{ 0 };
        std::memcpy(&texel, pixels.data() + i, sizeof(texel));
        seen.insert(texel);
    }
    return seen.size();
}

// Renders the test scene through the main camera with a render_passes::TextureInspectPass in the main view, showing the
// texture the options name, and reads "Main/Inspect" back once: it must not be one colour.
class InspectShell final : public Shell
{
public:
    InspectShell(const Options& options, std::vector<std::string>& errors) :
        m_errors{ errors },
        m_inspection{
            .name = options.inspect,
            .mip = options.inspectMip,
            .layer = options.inspectLayer,
            .rangeMin = options.inspectRange.first,
            .rangeMax = options.inspectRange.second,
        },
        m_screenshot{ options.screenshot }
    {
    }

    void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) override
    {
        if (view.name != render_passes::names::mainView)
            return;
        // An unknown name would fail the graph's build, which ends the run without saying why
        if (!render_passes::TextureInspectPass::canInspect(graph.declarations(), m_inspection.name))
        {
            fail(std::format("the frame graph creates no texture '{}' the inspection can show", m_inspection.name));
            return;
        }
        graph.add<render_passes::TextureInspectPass>(m_inspection, desc);
    }

    void onFrame(FrameContext& frame) override
    {
        frame.update(frame.world, world::UpdateMode::Play);
        if (m_frame == inspectFrame && !m_failed)
        {
            if (auto checked = check(frame); !checked)
                fail(std::move(checked.error()));
        }
        ++m_frame;
    }

    [[nodiscard]] auto checked() const -> bool { return m_checked; }

private:
    void fail(std::string error)
    {
        if (!m_failed)
            m_errors.push_back(std::move(error));
        m_failed = true;
    }

    auto check(FrameContext& frame) -> std::expected<void, std::string>
    {
        const auto name = inspectName();
        auto pixels = frame.engine.readTexture(name);
        if (!pixels)
            return std::unexpected{ describe(pixels.error()) };
        const auto extent = frame.frameGraph.pool().extent(*frame.frameGraph.declarations().find(name));
        if (!m_screenshot.empty())
        {
            if (auto saved = savePng(m_screenshot, *pixels, extent); !saved)
                return std::unexpected{ saved.error() };
        }
        constexpr std::size_t enough{ 256 };
        const auto distinct = distinctTexels(*pixels, enough);
        if (distinct < 2)
            return std::unexpected{ std::format("'{}' (mip {}, layer {}, range {} to {}) shows as one colour in {}", m_inspection.name, m_inspection.mip,
                m_inspection.layer, m_inspection.rangeMin, m_inspection.rangeMax, name) };
        std::println("--inspect: {} shows '{}' (mip {}, layer {}, range {} to {}) in {}{} colours", name, m_inspection.name, m_inspection.mip,
            m_inspection.layer, m_inspection.rangeMin, m_inspection.rangeMax, distinct == enough ? "at least " : "", distinct);
        m_checked = true;
        return {};
    }

    std::vector<std::string>& m_errors;
    render_passes::TextureInspection m_inspection;
    std::string m_screenshot;
    std::uint32_t m_frame{ 0 };
    bool m_failed{ false };
    bool m_checked{ false };
};
}

auto runInspect(const Options& options) -> int
{
    std::vector<std::string> errors;
    bool checked{ false };
    {
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = inspectExtent.x,
            .height = inspectExtent.y,
            .headless = true,
            .frames = inspectFrames,
            .waitForStartupAssets = true,
            .gpuDriven = options.gpuDriven,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--inspect: failed to create the engine: {}", describe(engine.error()));
            return 1;
        }
        if (options.gpuDriven && !(*engine)->useGpuDrivenRendering())
        {
            std::println("{}", skipMeshShaders);
            return skipExitCode;
        }
        // The game as the launcher starts it, where aegis-test has it (its samples are the project), as runScene does
#ifdef AEGIS_TEST_EXAMPLES
        const auto game = aegis::launch::gameModule();
        const GameModule* const gameModule = &game;
#else
        const GameModule* const gameModule = nullptr;
#endif
        const InspectShell* inspectShell{ nullptr };
        const auto started = (*engine)->start({
            .game = gameModule,
            .createShell = [&](Engine&) {
                auto shell = std::make_unique<InspectShell>(options, errors);
                inspectShell = shell.get();
                return shell;
            },
            .scene = testSceneFile,
        });
        if (!started)
        {
            std::println(stderr, "--inspect: {}", describe(started.error()));
            return 1;
        }
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
        checked = inspectShell && inspectShell->checked();
    }
    if (errors.empty() && !checked)
        errors.push_back("the run ended before the inspected texture was read back");
    for (const auto& error : errors)
        std::println(stderr, "--inspect: {}", error);
    return errors.empty() ? 0 : 1;
}
}
