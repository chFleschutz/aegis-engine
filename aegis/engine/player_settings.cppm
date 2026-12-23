// aegis.game:player_settings: what the player chose about how the game runs, as player data the engine registers and
// applies (Engine::applyPlayerSettings).
export module aegis.game:player_settings;

import std;
import aegis.reflect;

export namespace aegis
{
/// @brief What the player chose about how the game runs (the glossary's Player settings): player data the engine registers
///        as "PlayerSettings", so its file is `PlayerSettings.json` beside the save games. An options menu changes
///        `context.playerData<PlayerSettings>()`, tries the change with ScriptContext::applyPlayerSettings and keeps it
///        with `context.savePlayerData<PlayerSettings>()`: applying doesn't save, and saving doesn't apply. The defaults
///        are what a first run starts with; a game that wants others changes them in its onStartup when no file was read
///        (`context.gameState().playerDataRead<PlayerSettings>()`).
/// @note A game's own options (the look sensitivity) are a player data type of the game.
struct PlayerSettings
{
    bool fullscreen{ false };
    bool vsync{ true };
    std::uint32_t frameLimit{ 0 }; // Frames per second, 0 for none
};

/// @brief Registers PlayerSettings as player data: part of registerEngineTypes.
[[nodiscard]] auto registerPlayerSettings(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;
}
