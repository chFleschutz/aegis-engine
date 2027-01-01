module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

namespace aegis::test
{
namespace
{
// What CubeSpawner announces.
struct CubeSpawned
{
    world::Entity holder;
};

// Spawns the engine's cube as its entity's child in its first update and announces it; destroys it when the
// check asks.
struct CubeSpawner : scripting::Script
{
    Entity holder;
    bool spawned{ false }; // An Entity says only whether it still exists
    bool destroyNow{ false };

    void onUpdate(float) override
    {
        if (!spawned)
        {
            spawned = true;
            holder = spawn(assets::engine::cube, entity(), Transform{ .location = { 0.9f, 0.0f, 0.0f }, .scale = math::Float3{ 0.3f } });
            emit(CubeSpawned{ holder });
        }
        if (destroyNow)
        {
            holder.destroy();
            destroyNow = false;
        }
    }
};

class SpawnCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        if (auto registered = scripting::registerScript<CubeSpawner>(engine.types(), "CubeSpawner"); !registered)
            return std::unexpected{ std::format("registering CubeSpawner: {}", reflect::describe(registered.error())) };
        return {};
    }

    // A script spawns the engine's cube and destroys it again while frames are in flight. Called once per
    // frame at the safe point; the world updates after it (FrameContext::update). A script spawns at once, but what it
    // destroys goes at the start of the update after the one that asks. Frame 1 attaches CubeSpawner to a new entity:
    // update 1 spawns the cube as the entity's child and announces it in an event. Frame 2 sees the cube's holder as
    // the spawner's child, holding a drawn mesh, and frame 3 the event naming it. Frame spawnDestroyFrame asks the
    // script to destroy the cube; two frames later it and its children are gone. The frame after the cube came and the
    // one after it went, the instance pass wrote the static instances the scene holds.
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t attachFrame{ 1 };
        constexpr std::uint32_t spawnedFrame{ attachFrame + 1 };
        constexpr std::uint32_t announcedFrame{ spawnedFrame + 1 };
        constexpr std::uint32_t destroyedFrame{ spawnDestroyFrame + 2 };
        auto& registry = context.world.registry();
        if (frame == attachFrame)
        {
            m_spawnBaseline = drawableStatic(registry);
            // Loaded now, so the script's spawn has the cube's entities at once
            (void)context.assets.loadModel(assets::engine::cube);
            m_spawner = registry.create("Spawner");
            if (auto attached = scripting::attachScript(registry, context.types, m_spawner, "CubeSpawner"); !attached)
                return std::unexpected{ std::format("attaching CubeSpawner: {}", reflect::describe(attached.error())) };
        }
        else if (frame == spawnedFrame)
        {
            const auto holder = cubeSpawner(registry).holder;
            if (!registry.valid(holder))
                return std::unexpected{ "the spawned cube's holder does not exist after the update that spawned it" };
            if (registry.get<Parent>(holder).entity != m_spawner)
                return std::unexpected{ "the spawned cube is not the spawner's child" };
            const auto drawn = drawableStatic(registry);
            if (drawn <= m_spawnBaseline)
                return std::unexpected{ std::format("spawning the cube left {} drawable static entities, {} before", drawn, m_spawnBaseline) };
            std::println("Spawn verified: the script's cube exists after the update that spawned it, {} -> {} static instances", m_spawnBaseline, drawn);
        }
        else if (frame == spawnDestroyFrame)
            cubeSpawner(registry).destroyNow = true;
        else if (frame == destroyedFrame)
        {
            if (registry.valid(cubeSpawner(registry).holder))
                return std::unexpected{ "the spawned cube's holder survives the update after its destroy" };
            if (const auto drawn = drawableStatic(registry); drawn != m_spawnBaseline)
                return std::unexpected{ std::format("destroying the cube left {} drawable static entities, {} before the spawn", drawn, m_spawnBaseline) };
            std::println("Spawn verified: the script destroyed its cube with its children");
        }
        else if (frame == announcedFrame || frame == destroyedFrame + 1)
        {
            if (frame == announcedFrame)
            {
                const auto events = registry.events().read<CubeSpawned>();
                if (events.size() != 1 || events[0].holder != cubeSpawner(registry).holder)
                    return std::unexpected{ std::format("{} CubeSpawned events readable, expected the one naming the holder", events.size()) };
            }
            const auto expected = drawableStatic(registry);
            if (const auto written = writtenStatic(context.frameGraph); written && *written != expected)
                return std::unexpected{ std::format("{} static instances written, the scene has {}", *written, expected) };
        }
        return {};
    }

private:
    // The frame that asks CubeSpawner to destroy its cube.
    static constexpr std::uint32_t spawnDestroyFrame{ 20 };

    [[nodiscard]] auto cubeSpawner(world::Registry& registry) const -> CubeSpawner&
    {
        return *dynamic_cast<CubeSpawner*>(registry.get<scripting::Scripts>(m_spawner).entries[0].script.get());
    }

    world::Entity m_spawner;            // The entity with CubeSpawner
    std::uint32_t m_spawnBaseline{ 0 }; // Drawable static entities before the spawn
};

const RegisterSceneCheck<SpawnCheck> registered{ {
    .name = "spawn",
    .summary = "a script spawns the engine's cube while frames are in flight and destroys it again",
} };
}
}
