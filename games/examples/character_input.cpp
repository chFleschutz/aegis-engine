#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Walks its entity's CharacterController by the input axes MoveX (along the world's right axis) and MoveY
///        (along its forward axis), and jumps on the input action Jump while grounded
class CharacterInput : public aegis::Script
{
public:
    AEGIS_FIELD(speed) float speed{ 4.0f };         // Meters per second
    AEGIS_FIELD(jumpSpeed) float jumpSpeed{ 5.0f }; // The take-off speed in meters per second

    static void describe(auto& type) { type.template needs<aegis::CharacterController>(); }

    void onFixedUpdate(float) override
    {
        auto walk = math::worldRight * input().axis("MoveX") + math::worldForward * input().axis("MoveY");
        if (math::length(walk) > 1.0f)
            walk = math::normalize(walk); // A diagonal is no faster

        auto& controller = entity().get<aegis::CharacterController>();
        controller.desiredVelocity = walk * speed;
        if (input().action("Jump").pressed() && controller.grounded)
            controller.desiredVelocity += math::worldUp * jumpSpeed;
    }
};

void registerCharacterInput(aegis::GameTypes& types)
{
    types.script<CharacterInput>("CharacterInput");
}
}
