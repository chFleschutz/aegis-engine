import std;
import aegis.game;

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace examples
{
/// @brief Where a KillZone puts its entity back: the last Checkpoint it reached
struct RespawnPoint
{
    math::Float3 location{ 0.0f }; // World space, a character's feet: a state field, so a save game keeps it
};
}

namespace
{
// Whether the last update began a contact between the script's entity and 'other'
auto touched(aegis::scripting::ScriptContext& context, aegis::world::Entity other) -> bool
{
    return other && std::ranges::any_of(context.events<physics::ContactBegin>(), [&](const auto& contact) {
        return (contact.a == context.entity() && contact.b == other) || (contact.a == other && contact.b == context.entity());
    });
}

/// @brief On a sensor: makes its entity's location the player's respawn place, the first time the player touches it
class Checkpoint : public aegis::scripting::Script
{
public:
    aegis::EntityRef player; // A registered field
    bool reached{ false };   // The player touched it: a state field, so going back to it never moves the respawn place back

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        const auto entity = context.find(player);
        if (reached || !touched(context, entity))
            return;
        reached = true;
        auto& registry = context.registry();
        if (!registry.has<examples::RespawnPoint>(entity))
            registry.add<examples::RespawnPoint>(entity);
        registry.get<examples::RespawnPoint>(entity).location = context.get<aegis::GlobalTransform>().location();
    }
};

/// @brief On a sensor: puts the player that touches it back at its RespawnPoint, standing still
class KillZone : public aegis::scripting::Script
{
public:
    aegis::EntityRef player; // A registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        const auto entity = context.find(player);
        if (!touched(context, entity))
            return;
        auto& registry = context.registry();
        if (!registry.has<examples::RespawnPoint>(entity))
        {
            aegis::log::warn("KillZone '{}' has no place to put the player back: it reached no Checkpoint", context.get<aegis::Name>().name);
            return;
        }
        physics::teleport(registry, entity, registry.get<examples::RespawnPoint>(entity).location);
        physics::setLinearVelocity(registry, entity, math::Float3{ 0.0f });
    }
};
}

namespace examples
{
auto registerCheckpoint(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::world::registerComponent<RespawnPoint>(types, "RespawnPoint")
        .and_then([](auto builder) { return builder.field("location", &RespawnPoint::location).state().status(); })
        .and_then([&types] { return aegis::scripting::registerScript<Checkpoint>(types, "Checkpoint"); })
        .and_then([](auto builder) { return builder.field("player", &Checkpoint::player).field("reached", &Checkpoint::reached).state().status(); })
        .and_then([&types] { return aegis::scripting::registerScript<KillZone>(types, "KillZone"); })
        .and_then([](auto builder) { return builder.field("player", &KillZone::player).status(); });
}
}
