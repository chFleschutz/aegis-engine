import std;
import aegis.game;

namespace math = aegis::math;

namespace
{
/// @brief Gives its entity's dynamic body one impulse, in the first fixed step that starts at or past 'launchSeconds'
///        of simulated time: the world's steps, so it launches in the same step at any frame rate
class Launcher : public aegis::scripting::Script
{
public:
    float launchSeconds{ 2.0f };              // A registered field
    math::Float3 impulse{ 0.0f, 0.0f, 5.0f }; // In newton seconds, world space, a registered field
    bool launched{ false };                   // It launched: a state field, so a restored save game doesn't launch again

    void onFixedUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (launched)
            return;
        // The start of this step: Time::steps counts this one too. From the step count, not a sum of steps, so it
        // doesn't drift; within a small epsilon, since launchSeconds is a float.
        const auto& time = context.time();
        const auto start = static_cast<double>(time.steps - 1) * time.fixedStepSeconds;
        if (start + 1e-4 < static_cast<double>(launchSeconds))
            return;
        launched = true;
        if (!aegis::physics::addImpulse(context.registry(), context.entity(), impulse))
            aegis::log::warn("Launcher on '{}' has no dynamic body to launch", context.get<aegis::Name>().name);
    }
};
}

namespace examples
{
auto registerLauncher(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<Launcher>(types, "Launcher").and_then([](auto builder) {
        return builder.field("launchSeconds", &Launcher::launchSeconds).field("impulse", &Launcher::impulse).field("launched", &Launcher::launched).state().status();
    });
}
}
