module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.paths;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

namespace aegis::test
{
namespace
{
// What SaveGameAsker asks for in its next update, once, and the SaveGameFinished events it read. Kept outside the script,
// which the load replaces.
enum class SaveGameAsk : std::uint8_t
{
    None,
    Save,
    Load,
};
SaveGameAsk g_saveGameAsk{ SaveGameAsk::None };
std::string g_saveGameSlot;
std::vector<scripting::SaveGameFinished> g_saveGameFinished;

// Saves or loads the slot g_saveGameSlot when the shell asks, and records the answers.
struct SaveGameAsker : scripting::Script
{
    void onUpdate(scripting::ScriptContext& context, float) override
    {
        for (const auto& finished : context.events<scripting::SaveGameFinished>())
            g_saveGameFinished.push_back(finished);
        switch (std::exchange(g_saveGameAsk, SaveGameAsk::None))
        {
        case SaveGameAsk::Save:
            context.saveGame(g_saveGameSlot);
            break;
        case SaveGameAsk::Load:
            context.loadGame(g_saveGameSlot);
            break;
        case SaveGameAsk::None:
            break;
        }
    }
};

class SaveGameCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        if (auto registered = scripting::registerScript<SaveGameAsker>(engine.types(), "SaveGameAsker"); !registered)
            return std::unexpected{ std::format("registering SaveGameAsker: {}", reflect::describe(registered.error())) };
        // A slot of its own, so runs at the same time don't share a file
        g_saveGameSlot = std::format("aegis-test-{:016x}", std::random_device{}() * 0x100000001ull);
        return {};
    }

    // A script saves the world to a save slot, the shell destroys one root entity and moves another, and
    // the script loads the slot back. Called once per frame at the safe point, after the engine ran the loads scripts
    // asked for. Frame saveAskFrame attaches SaveGameAsker to a new entity, which asks for the save in update
    // saveAskFrame; it runs at the start of the next update. The frame after, the file exists: the shell records the
    // entities, destroys one, moves another and has the script ask for the load, which the next frame's safe point
    // runs, before this. That frame finds both entities as they were saved and the entity count as it was; the
    // frame after, the restored script has read the load's SaveGameFinished. Then a missing slot and a bad slot name
    // fail and leave the world as it is, and the slot's file is deleted.
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t saveAskFrame{ 5 };
        constexpr std::uint32_t changeFrame{ saveAskFrame + 2 };
        constexpr std::uint32_t restoredFrame{ changeFrame + 1 };
        constexpr std::uint32_t answeredFrame{ restoredFrame + 1 };
        auto& registry = context.world.registry();
        const auto file = paths::saved(paths::project()) / std::format("{}.save", g_saveGameSlot);

        if (frame == saveAskFrame)
        {
            const auto asker = registry.create("SaveGameAsker");
            if (auto attached = scripting::attachScript(registry, context.types, asker, "SaveGameAsker"); !attached)
                return std::unexpected{ std::format("attaching SaveGameAsker: {}", reflect::describe(attached.error())) };
            g_saveGameAsk = SaveGameAsk::Save;
        }
        else if (frame == changeFrame)
        {
            if (!std::filesystem::exists(file))
                return std::unexpected{ std::format("the save did not write '{}'", file.string()) };
            // A root entity to destroy and another to move: neither the main camera nor one with scripts
            std::vector<world::Entity> roots;
            for (const auto handle : registry.view<StableId, Transform>())
            {
                const world::Entity entity{ handle };
                const bool root = !registry.has<Parent>(entity) || !registry.get<Parent>(entity).entity;
                if (root && entity != context.world.mainCamera() && !registry.has<scripting::Scripts>(entity))
                    roots.push_back(entity);
            }
            if (roots.size() < 2)
                return std::unexpected{ std::format("the test scene has {} root entities without scripts, two are needed", roots.size()) };
            std::ranges::sort(roots, {}, [&registry](world::Entity entity) { return registry.get<StableId>(entity).value; });
            m_saveCount = registry.entityCount();
            m_saveDestroyed = registry.get<StableId>(roots[0]);
            m_saveMoved = registry.get<StableId>(roots[1]);
            m_saveLocation = registry.get<Transform>(roots[1]).location;
            registry.destroy(roots[0]);
            registry.get<Transform>(roots[1]).location.x += 5.0f;
            registry.markStaticDirty(roots[1]);
            g_saveGameAsk = SaveGameAsk::Load;
        }
        else if (frame == restoredFrame)
        {
            if (!registry.find(m_saveDestroyed))
                return std::unexpected{ std::format("the destroyed entity {:016x} is not back after the load", m_saveDestroyed.value) };
            const auto moved = registry.find(m_saveMoved);
            if (!moved)
                return std::unexpected{ std::format("the moved entity {:016x} is gone after the load", m_saveMoved.value) };
            const auto location = registry.get<Transform>(moved).location;
            if (math::length(location - m_saveLocation) > 1e-5f)
                return std::unexpected{ std::format("the moved entity is at ({}, {}, {}) after the load, saved at ({}, {}, {})", location.x, location.y,
                    location.z, m_saveLocation.x, m_saveLocation.y, m_saveLocation.z) };
            if (registry.entityCount() != m_saveCount)
                return std::unexpected{ std::format("{} entities after the load, {} when it was saved", registry.entityCount(), m_saveCount) };
        }
        else if (frame == answeredFrame)
        {
            const auto answered = [](bool load) {
                return std::ranges::any_of(g_saveGameFinished, [load](const scripting::SaveGameFinished& finished) {
                    return finished.load == load && finished.ok && finished.slot == g_saveGameSlot;
                });
            };
            if (!answered(false) || !answered(true) || g_saveGameFinished.size() != 2)
                return std::unexpected{ std::format("the script read {} SaveGameFinished events, expected the save's and the load's, both ok", g_saveGameFinished.size()) };

            const auto count = registry.entityCount();
            if (context.engine.loadGame(context.world, "aegis-test-missing-slot"))
                return std::unexpected{ "loading a missing slot succeeded" };
            if (context.engine.loadGame(context.world, "../outside") || context.engine.saveGame(context.world, "../outside"))
                return std::unexpected{ "a bad slot name was accepted" };
            if (registry.entityCount() != count || !registry.find(m_saveMoved))
                return std::unexpected{ "a failed load changed the world" };

            std::error_code error;
            std::filesystem::remove(file, error);
            if (error)
                return std::unexpected{ std::format("cannot delete '{}': {}", file.string(), error.message()) };
            std::println("Save game verified: a script saved the world and loaded it back, with the destroyed and the moved entity as they were saved");
        }
        return {};
    }

private:
    std::size_t m_saveCount{ 0 }; // The entities when the world was saved
    StableId m_saveDestroyed;     // The root entity destroyed after the save
    StableId m_saveMoved;         // The root entity moved after the save
    math::Float3 m_saveLocation;  // Its saved location
};

const RegisterSceneCheck<SaveGameCheck> registered{ {
    .name = "save-game",
    .summary = "a script saves the world to a slot and loads it back as it was saved",
    .paths = CheckPaths::CpuDriven,
} };
}
}
