import std;
import aegis.game;

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace
{
/// @brief On a sensor: gives a character (CharacterController) that touches it the velocity 'launch'
/// @note The part across the up axis lasts only if the character's script walks on from its velocity, as
///       FirstPersonController does (physics::setLinearVelocity).
class JumpPad : public aegis::scripting::Script
{
public:
    math::Float3 launch{ 0.0f, 0.0f, 10.0f }; // In meters per second, world space, a registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        auto& registry = context.registry();
        for (const auto& contact : context.events<physics::ContactBegin>())
        {
            if (contact.a != context.entity() && contact.b != context.entity())
                continue;
            const auto other = contact.a == context.entity() ? contact.b : contact.a;
            if (registry.valid(other) && registry.has<physics::CharacterController>(other))
                physics::setLinearVelocity(registry, other, launch);
        }
    }
};
}

namespace examples
{
auto registerJumpPad(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<JumpPad>(types, "JumpPad").and_then([](auto builder) {
        return builder.field("launch", &JumpPad::launch).status();
    });
}
}
