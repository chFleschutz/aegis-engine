#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Gives its entity's dynamic body one impulse, in the first fixed step that starts at or past 'launchSeconds'
///        after the script's own start: it waits in fixed steps, so it launches in the same step at any frame rate
class Launcher : public aegis::Script
{
public:
    AEGIS_FIELD(launchSeconds) float launchSeconds{ 2.0f };
    AEGIS_FIELD(impulse) math::Float3 impulse{ 0.0f, 0.0f, 5.0f }; // In newton seconds, world space
    // It launched. State, so a restored save game doesn't launch again.
    AEGIS_FIELD(launched, .state = true) bool launched{ false };
    AEGIS_FIELD(wait, .state = true) aegis::Timer wait;

    void onCreate() override
    {
        if (!wait.started() && launchSeconds > 0.0f)
            wait.start(launchSeconds);
    }

    void onFixedUpdate(float stepSeconds) override
    {
        if (launched)
            return;
        // The step it runs out in only ends at launchSeconds: the next one is the first that starts there
        if (wait.running())
        {
            wait.tick(stepSeconds);
            return;
        }
        launched = true;
        aegis::physics::addImpulse(entity(), impulse);
    }
};

void registerLauncher(aegis::GameTypes& types)
{
    types.script<Launcher>("Launcher");
}
}
