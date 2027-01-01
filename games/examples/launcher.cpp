#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Gives its entity's dynamic body one impulse, in the first fixed step that starts at or past 'launchSeconds'
///        of simulated time: the world's steps, so it launches in the same step at any frame rate
class Launcher : public aegis::Script
{
public:
    AEGIS_FIELD(launchSeconds) float launchSeconds{ 2.0f };
    AEGIS_FIELD(impulse) math::Float3 impulse{ 0.0f, 0.0f, 5.0f }; // In newton seconds, world space
    // It launched. State, so a restored save game doesn't launch again.
    AEGIS_FIELD(launched, .state = true) bool launched{ false };

    void onFixedUpdate(float) override
    {
        if (launched)
            return;
        // The start of this step: Time::steps counts this one too. From the step count, not a sum of steps, so it
        // doesn't drift; within a small epsilon, since launchSeconds is a float.
        const auto start = static_cast<double>(time().steps - 1) * time().fixedStepSeconds;
        if (start + 1e-4 < static_cast<double>(launchSeconds))
            return;
        launched = true;
        aegis::physics::addImpulse(entity(), impulse);
    }
};

void registerLauncher(aegis::GameTypes& types)
{
    types.script<Launcher>("Launcher");
}
}
