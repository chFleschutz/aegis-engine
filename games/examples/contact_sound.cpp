#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Starts its entity's AudioSource once, the first time its entity's body starts touching a dynamic body
/// @note Give the AudioSource playOnBegin false.
class ContactSound : public aegis::Script
{
public:
    // It played. State, so a restored save game, whose bodies begin their contacts again, doesn't play it again.
    AEGIS_FIELD(played, .state = true) bool played{ false };

    static void describe(auto& type) { type.template needs<aegis::AudioSource>(); }

    void onUpdate(float) override
    {
        if (played)
            return;
        for (const auto& contact : aegis::physics::contactsBegan(entity()))
        {
            const auto* body = contact.other.tryGet<aegis::RigidBody>();
            if (!body || body->motionType != aegis::MotionType::Dynamic)
                continue;
            aegis::audio::play(entity());
            played = true;
            return;
        }
    }
};

void registerContactSound(aegis::GameTypes& types)
{
    types.script<ContactSound>("ContactSound");
}
}
