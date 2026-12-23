import std;
import aegis.game;

namespace
{
/// @brief Plays the world's music (audio::playMusic): 'trackA' from the start, and at each press of the input action
///        'action' a cross-fade to the other track over 'fadeSeconds'
/// @note The world's music says which track plays, so the script keeps no state: a loaded save game, whose music plays
///       on through the reset, keeps its track and switches from it.
class MusicSwitch : public aegis::scripting::Script
{
public:
    aegis::assets::AssetRef<aegis::assets::AudioClip> trackA; // A registered field
    aegis::assets::AssetRef<aegis::assets::AudioClip> trackB; // A registered field
    std::string action{ "Music" };                            // A registered field
    float fadeSeconds{ 2.0f };                                // A registered field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!aegis::audio::music(context.registry()))
            play(context, trackA);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (context.input().action(action).pressed())
            play(context, aegis::audio::music(context.registry()) == trackA.id() ? trackB : trackA);
    }

private:
    void play(aegis::scripting::ScriptContext& context, const aegis::assets::AssetRef<aegis::assets::AudioClip>& track) const
    {
        if (auto played = aegis::audio::playMusic(context.registry(), track, { .fadeSeconds = fadeSeconds }); !played)
            aegis::log::warn("MusicSwitch on '{}' can't play: {}", context.get<aegis::Name>().name, aegis::audio::describe(played.error()));
    }
};
}

namespace examples
{
auto registerMusicSwitch(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<MusicSwitch>(types, "MusicSwitch").and_then([](auto builder) {
        return builder.field("trackA", &MusicSwitch::trackA)
            .field("trackB", &MusicSwitch::trackB)
            .field("action", &MusicSwitch::action)
            .field("fadeSeconds", &MusicSwitch::fadeSeconds, { .min = 0.0, .step = 0.1, .unit = "s" })
            .status();
    });
}
}
