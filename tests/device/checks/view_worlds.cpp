module;
#include <cstdio>

module aegis.test;

import std;
import aegis.assets;
import aegis.assets.data;
import aegis.audio;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.render_graph;
import aegis.render_passes;
import aegis.serialize;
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
// The view of the shown world, through its main camera, and the one with a world of its own
constexpr std::string_view mainViewName{ "Main" };
constexpr std::string_view secondViewName{ "Second" };
// The second world: two animated models, one of them the skinned Fox
constexpr std::string_view secondSceneFile{ "scenes/animation.scene" };
constexpr std::string_view mainDocumentFile{ "ui/test.ui" };
constexpr std::string_view secondDocumentFile{ "ui/test_alt.ui" };

// The frame from which no world updates any more, so every later frame renders the same worlds
constexpr std::uint32_t freezeFrame{ 10 };
// The third world's first update, which finds its main camera with the aspect the frame before gave it
constexpr std::uint32_t thirdWorldFrame{ 1 };
// The frame that puts the third world's cube in front of the second one's camera, whose place is known by then
constexpr std::uint32_t cubeFrame{ 3 };
// The frame that starts the sound at the shown world's main camera, whose place its first update gave it, early enough
// for the mixer to settle until freezeFrame
constexpr std::uint32_t soundFrame{ 1 };
constexpr float soundLevel{ 0.5f };
// Where the third world's main camera is: far from the sound, which would be all but silent there
constexpr math::Float3 farAway{ 1000.0f, 0.0f, 0.0f };
// The frames each step takes: the views it asks for reach the frame graph in the next frame, which the one after reads
constexpr std::uint32_t stepFrames{ 2 };

// A change must show in at least this share of a view's pixels
constexpr double changedShare{ 0.01 };

using Pixels = std::vector<std::byte>;

// The share of the pixels in which 'a' and 'b' differ at all
auto differingShare(const Pixels& a, const Pixels& b) -> double
{
    if (a.size() != b.size())
        return 1.0;
    std::size_t differing{ 0 };
    for (std::size_t i = 0; i < a.size(); i += 4)
        differing += std::memcmp(a.data() + i, b.data() + i, 4) != 0 ? 1 : 0;
    return static_cast<double>(differing) / static_cast<double>(a.size() / 4);
}

// A clip whose samples are all soundLevel, so the mix's peak is its volume as it is heard
auto constantClip() -> assets::AssetRef<assets::AudioClip>
{
    auto clip = std::make_shared<assets::AudioClip>();
    clip->channels = 1;
    clip->sampleRate = 48000;
    clip->frames = 48000;
    clip->samples.assign(clip->frames, soundLevel);
    return assets::AssetRef<assets::AudioClip>::ready(assets::AssetId{ 1290 }, std::move(clip));
}

// Turns temporal AA off for the views of 'graph': those with a world of their own read other settings than the main ones
auto disableEveryTemporalAa(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "TemporalAaSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "enabled", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
    }
    return {};
}

// Sets the view mode of the main view's lighting pass, as the editor's view-mode menu does
auto setMainViewMode(render_graph::FrameGraph& graph, std::string_view mode) -> std::expected<void, std::string>
{
    for (const auto& description : graph.describePasses())
    {
        const auto settings = description.pass->settings();
        if (description.scope != mainViewName || !settings || settings->type.name != "LightingSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "viewMode", mode); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ std::format("the view '{}' has no lighting pass", mainViewName) };
}

// The instances the skinning pass of the view 'scope' skinned last frame
auto skinnedIn(const render_graph::FrameGraph& graph, std::string_view scope) -> std::uint32_t
{
    for (const auto& description : graph.describePasses())
    {
        if (const auto* skinning = dynamic_cast<const render_passes::SkinningPass*>(description.pass); skinning && description.scope == scope)
            return skinning->skinnedCount();
    }
    return 0;
}

// Renders the test scene into "Main" and a second world into "Second", a view with a world of its own, and reads both back
// after each change: together and alone, with another view mode, without canvases, with a third world, and with the second
// one destroyed. Nothing done to one view may change the other. While the worlds update, a sound at the shown world's main
// camera must be heard from there, though the third world updates last and its main camera is far away.
class ViewWorldsShell final : public Shell
{
public:
    explicit ViewWorldsShell(std::vector<std::string>& errors) :
        m_errors{ errors }
    {
    }

    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override
    {
        if (auto created = createWorlds(engine); !created)
        {
            m_errors.push_back(std::move(created.error()));
            m_failed = true;
        }
        first.renderViews = currentViews();
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        if (!m_failed)
        {
            // Frames rendered apart must agree: no jitter, whatever the graph was rebuilt for
            auto stepped = disableEveryTemporalAa(frame.frameGraph);
            if (stepped && m_frame == thirdWorldFrame)
                stepped = checkNewCamera();
            if (stepped && m_frame == soundFrame)
                stepped = playSound(frame.world);
            if (stepped && m_frame == cubeFrame)
                placeCube();
            if (stepped && m_frame == freezeFrame)
                stepped = checkSound(frame.engine);
            if (stepped)
                stepped = step(frame);
            if (!stepped)
            {
                m_errors.push_back(std::format("frame {}: {}", m_frame, stepped.error()));
                m_failed = true;
            }
        }
        if (m_frame < freezeFrame)
        {
            for (auto* world : { &frame.world, m_second, m_third })
            {
                if (world && (world != m_third || m_frame >= thirdWorldFrame))
                    frame.update(*world, world::UpdateMode::Play);
            }
        }
        ++m_frame;
        frame.reply.renderViews = currentViews();
        frame.reply.shownCanvases = m_canvases;
    }

    [[nodiscard]] auto checked() const -> bool { return m_checked; }

private:
    [[nodiscard]] auto currentViews() const -> std::vector<RenderView>
    {
        std::vector<RenderView> views;
        if (m_showMain)
            views.push_back({ .name = std::string{ mainViewName }, .extent = viewExtent });
        if (m_drawn)
            views.push_back({ .name = std::string{ secondViewName }, .camera = m_camera, .extent = m_secondExtent, .world = m_drawn });
        return views;
    }

    // The second world, from its scene, and the third, of the engine's cube and a light, and a canvas in each of the first
    // two; Engine::start waits for their assets
    auto createWorlds(Engine& engine) -> std::expected<void, std::string>
    {
        auto& assets = engine.assets();
        const auto scene = assets.id(secondSceneFile);
        if (!scene)
            return std::unexpected{ describe(scene.error()) };
        m_second = &engine.createWorld();
        m_drawn = m_second;
        if (auto loaded = engine.loadScene(*m_second, *scene); !loaded)
            return std::unexpected{ describe(loaded.error()) };

        m_third = &engine.createWorld();
        auto cube = assets.instantiateScene(*m_third, assets::engine::cube, world::Entity{});
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        m_cube = *cube;
        auto& third = m_third->registry();
        m_thirdCamera = third.create("Camera", farAway);
        third.add<Camera>(m_thirdCamera);
        m_third->setMainCamera(m_thirdCamera);
        third.add<DirectionalLight>(third.create("Sun", {}, math::Quat::fromEuler(math::Float3{ math::radians(50.0f), 0.0f, math::radians(30.0f) })));

        for (const auto& [world, file] : { std::pair{ &engine.world(), mainDocumentFile }, std::pair{ m_second, secondDocumentFile } })
        {
            const auto document = assets.id(file);
            if (!document)
                return std::unexpected{ describe(document.error()) };
            auto& registry = world->registry();
            const auto entity = registry.create("Canvas");
            registry.add<UiCanvas>(entity).document = assets.load<serialize::UiDocument>(*document);
            m_secondCanvas = entity; // The last one's
        }
        return {};
    }

    // What the view 'name' showed in the last frame
    static auto read(FrameContext& frame, std::string_view name) -> std::expected<Pixels, std::string>
    {
        auto pixels = frame.engine.readView(name);
        if (!pixels)
            return std::unexpected{ std::format("reading the view '{}' back failed: {}", name, describe(pixels.error())) };
        return std::move(*pixels);
    }

    // That the view 'name' shows what it showed beside the other ('expected' the image of the first step), or, with
    // 'changed', something else
    static auto check(FrameContext& frame, std::string_view name, const Pixels& expected, bool changed, std::string_view what)
        -> std::expected<void, std::string>
    {
        const auto pixels = read(frame, name);
        if (!pixels)
            return std::unexpected{ pixels.error() };
        const auto share = differingShare(*pixels, expected);
        if (changed && share < changedShare)
            return std::unexpected{ std::format("{}: '{}' changed in only {:.3f}% of its pixels", what, name, share * 100.0) };
        if (!changed && share > 0.0)
            return std::unexpected{ std::format("{}: '{}' differs from the two views rendered together in {:.3f}% of its pixels", what, name, share * 100.0) };
        std::println("--view-worlds: {}: '{}' {}", what, name, changed ? std::format("changed in {:.1f}% of its pixels", share * 100.0) : "is the same");
        return {};
    }

    auto checkBoth(FrameContext& frame, bool mainChanged, bool secondChanged, std::string_view what) const -> std::expected<void, std::string>
    {
        return check(frame, mainViewName, m_main, mainChanged, what).and_then([&] {
            return check(frame, secondViewName, m_secondImage, secondChanged, what);
        });
    }

    auto checkBuilds(FrameContext& frame, std::string_view what) const -> std::expected<void, std::string>
    {
        if (const auto builds = frame.presentation.graphBuilds(); builds != m_builds)
            return std::unexpected{ std::format("{} built the frame graph {} times", what, builds - m_builds) };
        return {};
    }

    // Each step checks what the one before it set up, then sets up the next
    auto step(FrameContext& frame) -> std::expected<void, std::string>
    {
        if (m_frame < freezeFrame || (m_frame - freezeFrame) % stepFrames != 0)
            return {};
        switch ((m_frame - freezeFrame) / stepFrames)
        {
        case 0:
            m_secondExtent = sideViewExtent; // The worlds stand still by now: the camera follows without an update
            return {};
        case 1: return throughMainCamera(frame);
        case 2:
        {
            auto main = read(frame, mainViewName);
            auto second = read(frame, secondViewName);
            if (!main || !second)
                return std::unexpected{ !main ? main.error() : second.error() };
            m_main = std::move(*main);
            m_secondImage = std::move(*second);
            if (const auto share = differingShare(m_secondImage, m_throughMain); share > 0.0)
                return std::unexpected{ std::format("'{}' through the shell's copy of its world's main camera differs in {:.3f}% of its pixels", secondViewName, share * 100.0) };
            m_drawn = nullptr;
            return {};
        }
        case 3:
            m_showMain = false;
            m_drawn = m_second;
            return check(frame, mainViewName, m_main, false, "alone");
        case 4:
            m_showMain = true;
            return check(frame, secondViewName, m_secondImage, false, "alone");
        case 5:
            return checkBoth(frame, false, false, "both again").and_then([&] { return setMainViewMode(frame.frameGraph, "Albedo"); });
        case 6:
            m_canvases.kind = CanvasFilter::Kind::None;
            return checkBoth(frame, true, false, "the main view's mode at Albedo").and_then([&] { return setMainViewMode(frame.frameGraph, "SceneColor"); });
        case 7:
            m_canvases.kind = CanvasFilter::Kind::All;
            m_second->registry().get<UiCanvas>(m_secondCanvas).visible = false;
            return checkBoth(frame, true, false, "no canvas of the shown world");
        case 8:
            m_second->registry().get<UiCanvas>(m_secondCanvas).visible = true;
            m_drawn = m_third;
            m_builds = frame.presentation.graphBuilds();
            return checkBoth(frame, false, true, "the second world's canvas hidden");
        case 9:
            m_drawn = m_second;
            return checkBoth(frame, false, true, "a third world").and_then([&] { return checkBuilds(frame, "naming a third world"); });
        case 10:
        {
            auto checked = checkBoth(frame, false, false, "the second world again").and_then([&] { return checkBuilds(frame, "naming the second world again"); });
            // The last frame drew it, and the frame graph still has its view this frame
            frame.engine.destroyWorld(*m_second);
            m_second = nullptr;
            m_drawn = nullptr;
            return checked;
        }
        case 11:
            m_checked = true;
            return check(frame, mainViewName, m_main, false, "the second world destroyed");
        default: return {};
        }
    }

    // Before its world's first update a main camera has its view's aspect, but the identity as its projection, by which
    // viewModelTransform knows that it has none yet
    [[nodiscard]] auto checkNewCamera() const -> std::expected<void, std::string>
    {
        const auto& matrices = m_third->registry().get<CameraMatrices>(m_thirdCamera);
        if (matrices.aspect == CameraMatrices{}.aspect)
            return std::unexpected{ "the main camera of a world that has not updated yet has no aspect of a view" };
        if (matrices.projection != math::Float4x4::identity())
            return std::unexpected{ "the main camera of a world that has not updated yet has a projection" };
        return {};
    }

    // Exactly at the camera: a sound beside it is panned, to about half on each side
    static auto playSound(world::World& shown) -> std::expected<void, std::string>
    {
        auto& registry = shown.registry();
        const auto camera = shown.mainCamera();
        if (!camera)
            return std::unexpected{ "the shown world has no main camera" };
        const auto location = registry.get<GlobalTransform>(camera).location();
        if (!audio::play(registry, constantClip(), { .loop = true, .spatial = true, .position = location }))
            return std::unexpected{ "the sound at the shown world's main camera does not play" };
        return {};
    }

    // The peak of the last frame in which the worlds updated
    static auto checkSound(Engine& engine) -> std::expected<void, std::string>
    {
        const auto peak = engine.audio().stats().peak;
        if (std::abs(peak - soundLevel) > 0.01f)
            return std::unexpected{ std::format("a sound at the shown world's main camera is heard at {:.3f}, expected {:.3f}", peak, soundLevel) };
        std::println("--view-worlds: a sound at the shown world's main camera is heard at {:.3f}", peak);
        return {};
    }

    void placeCube()
    {
        const auto& camera = m_second->registry().get<GlobalTransform>(m_second->mainCamera());
        auto& registry = m_third->registry();
        registry.get<Transform>(m_cube).location = camera.location() + camera.forward() * 4.0f;
        registry.markStaticDirty(m_cube);
    }

    // The second view has rendered through its world's main camera so far: that camera has the view's aspect,
    // though the view got its extent after the world's last update. From here on the shell's copy of it replaces it, for
    // the third world too.
    auto throughMainCamera(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto pixels = read(frame, secondViewName);
        if (!pixels)
            return std::unexpected{ pixels.error() };
        m_throughMain = std::move(*pixels);
        if (skinnedIn(frame.frameGraph, secondViewName) == 0)
            return std::unexpected{ std::format("the skinning pass of '{}' skinned nothing: {} has a skinned model", secondViewName, secondSceneFile) };

        for (const auto& [world, extent] : { std::pair{ &frame.world, viewExtent }, std::pair{ m_second, sideViewExtent } })
        {
            const auto camera = world->mainCamera();
            if (!camera || !world->registry().has<CameraMatrices, GlobalTransform>(camera))
                return std::unexpected{ "a world has no main camera" };
            const auto& matrices = world->registry().get<CameraMatrices>(camera);
            const auto aspect = matrices.aspect;
            const auto wanted = static_cast<float>(extent.x) / static_cast<float>(extent.y);
            if (aspect != wanted)
                return std::unexpected{ std::format("a main camera has the aspect {}, its view {}", aspect, wanted) };
            // The vertical scale over the horizontal one is the aspect the projection was built with
            if (const auto projected = std::abs(matrices.projection[1, 1] / matrices.projection[0, 0]); std::abs(projected - wanted) > 0.001f)
                return std::unexpected{ std::format("a main camera projects at the aspect {}, its view has {}", projected, wanted) };
        }
        m_camera = secondCamera();
        return {};
    }

    // The main camera of the second world, as a shell's camera
    [[nodiscard]] auto secondCamera() const -> RenderView::Camera
    {
        auto& registry = m_second->registry();
        const auto camera = m_second->mainCamera();
        const auto& matrices = registry.get<CameraMatrices>(camera);
        return { .view = matrices.view, .projection = matrices.projection, .position = registry.get<GlobalTransform>(camera).location() };
    }

    std::vector<std::string>& m_errors;
    std::uint32_t m_frame{ 0 };
    bool m_failed{ false };
    bool m_checked{ false };
    world::World* m_second{ nullptr };
    world::World* m_third{ nullptr };
    world::Entity m_secondCanvas;
    world::Entity m_cube;        // In the third world
    world::Entity m_thirdCamera; // Its main camera, far away, which no view renders through
    // What the next frame shows
    bool m_showMain{ true };
    world::World* m_drawn{ nullptr };           // By "Second"; none: no such view
    rhi::Extent2D m_secondExtent{ viewExtent }; // Another aspect than its own until the worlds stand still
    std::optional<RenderView::Camera> m_camera;
    CanvasFilter m_canvases;
    std::uint32_t m_builds{ 0 }; // The frame graphs built before the third world showed
    Pixels m_throughMain;        // "Second" through its world's main camera
    Pixels m_main;               // Both views rendered together
    Pixels m_secondImage;
};
}

auto runViewWorlds(const Options& options) -> int
{
    std::vector<std::string> errors;
    bool checked{ false };
    {
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = viewExtent.x,
            .height = viewExtent.y,
            .headless = true,
            .frames = freezeFrame + 12 * stepFrames,
            .screenshot = options.screenshot,
            .waitForStartupAssets = true,
            .screenshotView = true, // The main view alone, the only one left at the end
            .gpuDriven = options.gpuDriven,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--view-worlds: failed to create the engine: {}", describe(engine.error()));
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
        const ViewWorldsShell* viewShell{ nullptr };
        const auto started = (*engine)->start({
            .game = gameModule,
            .createShell = [&](Engine&) {
                auto shell = std::make_unique<ViewWorldsShell>(errors);
                viewShell = shell.get();
                return shell;
            },
            .scene = testSceneFile,
        });
        if (!started)
        {
            std::println(stderr, "--view-worlds: {}", describe(started.error()));
            return 1;
        }
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
        checked = viewShell && viewShell->checked();
    }
    if (errors.empty() && !checked)
        errors.push_back("the run ended before the last step");
    for (const auto& error : errors)
        std::println(stderr, "--view-worlds: {}", error);
    if (!errors.empty())
        return 1;
    std::println("--view-worlds: two worlds rendered in one frame, each view as it renders alone, heard from the shown one's camera");
    return 0;
}
}
