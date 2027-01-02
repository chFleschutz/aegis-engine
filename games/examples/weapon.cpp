#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace examples
{
/// @brief Fires a ray from the main camera along its forward each time the input action 'action' is pressed: spawns
///        'impact' where it hits and 'tracer' from the muzzle as it is drawn to there, and shows 'flash' for a moment
/// @note The impact's forward points into the surface, the way a Decal projects. On an entity with a DynamicTag the impact
///       is that entity's child and moves with it, else it stays in the world. The tracer runs along its forward and is
///       scaled along it to its length, so its prefab is 1 m long.
class Weapon : public aegis::Script
{
public:
    AEGIS_FIELD(action) std::string action{ "Fire" };
    AEGIS_FIELD(impact) aegis::AssetRef<aegis::Scene> impact;
    AEGIS_FIELD(tracer) aegis::AssetRef<aegis::Scene> tracer;
    AEGIS_FIELD(flash) aegis::EntityRef flash; // The Billboard at the muzzle
    AEGIS_FIELD(range, .min = 0.0, .step = 1.0, .unit = "m") float range{ 100.0f };
    AEGIS_FIELD(autoFire, .min = 0.0, .step = 0.1, .unit = "s", .tooltip = "Between shots without a press (0: it fires only on the action)") float autoFire{ 0.0f };
    AEGIS_FIELD(showRays, .tooltip = "Draws each shot's ray as a debug line for a second") bool showRays{ false };
    AEGIS_FIELD(shots, .state = true) std::int32_t shots{ 0 }; // How many it has fired

    void onCreate() override { showFlash(false); }

    void onUpdate(float deltaSeconds) override
    {
        m_flashLeft -= deltaSeconds;
        m_untilAutoFire -= deltaSeconds;
        if (input().action(action).pressed() || (autoFire > 0.0f && m_untilAutoFire <= 0.0f))
        {
            shoot();
            m_flashLeft = flashSeconds;
            m_untilAutoFire = autoFire;
        }
        showFlash(m_flashLeft > 0.0f);
    }

private:
    static constexpr float flashSeconds{ 0.05f }; // How long the muzzle flash shows

    void shoot()
    {
        const auto camera = find<aegis::MainCamera, aegis::GlobalTransform>();
        if (!camera)
        {
            aegis::log::warn("Weapon on '{}' can't fire: the world has no main camera", entity().name());
            return;
        }
        ++shots;
        const auto& eye = camera.get<aegis::GlobalTransform>();
        const auto hit = physics::raycast(world(), eye.location(), eye.forward(), { .maxDistance = range });
        if (hit)
            spawnImpact(*hit);
        const auto end = hit ? hit->point : eye.location() + eye.forward() * range;
        spawnTracer(end);
        if (showRays)
            aegis::debug_draw::line(world(), eye.location(), end, { .color = { 1.0f, 0.1f, 0.1f, 1.0f }, .seconds = 1.0f });
    }

    void spawnImpact(const physics::RayHit& hit) const
    {
        aegis::Transform placed{ .location = hit.point, .rotation = facing(-hit.normal) };
        // The PhysicsSystem tags the entity of every body that moves. A static body stays where the ray hit it.
        const bool moves = hit.entity.has<aegis::DynamicTag>();
        // A child is placed in its parent's space. Composed from the Transforms: the GlobalTransform is last frame's, and
        // the body the ray hit is where this frame's fixed steps put it.
        if (moves)
            placed = aegis::world::toLocal(aegis::world::globalFromTransforms(world(), hit.entity), placed.matrix());
        const auto holder = spawn(impact, moves ? hit.entity : aegis::Entity{}, placed);

        // Where two marks overlap, the newer one is to cover the older
        for (const auto part : holder.subtree())
        {
            if (auto* decal = part.tryGet<aegis::Decal>())
                decal->order = shots;
        }
    }

    void spawnTracer(const math::Float3& end) const
    {
        const auto muzzle = find(flash);
        const auto start = aegis::viewModelTransform(world(), muzzle ? muzzle : entity()).location();
        const float length = math::length(end - start);
        if (length > 0.0f)
            spawn(tracer, {}, { .location = (start + end) * 0.5f, .rotation = facing((end - start) / length), .scale = { 1.0f, length, 1.0f } });
    }

    void showFlash(bool shown) const
    {
        if (auto* billboard = find(flash).tryGet<aegis::Billboard>())
            billboard->color.w = shown ? 1.0f : 0.0f;
    }

    // The rotation that faces along 'forward' (unit length), its up side towards the world's up where it can
    static auto facing(const math::Float3& forward) -> math::Quat
    {
        const bool steep = std::abs(math::dot(forward, math::worldUp)) > 0.99f;
        const auto right = math::normalize(math::cross(forward, steep ? math::worldForward : math::worldUp));
        return math::normalize(math::Quat::fromMatrix(math::Float3x3::fromColumns(right, forward, math::cross(right, forward))));
    }

    float m_flashLeft{ 0.0f };     // Seconds
    float m_untilAutoFire{ 0.0f }; // Seconds
};

void registerWeapon(aegis::GameTypes& types)
{
    types.script<Weapon>("Weapon");
}
}
