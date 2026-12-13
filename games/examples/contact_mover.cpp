import std;
import aegis.game;

namespace math = aegis::math;

namespace
{
/// @brief Moves the entity 'target' names by 'offset' once, the first time its entity's body starts touching a dynamic
///        body (physics::ContactBegin): a sensor that opens a gate
/// @note The target may be static: a one-off move marks it dirty, so it needs no DynamicTag.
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
        auto& registry = context.registry();
        for (const auto& contact : context.events<aegis::physics::ContactBegin>())
        {
            if (contact.a != context.entity() && contact.b != context.entity())
                continue;
            const auto other = contact.a == context.entity() ? contact.b : contact.a;
            if (!registry.valid(other) || !registry.has<aegis::physics::RigidBody>(other) || registry.get<aegis::physics::RigidBody>(other).motionType != aegis::physics::MotionType::Dynamic)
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
        if (!registry.has<aegis::DynamicTag>(entity))
            registry.markStaticDirty(entity);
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
