module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.world;

namespace aegis::test
{
namespace
{
class WorldsCheck final : public SceneCheck
{
public:
    // A second world from the scene file, with the helmet left out so it draws fewer instances. It updates
    // once, in the first frame (it begins: its transforms and camera matrices are set), and then renders in the middle
    // third of the frames without updating. The main world updates in every frame and renders in the others, the
    // last one among them (its reference is the plain scene's image). The frame after each switch, the
    // instance pass must have written the static instances of the world it rendered.
    auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        const auto shownFrom = run().frames / 3;
        const auto shownUntil = 2 * run().frames / 3;
        if (frame == 0)
        {
            const auto scene = context.assets.find(run().scene);
            const auto helmet = findByName(context.world.registry(), "DamagedHelmet");
            if (!scene || !helmet)
                return std::unexpected{ std::format("{} is not in the sample project, or has no helmet", run().scene) };
            auto& second = context.engine.createWorld();
            if (auto created = context.assets.instantiateScene(second, *scene); !created)
            {
                context.engine.destroyWorld(second);
                return std::unexpected{ std::format("Loading the second world: {}", describe(created.error())) };
            }
            // The scene's entities keep their IDs in every world it is instantiated into.
            auto& registry = second.registry();
            registry.destroy(registry.find(context.world.registry().get<StableId>(helmet)));
            context.update(second, world::UpdateMode::Play);
            m_second = &second;
        }
        if (!m_second)
            return {};

        if (frame >= shownFrom && frame < shownUntil)
            context.render(*m_second);
        if (frame == shownFrom + 1 || frame == shownUntil + 1)
        {
            const bool second = frame == shownFrom + 1;
            const auto expected = drawableStatic(second ? m_second->registry() : context.world.registry());
            const auto* name = second ? "second" : "main";
            if (const auto written = writtenStatic(context.frameGraph); written && *written != expected)
                return std::unexpected{ std::format("{} static instances written, the {} world has {}", *written, name, expected) };
            std::println("World switch verified: the {} world rendered, {} static instances", name, expected);
        }
        if (frame + 1 == run().frames)
        {
            const auto secondUpdates = m_second->clock().frame();
            const auto mainUpdates = context.world.clock().frame();
            if (secondUpdates != 1 || mainUpdates != frame)
                return std::unexpected{ std::format("in {} frames the second world updated {} times, the main world {}", frame, secondUpdates, mainUpdates) };
            std::println("Worlds verified: in {} frames the second world updated once, the main world in each", frame);
        }
        return {};
    }

private:
    world::World* m_second{ nullptr }; // The second world, from the same scene file
};

const RegisterSceneCheck<WorldsCheck> registered{ {
    .name = "worlds",
    .summary = "a second world renders for a while, and the main one shows no trace of it after",
    // Temporal AA has 34 after the switch back (a camera cut) to converge, and the last frame has the place of the plain
    // scene's (30 frames, the same reference) in the jitter sequence of 8 frames: 102, or 102 plus a multiple of 8
    .frames = 102,
    .reference = "scene.png",
} };
}
}
