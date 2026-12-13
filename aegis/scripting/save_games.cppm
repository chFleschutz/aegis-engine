export module aegis.scripting:save_games;

import std;
import aegis.world;

export namespace aegis::scripting
{
/// @brief What a world gets once a save or a load its scripts asked for (ScriptContext::saveGame, loadGame) has run or
///        was refused: read it with ScriptContext::events in the update after. After a load it is sent in the restored
///        world.
struct SaveGameFinished
{
    std::string slot;
    bool load{ false };  // A load, else a save
    bool ok{ false };    // It ran; else 'message' says why not
    std::string message; // Empty when it ran
};

/// @brief The longest save slot name
inline constexpr std::size_t maxSlotNameLength{ 64 };

/// @brief Checks that 'slot' can name a save slot: 1 to 64 characters of `A-Z a-z 0-9 _ -`, so a slot never names a
///        path outside the folder its save games are in
/// @return Why it can't
[[nodiscard]] auto checkSlotName(std::string_view slot) -> std::expected<void, std::string>;

/// @brief What ScriptContext::saveGame and loadGame go through: the engine implements save() over its asset library
///        and runs the loads, and makes it each world's registry context (world::Registry::setContext<SaveGames>), so
///        aegis.scripting needs no engine. The requests themselves are kept here.
/// @note It must outlive the worlds whose scripts reach it: their queued saves point at it.
class SaveGames
{
public:
    /// @brief A load a script asked for (requestLoad), for the engine to run at the frame's safe point
    struct LoadRequest
    {
        world::World* world;
        std::string slot;
    };

    SaveGames() = default;
    SaveGames(const SaveGames&) = delete;
    SaveGames(SaveGames&&) = delete;
    virtual ~SaveGames() = default;

    auto operator=(const SaveGames&) -> SaveGames& = delete;
    auto operator=(SaveGames&&) -> SaveGames& = delete;

    /// @brief Saves 'world' to 'slot' now: what a queued save runs, at the start of the world's update after the one
    ///        that asked
    /// @return Why the save failed
    [[nodiscard]] virtual auto save(world::World& world, std::string_view slot) -> std::expected<void, std::string> = 0;

    /// @brief Queues saving 'world' to 'slot' as a deferred command (World::defer): it runs save() at the start of the
    ///        world's next update, after the commands queued before it, and sends SaveGameFinished. Counted as queued
    ///        until then.
    void queueSave(world::World& world, std::string slot);
    /// @brief The number of saves queued in 'world' that have not run yet
    [[nodiscard]] auto queuedSaves(const world::World& world) const -> std::size_t;
    /// @brief 'world' was emptied for a load, which threw its deferred commands away: answers each save it had queued
    ///        with SaveGameFinished { ok = false, message = "dropped by a load" }, sent in the emptied world
    void dropQueuedSaves(world::World& world);

    /// @brief Asks for loading 'slot' into 'world' at the frame's next safe point; a later request for the same world
    ///        replaces it (the last one wins)
    void requestLoad(world::World& world, std::string slot);
    /// @brief The loads asked for since the last call, one per world, in the order the worlds first asked
    [[nodiscard]] auto takeLoads() -> std::vector<LoadRequest>;

    /// @brief 'world' was emptied without a load (a new scene) or destroyed: forgets its queued saves and its load,
    ///        without an answer
    void forget(const world::World& world);

private:
    struct QueuedSave
    {
        const world::World* world;
        std::uint64_t id; // Its deferred command's, which removes it when it runs
        std::string slot;
    };

    std::vector<QueuedSave> m_saves; // In the order they were queued
    std::vector<LoadRequest> m_loads;
    std::uint64_t m_nextId{ 0 };
};
}
