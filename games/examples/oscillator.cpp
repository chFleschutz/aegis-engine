#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
/// @brief Moves its entity back and forth along 'offset' from where and when it starts, once every 'period' seconds, in
///        the world's fixed steps: a kinematic body (a moving platform) follows it the same at any frame rate
class Oscillator : public aegis::Script
{
public:
    AEGIS_FIELD(offset, .unit = "m") math::Float3 offset{ 0.0f, 0.0f, 1.0f }; // The farthest it moves from its start
    AEGIS_FIELD(period, .min = 0.0, .step = 0.1, .unit = "s") float period{ 4.0f };
    // Where it starts, which it moves around. State, since a restored save game finds the entity mid-way.
    AEGIS_FIELD(center, .state = true) math::Float3 center{ 0.0f };
    AEGIS_FIELD(centerSet, .state = true) bool centerSet{ false };
    AEGIS_FIELD(startSeconds, .unit = "s", .state = true) double startSeconds{ 0.0 }; // The simulated time it was created at

    void onCreate() override
    {
        if (centerSet)
            return;
        center = entity().get<aegis::Transform>().location;
        centerSet = true;
        startSeconds = time().simulatedSeconds();
    }

    void onFixedUpdate(float) override
    {
        if (period <= 0.0f)
            return;
        const auto seconds = time().simulatedSeconds() - startSeconds;
        const auto phase = static_cast<float>(std::fmod(seconds / period, 1.0)) * 2.0f * std::numbers::pi_v<float>;
        entity().get<aegis::Transform>().location = center + offset * std::sin(phase);
    }
};

void registerOscillator(aegis::GameTypes& types)
{
    types.script<Oscillator>("Oscillator");
}
}
