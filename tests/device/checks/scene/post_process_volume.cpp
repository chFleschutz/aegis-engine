module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.world;

namespace aegis::test
{
namespace
{
// The box volume's settings, which the frame must not show: the camera is out of its blend distance
// (postProcessBoxOffset).
const PostProcess postProcessBoxSettings{
    .bloomIntensity = 2.0f,
};

// Where the box volume (1 m on each side, blending in over the default 1 m) sits from the main camera: 2.5 m from its
// face, beyond the blend distance.
constexpr math::Float3 postProcessBoxOffset{ 0.0f, 0.0f, 3.0f };

// The settings of "post-process" everywhere from a volume (#377) instead of the camera, and a box of a higher priority the
// camera is out of: the frame matches that check's.
class PostProcessVolumeCheck final : public PostProcessCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        auto& registry = world.registry();
        const auto camera = world.mainCamera();
        if (!camera)
            return std::unexpected{ std::format("{} has no main camera", run().scene) };
        const auto everywhere = registry.create("Post Process Volume");
        registry.add<PostProcessVolume>(everywhere, PostProcessVolume{ .unbounded = true });
        registry.add<PostProcess>(everywhere, postProcessSettings());
        const auto box = registry.create("Post Process Box", registry.get<Transform>(camera).location + postProcessBoxOffset);
        registry.add<PostProcessVolume>(box, PostProcessVolume{ .priority = 1.0f });
        registry.add<PostProcess>(box, postProcessBoxSettings);
        registry.markStaticDirty(box); // Once the world has begun, a new static entity needs it for its global transform
        return {};
    }
};

const RegisterSceneCheck<PostProcessVolumeCheck> registered{ {
    .name = "post-process-volume",
    .summary = "settings from an unbounded volume give the frame the camera's own give",
    .reference = "scene-post-process.png",
    .paths = CheckPaths::CpuDriven,
} };
}
}
