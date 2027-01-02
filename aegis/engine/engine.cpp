module;

#include <cassert>
#include <cstdlib>

module aegis.engine;

import std;
import aegis.animation;
import aegis.asset_library.gpu;
import aegis.debug_draw;
import aegis.particles;
import aegis.paths;
import aegis.physics;
import aegis.project_file;
import aegis.render_bridge;
import aegis.render_passes;
import aegis.scripting;
import aegis.ui;
import aegis.ui.render;
import :canvas_frames;
import :device_files;
import :frame_limiter;
import :frame_timer;
import :input_router;
import :player_store;
import :world_host;

namespace aegis
{
namespace
{
// A view's "Final" (RGBA16F) between frames: the UI pass samples it
constexpr auto viewFinalState = rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment);

// Fixed, so a headless run does not depend on the machine; one fixed step of the worlds per frame
constexpr float HEADLESS_FRAME_DELTA_SEC{ world::FixedStep::DEFAULT_STEP_SEC };

// The asset library's environment baker: Ibl's pipelines, shared by the copies of the function.
auto environmentBaker(rhi::Device& device) -> std::expected<EnvironmentBaker, std::string>
{
    auto created = render_passes::Ibl::create(device);
    if (!created)
        return std::unexpected{ std::format("failed to create the IBL pipelines: {}", render_graph::describe(created.error())) };
    auto ibl = std::make_shared<render_passes::Ibl>(std::move(*created));
    return [ibl](std::shared_ptr<const assets::Texture> equirect) -> std::expected<EnvironmentBake, std::string> {
        auto bake = ibl->bake(std::move(equirect));
        if (!bake)
            return std::unexpected{ render_graph::describe(bake.error()) };
        // The pipelines outlive the bake that runs them: it goes first, waiting for the GPU if it is not done
        struct Baking
        {
            std::shared_ptr<render_passes::Ibl> ibl;
            render_passes::PendingBake bake;
        };
        auto baking = std::make_shared<Baking>(Baking{ .ibl = ibl, .bake = std::move(*bake) });
        return EnvironmentBake{
            .done = [baking] { return baking->bake.done(); },
            .take = [baking]() -> std::expected<std::shared_ptr<assets::Environment>, std::string> {
                auto environment = baking->bake.take();
                if (!environment)
                    return std::unexpected{ render_graph::describe(environment.error()) };
                return std::move(*environment);
            },
        };
    };
}

// The view of 'views' that renders into the target 'name' (viewTargets names it); null without one
auto viewNamed(const std::vector<RenderView>& views, std::string_view name) -> const RenderView*
{
    const auto view = std::ranges::find_if(views, [&](const RenderView& each) {
        return (each.name.empty() ? render_passes::names::mainView : std::string_view{ each.name }) == name;
    });
    return view != views.end() ? &*view : nullptr;
}

// Whether 'target' draws the shown world: neither the graph, which follows the last reply, nor this frame's 'views' give it
// a world of its own
auto drawsShownWorld(const ViewTarget& target, const std::vector<RenderView>& views) -> bool
{
    const auto* view = viewNamed(views, target.name);
    return !target.ownWorld && !(view && view->world);
}

// A frame scene for as long as its source is bound to it. Neither moves: the source points at the scene.
struct BoundScene
{
    BoundScene(render_passes::FrameScene drawn, render_passes::FrameSceneSource& source) :
        scene{ std::move(drawn) },
        scope{ source.bind(scene) }
    {
    }

    render_passes::FrameScene scene;
    render_passes::FrameSceneSource::Scope scope; // Ends before the scene
};

// The folder the pipeline cache is kept in across runs (AppDesc::pipelineCache, pipelineCacheFolder); empty for none
auto pipelineCacheFolder(const AppDesc& desc) -> std::filesystem::path
{
    return desc.pipelineCache ? desc.pipelineCacheFolder : std::filesystem::path{};
}
}

auto makeError(EngineErrorCode code, std::string message) -> EngineError
{
    return EngineError{ .code = code, .message = std::move(message) };
}

auto assetSources(const AppDesc& desc) -> AssetLibrary::Sources
{
    auto sources = AssetLibrary::Sources::standard();
    if (!desc.project.empty())
    {
        sources.project = desc.project;
        sources.indexFile = desc.project / ".aegis" / "index";
        sources.importCache = paths::cacheOverride().value_or(desc.project / ".aegis" / "cache") / "imported";
    }
    if (!desc.engineContent.empty())
        sources.engineContent = desc.engineContent;
    return sources;
}

auto registerEngineTypes(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    return world::registerComponents(types)
        .and_then([&types] { return serialize::registerComponents(types); })
        .and_then([&types] { return scripting::registerFlyCamera(types); })
        .and_then([&types] { return audio::registerComponents(types); })
        .and_then([&types] { return physics::registerComponents(types); })
        .and_then([&types] { return animation::registerComponents(types); }) // A skinned model's scene names them
        .and_then([&types] { return particles::registerComponents(types); })
        .and_then([&types] { return ui::registerControls(types); })
        .and_then([&types] { return registerUiCanvas(types); })
        .and_then([&types] { return registerPlayerSettings(types); })
        .and_then([&types] { return types.validate(); });
}

auto registerGameTypes(reflect::TypeRegistry& types, const GameModule& game) -> std::expected<void, EngineError>
{
    GameTypes gameTypes{ types };
    if (game.registerTypes)
        game.registerTypes(gameTypes);
    if (auto validated = gameTypes.status().and_then([&types] { return types.validate(); }); !validated)
        return std::unexpected{ makeError(EngineErrorCode::TypesFailed, std::format("Failed to register the types of {}: {}", game.name, reflect::describe(validated.error()))) };
    return {};
}

auto GameShell::onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError>
{
    return rejectShellOptions(engine.desc().shellOptions);
}

void Shell::onQuitRequested(FrameContext& frame, world::World& /*world*/)
{
    frame.engine.quit();
}

void GameShell::onFrame(FrameContext& frame)
{
    frame.update(frame.world, world::UpdateMode::Play);
    frame.reply.gameCursor = frame.engine.windowCursor();
}

auto frameLimitWait(std::uint32_t frameLimit, std::chrono::nanoseconds elapsed) -> std::chrono::nanoseconds
{
    if (frameLimit == 0)
        return std::chrono::nanoseconds::zero();
    const auto interval = std::chrono::nanoseconds{ std::chrono::seconds{ 1 } } / frameLimit;
    return std::max(interval - elapsed, std::chrono::nanoseconds::zero());
}

auto displaySettings(const PlayerSettings& settings) -> DisplaySettings
{
    return {
        .windowMode = settings.fullscreen ? platform::WindowMode::Fullscreen : platform::WindowMode::Windowed,
        .presentMode = settings.vsync ? rhi::PresentMode::Fifo : rhi::PresentMode::Immediate,
        .frameLimit = settings.frameLimit,
    };
}

auto busVolumes(const PlayerSettings& settings) -> std::array<float, 6>
{
    std::array<float, 6> volumes{};
    const auto set = [&volumes](audio::Bus bus, float slider) {
        const auto clamped = std::clamp(slider, 0.0f, 1.0f);
        volumes[std::to_underlying(bus)] = clamped * clamped;
    };
    set(audio::Bus::Master, settings.masterVolume);
    set(audio::Bus::Effects, settings.effectsVolume);
    set(audio::Bus::Music, settings.musicVolume);
    set(audio::Bus::Ambience, settings.ambienceVolume);
    set(audio::Bus::Voice, settings.voiceVolume);
    set(audio::Bus::Ui, settings.uiVolume);
    return volumes;
}

auto withCommandLine(DisplaySettings display, const AppDesc& desc) -> DisplaySettings
{
    display.presentMode = desc.presentMode.value_or(display.presentMode);
    display.frameLimit = desc.frameLimit.value_or(display.frameLimit);
    return display;
}

auto dumpAsset(const AppDesc& desc) -> std::expected<std::string, EngineError>
{
    const auto id = assets::AssetId::parse(desc.dumpAsset);
    if (!id)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("--dump-asset needs an asset ID (16 lowercase hex digits), got '{}'", desc.dumpAsset)) };

    // The development store, scanned as the library's but writing nothing: no sidecars, no evicted entries
    const auto sources = assetSources(desc);
    const auto store = assets::ProjectStore::open({
        .scan = { .roots = { { paths::projectContent(sources.project) }, { sources.engineContent, true } }, .indexFile = sources.indexFile },
        .importCache = sources.importCache,
    });
    if (!store)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, std::format("Failed to scan the assets: {}", assets::describe(store.error()))) };
    auto text = (*store)->dump(*id);
    if (!text)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, assets::describe(text.error())) };
    return std::move(*text);
}

auto developmentPipelineCacheFolder() -> std::filesystem::path
{
    // A Shipping build knows no cache folder unless AEGIS_CACHE_DIR names one: 'pipelines' alone would be a folder of
    // the working directory
    const auto& cache = paths::cache();
    return cache.empty() ? std::filesystem::path{} : cache / "pipelines";
}

auto useDevelopmentProject(AppDesc& desc, const assets::Importer* importer) -> std::expected<void, EngineError>
{
    const auto& project = desc.project.empty() ? paths::project() : desc.project;
    auto file = loadProjectFile(project);
    if (!file)
        return std::unexpected{ makeError(EngineErrorCode::ProjectFailed, std::format("Failed to read the project file {}", file.error())) };
    desc.projectFile = std::move(*file);
    desc.assetStore = [importer](const AssetLibrary::Sources& sources) { return openProjectStore(sources, importer); };
    // Without a project folder (a Shipping build knows none unless AEGIS_PROJECT_DIR names one) the saved folder would
    // be one of the working directory: the run then saves nowhere
    if (desc.saveFolder.empty() && !project.empty())
        desc.saveFolder = paths::saved(project);
    if (desc.pipelineCacheFolder.empty())
        desc.pipelineCacheFolder = developmentPipelineCacheFolder();
    return {};
}

auto useCookedPak(AppDesc& desc, const std::filesystem::path& pak) -> std::expected<void, EngineError>
{
    auto opened = assets::PakStore::open(pak);
    if (!opened)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, std::format("Failed to open the game's pak: {}", assets::describe(opened.error()))) };

    // The project file the cook put in, or the defaults of a project without one
    auto named = (*opened)->readNamed(PROJECT_FILE_NAME);
    if (named)
    {
        const std::string_view text{ reinterpret_cast<const char*>(named->data()), named->size() };
        auto file = parseProjectFile(text);
        if (!file)
            return std::unexpected{ makeError(EngineErrorCode::ProjectFailed, std::format("The project file in '{}' is invalid: {}", pak.string(), serialize::describe(file.error()))) };
        desc.projectFile = std::move(*file);
    }
    else if (named.error().code == assets::ErrorCode::FileNotFound)
        desc.projectFile = {};
    else
        return std::unexpected{ makeError(EngineErrorCode::ProjectFailed, std::format("Failed to read the project file from the pak: {}", assets::describe(named.error()))) };

    // Hands over the store opened here, whatever the folders: the engine asks once
    auto store = std::make_shared<std::unique_ptr<assets::PakStore>>(std::move(*opened));
    desc.assetStore = [store, pak](const AssetLibrary::Sources&) -> std::expected<std::unique_ptr<assets::AssetStore>, AssetLibraryError> {
        if (!*store)
            return makeError(AssetLibraryErrorCode::Unsupported, std::format("The store of the pak '{}' was handed over already", pak.string()));
        return std::unique_ptr<assets::AssetStore>{ std::move(*store) };
    };
    return {};
}

void FrameContext::update(world::World& world, world::UpdateMode mode)
{
    assert(engine.m_host->contains(world) && "FrameContext::update: not one of the engine's worlds");
    auto& updates = reply.updates;
    if (const auto found = std::ranges::find(updates, &world, &ShellReply::WorldUpdate::world); found != updates.end())
        found->mode = mode;
    else
        updates.push_back({ .world = &world, .mode = mode });
}

void FrameContext::render(world::World& world)
{
    assert(engine.m_host->contains(world) && "FrameContext::render: not one of the engine's worlds");
    reply.render = &world;
}

auto FrameContext::instances(const world::World& world) const -> const render_passes::InstanceStore&
{
    assert(engine.m_host->contains(world) && "FrameContext::instances: not one of the engine's worlds");
    return engine.m_host->instances(world);
}

auto Engine::loadScene(assets::AssetId scene) -> std::expected<void, EngineError>
{
    return loadScene(world(), scene);
}

auto Engine::loadScene(world::World& world, assets::AssetId scene) -> std::expected<void, EngineError>
{
    return m_host->loadScene(world, scene);
}

auto Engine::saveGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>
{
    return m_host->saveGame(world, slot);
}

auto Engine::loadGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>
{
    return m_host->loadGame(world, slot);
}

auto Engine::savePlayerData(const reflect::TypeInfo& type) -> std::expected<void, EngineError>
{
    return m_player->savePlayerData(type);
}

auto Engine::runQuitRequests(FrameContext& frame) -> std::vector<world::World*>
{
    auto quitting = m_host->takeQuits();
    for (auto* asked : quitting)
    {
        // An earlier world's quit may have destroyed this one
        if (m_host->contains(*asked))
            m_shell->onQuitRequested(frame, *asked);
    }
    return quitting;
}

void Engine::waitForAssets()
{
    m_host->waitForAssets();
    m_waitForPipelines = true;
}

void Engine::buildScene(const std::function<void(SceneContext& context)>& initialize)
{
    m_host->buildScene(world(), initialize);
}

void Engine::newScene()
{
    m_host->newScene(world());
}

void Engine::setTitle(std::string_view title)
{
    if (m_platform->window)
        m_platform->window->setTitle(title);
}

void Engine::setPresentMode(rhi::PresentMode mode)
{
    m_gpu->renderer->setPresentMode(mode);
}

auto Engine::windowMode() const -> platform::WindowMode
{
    return m_platform->window ? m_platform->window->mode() : platform::WindowMode::Windowed;
}

void Engine::switchWindowMode()
{
    const auto asked = std::exchange(m_askedWindowMode, std::nullopt);
    if (asked && m_platform->window)
        m_platform->window->setMode(*asked);
}

void Engine::applyPlayerSettings()
{
    if (!m_player->appliesSettings())
        return;
    const auto& settings = *gameState().getPlayerData<PlayerSettings>();
    applyDisplay(displaySettings(settings));
    applyVolumes(settings);
}

void Engine::applyDisplay(const DisplaySettings& display)
{
    if (headless())
        return;
    setWindowMode(display.windowMode);
    setPresentMode(display.presentMode);
    setFrameLimit(display.frameLimit);
}

void Engine::applyVolumes(const PlayerSettings& settings)
{
    const auto volumes = busVolumes(settings);
    for (std::size_t bus = 0; bus < volumes.size(); ++bus)
        audio().setBusVolume(static_cast<audio::Bus>(bus), volumes[bus]);
}

void Engine::restoreCursor()
{
    m_input->restoreCursor();
}

auto Engine::contentScale() const -> float
{
    return m_platform->window ? m_platform->window->contentScale() : 1.0f;
}

auto Engine::targetExtent() const -> rhi::Extent2D
{
    return m_gpu->renderer->extent();
}

auto Engine::windowCursor() const -> std::optional<math::Float2>
{
    return m_input->cursor(targetExtent());
}

void Engine::feedCanvasInput(const ui::InputFrame& frame)
{
    m_input->feedCanvases(frame);
}

auto Engine::headlessInput() -> platform::InputState*
{
    return m_input->headlessState();
}

auto Engine::gameState() -> scripting::GameState&
{
    return m_player->gameState();
}

void Engine::beginPlay()
{
    m_player->beginPlay();
}

auto Engine::createWorld() -> world::World&
{
    auto& created = m_host->create();
    // Headless, a fixed step, so a run does not depend on the machine.
    created.clock() = m_desc.headless ? core::FrameClock::fixed(HEADLESS_FRAME_DELTA_SEC) : core::FrameClock::clamped(MAX_FRAME_DELTA_SEC);
    return created;
}

void Engine::destroyWorld(world::World& world)
{
    assert(&world != m_mainWorld && "Engine::destroyWorld: the main world is never destroyed");
    for (auto* reply : { &m_reply, &m_lastReply })
    {
        std::erase_if(reply->updates, [&world](const ShellReply::WorldUpdate& update) { return update.world == &world; });
        std::erase_if(reply->renderViews, [&world](const RenderView& view) { return view.world == &world; });
        if (reply->render == &world)
            reply->render = nullptr;
    }
    // A world created at its address later has other instances, and another camera
    std::erase_if(m_lastRendered, [&world](const auto& last) { return last.second == &world; });
    m_cameraCuts.forget(world);
    m_host->destroy(world);
}

auto buildFrameGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const GraphBuild& game,
    Shell& shell, const CanvasPassSources* canvases, const render_passes::DebugLines* debugLines) -> void
{
    render_passes::addDefaultPasses(graph, desc,
        [&game, &shell, canvases, debugLines](render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& viewDesc, const render_passes::ViewContext& view) {
            // The game's and the shell's passes draw things of the shown world, so another world's view gets neither
            const bool ownWorld = viewDesc.views.view(view.index).ownWorld;
            if (game && !ownWorld)
                game(graph, viewDesc, view);
            else
                render_passes::addScenePasses(graph, viewDesc, view);
            // The debug lines too are the shown world's. A game's own passes may create neither of what the pass reads.
            const auto declares = [&graph, &view](std::string_view name) {
                return graph.declarations().find(render_graph::scopedName(view.name, name)).has_value();
            };
            if (debugLines && !ownWorld && declares(render_passes::names::depth) && declares(render_passes::names::cameraData))
                graph.add<render_passes::DebugLinePass>(*debugLines, viewDesc, view, render_passes::DebugLineNames{ .pass = "Debug Draw", .segments = "DebugDrawSegments" });
            // The shell's overlays draw in the world (debug lines), so under the game's UI, which draws over both
            if (!ownWorld)
                shell.buildGraph(graph, viewDesc, view);
            if (canvases)
                graph.add<ui::CanvasPass>(canvases->source, canvases->atlases, viewDesc.pipelines,
                    ui::CanvasPass::Desc{ .view = view.index, .targetEncodes = viewDesc.targetEncodes() });
        });
}

void Engine::setShell(std::unique_ptr<Shell> shell)
{
    m_shell = shell ? std::move(shell) : std::make_unique<GameShell>();
}

Engine::Engine(const AppDesc& desc) :
    m_desc{ desc },
    m_frameLimiter{ std::make_unique<FrameLimiter>() },
    m_frameLimit{ desc.frameLimit.value_or(0) },
    // One worker fewer than the default, at least one: the main thread keeps a core while a load runs (#784)
    m_jobs{ { .threads = std::max(core::defaultJobThreads(), 2u) - 1 } }
{
}

auto Engine::create(const AppDesc& desc) -> std::expected<std::unique_ptr<Engine>, EngineError>
{
    // Before anything is made: the engine has no store of its own to fall back on
    if (!desc.assetStore)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "The engine needs an asset store (AppDesc::assetStore)") };
    std::unique_ptr<Engine> engine{ new Engine{ desc } };
    if (auto initialized = engine->initialize(); !initialized)
        return std::unexpected{ std::move(initialized.error()) };
    return engine;
}

auto Engine::initialize() -> std::expected<void, EngineError>
{
    // First, so a path that can't be written fails before the window and device are made
    if (!m_desc.frameTimes.empty())
    {
        auto timer = FrameTimer::open(m_desc.frameTimes);
        if (!timer)
            return std::unexpected{ std::move(timer.error()) };
        m_frameTimer = std::move(*timer);
    }
    auto registered = registerEngineTypes(m_types).and_then([] { return render_passes::validatePassSettingsTypes(); });
    if (!registered)
        return std::unexpected{ makeError(EngineErrorCode::TypesFailed, std::format("Failed to register the built-in types: {}", reflect::describe(registered.error()))) };
    auto platform = Platform::create(m_desc);
    if (!platform)
        return std::unexpected{ std::move(platform.error()) };
    m_platform = std::move(*platform);
    // Before the first world, whose systems point at it, and before the project file's input map
    m_input = std::make_unique<InputRouter>(m_platform->window.get(), m_platform->input.get());
    if (m_platform->window)
        m_platform->window->setCloseHandler([this] { return m_shell->canClose(); });
    applyProjectFile();
    auto gpu = Gpu::create(m_desc, m_platform->window.get());
    if (!gpu)
        return std::unexpected{ std::move(gpu.error()) };
    m_gpu = std::move(*gpu);
    if (auto created = createAssets(); !created)
        return created;
    showProjectIcon();
    m_mainWorld = &createWorld();
    auto presentation = Presentation::create({
        .window = m_platform->window.get(),
        .context = *m_gpu->context,
        .device = *m_gpu->device,
        .renderer = *m_gpu->renderer,
        .framesInFlight = FRAMES_IN_FLIGHT,
        .gpuDriven = useGpuDrivenRendering(),
        .jobs = &m_jobs,
        // The game's passes and the shell as they are when the graph is built (setGraphBuild, setShell)
        .declare = [this](render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc) {
            const CanvasPassSources canvases{ .source = m_presentation->canvasSource(), .atlases = m_presentation->glyphAtlases() };
            buildFrameGraph(graph, desc, m_graphBuild, *m_shell, &canvases, debug_draw::enabled ? &m_debugLines : nullptr);
        },
    });
    if (!presentation)
        return std::unexpected{ std::move(presentation.error()) };
    m_presentation = std::move(*presentation);

    log::info("Engine Initialized!");
    log::info("Using {} Driven Rendering{}", useGpuDrivenRendering() ? "GPU" : "CPU", m_desc.headless ? " (headless)" : "");
    log::info("\n\n\n"
              "\t\t\t\t      ###   #######   ######   ####   ###### \n"
              "\t\t\t\t     ## ##  ##       ##    ##   ##   ##    ##\n"
              "\t\t\t\t    ##  ##  ##       ##         ##   ##      \n"
              "\t\t\t\t   ##   ##  ######   ##         ##    ###### \n"
              "\t\t\t\t  ########  ##       ##  ####   ##         ##\n"
              "\t\t\t\t ##     ##  ##       ##    ##   ##   ##    ##\n"
              "\t\t\t\t##      ##  #######   ######   ####   ###### \n"
              "\n\n");
    return {};
}

Engine::~Engine()
{
    // The GPU may still use what the members free. The shell ends first, while the worlds, the frame graph and ImGui
    // still exist; the members then go bottom up. A failed create() leaves the later members empty.
    if (m_gpu)
        m_gpu->device->waitIdle();
    if (m_shellStarted)
        m_shell->onShutdown(); // No shell ends without its start
    m_shell.reset();
    // While the device exists; it holds every pipeline created this run, the shell's and ImGui's included, and those
    // still in creation once they are done.
    if (m_presentation)
        m_presentation->pipelines().waitForCreations();
    if (const auto folder = pipelineCacheFolder(m_desc); m_gpu && !folder.empty())
        savePipelineCache(*m_gpu->device, folder);
}

auto Engine::useGpuDrivenRendering() const -> bool
{
    return m_desc.gpuDriven && m_gpu->device->capabilities().meshShaders;
}

auto Engine::start(const EngineStart& start) -> std::expected<void, EngineError>
{
    assert(!m_started && "Engine::start: runs once, before run()");
    m_started = true;
    const auto* game = start.game;
    // Each step's error keeps its code; what failed goes before its message
    const auto failed = [](std::string_view what, EngineError error) {
        error.message = std::format("{}: {}", what, error.message);
        return std::unexpected{ std::move(error) };
    };

    if (game)
    {
        if (auto registered = registerGameTypes(types(), *game); !registered)
            return std::unexpected{ std::move(registered.error()) };
    }
    // The game state, of the types registered by now, and before the game's world setup, which may read it
    m_player->begin(start.playerSettings);
    for (auto* existing : m_host->all())
        m_player->attach(existing->registry());
    if (game && game->setupWorld)
        m_host->setGameSetup([this, setup = game->setupWorld](world::World& world) { setup(*this, world); });
    setShell(start.createShell ? start.createShell(*this) : nullptr);
    if (game && game->onStartup)
    {
        if (auto started = game->onStartup(*this); !started)
            return failed(std::format("{} failed to start", game->name), std::move(started.error()));
    }
    // After the game's onStartup, which may set a first run's settings
    if (m_player->appliesSettings())
    {
        const auto& settings = *gameState().getPlayerData<PlayerSettings>();
        applyDisplay(withCommandLine(displaySettings(settings), m_desc));
        switchWindowMode(); // Before the scene loads; the first frame resizes the renderer
        applyVolumes(settings);
    }
    if (auto loaded = loadStartupScene(start.scene, game); !loaded)
        return loaded;

    // The startup scene whole before the shell starts, so its options see every entity (--editor-select)
    if (m_desc.waitForStartupAssets)
        waitForAssets();
    // The first frame's last reply, which run() builds the frame graph for
    if (auto started = m_shell->onStartup(*this, m_lastReply); !started)
        return failed("The shell failed to start", std::move(started.error()));
    m_shellStarted = true;
    // And what the shell's onStartup requested
    if (m_desc.waitForStartupAssets)
        waitForAssets();
    return {};
}

auto Engine::loadStartupScene(std::string_view scene, const GameModule* game) -> std::expected<void, EngineError>
{
    // --scene, then the host's, then the game's
    if (!m_desc.scene.empty())
        scene = m_desc.scene;
    else if (scene.empty() && game)
        scene = game->startupScene;
    if (scene.empty())
        return {};
    const auto id = assets().find(scene);
    if (!id)
    {
        const auto project = game ? std::format("the project of {}", game->name) : std::string{ "the project" };
        return std::unexpected{ makeError(EngineErrorCode::SceneFailed, std::format("No scene file '{}' in {}", scene, project)) };
    }
    if (auto loaded = loadScene(*id); !loaded)
        return loaded;
    m_startupScene = *id;
    return {};
}

auto Engine::run() -> int
{
    assert(m_shellStarted && "Engine::run: start() must have succeeded first");
    const bool headless = this->headless();
    auto* window = m_platform->window.get();
    auto& device = *m_gpu->device;
    auto* timer = m_frameTimer.get();
    std::uint32_t frames{ 0 };
    int exitCode{ exitSuccess };

    // Once the game's passes (setGraphBuild) and the shell, with its options, are known (start), for the views the
    // shell's onStartup asked for, which the first frame follows, and for its graph revision, so the first frame
    // rebuilds nothing.
    if (auto created = m_presentation->buildGraph(m_lastReply.renderViews, m_lastReply.graphRevision); !created)
    {
        m_player->runSaveRequests(); // What onStartup asked for
        log::fatal("{}", describe(created.error()));
        return exitFailure;
    }

    if (headless)
        m_clock = core::FrameClock::fixed(HEADLESS_FRAME_DELTA_SEC);
    resetClocks(std::chrono::steady_clock::now());
    while (!m_quit && (headless || !window->shouldClose()) && (m_desc.frames == 0 || frames < m_desc.frames))
    {
        ScopeProfiler frameTime("Frame Time");

        const auto currentFrameBegin = std::chrono::steady_clock::now();
        if (timer)
            timer->begin(currentFrameBegin);

        auto rendered = frame(currentFrameBegin);
        if (!rendered)
        {
            log::fatal("{}", describe(rendered.error()));
            exitCode = exitFailure;
            break;
        }
        if (!*rendered)
            continue; // Minimized
        mark(timer, FrameTimer::Mark::Render);
        if (timer)
        {
            const FrameTimer::Counters counters{
                .waitMs = m_gpu->renderer->waitMs(),
                .uploadBytes = device.queuedUploadBytes(),
                .jobTime = m_jobs.busyTime(),
                .loading = m_assets->jobsInFlight(),
            };
            timer->rendered(frames, counters);
        }
        const double limitMs = limitFrame(currentFrameBegin);
        // Frame Time less this is the CPU's time (the editor's status bar)
        Profiler::instance().addTime("Frame Wait", m_gpu->renderer->waitMs() + limitMs);
        ++frames;
    }
    if (timer)
        timer->finish();         // First: the last frame's time ends here, without the write below
    m_player->runSaveRequests(); // What the last update asked for: there is no next safe point

    device.waitIdle();

    if (exitCode == exitSuccess && !m_desc.screenshot.empty())
    {
        if (auto saved = saveScreenshot(); !saved)
        {
            log::error("Failed to save the screenshot: {}", describe(saved.error()));
            exitCode = exitFailure;
        }
    }
    // Validation errors never throw; like aegis-test, a run that caused one has failed.
    if (const auto errors = rhi::Context::validationErrorCount(); errors > 0)
    {
        log::error("Validation failed: {} errors reported (see stderr)", errors);
        exitCode = exitFailure;
    }
    return exitCode;
}

auto Engine::limitFrame(std::chrono::steady_clock::time_point begin) -> double
{
    if (headless())
        return 0.0; // Its clock is fixed: a wait would only make the run longer
    const auto now = std::chrono::steady_clock::now();
    const auto wait = frameLimitWait(m_frameLimit, now - begin);
    if (wait == std::chrono::nanoseconds::zero())
        return 0.0;
    m_frameLimiter->waitUntil(now + wait);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - now).count();
}

auto Engine::frame(std::chrono::steady_clock::time_point begin) -> std::expected<bool, EngineError>
{
    const bool headless = this->headless();
    auto* window = m_platform->window.get();
    auto& device = *m_gpu->device;
    auto& renderer = *m_gpu->renderer;
    auto* timer = m_frameTimer.get();

    if (!headless)
    {
        window->update();
        if (window->isMinimized())
        {
            window->waitEvents();
            resetClocks(std::chrono::steady_clock::now()); // Not part of the next frame's delta
            return false;
        }
        switchWindowMode();
        if (window->wasResized() || renderer.needsResize())
        {
            if (auto resized = resize(); !resized)
                return std::unexpected{ resized.error() };
        }

        // The shell decided what the game doesn't see in its last reply, from the UI it built last frame.
        m_input->capture(m_lastReply.capture);
        m_platform->input->update();
    }
    // The clock clamps a long frame (a breakpoint, a load) so the UI doesn't get the whole stall; so do the worlds'.
    const float frameTimeSec = m_clock.tick(begin);
    // The graph follows the views and the graph revision the shell asked for last frame, before this frame's UI shows
    // their textures.
    if (auto followed = m_presentation->followViews(m_lastReply.renderViews, m_lastReply.graphRevision); !followed)
        return std::unexpected{ followed.error() };
    mark(timer, FrameTimer::Mark::Events);
    // The safe point: the quits, scene changes and loads scripts asked for last frame run first, so the shell's UI
    // shows the new scenes and the restored worlds. The shell's UI and edits come before the update, so an edit shows
    // this frame. The shell also replies: the worlds that update and the one that renders, the input, the cursor, the
    // canvases and the views; the rest of the frame reads this reply.
    runShell(frameTimeSec);
    mark(timer, FrameTimer::Mark::Shell);
    // A shortcut the shell ran this frame keeps its key from the game's update too.
    if (!headless)
        m_input->capture(m_reply.capture);
    // The cameras the shell's UI asks for this frame; every world's main camera gets the aspect it renders at.
    const auto& views = m_reply.renderViews;
    assert(validViewWorlds(views) && "RenderView::world: one of the engine's worlds, neither the one that renders nor another view's");
    updateCameraAspect(views);
    // The shown world's canvases take the input before its scripts (UiCanvasSystem); what they consume is kept
    // from those scripts in the same update (InputRouter::capture, through CanvasInput::routed).
    prepareCanvasInput(views);
    // Requested assets whose jobs finished are published, then the assets that became ready since the last frame:
    // a static mesh renderer that skipped a pending mesh or material is read again only with its world's whole
    // static set.
    m_assets->update();
    m_host->takePublishedAssets();
    mark(timer, FrameTimer::Mark::Assets);
    // Update: each world's systems run phase by phase, scripts first: they write the transforms, the others
    // derive from them (camera matrices included). In edit mode only the derived ones run.
    updateWorlds(begin);
    mark(timer, FrameTimer::Mark::Worlds);
    // Every world's sounds are heard from the shown world's main camera, whichever worlds updated.
    audio::placeListener(*m_platform->audio, shownWorld().registry());
    // Headless, the sounds advance by the frame's time; either way the finished ones are freed.
    m_platform->audio->advance(frameTimeSec);

    // Rendering: uploads queued this frame (or while loading) go first, on the same queue.
    if (auto flushed = device.flushUploads(); !flushed)
        return std::unexpected{ makeError(EngineErrorCode::DeviceFailed, std::format("Failed to flush uploads: {}", rhi::describe(flushed.error()))) };
    mark(timer, FrameTimer::Mark::Flush);
    // The passes draw the instances, camera, lights and sky of the shown world, and those of each view's own, as each
    // world's last update left them.
    auto& shown = shownWorld();
    RenderedWorlds rendered;
    m_cameraCuts.beginFrame();
    std::vector<render_passes::InstanceStore*> drawnStores{ &syncDrawn({}, shown, rendered) };
    const auto scene = frameScene(shown, *drawnStores.front(), views);
    std::deque<BoundScene> ownScenes; // Bound until the end of this frame's iteration, as 'scene' is below
    const auto& targets = m_presentation->views();
    for (std::uint32_t index = 0; index < targets.size(); ++index)
    {
        if (!targets[index].ownWorld)
            continue;
        auto& source = m_presentation->ownFrameScene(index);
        if (const auto* view = viewNamed(views, targets[index].name); view && view->world)
        {
            auto& instances = syncDrawn(targets[index].name, *view->world, rendered);
            drawnStores.push_back(&instances);
            ownScenes.emplace_back(ownWorldScene(index, *view, instances), source);
        }
        else
        {
            // The graph follows this frame's reply from the next one on: until then the view draws nothing. The passes
            // index the plan's views unchecked.
            ownScenes.emplace_back(render_passes::FrameScene{ .instances = m_noInstances, .views = m_presentation->viewPlan().sceneViews(), .deltaSeconds = m_clock.delta() }, source);
        }
    }
    m_lastRendered = std::move(rendered);
    // The cascades follow the light's count and presence, which a scene load, play mode or an edit changes.
    if (auto followed = m_presentation->followLight(scene.directionalLight); !followed)
        return std::unexpected{ followed.error() };
    // The atlas follows whether a spot or point light casts a shadow, which its castsShadows or the camera changes.
    if (auto followed = m_presentation->followShadowAtlas(scene); !followed)
        return std::unexpected{ followed.error() };
    // The passes read it until the end of this frame's iteration.
    const auto boundScene = m_presentation->frameScene().bind(scene);
    takeDebugLines(shown);
    // The canvases the views show, which the canvas passes draw
    const auto boundCanvases = m_presentation->canvasSource().bind(buildCanvases(shown, views));
    // What recording can't do without (the draw batches' pipelines, buffers grown to the frame's instances and
    // lights) is created before it; failing that ends the run, as a failed frame does.
    // A new draw batch's pipeline is created on a job, and the batch draws from the frame it is done; after
    // waitForAssets, and in every frame of a run that renders the same frames every time, this frame waits for it.
    auto& frameGraph = m_presentation->frameGraph();
    auto& pipelines = m_presentation->pipelines();
    pipelines.setWaitForCreations(std::exchange(m_waitForPipelines, false) || m_desc.waitForStartupAssets);
    auto prepared = frameGraph.prepare();
    pipelines.setWaitForCreations(false);
    if (!prepared)
        return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("Failed to prepare a frame: {}", render_graph::describe(prepared.error()))) };
    mark(timer, FrameTimer::Mark::Prepare);
    std::expected<void, render_graph::Error> materials;
    auto drawn = renderer.renderFrame([this, &frameGraph, &drawnStores, &device, &materials](const aegis::renderer::Renderer::FrameInfo& info) {
        m_lastFrameIndex = info.frameIndex;
        // Each world's store keeps parameter blocks of its own, also for a material both worlds draw
        for (auto* instances : drawnStores)
        {
            materials = instances->updateMaterials(device, info.frameIndex, FRAMES_IN_FLIGHT);
            if (materials)
                materials = instances->updateSkinning(device, info.frameIndex, FRAMES_IN_FLIGHT);
            if (!materials)
                return; // Nothing drawn: the frame fails below
        }
        frameGraph.execute(info.cmd, info.frameIndex, info.target);
        // Recorded: the next frame needs only what changes after this one.
        for (auto* instances : drawnStores)
            instances->endFrame();
        m_cameraCuts.frameDrawn();
    });
    if (!drawn)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, std::format("Failed to render a frame: {}", aegis::renderer::describe(drawn.error()))) };
    if (!materials)
    {
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed,
            std::format("Failed to update the materials or skinning buffers: {}", render_graph::describe(materials.error()))) };
    }
    // The next frame reads it before its shell runs
    m_lastReply = std::exchange(m_reply, {});
    return true;
}

auto Engine::Platform::create(const AppDesc& desc) -> std::expected<std::unique_ptr<Platform>, EngineError>
{
    auto created = std::make_unique<Platform>();
    if (!desc.headless)
    {
        auto window = platform::Window::create({ .title = desc.title, .width = desc.width, .height = desc.height });
        if (!window)
            return std::unexpected{ makeError(EngineErrorCode::WindowFailed, std::format("Failed to create the window: {}", platform::describe(window.error()))) };
        created->window = std::make_unique<platform::Window>(std::move(*window));
        created->input = std::make_unique<platform::Input>(*created->window);
    }
    // Headless runs never open a device, so they behave the same on every machine.
    auto audio = audio::AudioEngine::create({ .device = !desc.headless });
    if (!audio)
        return std::unexpected{ makeError(EngineErrorCode::AudioFailed, std::format("Failed to start the audio: {}", audio::describe(audio.error()))) };
    created->audio = std::move(*audio);
    return created;
}

void Engine::applyProjectFile()
{
    const auto& file = m_desc.projectFile;
    m_input->setMap(file.input);
    // The game's code can still change it, and the editor does
    if (m_platform->window && !file.name.empty())
        m_platform->window->setTitle(file.name);
}

void Engine::showProjectIcon()
{
    const auto& icon = m_desc.projectFile.icon;
    if (!m_platform->window || icon.empty())
        return;
    const auto id = m_assets->id(icon);
    if (!id)
    {
        log::warn("The project's icon is not shown: {}", describe(id.error()));
        return;
    }
    const auto& store = m_assets->store();
    const auto* entry = store.find(*id);
    if (!entry || !entry->key.empty() || assets::importerFor(entry->path) != "texture")
    {
        log::warn("The project's icon '{}' is not shown: it is not an image file", icon);
        return;
    }
    // The texture asset's import, mip 0 of which is the image as it is
    auto loaded = store.loadTexture(*entry, { .name = entry->path, .srgb = assets::textureSrgb(entry->settings, true) });
    if (!loaded)
    {
        log::warn("The project's icon is not shown: {}", assets::describe(loaded.error()));
        return;
    }
    const auto& texture = loaded->texture;
    if (texture.format == assets::TextureFormat::RGBA32Float)
    {
        log::warn("The project's icon '{}' is not shown: it is an HDR image", icon);
        return;
    }
    const auto size = std::size_t{ texture.width } * texture.height * assets::bytesPerTexel(texture.format);
    m_platform->window->setIcon(texture.width, texture.height, std::span{ texture.pixels }.first(size));
}

auto Engine::Gpu::create(const AppDesc& desc, platform::Window* window) -> std::expected<std::unique_ptr<Gpu>, EngineError>
{
    auto created = std::make_unique<Gpu>();
    auto context = rhi::Context::create({ .appName = desc.title.c_str(), .window = window ? window->glfwWindow() : nullptr });
    if (!context)
        return std::unexpected{ makeError(EngineErrorCode::DeviceFailed, std::format("Failed to create the Vulkan context ({})", rhi::describe(context.error()))) };
    created->context = std::move(*context);

    auto device = created->context->createDevice({});
    if (!device)
        return std::unexpected{ makeError(EngineErrorCode::DeviceFailed, std::format("Failed to create the Vulkan device ({})", rhi::describe(device.error()))) };
    created->device = std::move(*device);
    // Before the renderer, which creates the first pipelines. The file is named after the device that was picked.
    if (const auto folder = pipelineCacheFolder(desc); !folder.empty())
        loadPipelineCache(*created->device, folder);

    auto renderer = renderer::Renderer::create({
        .context = *created->context,
        .device = *created->device,
        .window = window,
        .offscreen = { .extent = { desc.width, desc.height } },
        .presentMode = desc.presentMode.value_or(rhi::PresentMode::Mailbox),
    });
    if (!renderer)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, std::format("Failed to create the renderer: {}", renderer::describe(renderer.error()))) };
    created->renderer = std::move(*renderer);
    return created;
}

auto Engine::createAssets() -> std::expected<void, EngineError>
{
    auto bakeEnvironment = environmentBaker(*m_gpu->device);
    if (!bakeEnvironment)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, std::move(bakeEnvironment.error())) };
    auto store = m_desc.assetStore(assetSources(m_desc));
    if (!store)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(store.error())) };
    if (!*store)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, "The asset store factory (AppDesc::assetStore) gave no store") };
    auto assets = AssetLibrary::create(std::move(*store), m_types, &m_jobs);
    if (!assets)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(assets.error())) };
    m_assets.emplace(std::move(*assets));
    if (auto registered = registerGpuAssets(*m_assets, { .device = *m_gpu->device, .bakeEnvironment = std::move(*bakeEnvironment) }); !registered)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(registered.error())) };
    // Before the first world, whose registry points at it
    m_player = std::make_unique<PlayerStore>(PlayerStore::Desc{
        .types = m_types,
        .assets = *m_assets,
        .input = *m_input,
        .projectInput = m_desc.projectFile.input,
        .saveFolder = m_desc.saveFolder,
    });
    m_host = std::make_unique<WorldHost>(WorldHost::Desc{
        .assets = *m_assets,
        .types = m_types,
        .input = *m_input,
        .audio = *m_platform->audio,
        .physics = m_desc.projectFile.physics,
        .player = *m_player,
        .saveFolder = m_desc.saveFolder,
    });
    if (auto registered = registerUiAssetLoaders(*m_assets, m_types); !registered)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(registered.error())) };
    // The default theme's text shares the asset's atlas with the themes that name it, and follows its hot reload
    ui::ControlTree::setDefaultFont(m_assets->load<ui::Font>(assets::engine::defaultFont));
    m_canvasFrames = std::make_unique<CanvasFrameBuilder>(*m_gpu->device);
    return {};
}

auto Engine::resize() -> std::expected<void, EngineError>
{
    auto& renderer = *m_gpu->renderer;
    if (auto resized = renderer.resize(rhi::Extent2D{ m_platform->window->extent() }); !resized)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, std::format("Failed to resize the renderer: {}", renderer::describe(resized.error()))) };
    m_platform->window->resetResized();
    return m_presentation->targetResized();
}

void Engine::prepareCanvasInput(const std::vector<RenderView>& views)
{
    auto& shown = shownWorld();
    const auto update = std::ranges::find(m_reply.updates, &shown, &ShellReply::WorldUpdate::world);
    if (update == m_reply.updates.end() || update->mode != world::UpdateMode::Play)
    {
        m_input->prepareCanvases({ .shell = m_reply.capture });
        return;
    }
    m_input->prepareCanvases({
        .playing = &shown.registry(),
        .shell = m_reply.capture,
        .gameCursor = m_reply.gameCursor,
        .gameView = gameViewExtent(views),
        // The UI's clock, which ticked before this: headless at the fixed delta, so a run's click counts don't depend
        // on the machine
        .time = m_clock.elapsed(),
    });
}

void Engine::runShell(float deltaSeconds)
{
    m_reply = {}; // Each frame's reply starts from the defaults
    m_presentation->beginFrame(m_gpu->renderer->extent(), deltaSeconds);
    FrameContext frame{
        .engine = *this,
        .world = world(),
        .types = m_types,
        .assets = *m_assets,
        .frameGraph = m_presentation->frameGraph(),
        .views = m_presentation->views(),
        .presentation = *m_presentation,
        .renderer = *m_gpu->renderer,
        .deltaSeconds = deltaSeconds,
        .canvasTextFocus = m_input->canvasTextFocus(),
        .reply = m_reply,
    };
    // First, so the data is in its file whatever the quits, scene changes and loads end
    m_player->runSaveRequests();
    if (m_player->takeSettingsRequest())
        applyPlayerSettings();
    // In this order: a world that quits gets no scene change, and a new scene forgets its world's save game load
    const auto quitting = runQuitRequests(frame);
    if (m_host->runSceneRequests(quitting, m_desc.waitForStartupAssets))
        m_waitForPipelines = true; // As after every wait for assets (waitForAssets)
    m_host->runLoadRequests();
    m_shell->onFrame(frame);
    m_presentation->endFrame();
}

void Engine::updateWorlds(core::FrameClock::Clock::time_point now)
{
    for (auto* each : m_host->all())
    {
        const auto update = std::ranges::find(m_reply.updates, each, &ShellReply::WorldUpdate::world);
        if (update == m_reply.updates.end())
            each->clock().reset(now); // It stands still: the time until it updates again is no step
        else
            m_host->update(*each, each->clock().tick(now), update->mode);
    }
}

void Engine::resetClocks(core::FrameClock::Clock::time_point now)
{
    m_clock.reset(now);
    for (auto* each : m_host->all())
        each->clock().reset(now);
}

auto Engine::gameViewExtent(const std::vector<RenderView>& views) const -> rhi::Extent2D
{
    if (const auto* target = gameViewTarget(views))
        return target->extent;
    return m_platform->window ? rhi::Extent2D{ m_platform->window->extent() } : m_gpu->renderer->extent();
}

auto Engine::gameViewTarget(const std::vector<RenderView>& views) const -> const ViewTarget*
{
    // The main camera renders into the first view without a camera of its own, or onto the window.
    const ViewTarget* first{ nullptr };
    for (const auto& target : m_presentation->views())
    {
        if (!drawsShownWorld(target, views))
            continue;
        const auto* view = viewNamed(views, target.name);
        if (!view || !view->camera)
            return &target;
        first = first ? first : &target;
    }
    return first;
}

void Engine::updateCameraAspect(const std::vector<RenderView>& views)
{
    const auto setAspect = [](world::World& world, rhi::Extent2D extent) {
        auto& registry = world.registry();
        const auto mainCamera = world.mainCamera();
        if (extent.y == 0 || !mainCamera || !registry.has<Camera, CameraMatrices>(mainCamera))
            return;
        auto& matrices = registry.get<CameraMatrices>(mainCamera);
        const auto aspect = static_cast<float>(extent.x) / static_cast<float>(extent.y);
        if (matrices.aspect == aspect)
            return;
        matrices.aspect = aspect;
        // The projection too, as CameraSystem builds it: a world that stands still is drawn without an update. Not a new
        // camera's, whose matrices stay the identity until its first LateUpdate, by which viewModelTransform knows it.
        if (matrices.projection == math::Float4x4::identity())
            return;
        const auto& camera = registry.get<Camera>(mainCamera);
        matrices.projection = math::perspective(camera.fov, aspect, camera.near, camera.far);
    };
    const auto gameExtent = gameViewExtent(views);
    for (auto* each : m_host->all())
    {
        auto extent = gameExtent;
        for (const auto& target : m_presentation->views())
        {
            if (const auto* view = viewNamed(views, target.name); target.ownWorld && view && view->world == each && !view->camera)
                extent = target.extent;
        }
        setAspect(*each, extent);
    }
}

auto Engine::validViewWorlds(const std::vector<RenderView>& views) -> bool
{
    std::vector<const world::World*> drawn{ &shownWorld() };
    for (const auto& view : views)
    {
        if (!view.world)
            continue;
        if (!m_host->contains(*view.world) || std::ranges::contains(drawn, view.world))
            return false;
        drawn.push_back(view.world);
    }
    return true;
}

auto Engine::syncDrawn(const std::string& view, world::World& world, RenderedWorlds& rendered) -> render_passes::InstanceStore&
{
    auto& instances = m_host->instances(world);
    // Another world than last frame, or none: the passes' buffers don't hold these instances, so all of them are written
    if (const auto last = m_lastRendered.find(view); last == m_lastRendered.end() || last->second != &world)
        instances.markAllDirty();
    rendered.emplace(view, &world);
    m_host->sync(world);
    return instances;
}

auto Engine::buildCanvases(world::World& shown, const std::vector<RenderView>& views) -> const ui::CanvasFrame&
{
    // Laid out at each main view's extent, the game view's last, as input reads its layout
    const auto* gameView = gameViewTarget(views);
    const auto gameViewName = gameView ? std::string_view{ gameView->name } : std::string_view{};
    std::vector<CanvasFrameBuilder::OtherView> others;
    const auto& targets = m_presentation->views();
    for (std::uint32_t index = 0; index < targets.size(); ++index)
    {
        if (drawsShownWorld(targets[index], views))
            continue;
        // A view that gets or loses its world this frame shows no canvas until the graph follows
        const auto* view = viewNamed(views, targets[index].name);
        others.push_back({ .view = index, .registry = targets[index].ownWorld && view && view->world ? &view->world->registry() : nullptr });
    }
    return m_canvasFrames->build(shown.registry(), m_reply.shownCanvases, m_presentation->viewPlan(), gameViewName, m_gpu->renderer->extent(),
        contentScale(), others);
}

void Engine::takeDebugLines(world::World& shown)
{
    m_debugLines.clear();
    auto* system = shown.registry().context<debug_draw::DebugDrawSystem>();
    if (!system)
        return;
    for (const auto& segment : system->due(shown.registry()))
        m_debugLines.line(segment.from, segment.to, segment.color);
}

void Engine::followCamera(render_passes::FrameScene::View& view, const detail::CameraSource& source)
{
    view.camera->cut = m_cameraCuts.follow(view.name, source, view.camera->cut);
}

auto Engine::ownWorldScene(std::uint32_t index, const RenderView& view, const render_passes::InstanceStore& instances)
    -> render_passes::FrameScene
{
    auto& world = *view.world;
    const auto defaultEnvironment = m_assets->defaultEnvironment(); // As in frameScene
    auto scene = aegis::extractFrameScene(world, instances, m_clock.delta(), defaultEnvironment.get());
    const auto mainCamera = scene.camera(0);
    scene.views = m_presentation->viewPlan().sceneViews();
    auto& target = scene.views[index];
    target.camera = view.camera ? view.camera : mainCamera;
    // The world beside the shell's camera too: showing another world is a cut, moving that camera is not
    if (target.camera)
        followCamera(target, { .world = &world, .mainCamera = view.camera ? world::Entity{} : world.mainCamera(), .ownWorld = true });
    aegis::resolvePostProcess(world, scene);
    return scene;
}

auto Engine::frameScene(world::World& shown, const render_passes::InstanceStore& instances, const std::vector<RenderView>& views)
    -> render_passes::FrameScene
{
    // A Sky that names no environment is drawn with the default one, and so is one whose environment is still pending
    // meanwhile
    const auto defaultEnvironment = m_assets->defaultEnvironment();
    auto scene = aegis::extractFrameScene(shown, instances, m_clock.delta(), defaultEnvironment.get());
    // The views the graph renders, from the plan it was built with. A main view renders through the camera of the
    // shell's view of its name asked for this frame, else the world's main camera; without views of its own (the graph
    // follows the shell's from the next frame) always the main camera, onto the target. One that draws another world has
    // none in this scene.
    const auto mainCamera = scene.camera(0);
    const auto& targets = m_presentation->views();
    scene.views = m_presentation->viewPlan().sceneViews();
    const detail::CameraSource mainSource{ .world = &shown, .mainCamera = shown.mainCamera() };
    for (std::size_t index = 0; index < scene.views.size(); ++index)
    {
        auto& target = scene.views[index];
        if (target.kind != render_passes::ViewKind::Main)
            continue;
        if (!targets.empty() && !drawsShownWorld(targets[index], views)) // The plan's main views are the targets, in order
            continue;
        auto source = mainSource;
        if (targets.empty())
            target.camera = mainCamera;
        else
        {
            const auto* view = viewNamed(views, target.name);
            const bool throughShell = view && view->camera;
            target.camera = throughShell ? view->camera : mainCamera;
            if (throughShell)
                source.mainCamera = {}; // The shown world still: showing another is a cut, moving the shell's camera is not
        }
        if (target.camera)
            followCamera(target, source);
    }
    aegis::resolvePostProcess(shown, scene);
    render_passes::fitShadowViews(scene);
    return scene;
}

auto Engine::readView(std::string_view name) -> std::expected<std::vector<std::byte>, EngineError>
{
    if (!m_gpu || !m_gpu->renderer || !m_presentation)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "Reading a view needs the renderer") };
    const auto& targets = m_presentation->views();
    const auto view = std::ranges::find(targets, name, &ViewTarget::name);
    if (view == targets.end())
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("The frame graph renders no view '{}'", name)) };
    m_gpu->device->waitIdle();
    return readBackRgba8(*m_gpu->device, m_presentation->frameGraph().pool().texture(view->final), view->extent, rhi::Format::RGBA16_SFLOAT,
        viewFinalState);
}

auto Engine::readTexture(std::string_view fullName) -> std::expected<std::vector<std::byte>, EngineError>
{
    if (!m_gpu || !m_gpu->renderer || !m_presentation)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "Reading a texture needs the renderer") };
    auto& graph = m_presentation->frameGraph();
    const auto& declarations = graph.declarations();
    const auto found = declarations.find(fullName);
    const auto* desc = found ? std::get_if<render_graph::TextureDesc>(&declarations.entries()[found->index].info) : nullptr;
    if (!desc)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("The frame graph creates no texture '{}'", fullName)) };
    // After the frame the pair swapped: its current image is the one the next frame writes
    if (desc->lifetime == render_graph::Lifetime::History)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("'{}' is a history pair, which can't be read back", fullName)) };
    if (!core::hasFlag(desc->usage, rhi::ImageUsage::TransferSrc))
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments,
            std::format("'{}' is declared without TransferSrc usage (TextureDesc::usage), which a readback copies with", fullName)) };
    auto& pool = graph.pool();
    if (const auto format = pool.format(*found); format != rhi::Format::RGBA16_SFLOAT)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments,
            std::format("'{}' is {}, not the RGBA16_SFLOAT a texture is read back from", fullName, rhi::formatName(format))) };
    const auto after = graph.accessAfterFrame(*found);
    if (!after)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("No pass of the frame graph accesses '{}'", fullName)) };
    m_gpu->device->waitIdle();
    return readBackRgba8(*m_gpu->device, pool.texture(*found), pool.extent(*found), rhi::Format::RGBA16_SFLOAT, render_graph::detail::toResourceState(*after));
}

auto Engine::readFrame() -> std::expected<std::vector<std::byte>, EngineError>
{
    if (!m_gpu || !m_gpu->renderer)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "Reading the frame needs the renderer") };
    const auto& renderer = *m_gpu->renderer;
    if (!renderer.offscreen() || renderer.targetFormat() != rhi::Format::RGBA8_UNORM)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "Reading the frame needs the headless RGBA8 target") };
    m_gpu->device->waitIdle();
    return readBackRgba8(*m_gpu->device, renderer.offscreenTarget(m_lastFrameIndex), renderer.extent(), rhi::Format::RGBA8_UNORM,
        rhi::ResourceState::colorAttachment);
}

// Reads the offscreen target back (the last frame's slot), the whole frame with the shell's UI over it, or with
// AppDesc::screenshotView each view's target, and writes it as PNG. The device is idle.
auto Engine::saveScreenshot() -> std::expected<void, EngineError>
{
    // The target's format also decides the view's encoding (PostProcessingPass): RGBA8 gets it gamma encoded.
    const auto& renderer = *m_gpu->renderer;
    if (!renderer.offscreen() || renderer.targetFormat() != rhi::Format::RGBA8_UNORM)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "Screenshots need the headless RGBA8 target") };

    const auto write = [](const std::filesystem::path& path, rhi::Extent2D extent, const std::vector<std::byte>& pixels) -> std::expected<void, EngineError> {
        if (auto written = writePng(path, extent, pixels); !written)
            return written;
        log::info("Screenshot saved: {}", path.string());
        return {};
    };

    const auto& targets = m_presentation->views();
    if (targets.empty() || !m_desc.screenshotView)
    {
        const auto pixels = readBackRgba8(*m_gpu->device, renderer.offscreenTarget(m_lastFrameIndex), renderer.extent(), rhi::Format::RGBA8_UNORM,
            rhi::ResourceState::colorAttachment);
        if (!pixels)
            return std::unexpected{ pixels.error() };
        return write(m_desc.screenshot, renderer.extent(), *pixels);
    }
    // One view's goes to the path; several go next to it, each named after its view.
    const std::filesystem::path path{ m_desc.screenshot };
    for (const auto& view : targets)
    {
        const auto pixels = readBackRgba8(*m_gpu->device, m_presentation->frameGraph().pool().texture(view.final), view.extent,
            rhi::Format::RGBA16_SFLOAT, viewFinalState);
        if (!pixels)
            return std::unexpected{ pixels.error() };
        const auto viewPath = targets.size() == 1
                                  ? path
                                  : path.parent_path() / std::format("{}-{}{}", path.stem().string(), view.name, path.extension().string());
        if (auto written = write(viewPath, view.extent, *pixels); !written)
            return written;
    }
    return {};
}
}
