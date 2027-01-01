#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace audio = aegis::audio;

namespace examples
{
/// @brief Plays the world's music (audio::playMusic): 'trackA' from the start, and at each press of the input action
///        'action' a cross-fade to the other track over 'fadeSeconds'
/// @note The world's music says which track plays, so the script keeps no state: a loaded save game, whose music plays
///       on through the reset, keeps its track and switches from it.
class MusicSwitch : public aegis::Script
{
public:
    AEGIS_FIELD(trackA) aegis::AssetRef<aegis::AudioClip> trackA;
    AEGIS_FIELD(trackB) aegis::AssetRef<aegis::AudioClip> trackB;
    AEGIS_FIELD(action) std::string action{ "Music" };
    AEGIS_FIELD(fadeSeconds, .min = 0.0, .step = 0.1, .unit = "s") float fadeSeconds{ 2.0f };

    void onCreate() override
    {
        if (!audio::music(world()))
            audio::playMusic(world(), trackA, { .fadeSeconds = fadeSeconds });
    }

    void onUpdate(float) override
    {
        if (input().action(action).pressed())
            audio::playMusic(world(), audio::music(world()) == trackA.id() ? trackB : trackA, { .fadeSeconds = fadeSeconds });
    }
};

void registerMusicSwitch(aegis::GameTypes& types)
{
    types.script<MusicSwitch>("MusicSwitch");
}
}
