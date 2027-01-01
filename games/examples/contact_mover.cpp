#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Moves the entity 'target' names by 'offset' once, the first time its entity's body starts touching a dynamic
///        body: a sensor that opens a gate
class ContactMover : public aegis::Script
{
public:
    AEGIS_FIELD(target) aegis::EntityRef target;                 // The entity to move
    AEGIS_FIELD(offset) math::Float3 offset{ 0.0f, 0.0f, 1.0f }; // Meters added to the target's location
    // It moved the target. State, so a restored save game doesn't move it again.
    AEGIS_FIELD(moved, .state = true) bool moved{ false };

    void onUpdate(float) override
    {
        if (moved)
            return;
        for (const auto& contact : aegis::physics::contactsBegan(entity()))
        {
            const auto* body = contact.other.tryGet<aegis::RigidBody>();
            if (!body || body->motionType != aegis::MotionType::Dynamic)
                continue;
            moved = true;
            moveTarget();
            return;
        }
    }

private:
    void moveTarget() const
    {
        if (auto* transform = find(target).tryGet<aegis::Transform>())
            transform->location += offset;
        else
            aegis::log::warn("ContactMover on '{}' has no target with a Transform to move", entity().name());
    }
};

void registerContactMover(aegis::GameTypes& types)
{
    types.script<ContactMover>("ContactMover");
}
}
