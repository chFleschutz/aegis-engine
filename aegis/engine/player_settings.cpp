module aegis.game;

import std;
import aegis.reflect;
import aegis.scripting;

namespace aegis
{
auto registerPlayerSettings(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    auto builder = scripting::registerPlayerData<PlayerSettings>(types, "PlayerSettings");
    if (!builder)
        return std::unexpected{ builder.error() };
    builder->displayName("Player Settings")
        .field("fullscreen", &PlayerSettings::fullscreen)
        .field("vsync", &PlayerSettings::vsync)
        .field("frameLimit", &PlayerSettings::frameLimit, { .tooltip = "Frames per second, 0 for no limit" })
        .field("masterVolume", &PlayerSettings::masterVolume, { .min = 0.0, .max = 1.0, .step = 0.05 })
        .field("effectsVolume", &PlayerSettings::effectsVolume, { .min = 0.0, .max = 1.0, .step = 0.05 })
        .field("musicVolume", &PlayerSettings::musicVolume, { .min = 0.0, .max = 1.0, .step = 0.05 })
        .field("ambienceVolume", &PlayerSettings::ambienceVolume, { .min = 0.0, .max = 1.0, .step = 0.05 })
        .field("voiceVolume", &PlayerSettings::voiceVolume, { .min = 0.0, .max = 1.0, .step = 0.05 })
        .field("uiVolume", &PlayerSettings::uiVolume, { .min = 0.0, .max = 1.0, .step = 0.05 });
    return builder->status();
}
}
