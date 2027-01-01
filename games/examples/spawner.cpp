#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Fills a box with clones of the meshes of its children (the templates), for the stress scenes
///
/// The clones take turns over the templates, so differently colored templates give differently colored
/// clones. Their places, sizes and rotations are random but the same every run (the seed).
class Spawner : public aegis::Script
{
public:
    AEGIS_FIELD(count) std::uint32_t count{ 100 };
    AEGIS_FIELD(extent) math::Float3 extent{ 10.0f }; // Half the size of the box, around the spawner
    AEGIS_FIELD(scale) math::Float2 scale{ 1.0f };    // Range of the clones' uniform scale
    AEGIS_FIELD(tilt) math::Float3 tilt{ 0.0f };      // Rotation every clone starts with, Euler angles in degrees
    AEGIS_FIELD(tumble) bool tumble{ false };         // Random rotation about every axis, else only about the up axis
    AEGIS_FIELD(spin) math::Float2 spin{ 0.0f };      // Range of the clones' spin about the up axis in degrees per second; 0 keeps them static
    AEGIS_FIELD(seed) std::uint32_t seed{ 1 };

    void onCreate() override
    {
        std::vector<aegis::Entity> templates;
        for (const auto child : entity().children())
        {
            if (const auto mesh = child.firstWith<aegis::MeshRenderer>())
                templates.push_back(mesh);
        }
        if (templates.empty())
        {
            aegis::log::warn("Spawner on '{}' has no child with a mesh to clone", entity().name());
            return;
        }

        std::mt19937 rng{ seed };
        auto uniform = [&rng](float min, float max) { return std::uniform_real_distribution<float>{ min, max }(rng); };
        const auto center = entity().get<aegis::Transform>().location;
        const bool spinning = spin.y > 0.0f;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const math::Float3 location{ uniform(-extent.x, extent.x), uniform(-extent.y, extent.y), uniform(-extent.z, extent.z) };
            const math::Float3 angles = tumble ? math::Float3{ uniform(0.0f, 360.0f), uniform(0.0f, 360.0f), uniform(0.0f, 360.0f) }
                                               : math::Float3{ 0.0f, 0.0f, uniform(0.0f, 360.0f) };
            const auto rotation = math::Quat::fromEuler(math::radians(tilt + angles));
            const math::Float3 size{ uniform(scale.x, scale.y) };

            // The reference stays valid while the clone gets its own: adding a component moves no other
            const auto& renderer = templates[i % templates.size()].get<aegis::MeshRenderer>();
            const auto clone = create(std::format("Clone {}", i), { .location = center + location, .rotation = rotation, .scale = size });
            clone.add<aegis::MeshRenderer>(renderer.mesh, renderer.material);
            if (spinning)
            {
                clone.add<aegis::DynamicTag>(); // Moves in every frame, so its instance belongs in the dynamic set
                m_spinning.push_back({ clone, math::radians(uniform(spin.x, spin.y)) });
            }
        }
    }

    void onUpdate(float deltaSeconds) override
    {
        for (const auto& [clone, speed] : m_spinning)
            clone.get<aegis::Transform>().rotation *= math::Quat::fromAxisAngle(math::worldUp, speed * deltaSeconds);
    }

private:
    struct Spinning
    {
        aegis::Entity clone;
        float speed; // Radians per second
    };
    std::vector<Spinning> m_spinning;
};

void registerSpawner(aegis::GameTypes& types)
{
    types.script<Spawner>("Spawner");
}
}
