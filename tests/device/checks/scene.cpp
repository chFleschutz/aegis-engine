module;

#include <imgui.h>
#include <stb/stb_image.h>

module aegis.test;

import std;
import aegis.engine;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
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

// The frames whose pass timings verifyTimings averages: the last ones read back.
constexpr std::size_t timingAverageFrames{ 100 };

// The test's side of the app, for --scene and for a scene check: sets what the --no-... switches and --view-mode ask for in
// the first frame, calls the check's hooks, draws the stats window and checks the frame graph's timings. Failures go to the
// SceneResult; the run carries on.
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
        if (!m_options.viewMode.empty() && m_frame == 0)
        {
            if (auto set = test::setViewMode(frame.frameGraph, m_options.viewMode); !set)
                m_result.errors.push_back(std::format("Setting the view mode failed: {}", set.error()));
        }
        if (m_options.noAmbientOcclusion && m_frame == 0)
        {
            if (auto disabled = test::disableAmbientOcclusion(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling ambient occlusion failed: {}", disabled.error()));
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

    // The views of the next frame's graph, from m_frame.
    [[nodiscard]] auto currentViews() const -> std::vector<RenderView>
    {
        if (m_check)
            return m_check->views(m_frame);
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
    std::uint32_t m_frame{ 0 };                                  // Frames begun so far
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
    const auto* const registered = options.check.empty() ? nullptr : findSceneCheck(options.check);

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
