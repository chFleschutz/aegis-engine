// Test data, not a sample: don't improve it. An agent that had read only docs/scripting.md wrote this file, and it is
// committed as first written, to show that the guide is enough (#1211). Only a new trial changes it: a fresh agent gets
// the guide, the task below and the names in it, and its first answer replaces the file. ../guide_scripts.test.cpp runs it.
//
// The task: a sensor that, when the character `player` touches it, adds `points` to the field `value` of the game state
// `Score` once and destroys itself.

#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief What the player has collected so far, across scenes
struct Score
{
    AEGIS_FIELD(value) std::int32_t value{ 0 };
};

/// @brief On a sensor: gives its points to the score when the player touches it, and is gone
class Pickup : public aegis::Script
{
public:
    AEGIS_FIELD(player, .tooltip = "The character that can collect it") aegis::EntityRef player;
    AEGIS_FIELD(points) std::int32_t points{ 1 };

    void onUpdate(float) override
    {
        namespace physics = aegis::physics;
        const auto character = find(player);
        if (!character || !std::ranges::contains(physics::contactsBegan(entity()), character, &physics::Contact::other))
            return;

        gameState<Score>().value += points;
        entity().destroy(); // At the start of the next update, so this hook doesn't run again
    }
};

void registerPickup(aegis::GameTypes& types)
{
    types.gameState<Score>("Score");
    types.script<Pickup>("Pickup");
}
}
