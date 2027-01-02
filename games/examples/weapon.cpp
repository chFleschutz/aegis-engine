#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace examples
{
/// @brief Moves its entity back and forth along 'offset' from where and when it starts, once every 'period' seconds, in
///        the world's fixed steps: a kinematic body (a moving platform) follows it the same at any frame rate
class Oscillator : public aegis::Script
{
public:
    AEGIS_FIELD(offset, .unit = "m") math::Float3 offset{ 0.0f, 0.0f, 1.0f }; // The farthest it moves from its start
    AEGIS_FIELD(period, .min = 0.0, .step = 0.1, .unit = "s") float period{ 4.0f };
    // Where it starts, which it moves around. State, since a restored save game finds the entity mid-way.
    AEGIS_FIELD(center, .state = true) math::Float3 center{ 0.0f };
    AEGIS_FIELD(centerSet, .state = true) bool centerSet{ false };
    AEGIS_FIELD(startSeconds, .unit = "s", .state = true) double startSeconds{ 0.0 }; // The simulated time it was created at

    void onCreate() override
    {
        if (centerSet)
            return;
        center = entity().get<aegis::Transform>().location;
        centerSet = true;
        startSeconds = time().simulatedSeconds();
    }

    void onFixedUpdate(float) override
    {
        if (period <= 0.0f)
            return;
        const auto seconds = time().simulatedSeconds() - startSeconds;
        const auto phase = static_cast<float>(std::fmod(seconds / period, 1.0)) * 2.0f * std::numbers::pi_v<float>;
        entity().get<aegis::Transform>().location = center + offset * std::sin(phase);
    }
};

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
    AEGIS_FIELD(shots, .state = true) std::int32_t shots{ 0 };            // How many it has fired
    AEGIS_FIELD(flashTimer, .state = true) aegis::Timer flashTimer;       // Runs while the muzzle flash shows
    AEGIS_FIELD(autoFireTimer, .state = true) aegis::Timer autoFireTimer; // Runs until the next shot without a press

    void onCreate() override { showFlash(flashTimer.running()); }

    void onUpdate(float deltaSeconds) override
    {
        flashTimer.tick(deltaSeconds);
        autoFireTimer.tick(deltaSeconds);
        const bool pressed = input().action(action).pressed();
        if (pressed || (autoFire > 0.0f && !autoFireTimer.running()))
        {
            shoot();
            flashTimer.start(flashSeconds);
            if (pressed)
                autoFireTimer.start(autoFire); // From the press on
            else
                autoFireTimer.repeat(autoFire); // From when it was due, so the rate is the same at any frame rate
        }
        showFlash(flashTimer.running());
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
        aegis::Transform placed{ .location = hit.point, .rotation = math::lookRotation(-hit.normal) };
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
            spawn(tracer, {}, { .location = (start + end) * 0.5f, .rotation = math::lookRotation(end - start), .scale = { 1.0f, length, 1.0f } });
    }

    void showFlash(bool shown) const
    {
        if (const auto billboard = find(flash))
            billboard.setHidden(!shown);
    }
};

void registerWeapon(aegis::GameTypes& types)
{
    types.script<Oscillator>("Oscillator");
    types.script<Weapon>("Weapon");
}
}
