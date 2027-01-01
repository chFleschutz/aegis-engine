#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace examples
{
/// @brief Where a KillZone puts its entity back: the last Checkpoint it reached
struct RespawnPoint
{
    AEGIS_FIELD(location, .state = true) math::Float3 location{ 0.0f }; // World space, a character's feet
};

/// @brief On a sensor: makes its entity's location the player's respawn place, the first time the player touches it
class Checkpoint : public aegis::Script
{
public:
    AEGIS_FIELD(player) aegis::EntityRef player;
    // The player touched it. State, so going back to it never moves the respawn place back.
    AEGIS_FIELD(reached, .state = true) bool reached{ false };

    void onUpdate(float) override
    {
        const auto character = find(player);
        if (reached || !std::ranges::contains(physics::contactsBegan(entity()), character, &physics::Contact::other))
            return;
        reached = true;
        character.getOrAdd<RespawnPoint>().location = entity().get<aegis::GlobalTransform>().location();
    }
};

/// @brief On a sensor: puts the player that touches it back at its RespawnPoint, standing still
class KillZone : public aegis::Script
{
public:
    AEGIS_FIELD(player) aegis::EntityRef player;

    void onUpdate(float) override
    {
        const auto character = find(player);
        if (!std::ranges::contains(physics::contactsBegan(entity()), character, &physics::Contact::other))
            return;
        const auto* respawn = character.tryGet<RespawnPoint>();
        if (!respawn)
        {
            aegis::log::warn("KillZone '{}' has no place to put the player back: it reached no Checkpoint", entity().name());
            return;
        }
        physics::teleport(character, respawn->location);
        physics::setLinearVelocity(character, math::Float3{ 0.0f });
    }
};

void registerCheckpoint(aegis::GameTypes& types)
{
    types.component<RespawnPoint>("RespawnPoint");
    types.script<Checkpoint>("Checkpoint");
    types.script<KillZone>("KillZone");
}
}
