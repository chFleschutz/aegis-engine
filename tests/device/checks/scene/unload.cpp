module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.world;

namespace aegis::test
{
namespace
{
// An ID no asset has, loaded as a material, which fails and gets the fallback material.
constexpr assets::AssetId missingMaterial{ 0x7e5a1c3b9d2f4068 };

class UnloadCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        m_engine = &engine;
        return {};
    }

    // A third of the way in, the main world switches to an empty scene (Engine::newScene), which must release
    // what the scene loaded: the asset library holds as many slots as before the scene loaded. At two thirds the scene
    // loads again under the same IDs, into as many slots as the first time, and at five sixths it loads over itself,
    // keeping the slots of the assets it shares with itself; it renders to the last frame, which the
    // offscreen frame check reads back. The frames between render the empty world.
    auto beforeUpdate(FrameContext& /*context*/, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame == 0)
        {
            m_loadedSlots = m_engine->assets().slotCount();
            // A material that fails to load: its fallback material and the checker texture it holds must go too
            if (m_engine->assets().loadMaterial(missingMaterial).state() != assets::AssetState::Failed)
                return std::unexpected{ std::format("material {} loaded, expected it to fail", missingMaterial) };
        }
        if (frame == run().frames / 3)
        {
            m_engine->newScene();
            const auto slots = m_engine->assets().slotCount();
            if (slots != run().slotsBefore)
                return std::unexpected{ std::format("the library holds {} asset slots after switching to an empty scene, {} before the scene loaded ({} with it)",
                    slots, run().slotsBefore, m_loadedSlots) };
            std::println("Asset unload verified: {} asset slots with the scene, back to {} after switching to an empty scene", m_loadedSlots, slots);
        }
        if (frame == 2 * run().frames / 3)
        {
            const auto scene = m_engine->assets().find(run().scene);
            if (!scene)
                return std::unexpected{ std::format("{} is not in the sample project", run().scene) };
            if (auto loaded = m_engine->loadScene(*scene); !loaded)
                return std::unexpected{ std::format("loading the scene again: {}", describe(loaded.error())) };
            m_engine->waitForAssets();
            const auto slots = m_engine->assets().slotCount();
            if (slots != m_loadedSlots)
                return std::unexpected{ std::format("the scene loaded again into {} asset slots, the first time into {}", slots, m_loadedSlots) };
            std::println("Asset reload verified: the scene loaded again into {} asset slots", slots);
        }
        if (frame == 5 * run().frames / 6 && frame != 2 * run().frames / 3)
        {
            // The scene loads over itself: the assets both scenes use keep their slots instead of loading again. A
            // weak reference leaves the slot to the library's collect.
            std::weak_ptr<const void> meshSlot;
            assets::AssetId meshId;
            for (auto&& [entity, renderer] : m_engine->world().registry().view<MeshRenderer>().each())
            {
                if (renderer.mesh.slot())
                {
                    meshSlot = renderer.mesh.slot();
                    meshId = renderer.mesh.id();
                    break;
                }
            }
            if (meshSlot.expired())
                return std::unexpected{ "the scene has no mesh renderer with a mesh to watch over a reload" };
            const auto scene = m_engine->assets().find(run().scene);
            if (!scene)
                return std::unexpected{ std::format("{} is not in the sample project", run().scene) };
            if (auto loaded = m_engine->loadScene(*scene); !loaded)
                return std::unexpected{ std::format("loading the scene over itself: {}", describe(loaded.error())) };
            m_engine->waitForAssets();
            if (m_engine->assets().loadMesh(meshId).slot() != meshSlot.lock())
                return std::unexpected{ std::format("the mesh {} was loaded again into a new slot when the scene loaded over itself", meshId) };
            std::println("Asset sharing verified: the scene loaded over itself kept the slot of mesh {}", meshId);
        }
        return {};
    }

private:
    Engine* m_engine{ nullptr };
    std::size_t m_loadedSlots{ 0 }; // The asset library's slots with the scene loaded
};

const RegisterSceneCheck<UnloadCheck> registered{ {
    .name = "unload",
    .summary = "an empty scene releases the scene's assets, which load again after it",
    .frames = 60,
} };
}
}
