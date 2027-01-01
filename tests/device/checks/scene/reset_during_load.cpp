module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.serialize;
import aegis.world;

namespace aegis::test
{
namespace
{
class ResetDuringLoadCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        m_engine = &engine;
        return {};
    }

    // The scene loaded without waiting, so its requests are in flight at the first frame's safe
    // point, where the main world is reset (Engine::newScene) while their jobs run. Nothing holds their slots any more,
    // so each finished job is dropped, by this frame's update or the wait at the next: its pending slots are erased,
    // and the library holds as many slots as before the scene loaded. That frame loads the scene again without
    // waiting, resets it at once and loads it once more: each request finds its load still running and takes its slot
    // over, starting no new job. Frames render while they publish, until resetWaitFrame waits for them: no slot may
    // stay pending. The helmet's model loads among them: its holder has no entities until the model has published
    // (serialize::PendingInstance), and has them after the wait.
    // Validation (the run's exit code) covers the uploads that finish after a reset. This runs before the engine
    // publishes the frame's finished requests.
    auto beforeUpdate(FrameContext& /*context*/, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t reloadFrame{ 1 };
        constexpr std::uint32_t resetWaitFrame{ 4 };
        auto& assets = m_engine->assets();
        const auto loadAgain = [this, &assets]() -> std::expected<void, std::string> {
            const auto scene = assets.find(run().scene);
            if (!scene)
                return std::unexpected{ std::format("{} is not in the sample project", run().scene) };
            if (auto loaded = m_engine->loadScene(*scene); !loaded)
                return std::unexpected{ std::format("loading the scene again: {}", describe(loaded.error())) };
            return {};
        };
        if (frame == 0)
        {
            m_resetInFlight = assets.jobsInFlight();
            if (m_resetInFlight == 0)
                return std::unexpected{ "no request was in flight at the first frame: the scene's assets published before the reset" };
            if (auto waiting = checkHelmetWaits(true); !waiting)
                return waiting;
            m_engine->newScene();
        }
        else if (frame == reloadFrame)
        {
            assets.waitForAssets(); // Drops what the update didn't
            if (const auto slots = assets.slotCount(); slots != run().slotsBefore || assets.pendingCount() != 0)
                return std::unexpected{ std::format("the dropped requests left {} asset slots ({} pending), {} before the scene loaded",
                    slots, assets.pendingCount(), run().slotsBefore) };
            if (auto loaded = loadAgain(); !loaded)
                return loaded;
            m_takeOverInFlight = assets.jobsInFlight();
            if (m_takeOverInFlight == 0)
                return std::unexpected{ "loading the scene again requested nothing" };
            m_engine->newScene();
            if (auto loaded = loadAgain(); !loaded)
                return loaded;
            if (const auto inFlight = assets.jobsInFlight(); inFlight != m_takeOverInFlight)
                return std::unexpected{ std::format("{} requests in flight after a reset and a load, {} before: the running loads were not taken over",
                    inFlight, m_takeOverInFlight) };
            if (auto waiting = checkHelmetWaits(true); !waiting)
                return waiting;
        }
        else if (frame == resetWaitFrame)
        {
            m_engine->waitForAssets();
            if (const auto pending = assets.pendingCount(); pending != 0 || assets.jobsInFlight() != 0)
                return std::unexpected{ std::format("{} asset slots still pending and {} requests in flight after waitForAssets", pending, assets.jobsInFlight()) };
            if (auto placed = checkHelmetWaits(false); !placed)
                return placed;
            std::println("Reset during load verified: {} requests dropped by a reset, {} taken over by a load after another; none pending after the wait",
                m_resetInFlight, m_takeOverInFlight);
        }
        return {};
    }

private:
    // Whether the holder of the helmet's model instance still waits for its model ('waits'): it
    // is marked (serialize::PendingInstance) and has no entities; or it has them.
    auto checkHelmetWaits(bool waits) const -> std::expected<void, std::string>
    {
        auto& registry = m_engine->world().registry();
        world::Entity holder;
        for (auto&& [entity, name] : registry.view<Name>().each())
        {
            if (name.name == "DamagedHelmet")
                holder = world::Entity{ entity };
        }
        if (!holder || !registry.has<serialize::SceneInstance>(holder))
            return std::unexpected{ std::format("{} has no DamagedHelmet holding a scene instance", run().scene) };
        const bool marked = registry.has<serialize::PendingInstance>(holder);
        const bool members = static_cast<bool>(registry.get<Children>(holder).first);
        if (waits && (!marked || members))
            return std::unexpected{ "the helmet's instance did not wait for its model: its entities exist before the model published" };
        // Its scene's request is one of the requests in flight that the reset drops or the load takes over
        if (waits && registry.get<serialize::SceneInstance>(holder).scene.state() != assets::AssetState::Pending)
            return std::unexpected{ "the helmet's instance is marked, but its scene is not pending" };
        if (!waits && (marked || !members))
            return std::unexpected{ "the helmet's instance has no entities after waitForAssets" };
        return {};
    }

    Engine* m_engine{ nullptr };
    std::size_t m_resetInFlight{ 0 };    // The requests in flight at the first reset
    std::size_t m_takeOverInFlight{ 0 }; // The loads a reset and a load took over
};

const RegisterSceneCheck<ResetDuringLoadCheck> registered{ {
    .name = "reset-during-load",
    .summary = "the world is reset while its assets load, and the scene loaded again gets every one",
    .paths = CheckPaths::CpuDriven,
    .loadsInBackground = true,
} };
}
}
