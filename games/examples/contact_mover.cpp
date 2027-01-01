import std;
import aegis.game;

namespace math = aegis::math;

namespace
{
/// @brief Moves the entity 'target' names by 'offset' once, the first time its entity's body starts touching a dynamic
///        body: a sensor that opens a gate
class ContactMover : public aegis::scripting::Script
{
public:
    aegis::EntityRef target;                 // The entity to move, a registered field
    math::Float3 offset{ 0.0f, 0.0f, 1.0f }; // Meters added to the target's location, a registered field
    bool moved{ false };                     // It moved the target: a state field, so a restored save game doesn't move it again

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (moved)
            return;
        for (const auto& contact : aegis::physics::contactsBegan(context.entity()))
        {
            const auto* body = contact.other.tryGet<aegis::physics::RigidBody>();
            if (!body || body->motionType != aegis::physics::MotionType::Dynamic)
                continue;
            moved = true;
            move(context);
            return;
        }
    }

private:
    void move(aegis::scripting::ScriptContext& context) const
    {
        auto& registry = context.registry();
        const auto entity = context.find(target);
        if (!entity || !registry.has<aegis::Transform>(entity))
        {
            aegis::log::warn("ContactMover on '{}' has no target with a Transform to move", context.get<aegis::Name>().name);
            return;
        }
        registry.get<aegis::Transform>(entity).location += offset;
    }
};
}

namespace examples
{
auto registerContactMover(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<ContactMover>(types, "ContactMover").and_then([](auto builder) {
        return builder.field("target", &ContactMover::target).field("offset", &ContactMover::offset).field("moved", &ContactMover::moved).state().status();
    });
}
}
