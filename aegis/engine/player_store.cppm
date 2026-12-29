// aegis.engine:player_store: the game state with its player data, and the inputs the player bound, in memory and in the
// save folder.
// An implementation partition: the engine's own, kept out of what games import, so a change to it rebuilds only the engine.
module aegis.engine:player_store;

import std;
import aegis.game;
import aegis.platform;
import aegis.reflect;
import aegis.scripting;
import aegis.world;
import :input_router;

namespace aegis
{
/// @brief The game state with its player data, and the inputs the player bound, in memory and in the save folder
///        (`<type>.json`, `input.json`): it reads the player data at the start and for each new play and, where the
///        player's settings apply (appliesSettings), `input.json` at the start, and writes what the worlds' scripts ask
///        for (ScriptContext::savePlayerData; setActionBindings, to `input.json` only where they apply). Every world's
///        registry points at its requests and its game state (attach), so it is made before the first world and
///        outlives them all.
class PlayerStore
{
public:
    /// @brief What the store works on; all of it outlives the store.
    struct Desc
    {
        /// @brief The registered types, the game's from begin() on.
        const reflect::TypeRegistry& types;
        /// @brief Resolves the assets player data references.
        AssetLibrary& assets;
        /// @brief Holds the input map in effect, which the player's bindings change.
        InputRouter& input;
        /// @brief The project's input map (ProjectFile::input), which the player's bindings are laid over.
        const platform::InputMap& projectInput;
        /// @brief The save folder (AppDesc::saveFolder); empty for none: nothing is read, and a save fails.
        const std::filesystem::path& saveFolder;
    };

    explicit PlayerStore(const Desc& desc);

    PlayerStore(const PlayerStore&) = delete;
    PlayerStore(PlayerStore&&) = delete;
    auto operator=(const PlayerStore&) -> PlayerStore& = delete;
    auto operator=(PlayerStore&&) -> PlayerStore& = delete;

    /// @brief Engine::start's part: creates the game state, of the types registered by now, with its player data read
    ///        from the files and, with 'appliesSettings' (EngineStart::playerSettings), lays the player's `input.json`
    ///        over the project's input map. The worlds there are get the game state through attach, which the caller
    ///        runs for each afterwards (Engine::start).
    void begin(bool appliesSettings);
    /// @brief The game state (Engine::gameState); it exists from begin() on.
    [[nodiscard]] auto gameState() -> scripting::GameState&;
    /// @brief Whether the player's settings apply and the inputs the player bound outlast the run
    ///        (EngineStart::playerSettings); false until begin().
    [[nodiscard]] auto appliesSettings() const -> bool;

    /// @brief Points 'registry' at what its world's scripts save player data, apply the player's settings and change
    ///        the input map through, and, once begun, at the game state: its contexts scripting::PlayerDataSaves,
    ///        PlayerSettingsRequests, InputBindingRequests and GameState.
    void attach(world::Registry& registry);
    /// @brief Forgets that 'world' asked to save player data: it is destroyed or gets a new scene. The data is still
    ///        written, without an answer to it.
    void forget(const world::World& world);

    /// @brief Writes the player data 'type' as it is now to its file in the save folder (Engine::savePlayerData).
    /// @return EngineErrorCode::PlayerDataFailed without a save folder, for a value a file can't hold, or for a file
    ///         that can't be written, which is then as it was.
    [[nodiscard]] auto savePlayerData(const reflect::TypeInfo& type) -> std::expected<void, EngineError>;
    /// @brief runPlayerDataSaves and runInputRequests: what must reach its file before a run or a play ends.
    void runSaveRequests();
    /// @brief Whether a world's script asked to apply the player's settings (ScriptContext::applyPlayerSettings) since
    ///        the last call.
    [[nodiscard]] auto takeSettingsRequest() -> bool;
    /// @brief Brings back what a new run of the game starts from (Engine::beginPlay): writes what scripts still asked
    ///        to save, resets the game state, reads the player data from its files again and, unless the player's
    ///        bindings outlast the run (appliesSettings), makes the input map the project's again.
    void beginPlay();

private:
    /// @brief Fills the game state's player data from its files, resolving the assets it references. A type without a file
    ///        under its name or an earlier one gets its defaults, and so does one whose file doesn't read, with a warning;
    ///        that file stays until the next save replaces it.
    void readPlayerData();
    /// @brief Writes the player data the worlds' scripts asked for (ScriptContext::savePlayerData), each answered with a
    ///        PlayerDataSaved in the worlds that asked and are still there. A failure is logged too, since a world that
    ///        ends or changes its scene gets no answer.
    void runPlayerDataSaves();
    /// @brief Changes the input map as the worlds' scripts asked (applyInputRequests) and, with appliesSettings, writes
    ///        `input.json`.
    void runInputRequests();
    /// @brief Lays the player's `input.json` over the project's input map. An action or axis the project lacks, or one that
    ///        names an unknown input, is skipped with a warning; a file that doesn't read is ignored with one, and stays
    ///        until the next change of a binding replaces it.
    void readInputBindings();
    /// @brief Writes the actions and axes that differ from the project's to `input.json`, or removes the file when none
    ///        does. A failure is logged.
    void saveInputBindings();

    const reflect::TypeRegistry& m_types;
    AssetLibrary& m_assets;
    InputRouter& m_input;
    const platform::InputMap& m_projectInput;
    const std::filesystem::path& m_saveFolder;
    bool m_appliesSettings{ false }; // EngineStart::playerSettings
    // Every world's registry context, each:
    scripting::PlayerDataSaves m_playerDataSaves;               // What scripts save player data through
    scripting::PlayerSettingsRequests m_playerSettingsRequests; // What scripts apply the player's settings through
    scripting::InputBindingRequests m_inputRequests;            // What scripts change the input map through
    std::optional<scripting::GameState> m_gameState;            // The game's state, from begin() on
};
}
