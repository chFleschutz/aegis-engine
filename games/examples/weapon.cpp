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

/// @brief A target that flashes when a shot hits it, is gone for a while after 'health' hits, and from its first return on
///        swings to and fro by an Oscillator it adds to itself
/// @note It waits in fixed steps, so it comes back the same number of them after the hit at any frame rate. While it is gone
///       it is only hidden: its body stays, so a shot that meets it does nothing to it.
class Target : public aegis::Script
{
public:
    AEGIS_FIELD(health, .min = 1.0, .tooltip = "The hits it takes") std::int32_t health{ 3 };
    AEGIS_FIELD(flashSeconds, .min = 0.0, .step = 0.05, .unit = "s") float flashSeconds{ 0.1f };
    AEGIS_FIELD(downSeconds, .min = 0.0, .step = 0.1, .unit = "s", .tooltip = "How long it is gone") float downSeconds{ 2.0f };
    AEGIS_FIELD(swing, .unit = "m", .tooltip = "The farthest it swings from where it stood, to both sides") math::Float3 swing{ 0.5f, 0.0f, 0.0f };
    AEGIS_FIELD(swingSeconds, .min = 0.0, .step = 0.1, .unit = "s", .tooltip = "For one swing to and fro") float swingSeconds{ 4.0f };
    AEGIS_FIELD(hits, .state = true) std::int32_t hits{ 0 }; // Since it was last whole
    AEGIS_FIELD(flash, .state = true) aegis::Timer flash;    // Runs while it glows
    AEGIS_FIELD(down, .state = true) aegis::Timer down;      // Runs while it is gone

    // Called by the Weapon that hits it
    void hit()
    {
        if (entity().hidden())
            return;
        entity().getOrAdd<aegis::Tint>().emissive = flashColor;
        flash.start(flashSeconds);
        if (++hits < health)
            return;
        entity().setHidden(true);
        down.start(downSeconds);
    }

    void onFixedUpdate(float stepSeconds) override
    {
        if (flash.tick(stepSeconds))
            entity().remove<aegis::Tint>();
        if (!down.tick(stepSeconds))
            return;
        hits = 0;
        entity().setHidden(false);
        if (entity().script<Oscillator>())
            return; // It swings already
        if (auto* mover = entity().addScript<Oscillator>())
        {
            mover->offset = swing;
            mover->period = swingSeconds;
        }
    }

private:
    static constexpr math::Float3 flashColor{ 2.5f, 0.5f, 0.2f }; // Far brighter than the lamp lights it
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
    AEGIS_FIELD(showRays, .tooltip = "Draws each shot as a debug line for a second, from the muzzle: the ray itself runs along the view, where it shows as a dot") bool showRays{ false };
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
        {
            spawnImpact(*hit);
            if (auto* target = hit->entity.script<Target>())
                target->hit();
        }
        const auto muzzle = drawnMuzzle();
        const auto end = hit ? hit->point : eye.location() + eye.forward() * range;
        spawnTracer(muzzle, end);
        if (showRays)
            aegis::debug_draw::line(world(), muzzle, end, { .color = { 1.0f, 0.1f, 0.1f, 1.0f }, .seconds = 1.0f });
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

    // Where the muzzle is drawn, which is not where it is: the weapon is a ViewModel
    auto drawnMuzzle() const -> math::Float3
    {
        const auto muzzle = find(flash);
        return aegis::viewModelTransform(world(), muzzle ? muzzle : entity()).location();
    }

    void spawnTracer(const math::Float3& start, const math::Float3& end) const
    {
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
    types.script<Target>("Target");
    types.script<Weapon>("Weapon");
}
}
