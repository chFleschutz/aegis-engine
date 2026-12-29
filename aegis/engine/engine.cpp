module;

#include <cassert>
#include <cstdlib>

module aegis.engine;

import std;
import aegis.animation;
import aegis.asset_library.gpu;
import aegis.particles;
import aegis.paths;
import aegis.physics;
import aegis.project_file;
import aegis.render_passes;
import aegis.scripting;
import aegis.ui;
import aegis.ui.render;
import :canvas_frames;
import :device_files;
import :frame_limiter;
import :frame_timer;

namespace aegis
{
namespace
{
// A view's "Final" (RGBA16F) between frames: the UI pass samples it
constexpr auto viewFinalState = rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment);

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

// Why 'scene' can't replace a world's entities: an ID 'store' has no scene file or model file under. What
// AssetLibrary::instantiateScene finds too, but only once the world is empty.
auto checkSceneFile(const assets::AssetStore& store, assets::AssetId scene) -> std::expected<void, std::string>
{
    const auto* entry = store.find(scene);
    if (!entry)
        return std::unexpected{ std::format("no asset has the ID {}", scene) };
    const bool model = entry->key.empty() && assets::importerFor(entry->path) == "model";
    if (!model && entry->type != serialize::Scene::assetType)
        return std::unexpected{ std::format("{} ('{}') is not a scene or model file", scene, entry->path) };
    return {};
}

// The whole of 'file', or why it can't be read
auto readTextFile(const std::filesystem::path& file) -> std::expected<std::string, std::string>
{
    std::ifstream stream{ file, std::ios::binary };
    if (!stream)
        return std::unexpected{ std::format("cannot open '{}'", file.string()) };
    std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    if (stream.bad())
        return std::unexpected{ std::format("cannot read '{}'", file.string()) };
    return text;
}

// Writes what a file writer of aegis.serialize gave to 'file' in the save folder, which it creates if needed; or why it
// can't, with the file as it was
auto writeSaveFile(const std::filesystem::path& file, const std::expected<std::string, serialize::Error>& text) -> std::expected<void, std::string>
{
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error)
        return std::unexpected{ std::format("cannot create '{}': {}", file.parent_path().string(), error.message()) };
    if (auto written = serialize::writeFileAtomically(file, text); !written)
        return std::unexpected{ serialize::describe(written.error()) };
    return {};
}

auto playerDataFile(const std::filesystem::path& folder, std::string_view name) -> std::filesystem::path
{
    return folder / std::format("{}.json", name);
}

auto inputBindingsFile(const std::filesystem::path& folder) -> std::filesystem::path
{
    return folder / std::format("{}.json", scripting::inputBindingsFileName);
}

// Something that can't be looked at counts: reading it says why
auto fileExists(const std::filesystem::path& file) -> bool
{
    std::error_code error;
    return std::filesystem::status(file, error).type() != std::filesystem::file_type::not_found;
}

// The file in 'folder' the player data 'type' is read from: the one of its name, else of an earlier name; none if the
// player has none
auto findPlayerDataFile(const std::filesystem::path& folder, const reflect::TypeInfo& type) -> std::optional<std::filesystem::path>
{
    if (auto file = playerDataFile(folder, type.name); fileExists(file))
        return file;
    for (const auto& alias : type.aliases)
    {
        if (!scripting::checkPlayerDataName(alias))
            continue; // Never named a file of player data
        if (auto file = playerDataFile(folder, alias); fileExists(file))
            return file;
    }
    return std::nullopt;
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
        .and_then([&types] { return scripting::registerKinematicMovementController(types); })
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
    auto registered = game.registerTypes ? game.registerTypes(types) : std::expected<void, reflect::Error>{};
    if (auto validated = registered.and_then([&types] { return types.validate(); }); !validated)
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

namespace
{
// The platform keys of the canvases' keys
struct CanvasKey
{
    platform::Key key;
    ui::InputKey uiKey;
    bool repeats; // Its repeats count as presses: holding it keeps stepping (the focus, a Slider)
};
constexpr std::array<CanvasKey, 15> CANVAS_KEYS{ {
    { platform::Key::Tab, ui::InputKey::Tab, true },
    { platform::Key::Enter, ui::InputKey::Enter, false },
    { platform::Key::KeyPadEnter, ui::InputKey::Enter, false },
    { platform::Key::Space, ui::InputKey::Space, false },
    { platform::Key::Left, ui::InputKey::Left, true },
    { platform::Key::Right, ui::InputKey::Right, true },
    { platform::Key::Escape, ui::InputKey::Escape, false },
    { platform::Key::Up, ui::InputKey::Up, true },
    { platform::Key::Down, ui::InputKey::Down, true },
    { platform::Key::Home, ui::InputKey::Home, false },
    { platform::Key::End, ui::InputKey::End, false },
    { platform::Key::PageUp, ui::InputKey::PageUp, true },
    { platform::Key::PageDown, ui::InputKey::PageDown, true },
    { platform::Key::Backspace, ui::InputKey::Backspace, true },
    { platform::Key::Delete, ui::InputKey::Delete, true },
} };

// The letter key of a canvas command, which counts with a Control key held and no Alt key (commandHeld). By GLFW's key
// code, which names the key's US position: the platform's keys stay positional for games' bindings.
struct CanvasCommand
{
    platform::Key key;
    ui::InputKey command;
};
constexpr std::array<CanvasCommand, 3> CANVAS_COMMANDS{ {
    { platform::Key::A, ui::InputKey::SelectAll },
    { platform::Key::C, ui::InputKey::Copy },
    { platform::Key::X, ui::InputKey::Cut },
} };
constexpr platform::Key PASTE_KEY{ platform::Key::V };

// Whether a letter key going down is a command: Control without Alt. AltGr arrives as Control with Alt on Windows, and
// types a character on some layouts (the Polish AltGr+A), which must not also be a command.
auto commandHeld(const platform::InputState& state) -> bool
{
    using platform::Key;
    return (state.keyDown(Key::LeftControl) || state.keyDown(Key::RightControl)) && !state.keyDown(Key::LeftAlt) && !state.keyDown(Key::RightAlt);
}
}

auto withCanvasCapture(InputCapture shell, const CanvasInputResult& canvases) -> InputCapture
{
    InputCapture capture{
        .keyboard = shell.keyboard || canvases.keyboardConsumed,
        .mouse = shell.mouse || canvases.pointerConsumed,
        .keys = std::move(shell.keys),
        .text = shell.text || canvases.textFocus,
    };
    // The text capture hides every key by one flag: no list of them is built
    if (canvases.textFocus)
        return capture;
    for (const auto& [key, uiKey, repeats] : CANVAS_KEYS)
    {
        if (core::hasFlag(canvases.keysConsumed, uiKey))
            capture.keys.push_back(key);
    }
    // Shift+Tab moves the focus back
    if (core::hasFlag(canvases.keysConsumed, ui::InputKey::Tab))
        capture.keys.insert(capture.keys.end(), { platform::Key::LeftShift, platform::Key::RightShift });
    bool command = false;
    for (const auto& [key, uiKey] : CANVAS_COMMANDS)
    {
        if (core::hasFlag(canvases.keysConsumed, uiKey))
        {
            capture.keys.push_back(key);
            command = true;
        }
    }
    if (command)
        capture.keys.insert(capture.keys.end(), { platform::Key::LeftControl, platform::Key::RightControl });
    return capture;
}

auto canvasInputFrame(const platform::InputState& state, std::optional<math::Float2> cursor, double time, const std::function<std::string()>& clipboard)
    -> ui::InputFrame
{
    using platform::Key;
    const auto scroll = state.scroll();
    ui::InputFrame frame{
        .cursor = cursor,
        .primaryDown = state.mouseDown(platform::MouseButton::Left),
        .primaryPressed = state.mousePressed(platform::MouseButton::Left),
        .primaryReleased = state.mouseReleased(platform::MouseButton::Left),
        .shiftDown = state.keyDown(Key::LeftShift) || state.keyDown(Key::RightShift),
        .wheel = { static_cast<float>(scroll.x), static_cast<float>(scroll.y) },
        .text = std::string{ state.text() },
        .time = time,
    };
    for (const auto& [key, uiKey, repeats] : CANVAS_KEYS)
    {
        if (state.keyPressed(key) || (repeats && state.keyRepeated(key)))
            frame.keysPressed |= uiKey;
    }
    if (commandHeld(state))
    {
        for (const auto& [key, uiKey] : CANVAS_COMMANDS)
        {
            if (state.keyPressed(key))
                frame.keysPressed |= uiKey;
        }
        // The one time the clipboard is read: on X11 that is a round trip to its owner
        if (state.keyPressed(PASTE_KEY) && clipboard)
            frame.paste = clipboard();
    }
    return frame;
}

auto fedCanvasFrame(ui::InputFrame frame, double time) -> ui::InputFrame
{
    frame.time = time;
    return frame;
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

auto applyInputRequests(platform::InputMap& map, const platform::InputMap& project, std::span<const scripting::InputBindingRequests::Request> requests)
    -> bool
{
    using Requests = scripting::InputBindingRequests;
    // Checked as the file that would hold it, so what plays now also reads back in the next run
    const auto replace = [&map](std::string_view what, std::string_view name, const platform::InputMap& change) {
        const auto refuse = [&](std::string_view why) {
            log::warn("Cannot change the bindings of the input {} '{}': {}", what, name, why);
            return false;
        };
        if (const auto written = writeInputBindings(change); !written)
            return refuse(serialize::describe(written.error()));
        if (!layInputBindings(map, change).empty())
            return refuse(std::format("the project has no {} of this name", what));
        return true;
    };

    bool applied = false;
    for (const auto& request : requests)
    {
        const bool done = core::match(
            request,
            [&](const Requests::SetAction& action) {
                platform::InputMap change;
                change.addAction(action.name, action.sources);
                return replace("action", action.name, change);
            },
            [&](const Requests::SetAxis& axis) {
                platform::InputMap change;
                change.addAxis(axis.name, axis.bindings);
                return replace("axis", axis.name, change);
            },
            [&](const Requests::Reset&) {
                map = project;
                return true;
            });
        applied = applied || done;
    }
    return applied;
}

auto headlessCursor(const platform::InputState& state, rhi::Extent2D extent) -> std::optional<math::Float2>
{
    if (!state.hasCursor())
        return std::nullopt;
    const auto cursor = state.cursor();
    if (cursor.x < 0.0 || cursor.y < 0.0 || cursor.x >= static_cast<double>(extent.x) || cursor.y >= static_cast<double>(extent.y))
        return std::nullopt;
    return math::Float2{ static_cast<float>(cursor.x), static_cast<float>(cursor.y) };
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

void FrameContext::update(world::World& world, world::UpdateMode mode)
{
    assert(engine.m_worlds.contains(world) && "FrameContext::update: not one of the engine's worlds");
    auto& updates = reply.updates;
    if (const auto found = std::ranges::find(updates, &world, &ShellReply::WorldUpdate::world); found != updates.end())
        found->mode = mode;
    else
        updates.push_back({ .world = &world, .mode = mode });
}

void FrameContext::render(world::World& world)
{
    assert(engine.m_worlds.contains(world) && "FrameContext::render: not one of the engine's worlds");
    reply.render = &world;
}

auto FrameContext::instances(const world::World& world) const -> const render_passes::InstanceStore&
{
    assert(engine.m_worlds.contains(world) && "FrameContext::instances: not one of the engine's worlds");
    return engine.m_worlds.instances(world);
}

auto Engine::loadScene(assets::AssetId scene) -> std::expected<void, EngineError>
{
    return loadScene(world(), scene);
}

auto Engine::loadScene(world::World& world, assets::AssetId scene) -> std::expected<void, EngineError>
{
    assert(m_worlds.contains(world) && "Engine::loadScene: not one of the engine's worlds");
    resetWorld(world);
    auto created = m_assets->instantiateScene(world, m_types, scene);
    // After the new scene's requests: the assets it shares with the old one stay loaded
    m_assets->collect();
    if (!created)
        return std::unexpected{ makeError(EngineErrorCode::SceneFailed, describe(created.error())) };
    m_sceneChanges.setScene(world, scene);
    return {};
}

auto Engine::saveFolder() const -> std::optional<std::filesystem::path>
{
    if (!m_desc.saveFolder.empty())
        return m_desc.saveFolder;
#ifdef AEGIS_SHIPPING
    // In development the files go into the project, which a Shipping build doesn't have: only a shipped game's launcher
    // names a folder, its user data folder
    return std::nullopt;
#else
    return paths::saved(m_desc.project.empty() ? paths::project() : m_desc.project);
#endif
}

auto Engine::saveGameFile(std::string_view slot) const -> std::expected<std::filesystem::path, EngineError>
{
    if (auto checked = scripting::checkSlotName(slot); !checked)
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::move(checked.error())) };
    const auto folder = saveFolder();
    if (!folder)
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("No folder for the save game '{}': no user data folder was found", slot)) };
    return *folder / std::format("{}.save", slot);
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
    if (auto written = writeSaveFile(*file, serialize::writeSaveGame(*saveGame)); !written)
        return failed(std::move(written.error()));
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
    auto text = readTextFile(*file);
    if (!text)
        return failed(std::move(text.error()));
    auto saveGame = serialize::parseSaveGame(*text, m_types);
    if (!saveGame)
        return failed(std::format("{}: {}", file->string(), serialize::describe(saveGame.error())));

    resetKeepingMusic(world);
    m_sceneChanges.forget(world); // After the scripts' onDestroy: a scene asked for there must not replace the restored world
    m_playerDataSaves.forget(world);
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

auto Engine::savePlayerData(const reflect::TypeInfo& type) -> std::expected<void, EngineError>
{
    const auto* object = gameState().find(type.type);
    assert(object && scripting::isPlayerData(type) && "Engine::savePlayerData: not a type registered with registerPlayerData before start()");
    const auto failed = [&type](std::string why) {
        return std::unexpected{ makeError(EngineErrorCode::PlayerDataFailed, std::format("Failed to save the player data '{}': {}", type.name, why)) };
    };
    const auto folder = saveFolder();
    if (!folder)
        return failed("no user data folder was found");
    if (auto written = writeSaveFile(playerDataFile(*folder, type.name), serialize::writePlayerData(type, object)); !written)
        return failed(std::move(written.error()));
    return {};
}

void Engine::readPlayerData()
{
    const auto folder = saveFolder();
    if (!folder)
        return; // The launcher warned that nothing is saved
    gameState().readPlayerData([this, &folder](const reflect::TypeInfo& type, void* object) {
        const auto file = findPlayerDataFile(*folder, type);
        if (!file)
            return false;
        const auto failed = [&type](std::string_view why) {
            log::warn("The player data '{}' starts with its defaults: {}", type.name, why);
            return false;
        };
        const auto text = readTextFile(*file);
        if (!text)
            return failed(text.error());
        const auto skipped = serialize::readPlayerData(*text, type, object);
        if (!skipped)
            return failed(std::format("'{}': {}", file->string(), serialize::describe(skipped.error())));
        if (!skipped->empty())
        {
            std::string names;
            for (const auto& [name, line] : *skipped)
                names += std::format("{}'{}' (line {})", names.empty() ? "" : ", ", name, line);
            log::warn("The player data '{}' skips fields it doesn't have in '{}': {}", type.name, file->string(), names);
        }
        m_assets->resolve(type, object, m_types);
        return true;
    });
}

void Engine::runPlayerDataSaves()
{
    for (const auto& [type, worlds] : m_playerDataSaves.take())
    {
        const auto saved = savePlayerData(*type);
        if (!saved)
            log::warn("{}", describe(saved.error()));
        for (auto* world : worlds)
        {
            world->registry().events().emit(scripting::PlayerDataSaved{
                .type = type->name,
                .ok = saved.has_value(),
                .message = saved ? std::string{} : describe(saved.error()),
            });
        }
    }
}

void Engine::runInputRequests()
{
    const auto requests = m_inputRequests.take();
    if (requests.empty())
        return;
    auto map = inputState().map();
    if (!applyInputRequests(map, m_desc.projectFile.input, requests))
        return;
    setInputMap(std::move(map));
    if (m_appliesPlayerSettings)
        saveInputBindings();
}

void Engine::runSaveRequests()
{
    runPlayerDataSaves();
    runInputRequests();
}

void Engine::readInputBindings()
{
    const auto folder = saveFolder();
    if (!folder)
        return; // The launcher warned that nothing is saved
    const auto file = inputBindingsFile(*folder);
    if (!fileExists(file))
        return;
    const auto ignored = [](std::string_view why) { log::warn("The player's input bindings are ignored: {}", why); };
    const auto text = readTextFile(file);
    if (!text)
        return ignored(text.error());
    std::vector<SkippedBindings> skipped;
    const auto bindings = serialize::parseJson(*text).and_then([&skipped](const reflect::Node& input) { return readInput(input, &skipped); });
    if (!bindings)
        return ignored(std::format("'{}': {}", file.string(), serialize::describe(bindings.error())));
    auto map = m_desc.projectFile.input;
    skipped.append_range(layInputBindings(map, *bindings));
    for (const auto& [name, reason, line] : skipped)
        log::warn("The player's input bindings of '{}' in '{}' are skipped: {}{}", name, file.string(), line != 0 ? std::format("line {}: ", line) : "", reason);
    setInputMap(std::move(map));
}

void Engine::saveInputBindings()
{
    const auto failed = [](std::string_view why) { log::warn("Failed to save the player's input bindings: {}", why); };
    const auto folder = saveFolder();
    if (!folder)
        return failed("no user data folder was found");
    const auto file = inputBindingsFile(*folder);
    const auto changed = changedInputBindings(inputState().map(), m_desc.projectFile.input);
    if (changed.empty())
    {
        std::error_code error;
        std::filesystem::remove(file, error);
        if (error)
            failed(std::format("cannot remove '{}': {}", file.string(), error.message()));
        return;
    }
    if (const auto written = writeSaveFile(file, writeInputBindings(changed)); !written)
        failed(written.error());
}

void Engine::setInputMap(platform::InputMap map)
{
    if (m_platform->input)
        m_platform->input->setMap(std::move(map));
    else
        m_platform->headlessInput.setMap(std::move(map));
}

auto Engine::runQuitRequests(FrameContext& frame) -> std::vector<world::World*>
{
    auto quitting = m_sceneChanges.takeQuits();
    for (auto* asked : quitting)
    {
        // An earlier world's quit may have destroyed this one
        if (m_worlds.contains(*asked))
            m_shell->onQuitRequested(frame, *asked);
    }
    return quitting;
}

void Engine::runSceneRequests(std::span<world::World* const> quitting)
{
    for (const auto& [world, scene] : m_sceneChanges.takeSceneRequests())
    {
        // Both refusals come before the world is touched
        auto changed = std::ranges::contains(quitting, world) ? std::unexpected{ std::string{ "the world asked to quit" } } : checkSceneFile(m_assets->store(), scene);
        if (changed)
        {
            if (auto loaded = loadScene(*world, scene); !loaded)
            {
                changed = std::unexpected{ describe(loaded.error()) };
                log::error("Failed to change the scene: {}", changed.error());
            }
            else if (m_desc.waitForStartupAssets)
                waitForAssets();
        }
        world->registry().events().emit(scripting::SceneChangeFinished{
            .scene = scene,
            .ok = changed.has_value(),
            .message = changed ? std::string{} : std::move(changed.error()),
        });
    }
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
    m_waitForPipelines = true;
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
    resetWorld(world());
    SceneContext context{ .scene = world(), .types = m_types, .assets = *m_assets };
    initialize(context);
    m_assets->collect(); // After its requests: the assets it shares with the old scene stay loaded
}

void Engine::newScene()
{
    resetWorld(world());
    // The old scene's assets that nothing holds any more (an editor's undo history and other worlds may)
    m_assets->collect();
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
    if (!m_appliesPlayerSettings)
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
    if (m_platform->input)
        m_platform->input->setCursorMode(platform::CursorMode::Normal);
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
    if (!m_platform->window)
        return headlessCursor(m_platform->headlessInput, targetExtent());
    if (m_platform->input->cursorMode() == platform::CursorMode::Disabled)
        return std::nullopt;
    const auto pixels = m_platform->window->toPixels(m_platform->input->state().cursor());
    const auto [width, height] = m_platform->window->extent();
    if (pixels.x < 0.0 || pixels.y < 0.0 || pixels.x >= static_cast<double>(width) || pixels.y >= static_cast<double>(height))
        return std::nullopt;
    return math::Float2{ static_cast<float>(pixels.x), static_cast<float>(pixels.y) };
}

auto Engine::gameState() -> scripting::GameState&
{
    assert(m_gameState && "Engine::gameState: start() creates it");
    return *m_gameState;
}

void Engine::beginPlay()
{
    runSaveRequests(); // What the last play still asked for, as the end of a run writes it
    gameState().reset();
    readPlayerData();
    if (!m_appliesPlayerSettings)
        setInputMap(m_desc.projectFile.input); // Else its bindings are in their file, and stay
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
    for (auto* reply : { &m_reply, &m_lastReply })
    {
        std::erase_if(reply->updates, [&world](const ShellReply::WorldUpdate& update) { return update.world == &world; });
        if (reply->render == &world)
            reply->render = nullptr;
    }
    if (m_lastRendered == &world)
        m_lastRendered = nullptr; // A world created at its address later has other instances
    // Emptied first, so what its scripts ask for in their onDestroy is forgotten with the rest, without an answer
    world.reset();
    if (m_saveGames)
        m_saveGames->forget(world);
    m_sceneChanges.forget(world);
    m_playerDataSaves.forget(world);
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
    world.addSystem<particles::ParticleSystem>();
    if (m_spawner)
        world.registry().setContext<scripting::Spawner>(*m_spawner);
    if (m_saveGames)
        world.registry().setContext<scripting::SaveGames>(*m_saveGames);
    world.registry().setContext<scripting::SceneChanges>(m_sceneChanges);
    world.registry().setContext<scripting::PlayerDataSaves>(m_playerDataSaves);
    world.registry().setContext<scripting::PlayerSettingsRequests>(m_playerSettingsRequests);
    world.registry().setContext<scripting::InputBindingRequests>(m_inputRequests);
    if (m_gameState) // None yet for the main world, which start() gives it
        world.registry().setContext<scripting::GameState>(*m_gameState);
    world.addSystem<audio::AudioSystem>(*m_platform->audio);
    if (m_worldSetup)
        m_worldSetup(world);
}

void Engine::resetWorld(world::World& world)
{
    resetKeepingMusic(world);
    // A new scene: the requests of the old one's scripts go with it, those their onDestroy just made too, so a change
    // can't chain into the next frame
    if (m_saveGames)
        m_saveGames->forget(world);
    m_sceneChanges.forget(world);
    m_playerDataSaves.forget(world);
}

void Engine::resetKeepingMusic(world::World& world)
{
    auto music = audio::takeMusic(world.registry());
    m_worlds.reset(world);
    audio::giveMusic(world.registry(), std::move(music));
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
            // The shell's overlays draw in the world (debug lines), so under the game's UI, which draws over both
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
    m_appliesPlayerSettings = start.playerSettings;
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
    // Of the types registered by now, and before the game's world setup, which may read it
    m_gameState.emplace(m_types);
    readPlayerData();
    if (m_appliesPlayerSettings)
        readInputBindings();
    for (auto* existing : m_worlds.all())
        existing->registry().setContext<scripting::GameState>(*m_gameState);
    if (game && game->setupWorld)
        setWorldSetup([this, setup = game->setupWorld](world::World& world) { setup(*this, world); });
    setShell(start.createShell ? start.createShell(*this) : nullptr);
    if (game && game->onStartup)
    {
        if (auto started = game->onStartup(*this); !started)
            return failed(std::format("{} failed to start", game->name), std::move(started.error()));
    }
    // After the game's onStartup, which may set a first run's settings
    if (m_appliesPlayerSettings)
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
        runSaveRequests(); // What onStartup asked for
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
        timer->finish(); // First: the last frame's time ends here, without the write below
    runSaveRequests();   // What the last update asked for: there is no next safe point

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
        captureInput(m_lastReply);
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
        captureInput(m_reply);
    // The cameras the shell's UI asks for this frame; every world's main camera gets the aspect it renders at.
    const auto& views = m_reply.renderViews;
    updateCameraAspect(views);
    // The shown world's canvases take the input before its scripts (UiCanvasSystem); what they consume is kept
    // from those scripts in the same update (captureInput, through CanvasInput::routed).
    prepareCanvasInput(views);
    // Requested assets whose jobs finished are published, then the assets that became ready since the last frame:
    // a static mesh renderer that skipped a pending mesh or material is read again only with its world's whole
    // static set.
    m_assets->update();
    takePublishedAssets();
    mark(timer, FrameTimer::Mark::Assets);
    // Update: each world's systems run phase by phase, scripts first: they write the transforms, the others
    // derive from them (camera matrices included). In edit mode only the derived ones run.
    updateWorlds(begin);
    mark(timer, FrameTimer::Mark::Worlds);
    // Headless, the sounds advance by the frame's time; either way the finished ones are freed.
    m_platform->audio->advance(frameTimeSec);

    // Rendering: uploads queued this frame (or while loading) go first, on the same queue.
    if (auto flushed = device.flushUploads(); !flushed)
        return std::unexpected{ makeError(EngineErrorCode::DeviceFailed, std::format("Failed to flush uploads: {}", rhi::describe(flushed.error()))) };
    mark(timer, FrameTimer::Mark::Flush);
    // The passes draw one world's instances, camera, lights and sky as its last update left them.
    auto& shown = shownWorld();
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
        return std::unexpected{ followed.error() };
    // The atlas follows whether a spot or point light casts a shadow, which its castsShadows or the camera changes.
    if (auto followed = m_presentation->followShadowAtlas(scene); !followed)
        return std::unexpected{ followed.error() };
    // The passes read it until the end of this frame's iteration.
    const auto boundScene = m_presentation->frameScene().bind(scene);
    // The shown world's canvases the shell shows, laid out at each main view's extent, the game view's last, as
    // input reads its layout; the canvas passes draw them
    const auto* gameView = gameViewTarget(views);
    const auto gameViewName = gameView ? std::string_view{ gameView->name } : std::string_view{};
    const auto& canvases = m_canvasFrames->build(shown.registry(), m_reply.shownCanvases, m_presentation->viewPlan(), gameViewName, renderer.extent(),
        contentScale());
    const auto boundCanvases = m_presentation->canvasSource().bind(canvases);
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
    auto rendered = renderer.renderFrame([this, &frameGraph, &instances, &device, &materials](const aegis::renderer::Renderer::FrameInfo& info) {
        m_lastFrameIndex = info.frameIndex;
        materials = instances.updateMaterials(device, info.frameIndex, FRAMES_IN_FLIGHT);
        if (materials)
            materials = instances.updateSkinning(device, info.frameIndex, FRAMES_IN_FLIGHT);
        if (!materials)
            return; // Nothing drawn: the frame fails below
        frameGraph.execute(info.cmd, info.frameIndex, info.target);
        // Recorded: the next frame needs only what changes after this one.
        instances.endFrame();
    });
    if (!rendered)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, std::format("Failed to render a frame: {}", aegis::renderer::describe(rendered.error()))) };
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
    setInputMap(file.input);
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

auto Engine::resize() -> std::expected<void, EngineError>
{
    auto& renderer = *m_gpu->renderer;
    if (auto resized = renderer.resize(rhi::Extent2D{ m_platform->window->extent() }); !resized)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, std::format("Failed to resize the renderer: {}", renderer::describe(resized.error()))) };
    m_platform->window->resetResized();
    return m_presentation->targetResized();
}

auto Engine::inputState() const -> const platform::InputState&
{
    return m_platform->input ? m_platform->input->state() : m_platform->headlessInput;
}

void Engine::setCaptured(const InputCapture& capture)
{
    if (m_platform->input)
        m_platform->input->setCaptured(capture.keyboard, capture.mouse, capture.keys, capture.text);
    else
        m_platform->headlessInput.setCaptured(capture.keyboard, capture.mouse, capture.keys, capture.text);
}

auto Engine::clipboardText() const -> std::string
{
    return m_platform->window ? m_platform->window->clipboardText() : m_platform->headlessClipboard;
}

void Engine::setClipboardText(std::string_view text)
{
    if (m_platform->window)
        m_platform->window->setClipboardText(text);
    else
        m_platform->headlessClipboard = text;
}

void Engine::captureInput(const ShellReply& reply)
{
    setCaptured(withCanvasCapture(reply.capture, m_canvasInput.consumed));
}

void Engine::prepareCanvasInput(const std::vector<RenderView>& views)
{
    m_canvasInput.target = nullptr;
    const auto feed = std::exchange(m_canvasFeed, std::nullopt);
    auto& shown = shownWorld();
    const auto update = std::ranges::find(m_reply.updates, &shown, &ShellReply::WorldUpdate::world);
    if (update == m_reply.updates.end() || update->mode != world::UpdateMode::Play)
    {
        // No canvas takes input this frame, so none keeps it from the game (headless, where no frame start captures
        // again, from this frame's update)
        m_canvasInput.consumed = {};
        captureInput(m_reply);
        return;
    }

    const auto extent = gameViewExtent(views);
    m_canvasInput.viewSize = { static_cast<float>(extent.x), static_cast<float>(extent.y) };
    // The UI's clock, which ticked before this: headless at the fixed delta, so a run's click counts don't depend on the
    // machine
    const double time = m_clock.elapsed();
    if (feed)
        m_canvasInput.frame = fedCanvasFrame(*feed, time);
    else
    {
        // The canvases read past what they consumed themselves, but not past what the shell keeps. Headless, the
        // input is the one checks apply events to, which the scripts read with the same capture.
        setCaptured(m_reply.capture);
        // Only a control that takes text gets a paste, so without a text focus (as of the last routing) Ctrl+V reads no
        // clipboard: a game's own Ctrl and V bindings cost nothing
        const std::function<std::string()> clipboard = [this] { return clipboardText(); };
        m_canvasInput.frame = canvasInputFrame(inputState(), m_reply.gameCursor, time, m_canvasInput.consumed.textFocus ? clipboard : std::function<std::string()>{});
        captureInput(m_reply);
    }
    m_canvasInput.routed = [this, fromPlatform = !feed] {
        // What a control copied or cut
        if (const auto copied = std::exchange(m_canvasInput.consumed.clipboard, std::nullopt))
            setClipboardText(*copied);
        // What the canvases consumed of the platform's frame replaces last frame's, before the scripts read
        if (fromPlatform)
            captureInput(m_reply);
    };
    m_canvasInput.target = &shown.registry();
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
        .canvasTextFocus = m_canvasInput.consumed.textFocus,
        .reply = m_reply,
    };
    // First, so the data is in its file whatever the quits, scene changes and loads end
    runSaveRequests();
    if (m_playerSettingsRequests.take())
        applyPlayerSettings();
    // In this order: a world that quits gets no scene change, and a new scene forgets its world's save game load
    const auto quitting = runQuitRequests(frame);
    runSceneRequests(quitting);
    runLoadRequests();
    m_shell->onFrame(frame);
    m_presentation->endFrame();
}

void Engine::updateWorlds(core::FrameClock::Clock::time_point now)
{
    for (auto* each : m_worlds.all())
    {
        const auto update = std::ranges::find(m_reply.updates, each, &ShellReply::WorldUpdate::world);
        if (update == m_reply.updates.end())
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
    // A Sky that names no environment is drawn with the default one, and so is one whose environment is still pending
    // meanwhile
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
