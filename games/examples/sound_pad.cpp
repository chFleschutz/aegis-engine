import std;
import aegis.game;

namespace
{
/// @brief Plays its clip each time the input action 'action' is pressed (audio::playSound), heard the same everywhere:
///        a press starts a sound of its own, so quick presses overlap, and the variations keep them from sounding alike
class SoundPad : public aegis::scripting::Script
{
public:
    aegis::assets::AssetRef<aegis::assets::AudioClip> clip; // A registered field
    std::string action{ "Shot" };                           // A registered field
    aegis::audio::Bus bus{ aegis::audio::Bus::Effects };    // A registered field
    float pitchVariation{ 0.0f };                           // SoundDesc's, a registered field
    float volumeVariation{ 0.0f };                          // SoundDesc's, a registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (!context.input().action(action).pressed())
            return;
        const aegis::audio::SoundDesc desc{ .bus = bus, .pitchVariation = pitchVariation, .volumeVariation = volumeVariation };
        if (auto started = aegis::audio::playSound(context.registry(), clip, desc); !started)
            aegis::log::warn("SoundPad on '{}' can't play: {}", context.get<aegis::Name>().name, aegis::audio::describe(started.error()));
    }
};
}

namespace examples
{
auto registerSoundPad(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<SoundPad>(types, "SoundPad").and_then([](auto builder) {
        return builder.field("clip", &SoundPad::clip)
            .field("action", &SoundPad::action)
            .field("bus", &SoundPad::bus)
            .field("pitchVariation", &SoundPad::pitchVariation, { .min = 0.0, .max = 0.95, .step = 0.01 })
            .field("volumeVariation", &SoundPad::volumeVariation, { .min = 0.0, .max = 0.95, .step = 0.01 })
            .status();
    });
}
}
