// Test data, not a sample: don't improve it. An agent that had read only docs/scripting.md wrote this file, and it is
// committed as first written, to show that the guide is enough (#1211). Only a new trial changes it: a fresh agent gets
// the guide, the task below and the names in it, and its first answer replaces the file. ../guide_scripts.test.cpp runs it.
//
// The task: a `Button` that, when the input action `Use` is pressed while the character `player` is within 2 m, calls a
// method of the `Door` script of the entity `door`, which raises its own entity by `height` over `seconds`.

#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Rises once when it is opened; its RigidBody is Kinematic
class Door : public aegis::Script
{
public:
    AEGIS_FIELD(height, .unit = "m") float height{ 3.0f };
    AEGIS_FIELD(seconds, .min = 0.0, .unit = "s") float seconds{ 1.0f };
    AEGIS_FIELD(opened, .state = true) bool opened{ false };
    AEGIS_FIELD(age, .state = true) float age{ 0.0f };
    AEGIS_FIELD(start, .state = true) aegis::math::Float3 start{ 0.0f };

    /// @brief Starts to raise the door; does nothing when it is already rising or open
    void open()
    {
        if (std::exchange(opened, true))
            return;
        start = entity().get<aegis::Transform>().location;
    }

    void onFixedUpdate(float stepSeconds) override
    {
        if (!opened)
            return;
        age = std::min(age + stepSeconds, seconds);
        const float done = seconds > 0.0f ? age / seconds : 1.0f;
        entity().get<aegis::Transform>().location = start + aegis::math::worldUp * (height * done);
    }
};

/// @brief Opens a door when the player presses "Use" close to it
class Button : public aegis::Script
{
public:
    AEGIS_FIELD(player, .tooltip = "The character that can press it") aegis::EntityRef player;
    AEGIS_FIELD(door, .tooltip = "The entity with the Door script") aegis::EntityRef door;

    void onUpdate(float) override
    {
        if (!input().action("Use").pressed())
            return;

        const auto character = find(player);
        if (!character || aegis::math::distance(character.worldLocation(), entity().worldLocation()) > reach)
            return;

        if (auto* target = find(door).script<Door>())
            target->open();
    }

private:
    static constexpr float reach{ 2.0f }; // In meters
};

void registerDoor(aegis::GameTypes& types)
{
    types.script<Door>("Door");
    types.script<Button>("Button");
}
}
