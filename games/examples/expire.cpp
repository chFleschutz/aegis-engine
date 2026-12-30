import std;
import aegis.game;
import aegis.serialize; // The holder of a spawned instance

namespace
{
/// @brief Destroys its entity and what is below it after 'seconds', and over the last 'fade' of them fades out the decals
///        and billboards on them
/// @note At the root of a prefab a script spawned (ScriptContext::spawn) it destroys the instance's holder too, which
///       would stay behind empty.
class Expire : public aegis::scripting::Script
{
public:
    float seconds{ 1.0f }; // How long it lives, a registered field
    float fade{ 0.0f };    // The seconds of them it fades out in, a registered field
    float age{ 0.0f };     // Seconds: a state field, so a restored save game goes on where it was

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        const float before = opacity();
        age += deltaSeconds;
        if (age >= seconds)
        {
            context.destroy(expiring(context));
            return;
        }
        // By their ratio, so the fade starts from the opacity the scene file gives
        if (const float after = opacity(); after < before)
            scaleOpacity(context, after / before);
    }

private:
    // 1 until the fade starts, then down to 0 at the end
    auto opacity() const -> float { return fade > 0.0f ? std::clamp((seconds - age) / fade, 0.0f, 1.0f) : 1.0f; }

    static void scaleOpacity(aegis::scripting::ScriptContext& context, float factor)
    {
        auto& registry = context.registry();
        for (const auto entity : registry.subtree(context.entity()))
        {
            if (registry.has<aegis::Decal>(entity))
                registry.get<aegis::Decal>(entity).opacity *= factor;
            if (registry.has<aegis::Billboard>(entity))
                registry.get<aegis::Billboard>(entity).color.w *= factor;
        }
    }

    // The holder of the instance whose only root the entity is, else the entity
    static auto expiring(aegis::scripting::ScriptContext& context) -> aegis::world::Entity
    {
        const auto& registry = context.registry();
        const auto holder = registry.parent(context.entity());
        const bool alone = holder && registry.has<aegis::serialize::SceneInstance>(holder) && std::ranges::distance(registry.children(holder)) == 1;
        return alone ? holder : context.entity();
    }
};
}

namespace examples
{
auto registerExpire(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<Expire>(types, "Expire").and_then([](auto builder) {
        return builder.field("seconds", &Expire::seconds, { .min = 0.0, .step = 0.1, .unit = "s" })
            .field("fade", &Expire::fade, { .min = 0.0, .step = 0.1, .unit = "s" })
            .field("age", &Expire::age)
            .state()
            .status();
    });
}
}
