module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.world;

namespace aegis::test
{
namespace
{
// Thick enough at the helmet, 3 m away, to tint it, opaque towards the horizon and thinning above it, with a glow towards
// the sun (fogSunYaw, fogSunPitch).
constexpr HeightFog fogSettings{
    .color = { 0.25f, 0.35f, 0.5f },
    .density = 0.06f,
    .heightFalloff = 0.5f,
    .sunIntensity = 3.0f,
};

// The fog's height, half a meter below the main camera (at Z 0 in the test scene).
constexpr float fogHeight{ -0.5f };

// Where the sun is, so its glow is in the frame: low, right of the helmet. Radians the directional light's forward axis
// (towards the sun) turns from the camera's (+Y) to the right, and up.
constexpr float fogSunYaw{ math::radians(25.0f) };
constexpr float fogSunPitch{ math::radians(8.0f) };

// A height fog below the camera (#988).
class FogCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        auto& registry = world.registry();
        const auto fog = registry.create("Height Fog", math::Float3{ 0.0f, 0.0f, fogHeight });
        registry.add<HeightFog>(fog, fogSettings);
        registry.markStaticDirty(fog); // Once the world has begun, a new static entity needs it for its global transform
        const auto sun = world.directionalLight();
        if (!sun || !registry.has<DirectionalLight>(sun))
            return std::unexpected{ std::format("{} has no directional light", run().scene) };
        registry.get<Transform>(sun).rotation = math::Quat::fromAxisAngle(math::world::up<float>, -fogSunYaw) *
                                                math::Quat::fromAxisAngle(math::world::right<float>, fogSunPitch);
        registry.markStaticDirty(sun);
        return {};
    }
};

const RegisterSceneCheck<FogCheck> registered{ {
    .name = "fog",
    .summary = "a height fog tints the helmet, hides the horizon and glows towards the sun",
    .reference = "scene-fog.png",
} };
}
}
