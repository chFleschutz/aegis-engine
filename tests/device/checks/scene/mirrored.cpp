module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.world;

namespace aegis::test
{
namespace
{
// A scale of -1 on x must not turn the helmet inside out (#171): its picture is the plain one's, mirrored.
class MirroredCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        auto& registry = world.registry();
        const auto helmet = findByName(registry, "DamagedHelmet");
        if (!helmet)
            return std::unexpected{ std::format("{} has no entity named DamagedHelmet", run().scene) };
        registry.get<Transform>(helmet).scale.x = -1.0f;
        registry.markStaticDirty(helmet);
        return {};
    }
};

const RegisterSceneCheck<MirroredCheck> registered{ {
    .name = "mirrored",
    .summary = "the helmet mirrored by a negative scale is not inside out",
    .reference = "scene-mirrored.png",
} };
}
}
