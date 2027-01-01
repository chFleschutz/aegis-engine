import std;
import aegis.game;

namespace
{
/// @brief Starts its entity's AudioSource once, the first time its entity's body starts touching a dynamic body
/// @note Give the AudioSource playOnBegin false.
class ContactSound : public aegis::scripting::Script
{
public:
    bool played{ false }; // It played: a state field, so a restored save game, whose bodies begin their contacts again,
                          // doesn't play it again

    static void describe(auto& type) { type.template needs<aegis::audio::AudioSource>(); }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (played)
            return;
        for (const auto& contact : aegis::physics::contactsBegan(context.entity()))
        {
            const auto* body = contact.other.tryGet<aegis::physics::RigidBody>();
            if (!body || body->motionType != aegis::physics::MotionType::Dynamic)
                continue;
            aegis::audio::play(context.entity());
            played = true;
            return;
        }
    }
};
}

namespace examples
{
auto registerContactSound(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<ContactSound>(types, "ContactSound").and_then([](auto builder) {
        return builder.field("played", &ContactSound::played).state().status();
    });
}
}
