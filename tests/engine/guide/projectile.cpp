// Test data, not a sample: don't improve it. An agent that had read only docs/scripting.md wrote this file, and it is
// committed as first written, to show that the guide is enough (#1211). Only a new trial changes it: a fresh agent gets
// the guide, the task below and the names in it, and its first answer replaces the file. ../guide_scripts.test.cpp runs it.
//
// The task: a script that, on the action `Fire`, spawns the prefab in its field `ball` at its entity and throws it along
// the entity's forward at `speed`.

#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Throws a ball forward from its entity on each press of "Fire"
class Projectile : public aegis::Script
{
public:
    AEGIS_FIELD(ball, .tooltip = "A prefab with a dynamic body") aegis::AssetRef<aegis::Scene> ball;
    AEGIS_FIELD(speed, .min = 0.0, .unit = "m/s") float speed{ 15.0f };

    void onUpdate(float) override
    {
        if (!input().action("Fire").pressed())
            return;

        const auto at = aegis::world::globalFromTransforms(world(), entity());
        const auto holder = spawn(ball, {}, { .location = at.location(), .rotation = at.rotation() });
        const auto body = holder.firstWith<aegis::RigidBody>(); // The ball itself, below the holder
        aegis::physics::setLinearVelocity(body, at.forward() * speed);
    }
};

void registerProjectile(aegis::GameTypes& types)
{
    types.script<Projectile>("Projectile");
}
}
