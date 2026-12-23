export module aegis.scripting:player_settings;

import std;

export namespace aegis::scripting
{
/// @brief What ScriptContext::applyPlayerSettings goes through: keeps that a script asked for it. The engine makes it each
///        world's registry context (world::Registry::setContext<PlayerSettingsRequests>) and applies the player's settings
///        at the frame's safe point, so aegis.scripting needs no engine.
class PlayerSettingsRequests
{
public:
    PlayerSettingsRequests() = default;
    PlayerSettingsRequests(const PlayerSettingsRequests&) = delete;
    PlayerSettingsRequests(PlayerSettingsRequests&&) = delete;
    ~PlayerSettingsRequests() = default;

    auto operator=(const PlayerSettingsRequests&) -> PlayerSettingsRequests& = delete;
    auto operator=(PlayerSettingsRequests&&) -> PlayerSettingsRequests& = delete;

    /// @brief Asks for applying the player's settings at the frame's next safe point: once, however often it was asked for
    void request() { m_asked = true; }
    /// @brief Whether a script asked since the last call
    [[nodiscard]] auto take() -> bool { return std::exchange(m_asked, false); }

private:
    bool m_asked{ false };
};
}
