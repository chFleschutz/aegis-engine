#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Plays its clip each time the input action 'action' is pressed (audio::play), heard the same everywhere:
///        a press starts a sound of its own, so quick presses overlap, and the variations keep them from sounding alike
class SoundPad : public aegis::Script
{
public:
    AEGIS_FIELD(clip) aegis::AssetRef<aegis::AudioClip> clip;
    AEGIS_FIELD(action) std::string action{ "Shot" };
    AEGIS_FIELD(bus) aegis::AudioBus bus{ aegis::AudioBus::Effects };
    // SoundDesc's
    AEGIS_FIELD(pitchVariation, .min = 0.0, .max = 0.95, .step = 0.01) float pitchVariation{ 0.0f };
    AEGIS_FIELD(volumeVariation, .min = 0.0, .max = 0.95, .step = 0.01) float volumeVariation{ 0.0f };

    void onUpdate(float) override
    {
        if (input().action(action).pressed())
            aegis::audio::play(world(), clip, { .bus = bus, .pitchVariation = pitchVariation, .volumeVariation = volumeVariation });
    }
};

void registerSoundPad(aegis::GameTypes& types)
{
    types.script<SoundPad>("SoundPad");
}
}
