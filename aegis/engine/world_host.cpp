module;

#include <cassert>

module aegis.engine;

import std;
import aegis.animation;
import aegis.asset_library;
import aegis.assets.data;
import aegis.assets.store;
import aegis.audio;
import aegis.core;
import aegis.debug_draw;
import aegis.particles;
import aegis.physics;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;
import :input_router;
import :player_store;
import :save_folder;
import :world_host;

namespace aegis
{
namespace
{
// What Script::spawn instantiates through: the engine's asset library.
class AssetSpawner final : public scripting::Spawner
{
public:
    explicit AssetSpawner(AssetLibrary& assets) :
        m_assets(assets)
    {
    }

    auto spawn(world::World& world, assets::AssetId scene, world::Entity parent)
        -> std::expected<world::Entity, std::string> override
    {
        auto holder = m_assets.instantiateScene(world, scene, parent);
        if (!holder)
            return std::unexpected{ describe(holder.error()) };
        return *holder;
    }

private:
    AssetLibrary& m_assets;
};

// What Script::saveGame saves through: the host's saveGame. The host runs the loads itself
// (WorldHost::runLoadRequests).
class EngineSaveGames final : public scripting::SaveGames
{
public:
    explicit EngineSaveGames(WorldHost& host) :
        m_host(host)
    {
    }

    auto save(world::World& world, std::string_view slot) -> std::expected<void, std::string> override
    {
        auto saved = m_host.saveGame(world, slot);
        if (!saved)
            return std::unexpected{ describe(saved.error()) };
        return {};
    }

private:
    WorldHost& m_host;
};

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
}

WorldHost::WorldHost(const Desc& desc) :
    m_assets{ desc.assets },
    m_types{ desc.types },
    m_input{ desc.input },
    m_audio{ desc.audio },
    m_physics{ desc.physics },
    m_player{ desc.player },
    m_saveFolder{ desc.saveFolder },
    m_spawner{ std::make_unique<AssetSpawner>(desc.assets) },
    m_saveGames{ std::make_unique<EngineSaveGames>(*this) }
{
}

auto WorldHost::create() -> world::World&
{
    return m_worlds.create();
}

void WorldHost::destroy(world::World& world)
{
    // Emptied first, so what its scripts ask for in their onDestroy is forgotten with the rest, without an answer
    world.reset();
    forgetRequests(world);
    m_worlds.destroy(world);
}

void WorldHost::setGameSetup(std::function<void(world::World& world)> setup)
{
    m_worldSetup = std::move(setup);
    if (!m_worldSetup)
        return;
    for (auto* existing : m_worlds.all())
        m_worldSetup(*existing);
}

auto WorldHost::loadScene(world::World& world, assets::AssetId scene) -> std::expected<void, EngineError>
{
    assert(m_worlds.contains(world) && "Engine::loadScene: not one of the engine's worlds");
    resetWorld(world);
    auto created = m_assets.instantiateScene(world, scene);
    // After the new scene's requests: the assets it shares with the old one stay loaded
    m_assets.collect();
    if (!created)
        return std::unexpected{ makeError(EngineErrorCode::SceneFailed, describe(created.error())) };
    m_sceneChanges.setScene(world, scene);
    return {};
}

void WorldHost::buildScene(world::World& world, const std::function<void(SceneContext& context)>& initialize)
{
    resetWorld(world);
    SceneContext context{ .world = world, .types = m_types, .assets = m_assets };
    initialize(context);
    m_assets.collect(); // After its requests: the assets it shares with the old scene stay loaded
}

void WorldHost::newScene(world::World& world)
{
    resetWorld(world);
    // The old scene's assets that nothing holds any more (an editor's undo history and other worlds may)
    m_assets.collect();
}

auto WorldHost::saveGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>
{
    assert(m_worlds.contains(world) && "Engine::saveGame: not one of the engine's worlds");
    const auto failed = [slot](std::string why) {
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("Failed to save the game to slot '{}': {}", slot, why)) };
    };
    auto file = saveGameFile(m_saveFolder, slot);
    if (!file)
        return std::unexpected{ std::move(file.error()) };
    auto saveGame = serialize::snapshot(world, m_types);
    if (!saveGame)
        return failed(serialize::describe(saveGame.error()));
    if (auto written = writeSaveFile(*file, serialize::writeSaveGame(*saveGame)); !written)
        return failed(std::move(written.error()));
    return {};
}

auto WorldHost::loadGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>
{
    assert(m_worlds.contains(world) && "Engine::loadGame: not one of the engine's worlds");
    const auto failed = [slot](std::string why) {
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("Failed to load the game from slot '{}': {}", slot, why)) };
    };
    auto file = saveGameFile(m_saveFolder, slot);
    if (!file)
        return std::unexpected{ std::move(file.error()) };
    // Read and checked before the world is touched: a missing, damaged or incompatible save game leaves it as it is
    auto text = core::readText(*file);
    if (!text)
        return failed(std::move(text.error()));
    auto saveGame = serialize::parseSaveGame(*text, m_types);
    if (!saveGame)
        return failed(std::format("{}: {}", file->string(), serialize::describe(saveGame.error())));

    resetKeepingMusic(world);
    m_sceneChanges.forget(world); // After the scripts' onDestroy: a scene asked for there must not replace the restored world
    m_player.forget(world);
    const auto prepare = [this](const reflect::TypeInfo& type, void* component) { m_assets.resolve(type, component); };
    auto restored = serialize::restore(world, m_types, *saveGame, prepare);
    // After the save game's requests: the assets it shares with the world it replaced stay loaded
    m_assets.collect();
    // The reset threw away the saves its scripts had queued
    m_saveGames->dropQueuedSaves(world);
    if (!restored)
        return failed(serialize::describe(restored.error()));
    return {};
}

void WorldHost::takePublishedAssets()
{
    if (m_assets.takeReadied().resync)
    {
        for (auto* each : m_worlds.all())
            each->registry().invalidateStatic();
    }
    // A model file's scene publishes after its model: the holders that waited for it get their entities, whose meshes
    // and materials are ready
    const auto prepare = [this](const reflect::TypeInfo& type, void* component) { m_assets.resolve(type, component); };
    for (auto* each : m_worlds.all())
        (void)serialize::placePendingInstances(each->registry(), m_types, prepare);
}

void WorldHost::waitForAssets()
{
    // The entities placed for a pending instance may request assets of their own: those are waited for too
    do
    {
        m_assets.waitForAssets();
        takePublishedAssets();
    } while (m_assets.jobsInFlight() != 0);
}

auto WorldHost::takeQuits() -> std::vector<world::World*>
{
    return m_sceneChanges.takeQuits();
}

auto WorldHost::runSceneRequests(std::span<world::World* const> quitting, bool waitForAssets) -> bool
{
    bool waited = false;
    for (const auto& [world, scene] : m_sceneChanges.takeSceneRequests())
    {
        // Both refusals come before the world is touched
        auto changed = std::ranges::contains(quitting, world) ? std::unexpected{ std::string{ "the world asked to quit" } } : checkSceneFile(m_assets.store(), scene);
        if (changed)
        {
            if (auto loaded = loadScene(*world, scene); !loaded)
            {
                changed = std::unexpected{ describe(loaded.error()) };
                log::error("Failed to change the scene: {}", changed.error());
            }
            else if (waitForAssets)
            {
                this->waitForAssets();
                waited = true;
            }
        }
        world->registry().events().emit(scripting::SceneChangeFinished{
            .scene = scene,
            .ok = changed.has_value(),
            .message = changed ? std::string{} : std::move(changed.error()),
        });
    }
    return waited;
}

void WorldHost::runLoadRequests()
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

void WorldHost::setUpWorld(world::World& world)
{
    // The engine's systems, always present. Their phases order them (animation, scripts, physics, then
    // transforms, then cameras); the game's come after them (setGameSetup), in the phase they declare.
    if (debug_draw::enabled)
        world.addSystem<debug_draw::DebugDrawSystem>(); // First: what any other system draws in an update belongs to it
    world.addSystem<animation::AnimationSystem>();      // PreUpdate: poses and attached colliders are current before the fixed steps
    // Headless, scripts see the input map and what checks apply, and have no cursor to change (a null device)
    world.addSystem<scripting::ScriptSystem>(m_input.state(), m_input.device());
    world.addSystem<physics::PhysicsSystem>(m_physics);                        // After the scripts, whose fixed steps move kinematic bodies
    world.addSystem<UiCanvasSystem>(m_assets, m_types, m_input.canvasInput()); // PreUpdate: the scripts find this frame's trees and events
    world.addSystem<world::TransformSystem>();
    world.addSystem<world::CameraSystem>();
    world.addSystem<particles::ParticleSystem>();
    world.registry().setContext<scripting::Spawner>(*m_spawner);
    world.registry().setContext<scripting::SaveGames>(*m_saveGames);
    world.registry().setContext<scripting::SceneChanges>(m_sceneChanges);
    world.registry().setContext<const reflect::TypeRegistry>(m_types); // Entity::addScript finds a script's type there

    m_player.attach(world.registry()); // The game state too, once Engine::start made it: not yet for the main world
    world.addSystem<audio::AudioSystem>(m_audio);
    if (m_worldSetup)
        m_worldSetup(world);
}

void WorldHost::resetWorld(world::World& world)
{
    resetKeepingMusic(world);
    // A new scene: the requests of the old one's scripts go with it, those their onDestroy just made too, so a change
    // can't chain into the next frame
    forgetRequests(world);
}

void WorldHost::forgetRequests(world::World& world)
{
    m_saveGames->forget(world);
    m_sceneChanges.forget(world);
    m_player.forget(world);
}

void WorldHost::resetKeepingMusic(world::World& world)
{
    auto music = audio::takeMusic(world.registry());
    m_worlds.reset(world);
    audio::giveMusic(world.registry(), std::move(music));
}
}
