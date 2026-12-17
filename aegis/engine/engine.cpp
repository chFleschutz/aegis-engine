module;

#include <cassert>
#include <cstdlib>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

module aegis.engine;

import std;
import aegis.animation;
import aegis.asset_library.gpu;
import aegis.paths;
import aegis.physics;
import aegis.project_file;
import aegis.render_passes;
import aegis.scripting;
import aegis.ui;
import aegis.ui.render;
import :canvas_frames;

namespace aegis
{
namespace
{
// What ScriptContext::spawn instantiates through: the engine's asset library and types.
class AssetSpawner final : public scripting::Spawner
{
public:
    AssetSpawner(AssetLibrary& assets, const reflect::TypeRegistry& types) :
        m_assets(assets),
        m_types(types)
    {
    }

    auto spawn(world::World& world, assets::AssetId scene, world::Entity parent, std::uint64_t holderId)
        -> std::expected<world::Entity, std::string> override
    {
        auto holder = m_assets.instantiateScene(world, m_types, scene, parent, holderId);
        if (!holder)
            return std::unexpected{ describe(holder.error()) };
        return *holder;
    }

private:
    AssetLibrary& m_assets;
    const reflect::TypeRegistry& m_types;
};

// What ScriptContext::saveGame saves through: the engine's saveGame. The engine runs the loads itself
// (Engine::runLoadRequests).
class EngineSaveGames final : public scripting::SaveGames
{
public:
    explicit EngineSaveGames(Engine& engine) :
        m_engine(engine)
    {
    }

    auto save(world::World& world, std::string_view slot) -> std::expected<void, std::string> override
    {
        auto saved = m_engine.saveGame(world, slot);
        if (!saved)
            return std::unexpected{ describe(saved.error()) };
        return {};
    }

private:
    Engine& m_engine;
};

constexpr std::uint32_t DEFAULT_HEADLESS_FRAMES{ 600 };

// parseArgs's options, for helpText
constexpr std::array ENGINE_OPTIONS{
    OptionHelp{ "--help", "Print this help and exit." },
    OptionHelp{ "--headless", "Render offscreen, with no window, input or UI. The run stops by itself,\nafter 600 frames unless --frames says otherwise." },
    OptionHelp{ "--frames <n>", "Render <n> frames, then exit." },
    OptionHelp{ "--screenshot <png>", "Save the last frame as PNG. Needs --headless." },
    OptionHelp{ "--frame-times <csv>", "Write one row per frame to <csv>: the frame's interval and each phase's\ntime, in microseconds (tools/frame-times.py reads it)." },
    OptionHelp{ "--width <n>", "The window's width, or the offscreen target's when headless (1920)." },
    OptionHelp{ "--height <n>", "The window's height, or the offscreen target's when headless (1080)." },
    OptionHelp{ "--project <dir>", "The project folder the assets come from. Defaults to project/ next to\nthe executable, then the game's folder in the source tree." },
    OptionHelp{ "--scene <path>", "The scene file to start with, by its path in the project's content/\nfolder. Defaults to the game's own." },
    OptionHelp{ "--dump-asset <id>", "Print the import cache entry of the asset with this ID (16 hex digits)\nand exit." },
};
// Fixed, so a headless run does not depend on the machine; one fixed step of the worlds per frame
constexpr float HEADLESS_FRAME_DELTA_SEC{ world::FixedStep::DEFAULT_STEP_SEC };

auto parseCount(std::string_view option, std::string_view value) -> std::expected<std::uint32_t, EngineError>
{
    std::uint32_t count{ 0 };
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
    if (error != std::errc{} || end != value.data() + value.size() || count == 0)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("{} needs a positive integer, got '{}'", option, value)) };
    return count;
}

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

// The folder the pipeline cache is kept in across runs (AppDesc::pipelineCache, pipelineCacheFolder); empty for none
auto pipelineCacheFolder(const AppDesc& desc) -> std::filesystem::path
{
    if (!desc.pipelineCache)
        return {};
    if (!desc.pipelineCacheFolder.empty())
        return desc.pipelineCacheFolder;
#ifdef AEGIS_SHIPPING
    return {}; // paths::cache() is a build tree's, if set at all: only a shipped game's launcher names a folder
#else
    return paths::cache() / "pipelines";
#endif
}

// The device's pipeline cache file in 'folder', named after the device that was picked
auto pipelineCachePath(const rhi::Device& device, const std::filesystem::path& folder) -> std::filesystem::path
{
    return folder / device.pipelineCacheName();
}

// Gives the device the pipeline cache an earlier run stored. A missing file is a first run; an unreadable one warns.
// Either way the cache stays empty.
auto loadPipelineCache(rhi::Device& device, const std::filesystem::path& folder) -> void
{
    const auto path = pipelineCachePath(device, folder);
    std::error_code error;
    if (!std::filesystem::exists(path, error) && !error)
        return;

    std::vector<std::byte> data;
    std::ifstream file{ path, std::ios::binary };
    if (!error)
    {
        const auto size = std::filesystem::file_size(path, error);
        if (!error)
            data.resize(size);
    }
    if (error || !file || !file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
    {
        log::warn("Could not read the pipeline cache {}; pipelines compile without it", path.string());
        return;
    }
    device.loadPipelineCache(data);
}

// Stores the device's pipeline cache for the next run. Written to a temporary file of this run's own first, so a run
// that reads it meanwhile, runs that end together (parallel tests share paths::cache()) or a write cut short never
// leave a half or mixed file under the real name. A failure warns and carries on.
auto savePipelineCache(const rhi::Device& device, const std::filesystem::path& folder) -> void
{
    const auto data = device.pipelineCacheData();
    if (!data)
    {
        log::warn("Could not read the pipeline cache from the device: {}", rhi::describe(data.error()));
        return;
    }

    const auto path = pipelineCachePath(device, folder);
    auto temporary = path;
    temporary += std::format(".{:08x}.tmp", std::random_device{}());
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    {
        std::ofstream file{ temporary, std::ios::binary | std::ios::trunc };
        file.write(reinterpret_cast<const char*>(data->data()), static_cast<std::streamsize>(data->size()));
        if (!file)
            error = std::make_error_code(std::errc::io_error);
    }
    if (!error)
        std::filesystem::rename(temporary, path, error);
    if (error)
    {
        log::warn("Could not write the pipeline cache {}: {}", path.string(), error.message());
        std::filesystem::remove(temporary, error);
    }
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
    return sources;
}

auto registerEngineTypes(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    return world::registerComponents(types)
        .and_then([&types] { return serialize::registerComponents(types); })
        .and_then([&types] { return scripting::registerKinematicMovementController(types); })
        .and_then([&types] { return audio::registerComponents(types); })
        .and_then([&types] { return physics::registerComponents(types); })
        .and_then([&types] { return animation::registerComponents(types); }) // A skinned model's scene names them
        .and_then([&types] { return ui::registerControls(types); })
        .and_then([&types] { return registerUiCanvas(types); })
        .and_then([&types] { return types.validate(); });
}

auto parseArgs(std::span<const char* const> args) -> std::expected<AppDesc, EngineError>
{
    AppDesc desc;
    for (std::size_t i = 1; i < args.size(); ++i)
    {
        const std::string_view arg{ args[i] };
        const auto hasValue = i + 1 < args.size();
        const auto takesValue = arg == "--screenshot" || arg == "--frame-times" || arg == "--project" || arg == "--scene" ||
                                arg == "--dump-asset" || arg == "--frames" || arg == "--width" || arg == "--height";
        if (takesValue && !hasValue)
            return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("{} needs a value", arg)) };

        if (arg == "--help")
        {
            desc.help = true;
        }
        else if (arg == "--headless")
        {
            desc.headless = true;
        }
        else if (arg == "--screenshot")
        {
            desc.screenshot = args[++i];
        }
        else if (arg == "--frame-times")
        {
            desc.frameTimes = args[++i]; // argv is in the native narrow encoding, as path expects
        }
        else if (arg == "--project")
        {
            desc.project = args[++i]; // argv is in the native narrow encoding, as path expects
        }
        else if (arg == "--scene")
        {
            desc.scene = args[++i];
        }
        else if (arg == "--dump-asset")
        {
            desc.dumpAsset = args[++i];
        }
        else if (arg == "--frames" || arg == "--width" || arg == "--height")
        {
            const auto count = parseCount(arg, args[++i]);
            if (!count)
                return std::unexpected{ count.error() };
            auto& target = arg == "--frames" ? desc.frames : arg == "--width" ? desc.width
                                                                              : desc.height;
            target = *count;
        }
        else if (arg.starts_with("--") && arg.size() > 2)
        {
            // The shell's: it validates them in onStartup
            auto& option = desc.shellOptions.emplace_back(ShellOption{ .name = std::string{ arg } });
            if (hasValue && !std::string_view{ args[i + 1] }.starts_with("--"))
                option.value = args[++i];
        }
        else
        {
            return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("Unknown argument '{}'", arg)) };
        }
    }

    if (!desc.screenshot.empty() && !desc.headless)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "--screenshot needs --headless") };
    // Headless has no window to close, so it always stops by itself.
    if (desc.headless && desc.frames == 0)
        desc.frames = DEFAULT_HEADLESS_FRAMES;
    // A headless run (a test, a screenshot) renders the startup scene whole from its first frame, so its frames repeat
    desc.waitForStartupAssets = desc.headless;
    return desc;
}

auto parseArgs(int argc, char** argv) -> std::expected<AppDesc, EngineError>
{
    const std::vector<const char*> args(argv, argv + argc);
    return parseArgs(std::span<const char* const>{ args });
}

auto helpText(std::string_view program, std::string_view overview, std::span<const OptionHelp> shellOptions) -> std::string
{
    std::vector<OptionHelp> options{ std::from_range, ENGINE_OPTIONS };
    options.append_range(shellOptions);
    std::ranges::sort(options, {}, &OptionHelp::name);
    const auto width = std::ranges::max(options | std::views::transform([](const OptionHelp& option) { return option.name.size(); }));

    auto text = std::format("OVERVIEW: {}\n\nUSAGE: {} [options]\n\nOPTIONS:\n", overview, program);
    for (const auto& option : options)
    {
        // "  --name   - first line", the description's further lines under its first
        auto lines = option.description | std::views::split('\n');
        auto line = lines.begin();
        std::format_to(std::back_inserter(text), "  {:<{}} - {}\n", option.name, width, std::string_view{ *line });
        for (++line; line != lines.end(); ++line)
            std::format_to(std::back_inserter(text), "  {:<{}}   {}\n", "", width, std::string_view{ *line });
    }
    return text;
}

auto tryHelp(std::string_view program) -> std::string
{
    return std::format("Try '{} --help'.", program);
}

auto rejectShellOptions(std::span<const ShellOption> options) -> std::expected<void, EngineError>
{
    if (options.empty())
        return {};
    return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("Unknown option '{}'", options.front().name)) };
}

auto GameShell::onStartup(Engine& engine) -> std::expected<void, EngineError>
{
    m_engine = &engine;
    return rejectShellOptions(engine.desc().shellOptions);
}

auto GameShell::gameCursor() const -> std::optional<math::Float2>
{
    return m_engine ? m_engine->windowCursor() : std::nullopt;
}

namespace
{
// The platform keys of the canvases' keys
struct CanvasKey
{
    platform::Key key;
    ui::InputKey uiKey;
    bool repeats; // Its repeats count as presses: holding it keeps stepping (the focus, a Slider)
};
constexpr std::array<CanvasKey, 7> CANVAS_KEYS{ {
    { platform::Key::Tab, ui::InputKey::Tab, true },
    { platform::Key::Enter, ui::InputKey::Enter, false },
    { platform::Key::KeyPadEnter, ui::InputKey::Enter, false },
    { platform::Key::Space, ui::InputKey::Space, false },
    { platform::Key::Left, ui::InputKey::Left, true },
    { platform::Key::Right, ui::InputKey::Right, true },
    { platform::Key::Escape, ui::InputKey::Escape, false },
} };
}

auto withCanvasCapture(InputCapture shell, const CanvasInputResult& canvases) -> InputCapture
{
    InputCapture capture{
        .keyboard = shell.keyboard || canvases.keyboardConsumed,
        .mouse = shell.mouse || canvases.pointerConsumed,
        .keys = std::move(shell.keys),
    };
    for (const auto& [key, uiKey, repeats] : CANVAS_KEYS)
    {
        if (core::hasFlag(canvases.keysConsumed, uiKey))
            capture.keys.push_back(key);
    }
    // Shift+Tab moves the focus back
    if (core::hasFlag(canvases.keysConsumed, ui::InputKey::Tab))
        capture.keys.insert(capture.keys.end(), { platform::Key::LeftShift, platform::Key::RightShift });
    return capture;
}

auto canvasInputFrame(const platform::InputState& state, std::optional<math::Float2> cursor) -> ui::InputFrame
{
    using platform::Key;
    ui::InputFrame frame{
        .cursor = cursor,
        .primaryDown = state.mouseDown(platform::MouseButton::Left),
        .primaryPressed = state.mousePressed(platform::MouseButton::Left),
        .primaryReleased = state.mouseReleased(platform::MouseButton::Left),
        .shiftDown = state.keyDown(Key::LeftShift) || state.keyDown(Key::RightShift),
    };
    for (const auto& [key, uiKey, repeats] : CANVAS_KEYS)
    {
        if (state.keyPressed(key) || (repeats && state.keyRepeated(key)))
            frame.keysPressed |= uiKey;
    }
    return frame;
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

auto useDevelopmentProject(AppDesc& desc, const assets::Importer* importer) -> std::expected<void, EngineError>
{
    auto file = loadProjectFile(desc.project.empty() ? paths::project() : desc.project);
    if (!file)
        return std::unexpected{ makeError(EngineErrorCode::ProjectFailed, std::format("Failed to read the project file {}", file.error())) };
    desc.projectFile = std::move(*file);
    desc.assetStore = [importer](const AssetLibrary::Sources& sources) { return openProjectStore(sources, importer); };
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

auto createEngine(int argc, char** argv, const assets::Importer* importer) -> std::expected<std::unique_ptr<Engine>, int>
{
    auto desc = parseArgs(argc, argv);
    if (!desc)
    {
        log::error("{}. {}", describe(desc.error()), tryHelp(argc > 0 ? argv[0] : "app"));
        return std::unexpected{ exitUsage };
    }
    if (auto used = useDevelopmentProject(*desc, importer); !used)
    {
        log::fatal("{}", describe(used.error()));
        return std::unexpected{ exitFailure };
    }
    auto engine = Engine::create(*desc);
    if (!engine)
    {
        log::fatal("{}", describe(engine.error()));
        return std::unexpected{ exitFailure };
    }
    return std::move(*engine);
}

void FrameContext::update(world::World& world, world::UpdateMode mode)
{
    assert(engine.m_worlds.contains(world) && "FrameContext::update: not one of the engine's worlds");
    auto& updates = engine.m_updates;
    if (const auto found = std::ranges::find(updates, &world, &Engine::WorldUpdate::world); found != updates.end())
        found->mode = mode;
    else
        updates.push_back({ .world = &world, .mode = mode });
}

void FrameContext::render(world::World& world)
{
    assert(engine.m_worlds.contains(world) && "FrameContext::render: not one of the engine's worlds");
    engine.m_renderRequest = &world;
}

auto FrameContext::instances(const world::World& world) const -> const render_passes::InstanceStore&
{
    assert(engine.m_worlds.contains(world) && "FrameContext::instances: not one of the engine's worlds");
    return engine.m_worlds.instances(world);
}

auto Engine::loadScene(assets::AssetId scene) -> std::expected<void, EngineError>
{
    resetWorld();
    auto created = m_assets->instantiateScene(world(), m_types, scene);
    // After the new scene's requests: the assets it shares with the old one stay loaded
    m_assets->collect();
    if (!created)
        return std::unexpected{ makeError(EngineErrorCode::SceneFailed, describe(created.error())) };
    return {};
}

auto Engine::saveGameFile(std::string_view slot) const -> std::expected<std::filesystem::path, EngineError>
{
    if (auto checked = scripting::checkSlotName(slot); !checked)
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::move(checked.error())) };
    const auto file = std::format("{}.save", slot);
    if (!m_desc.saveFolder.empty())
        return m_desc.saveFolder / file;
#ifdef AEGIS_SHIPPING
    // In development a save game goes into the project, which a Shipping build doesn't have: only a shipped game's
    // launcher names a folder, its user data folder
    return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("No folder for the save game '{}': no user data folder was found", slot)) };
#else
    const auto& project = m_desc.project.empty() ? paths::project() : m_desc.project;
    return paths::saved(project) / file;
#endif
}

auto Engine::saveGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>
{
    assert(m_worlds.contains(world) && "Engine::saveGame: not one of the engine's worlds");
    const auto failed = [slot](std::string why) {
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("Failed to save the game to slot '{}': {}", slot, why)) };
    };
    auto file = saveGameFile(slot);
    if (!file)
        return std::unexpected{ std::move(file.error()) };
    auto saveGame = serialize::snapshot(world, m_types);
    if (!saveGame)
        return failed(serialize::describe(saveGame.error()));
    std::error_code error;
    std::filesystem::create_directories(file->parent_path(), error);
    if (error)
        return failed(std::format("cannot create '{}': {}", file->parent_path().string(), error.message()));
    if (auto written = serialize::writeFileAtomically(*file, serialize::writeSaveGame(*saveGame)); !written)
        return failed(serialize::describe(written.error()));
    return {};
}

auto Engine::loadGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>
{
    assert(m_worlds.contains(world) && "Engine::loadGame: not one of the engine's worlds");
    const auto failed = [slot](std::string why) {
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("Failed to load the game from slot '{}': {}", slot, why)) };
    };
    auto file = saveGameFile(slot);
    if (!file)
        return std::unexpected{ std::move(file.error()) };
    // Read and checked before the world is touched: a missing, damaged or incompatible save game leaves it as it is
    std::ifstream stream{ *file, std::ios::binary };
    if (!stream)
        return failed(std::format("cannot open '{}'", file->string()));
    const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    if (stream.bad())
        return failed(std::format("cannot read '{}'", file->string()));
    auto saveGame = serialize::parseSaveGame(text, m_types);
    if (!saveGame)
        return failed(std::format("{}: {}", file->string(), serialize::describe(saveGame.error())));

    m_worlds.reset(world);
    const auto prepare = [this](const reflect::TypeInfo& type, void* component) { m_assets->resolve(type, component, m_types); };
    auto restored = serialize::restore(world, m_types, *saveGame, prepare);
    // After the save game's requests: the assets it shares with the world it replaced stay loaded
    m_assets->collect();
    // The reset threw away the saves its scripts had queued
    m_saveGames->dropQueuedSaves(world);
    if (!restored)
        return failed(serialize::describe(restored.error()));
    return {};
}

void Engine::runLoadRequests()
{
    for (auto& request : m_saveGames->takeLoads())
    {
        auto loaded = loadGame(*request.world, request.slot);
        request.world->registry().events().emit(scripting::SaveGameFinished{
            .slot = std::move(request.slot),
            .load = true,
            .ok = loaded.has_value(),
            .message = loaded ? std::string{} : describe(loaded.error()),
        });
    }
}

void Engine::waitForAssets()
{
    // The entities placed for a pending instance may request assets of their own: those are waited for too
    do
    {
        m_assets->waitForAssets();
        takePublishedAssets();
    } while (m_assets->jobsInFlight() != 0);
}

void Engine::takePublishedAssets()
{
    if (m_assets->takeReadied().resync)
    {
        for (auto* each : m_worlds.all())
            each->registry().invalidateStatic();
    }
    // A model file's scene publishes after its model: the holders that waited for it get their entities, whose meshes
    // and materials are ready
    const auto prepare = [this](const reflect::TypeInfo& type, void* component) { m_assets->resolve(type, component, m_types); };
    for (auto* each : m_worlds.all())
        (void)serialize::placePendingInstances(each->registry(), m_types, prepare);
}

void Engine::buildScene(const std::function<void(SceneContext& context)>& initialize)
{
    resetWorld();
    SceneContext context{ .scene = world(), .types = m_types, .assets = *m_assets };
    initialize(context);
    m_assets->collect(); // After its requests: the assets it shares with the old scene stay loaded
}

void Engine::newScene()
{
    resetWorld();
    // The old scene's assets that nothing holds any more (an editor's undo history and other worlds may)
    m_assets->collect();
}

void Engine::setTitle(std::string_view title)
{
    if (m_platform->window)
        m_platform->window->setTitle(title);
}

void Engine::restoreCursor()
{
    if (m_platform->input)
        m_platform->input->setCursorMode(platform::CursorMode::Normal);
}

auto Engine::contentScale() const -> float
{
    return m_platform->window ? m_platform->window->contentScale() : 1.0f;
}

auto Engine::windowCursor() const -> std::optional<math::Float2>
{
    if (!m_platform->window || m_platform->input->cursorMode() == platform::CursorMode::Disabled)
        return std::nullopt;
    const auto pixels = m_platform->window->toPixels(m_platform->input->state().cursor());
    const auto [width, height] = m_platform->window->extent();
    if (pixels.x < 0.0 || pixels.y < 0.0 || pixels.x >= static_cast<double>(width) || pixels.y >= static_cast<double>(height))
        return std::nullopt;
    return math::Float2{ static_cast<float>(pixels.x), static_cast<float>(pixels.y) };
}

auto Engine::createWorld() -> world::World&
{
    auto& created = m_worlds.create();
    // Headless, a fixed step, so a run does not depend on the machine.
    created.clock() = m_desc.headless ? core::FrameClock::fixed(HEADLESS_FRAME_DELTA_SEC) : core::FrameClock::clamped(MAX_FRAME_DELTA_SEC);
    return created;
}

void Engine::destroyWorld(world::World& world)
{
    assert(&world != m_mainWorld && "Engine::destroyWorld: the main world is never destroyed");
    std::erase_if(m_updates, [&world](const WorldUpdate& update) { return update.world == &world; });
    if (m_renderRequest == &world)
        m_renderRequest = nullptr;
    if (m_lastRendered == &world)
        m_lastRendered = nullptr; // A world created at its address later has other instances
    if (m_saveGames)
        m_saveGames->forget(world); // Its requests are dropped without an answer
    m_worlds.destroy(world);
}

void Engine::setWorldSetup(std::function<void(world::World& world)> setup)
{
    m_worldSetup = std::move(setup);
    if (!m_worldSetup)
        return;
    for (auto* existing : m_worlds.all())
        m_worldSetup(*existing);
}

void Engine::setUpWorld(world::World& world)
{
    // The engine's systems, always present. Their phases order them (animation, scripts, physics, then
    // transforms, then cameras); the game's come after them (setWorldSetup), in the phase they declare.
    world.addSystem<animation::AnimationSystem>(); // PreUpdate: poses and attached colliders are current before the fixed steps
    if (m_platform->input)
        world.addSystem<scripting::ScriptSystem>(m_platform->input->state(), m_platform->input.get());
    else
        world.addSystem<scripting::ScriptSystem>(m_platform->headlessInput); // Scripts see the input map, and what checks apply
    world.addSystem<physics::PhysicsSystem>(m_desc.projectFile.physics);     // After the scripts, whose fixed steps move kinematic bodies
    world.addSystem<UiCanvasSystem>(*m_assets, m_types, &m_canvasInput);     // PreUpdate: the scripts find this frame's trees and events
    world.addSystem<world::TransformSystem>();
    world.addSystem<world::CameraSystem>();
    if (m_spawner)
        world.registry().setContext<scripting::Spawner>(*m_spawner);
    if (m_saveGames)
        world.registry().setContext<scripting::SaveGames>(*m_saveGames);
    world.addSystem<audio::AudioSystem>(*m_platform->audio);
    if (m_worldSetup)
        m_worldSetup(world);
}

void Engine::resetWorld()
{
    if (m_saveGames)
        m_saveGames->forget(world()); // A new scene: the requests of the old one's scripts go with it
    m_worlds.reset(world());
}

auto buildFrameGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const GraphBuild& game,
    Shell& shell, const CanvasPassSources* canvases) -> void
{
    render_passes::addDefaultPasses(graph, desc,
        [&game, &shell, canvases](render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& viewDesc, const render_passes::ViewContext& view) {
            if (game)
                game(graph, viewDesc, view);
            else
                render_passes::addScenePasses(graph, viewDesc, view);
            // The game's UI over its scene, under the shell's overlays
            if (canvases)
                graph.add<ui::CanvasPass>(canvases->source, canvases->atlases, viewDesc.pipelines,
                    ui::CanvasPass::Desc{ .view = view.index, .targetEncodes = viewDesc.targetEncodes() });
            shell.buildGraph(graph, viewDesc, view);
        });
}

void Engine::setShell(std::unique_ptr<Shell> shell)
{
    m_shell = shell ? std::move(shell) : std::make_unique<GameShell>();
}

Engine::Engine(const AppDesc& desc) :
    m_desc{ desc },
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
        // The game's passes and the shell as they are when the graph is built (setGraphBuild, setShell)
        .declare = [this](render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc) {
            const CanvasPassSources canvases{ .source = m_presentation->canvasSource(), .atlases = m_presentation->glyphAtlases() };
            buildFrameGraph(graph, desc, m_graphBuild, *m_shell, &canvases);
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
    m_shell->onShutdown();
    m_shell.reset();
    // While the device exists; it holds every pipeline created this run, the shell's and ImGui's included.
    if (const auto folder = pipelineCacheFolder(m_desc); m_gpu && !folder.empty())
        savePipelineCache(*m_gpu->device, folder);
}

auto Engine::FrameTimer::open(const std::filesystem::path& path) -> std::expected<std::unique_ptr<FrameTimer>, EngineError>
{
    auto timer = std::make_unique<FrameTimer>();
    timer->file.open(path, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!timer->file)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("--frame-times: can't create '{}'", path.string())) };
    timer->rows.reserve(ROWS_SIZE);
    timer->rows = "frame,interval_us,events_us,shell_us,worlds_us,flush_us,prepare_us,render_us\n";
    return timer;
}

auto Engine::FrameTimer::begin(Clock::time_point start) -> void
{
    if (pending)
        write(start);
    pending = false;
    marks[std::to_underlying(Mark::Begin)] = start;
}

auto Engine::FrameTimer::rendered(std::uint32_t index) -> void
{
    frame = index;
    pending = true;
}

auto Engine::FrameTimer::finish() -> void
{
    if (pending)
        write(Clock::now());
    pending = false;
    file.write(rows.data(), static_cast<std::streamsize>(rows.size()));
    rows.clear();
    file.flush();
    if (!file)
        log::warn("Failed to write the frame times; the file may be incomplete");
}

auto Engine::FrameTimer::write(Clock::time_point end) -> void
{
    const auto us = [](Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration_cast<std::chrono::microseconds>(to - from).count();
    };
    const auto at = [this](Mark mark) { return marks[std::to_underlying(mark)]; };
    std::format_to(std::back_inserter(rows), "{},{},{},{},{},{},{},{}\n", frame, us(at(Mark::Begin), end), us(at(Mark::Begin), at(Mark::Events)),
        us(at(Mark::Events), at(Mark::Shell)), us(at(Mark::Shell), at(Mark::Worlds)), us(at(Mark::Worlds), at(Mark::Flush)),
        us(at(Mark::Flush), at(Mark::Prepare)), us(at(Mark::Prepare), end));
    // The file is written once the rows fill the reserved memory: every few thousand frames, never a flush
    if (rows.size() + MAX_ROW_SIZE > ROWS_SIZE)
    {
        file.write(rows.data(), static_cast<std::streamsize>(rows.size()));
        rows.clear();
    }
}

auto Engine::useGpuDrivenRendering() const -> bool
{
    return m_desc.gpuDriven && m_gpu->device->capabilities().meshShaders;
}

auto Engine::run() -> int
{
    const bool headless = this->headless();
    auto* window = m_platform->window.get();
    auto& device = *m_gpu->device;
    auto& renderer = *m_gpu->renderer;
    auto* timer = m_frameTimer.get();
    std::uint32_t frames{ 0 };
    int exitCode{ exitSuccess };

    // The startup scene whole before the shell starts, so its options see every entity (--editor-select)
    if (m_desc.waitForStartupAssets)
        waitForAssets();
    if (auto started = m_shell->onStartup(*this); !started)
    {
        // A bad shell option is a bad command line
        if (started.error().code == EngineErrorCode::InvalidArguments)
        {
            log::error("{}", describe(started.error()));
            return exitUsage;
        }
        log::fatal("The shell failed to start: {}", describe(started.error()));
        return exitFailure;
    }
    // And what the shell's onStartup requested
    if (m_desc.waitForStartupAssets)
        waitForAssets();
    // Once the game's passes (setGraphBuild) and the shell, with its options, are known.
    if (auto created = m_presentation->buildGraph(); !created)
    {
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

        if (!headless)
        {
            window->update();
            if (window->isMinimized())
            {
                window->waitEvents();
                resetClocks(std::chrono::steady_clock::now()); // Not part of the next frame's delta
                continue;
            }
            if (window->wasResized() || renderer.needsResize())
            {
                if (!resize())
                {
                    exitCode = exitFailure;
                    break;
                }
            }

            // The shell decides what the game doesn't see, from the UI it built last frame.
            captureInput();
            m_platform->input->update();
        }
        // The clock clamps a long frame (a breakpoint, a load) so the UI doesn't get the whole stall; so do the worlds'.
        const float frameTimeSec = m_clock.tick(currentFrameBegin);
        // The graph follows the views the shell's UI asked for last frame, before this frame's UI shows their textures.
        if (auto followed = m_presentation->followViews(m_shell->renderViews()); !followed)
        {
            log::fatal("{}", describe(followed.error()));
            exitCode = exitFailure;
            break;
        }
        if (timer)
            timer->mark(FrameTimer::Mark::Events);
        // The safe point: the loads scripts asked for last frame replace their worlds first, so the shell's UI shows
        // the restored worlds. The shell's UI and edits come before the update, so an edit shows this frame. The
        // shell also picks the worlds that update and the one that renders.
        runLoadRequests();
        runShell(frameTimeSec);
        if (timer)
            timer->mark(FrameTimer::Mark::Shell);
        // A shortcut the shell ran this frame keeps its key from the game's update too.
        if (!headless)
            captureInput();
        // The cameras the shell's UI asks for this frame; every world's main camera gets the aspect it renders at.
        const auto views = m_shell->renderViews();
        updateCameraAspect(views);
        // The shown world's canvases take the input before its scripts (UiCanvasSystem); what they consume is kept
        // from those scripts in the same update (captureInput, through CanvasInput::routed).
        prepareCanvasInput(views);
        // Requested assets whose jobs finished are published, then the assets that became ready since the last frame:
        // a static mesh renderer that skipped a pending mesh or material is read again only with its world's whole
        // static set.
        m_assets->update();
        takePublishedAssets();
        // Update: each world's systems run phase by phase, scripts first: they write the transforms, the others
        // derive from them (camera matrices included). In edit mode only the derived ones run.
        updateWorlds(currentFrameBegin);
        if (timer)
            timer->mark(FrameTimer::Mark::Worlds);
        // Headless, the sounds advance by the frame's time; either way the finished ones are freed.
        m_platform->audio->advance(frameTimeSec);

        // Rendering: uploads queued this frame (or while loading) go first, on the same queue.
        if (auto flushed = device.flushUploads(); !flushed)
        {
            log::fatal("Failed to flush uploads: {}", rhi::describe(flushed.error()));
            exitCode = exitFailure;
            break;
        }
        if (timer)
            timer->mark(FrameTimer::Mark::Flush);
        // The passes draw one world's instances, camera, lights and sky as its last update left them.
        auto& shown = m_renderRequest ? *m_renderRequest : world();
        auto& instances = m_worlds.instances(shown);
        // Another world than last frame: the passes' buffers hold the other one's instances, so all of these are written.
        if (&shown != m_lastRendered)
        {
            instances.markAllDirty();
            m_lastRendered = &shown;
        }
        m_worlds.sync(shown);
        const auto scene = frameScene(shown, instances, views);
        // The cascades follow the light's count and presence, which a scene load, play mode or an edit changes.
        if (auto followed = m_presentation->followLight(scene.directionalLight); !followed)
        {
            log::fatal("{}", describe(followed.error()));
            exitCode = exitFailure;
            break;
        }
        // The atlas follows whether a spot or point light casts a shadow, which its castsShadows or the camera changes.
        if (auto followed = m_presentation->followShadowAtlas(scene); !followed)
        {
            log::fatal("{}", describe(followed.error()));
            exitCode = exitFailure;
            break;
        }
        // The passes read it until the end of this frame's iteration.
        const auto boundScene = m_presentation->frameScene().bind(scene);
        // The shown world's canvases, laid out at each main view's extent, the game view's last, as input reads its
        // layout; the canvas passes draw them, unless the shell hides them
        const ui::CanvasFrame hiddenCanvases;
        const auto* gameView = gameViewTarget(views);
        const auto gameViewName = gameView ? std::string_view{ gameView->name } : std::string_view{};
        const auto& canvases = m_shell->showsCanvases() ? m_canvasFrames->build(shown.registry(), m_presentation->viewPlan(), gameViewName, renderer.extent(), contentScale())
                                                        : hiddenCanvases;
        const auto boundCanvases = m_presentation->canvasSource().bind(canvases);
        // What recording can't do without (the draw batches' pipelines, buffers grown to the frame's instances and
        // lights) is created before it; failing that ends the run, as a failed frame does.
        auto& frameGraph = m_presentation->frameGraph();
        if (auto prepared = frameGraph.prepare(); !prepared)
        {
            log::fatal("Failed to prepare a frame: {}", render_graph::describe(prepared.error()));
            exitCode = exitFailure;
            break;
        }
        if (timer)
            timer->mark(FrameTimer::Mark::Prepare);
        std::expected<void, render_graph::Error> materials;
        auto rendered = renderer.renderFrame([this, &frameGraph, &instances, &device, &materials](const aegis::renderer::Renderer::FrameInfo& frame) {
            m_lastFrameIndex = frame.frameIndex;
            materials = instances.updateMaterials(device, frame.frameIndex, FRAMES_IN_FLIGHT);
            if (materials)
                materials = instances.updateSkinning(device, frame.frameIndex, FRAMES_IN_FLIGHT);
            if (!materials)
                return; // Nothing drawn: the run ends below
            frameGraph.execute(frame.cmd, frame.frameIndex, frame.target);
            // Recorded: the next frame needs only what changes after this one.
            instances.endFrame();
        });
        if (!rendered)
        {
            log::fatal("Failed to render a frame: {}", aegis::renderer::describe(rendered.error()));
            exitCode = exitFailure;
            break;
        }
        if (!materials)
        {
            log::fatal("Failed to update the materials or skinning buffers: {}", render_graph::describe(materials.error()));
            exitCode = exitFailure;
            break;
        }
        // Frame Time less this is the CPU's time (the editor's status bar)
        Profiler::instance().addTime("Frame Wait", renderer.waitMs());
        if (timer)
            timer->rendered(frames);
        ++frames;
    }
    if (timer)
        timer->finish();

    device.waitIdle();

    if (exitCode == exitSuccess && !m_desc.screenshot.empty())
    {
        if (auto saved = saveScreenshot(); !saved)
        {
            log::error("Failed to save the screenshot: {}", saved.error());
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
    if (m_platform->input)
        m_platform->input->setMap(file.input);
    else
        m_platform->headlessInput.setMap(file.input);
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
    auto context = rhi::Context::create({ .appName = desc.title.c_str(), .window = window });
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
    auto assets = AssetLibrary::create(std::move(*store), &m_jobs);
    if (!assets)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(assets.error())) };
    m_assets.emplace(std::move(*assets));
    if (auto registered = registerGpuAssets(*m_assets, { .device = *m_gpu->device, .bakeEnvironment = std::move(*bakeEnvironment) }); !registered)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(registered.error())) };
    m_spawner = std::make_unique<AssetSpawner>(*m_assets, m_types);
    m_saveGames = std::make_unique<EngineSaveGames>(*this);
    if (auto registered = registerUiAssetLoaders(*m_assets, m_types); !registered)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(registered.error())) };
    // The default theme's text shares the asset's atlas with the themes that name it, and follows its hot reload
    ui::ControlTree::setDefaultFont(m_assets->load<ui::Font>(assets::engine::defaultFont));
    m_canvasFrames = std::make_unique<CanvasFrameBuilder>(*m_gpu->device);
    return {};
}

bool Engine::resize()
{
    auto& renderer = *m_gpu->renderer;
    if (auto resized = renderer.resize(rhi::Extent2D{ m_platform->window->extent() }); !resized)
    {
        log::fatal("Failed to resize the renderer: {}", renderer::describe(resized.error()));
        return false;
    }
    m_platform->window->resetResized();
    if (auto followed = m_presentation->targetResized(); !followed)
        log::fatal("{}", describe(followed.error()));
    return true;
}

auto Engine::inputState() const -> const platform::InputState&
{
    return m_platform->input ? m_platform->input->state() : m_platform->headlessInput;
}

void Engine::setCaptured(const InputCapture& capture)
{
    if (m_platform->input)
        m_platform->input->setCaptured(capture.keyboard, capture.mouse, capture.keys);
    else
        m_platform->headlessInput.setCaptured(capture.keyboard, capture.mouse, capture.keys);
}

void Engine::captureInput()
{
    setCaptured(withCanvasCapture(m_shell->inputCapture(), m_canvasInput.consumed));
}

void Engine::prepareCanvasInput(const std::vector<RenderView>& views)
{
    m_canvasInput.target = nullptr;
    const auto feed = std::exchange(m_canvasFeed, std::nullopt);
    auto& shown = m_renderRequest ? *m_renderRequest : world();
    const auto update = std::ranges::find(m_updates, &shown, &WorldUpdate::world);
    if (update == m_updates.end() || update->mode != world::UpdateMode::Play)
    {
        // No canvas takes input this frame, so none keeps it from the game (headless, where no frame start captures
        // again, from this frame's update)
        m_canvasInput.consumed = {};
        captureInput();
        return;
    }

    const auto extent = gameViewExtent(views);
    m_canvasInput.viewSize = { static_cast<float>(extent.x), static_cast<float>(extent.y) };
    m_canvasInput.routed = nullptr;
    if (feed)
        m_canvasInput.frame = *feed;
    else
    {
        // The canvases read past what they consumed themselves, but not past what the shell keeps. Headless, the
        // input is the one checks apply events to, which the scripts read with the same capture.
        setCaptured(m_shell->inputCapture());
        m_canvasInput.frame = canvasInputFrame(inputState(), m_shell->gameCursor());
        captureInput();
        // Once the canvases routed it, what they consumed this frame replaces last frame's, before the scripts read
        m_canvasInput.routed = [this] { captureInput(); };
    }
    m_canvasInput.target = &shown.registry();
}

void Engine::runShell(float deltaSeconds)
{
    m_updates.clear();
    m_renderRequest = nullptr;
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
    };
    m_shell->onFrame(frame);
    m_presentation->endFrame();
}

void Engine::updateWorlds(core::FrameClock::Clock::time_point now)
{
    for (auto* each : m_worlds.all())
    {
        const auto update = std::ranges::find(m_updates, each, &WorldUpdate::world);
        if (update == m_updates.end())
            each->clock().reset(now); // It stands still: the time until it updates again is no step
        else
            m_worlds.update(*each, each->clock().tick(now), update->mode);
    }
}

void Engine::resetClocks(core::FrameClock::Clock::time_point now)
{
    m_clock.reset(now);
    for (auto* each : m_worlds.all())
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
    const auto& targets = m_presentation->views();
    if (targets.empty())
        return nullptr;
    const auto throughMain = std::ranges::find_if(targets, [&](const ViewTarget& target) {
        const auto view = std::ranges::find_if(views, [&](const RenderView& each) {
            return (each.name.empty() ? render_passes::names::mainView : std::string_view{ each.name }) == target.name;
        });
        return view == views.end() || !view->camera;
    });
    return throughMain != targets.end() ? &*throughMain : &targets.front();
}

void Engine::updateCameraAspect(const std::vector<RenderView>& views)
{
    const auto extent = gameViewExtent(views);
    if (extent.y == 0)
        return;
    const auto aspect = static_cast<float>(extent.x) / static_cast<float>(extent.y);
    for (auto* each : m_worlds.all())
    {
        auto& registry = each->registry();
        if (const auto mainCamera = each->mainCamera(); mainCamera && registry.has<CameraMatrices>(mainCamera))
            registry.get<CameraMatrices>(mainCamera).aspect = aspect;
    }
}

auto Engine::frameScene(world::World& shown, const render_passes::InstanceStore& instances, const std::vector<RenderView>& views)
    -> render_passes::FrameScene
{
    // A Sky whose environment is still pending lights the scene with the default one meanwhile
    const auto defaultEnvironment = m_assets->defaultEnvironment();
    auto scene = aegis::extractFrameScene(shown, instances, m_clock.delta(), defaultEnvironment.get());
    // The views the graph renders, from the plan it was built with. A main view renders through the camera of the
    // shell's view of its name asked for this frame, else the world's main camera; without views of its own (the graph
    // follows the shell's from the next frame) always the main camera, onto the target.
    const auto mainCamera = scene.camera(0);
    const auto& targets = m_presentation->views();
    scene.views = m_presentation->viewPlan().sceneViews();
    const CameraSource mainSource{ .world = &shown, .mainCamera = shown.mainCamera() };
    std::unordered_map<std::string, CameraSource> sources;
    for (auto& target : scene.views)
    {
        if (target.kind != render_passes::ViewKind::Main)
            continue;
        auto source = mainSource;
        if (targets.empty())
            target.camera = mainCamera;
        else
        {
            const auto view = std::ranges::find_if(views, [&](const RenderView& each) {
                return (each.name.empty() ? render_passes::names::mainView : std::string_view{ each.name }) == target.name;
            });
            const bool throughShell = view != views.end() && view->camera;
            target.camera = throughShell ? view->camera : mainCamera;
            if (throughShell)
                source = CameraSource{};
        }
        if (!target.camera)
            continue;
        const auto last = m_cameraSources.find(target.name);
        if (last == m_cameraSources.end() || last->second != source)
            target.camera->cut = true;
        sources.emplace(target.name, source);
    }
    m_cameraSources = std::move(sources);
    render_passes::fitShadowViews(scene);
    return scene;
}

auto Engine::readBack(const rhi::Texture& image, rhi::Extent2D extent, bool view) -> std::expected<std::vector<std::byte>, std::string>
{
    // A view's target is its "Final" (RGBA16F), left sampled by the UI pass; the offscreen target a color attachment.
    const auto state = view ? rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment) : rhi::ResourceState::colorAttachment;
    const std::size_t texelSize{ view ? 4 * sizeof(std::uint16_t) : 4 };
    const auto byteSize = std::size_t{ extent.x } * extent.y * texelSize;

    auto readback = m_gpu->device->createBuffer({
        .name = "ScreenshotReadback",
        .size = byteSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "failed to create the readback buffer" };

    auto pool = m_gpu->device->createCommandPool({ .name = "ScreenshotReadback", .queueFamily = m_gpu->device->graphicsQueue().family() });
    if (!pool)
        return std::unexpected{ "failed to create the command pool" };
    auto cmd = m_gpu->device->createCommandBuffer({ .name = "ScreenshotReadback", .pool = *pool });
    if (!cmd)
        return std::unexpected{ "failed to create the command buffer" };

    // The image goes back to the state it was in, so the next frame's barriers still hold.
    const std::array regions{ rhi::BufferImageCopy{ .extent = rhi::Extent3D{ extent } } };
    cmd->begin(true);
    cmd->transitionImageLayout(image.view, state, rhi::ResourceState::copySrc);
    cmd->copyImageToBuffer(image.image, m_gpu->device->get(*readback), regions);
    cmd->transitionImageLayout(image.view, rhi::ResourceState::copySrc, state);
    cmd->end();
    auto submitted = m_gpu->device->graphicsQueue().submit(*cmd);
    if (!submitted)
        return std::unexpected{ "failed to submit the readback" };
    m_gpu->device->graphicsQueue().wait(*submitted);

    std::vector<std::byte> pixels(byteSize);
    m_gpu->device->get(*readback).read(pixels.data(), byteSize);
    m_gpu->device->free(*readback);
    if (view)
    {
        // RGBA16F to RGBA8, rounded to the nearest.
        std::vector<std::uint16_t> halves(byteSize / sizeof(std::uint16_t));
        std::memcpy(halves.data(), pixels.data(), byteSize);
        pixels.resize(halves.size());
        std::ranges::transform(halves, pixels.begin(), [](std::uint16_t half) {
            return static_cast<std::byte>(std::lround(std::clamp(math::halfToFloat(half), 0.0f, 1.0f) * 255.0f));
        });
    }
    return pixels;
}

auto Engine::readView(std::string_view name) -> std::expected<std::vector<std::byte>, std::string>
{
    const auto& targets = m_presentation->views();
    const auto view = std::ranges::find(targets, name, &ViewTarget::name);
    if (view == targets.end())
        return std::unexpected{ std::format("the frame graph renders no view '{}'", name) };
    m_gpu->device->waitIdle();
    return readBack(m_presentation->frameGraph().pool().texture(view->final), view->extent, true);
}

auto Engine::readFrame() -> std::expected<std::vector<std::byte>, std::string>
{
    if (!m_gpu || !m_gpu->renderer)
        return std::unexpected{ "reading the frame needs the renderer" };
    const auto& renderer = *m_gpu->renderer;
    if (!renderer.offscreen() || renderer.targetFormat() != rhi::Format::RGBA8_UNORM)
        return std::unexpected{ "reading the frame needs the headless RGBA8 target" };
    m_gpu->device->waitIdle();
    return readBack(renderer.offscreenTarget(m_lastFrameIndex), renderer.extent(), false);
}

// Reads the offscreen target back (the last frame's slot), the whole frame with the shell's UI over it, or with
// AppDesc::screenshotView each view's target, and writes it as PNG. The device is idle.
auto Engine::saveScreenshot() -> std::expected<void, std::string>
{
    // The target's format also decides the view's encoding (PostProcessingPass): RGBA8 gets it gamma encoded.
    const auto& renderer = *m_gpu->renderer;
    if (!renderer.offscreen() || renderer.targetFormat() != rhi::Format::RGBA8_UNORM)
        return std::unexpected{ "screenshots need the headless RGBA8 target" };

    const auto write = [](const std::string& path, rhi::Extent2D extent, const std::vector<std::byte>& pixels) -> std::expected<void, std::string> {
        constexpr int channels{ 4 };
        if (!stbi_write_png(path.c_str(), static_cast<int>(extent.x), static_cast<int>(extent.y), channels, pixels.data(),
                static_cast<int>(extent.x) * channels))
            return std::unexpected{ std::format("failed to write '{}'", path) };
        log::info("Screenshot saved: {}", path);
        return {};
    };

    const auto& targets = m_presentation->views();
    if (targets.empty() || !m_desc.screenshotView)
    {
        const auto pixels = readBack(renderer.offscreenTarget(m_lastFrameIndex), renderer.extent(), false);
        if (!pixels)
            return std::unexpected{ pixels.error() };
        return write(m_desc.screenshot, renderer.extent(), *pixels);
    }
    // One view's goes to the path; several go next to it, each named after its view.
    const std::filesystem::path path{ m_desc.screenshot };
    for (const auto& view : targets)
    {
        const auto pixels = readBack(m_presentation->frameGraph().pool().texture(view.final), view.extent, true);
        if (!pixels)
            return std::unexpected{ pixels.error() };
        const auto viewPath = targets.size() == 1
                                  ? path
                                  : path.parent_path() / std::format("{}-{}{}", path.stem().string(), view.name, path.extension().string());
        if (auto written = write(viewPath.string(), view.extent, *pixels); !written)
            return written;
    }
    return {};
}
}
