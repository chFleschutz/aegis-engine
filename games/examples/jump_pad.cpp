#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief On a sensor: gives a character (CharacterController) that touches it the velocity 'launch'
/// @note The part across the up axis lasts only if the character's script walks on from its velocity, as
///       FirstPersonController does (physics::setLinearVelocity).
class JumpPad : public aegis::Script
{
public:
    AEGIS_FIELD(launch) aegis::math::Float3 launch{ 0.0f, 0.0f, 10.0f }; // In meters per second, world space

    void onUpdate(float) override
    {
        for (const auto& contact : aegis::physics::contactsBegan(entity()))
        {
            if (contact.other.has<aegis::CharacterController>())
                aegis::physics::setLinearVelocity(contact.other, launch);
        }
    }
};

void registerJumpPad(aegis::GameTypes& types)
{
    types.script<JumpPad>("JumpPad");
}
}
