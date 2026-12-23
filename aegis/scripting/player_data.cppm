export module aegis.scripting:player_data;

import std;
import aegis.reflect;
import aegis.world;

export namespace aegis::scripting
{
/// @brief What a world gets once player data its scripts asked to save (ScriptContext::savePlayerData) was written, or
///        why it wasn't: read it with ScriptContext::events in the update after
struct PlayerDataSaved
{
    std::string type;    // Its registered name
    bool ok{ false };    // It is in its file; else 'message' says why not
    std::string message; // Empty when it was written
};

/// @brief What ScriptContext::savePlayerData goes through: keeps what the worlds' scripts asked for. The engine makes it
///        each world's registry context (world::Registry::setContext<PlayerDataSaves>) and writes the files at the
///        frame's safe point, so aegis.scripting needs no engine.
/// @note It names worlds by their address: forget() one that is destroyed, after its scripts' onDestroy ran.
class PlayerDataSaves
{
public:
    /// @brief A type whose file is to be written, and the worlds to tell
    struct Request
    {
        const reflect::TypeInfo* type;
        std::vector<world::World*> worlds; // Each once; none when all that asked are gone
    };

    PlayerDataSaves() = default;
    PlayerDataSaves(const PlayerDataSaves&) = delete;
    PlayerDataSaves(PlayerDataSaves&&) = delete;
    ~PlayerDataSaves() = default;

    auto operator=(const PlayerDataSaves&) -> PlayerDataSaves& = delete;
    auto operator=(PlayerDataSaves&&) -> PlayerDataSaves& = delete;

    /// @brief Asks for writing the file of 'type', player data, at the frame's next safe point, for 'world'. Asking
    ///        again before then writes it once.
    void request(world::World& world, const reflect::TypeInfo& type);
    /// @brief The types asked for since the last call, each once, in the order they were first asked for
    [[nodiscard]] auto take() -> std::vector<Request>;

    /// @brief 'world' was emptied or destroyed: it gets no answer any more. What it asked for is still written.
    void forget(const world::World& world);

private:
    std::vector<Request> m_requests;
};
}
