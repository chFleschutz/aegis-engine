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
        .field("frameLimit", &PlayerSettings::frameLimit, { .tooltip = "Frames per second, 0 for no limit" });
    return builder->status();
}
}
