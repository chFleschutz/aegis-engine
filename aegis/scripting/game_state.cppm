export module aegis.scripting:game_state;

import std;
import aegis.reflect;

export namespace aegis::scripting
{
/// @brief What registerPlayerData attaches to a type (reflect::TypeInfo::attachment): its instance is kept in a file
struct KeptInFile
{
};

/// @brief Whether 'type' is player data: game state registered with registerPlayerData, which a file keeps between runs
[[nodiscard]] auto isPlayerData(const reflect::TypeInfo& type) -> bool;

/// @brief Whether 'name' can name player data, and so its file: checkSlotName's rules, and not the name of the file the
///        player's input bindings are in (inputBindingsFileName), in any case: Windows and macOS see one file
/// @return reflect::ErrorCode::InvalidName, saying why not
[[nodiscard]] auto checkPlayerDataName(std::string_view name) -> std::expected<void, reflect::Error>;

/// @brief What a game knows across its scenes: one instance of every type registered with registerGameState (the level a
///        menu picked, the time of the last run). The engine owns the one store and makes it each world's registry
///        context (world::Registry::setContext<GameState>), so a scene change leaves it alone and every world sees the
///        same. Scripts reach it through ScriptContext::gameState, a game's other code through GameContext::gameState.
///
///        Player data (registerPlayerData) is game state too, which the store fills from its files
///        (readPlayerData): its values outlast the run. A save game holds the rest, the registered fields of each type
///        that is not player data, and its load writes them into the instances (serialize::restore).
/// @note An AssetRef field keeps its asset loaded across scenes. An EntityRef field finds nothing once its scene is
///       gone.
class GameState
{
public:
    /// @brief Holds a default-constructed instance of every game state type of 'types'; one registered later isn't in it
    /// @param types Must outlive the store
    explicit GameState(const reflect::TypeRegistry& types);
    GameState(const GameState&) = delete;
    GameState(GameState&&) = delete;
    ~GameState() = default;

    auto operator=(const GameState&) -> GameState& = delete;
    auto operator=(GameState&&) -> GameState& = delete;

    /// @brief The instance of the type 'type', or null if it isn't registered as game state. Valid until reset().
    [[nodiscard]] auto find(std::type_index type) -> void*;

    /// @brief The instance of T, or null if T isn't registered as game state. Valid until reset().
    template<typename T>
    [[nodiscard]] auto get() -> T*
    {
        return static_cast<T*>(find(std::type_index{ typeid(T) }));
    }

    /// @brief The type 'type' as registered, or null if it isn't registered as player data (registerPlayerData)
    [[nodiscard]] auto playerDataType(std::type_index type) const -> const reflect::TypeInfo*;

    /// @brief The instance of T, or null if T isn't registered as player data. Valid until reset() or readPlayerData().
    template<typename T>
    [[nodiscard]] auto getPlayerData() -> T*
    {
        return playerDataType(std::type_index{ typeid(T) }) ? get<T>() : nullptr;
    }

    /// @brief Whether T's instance came from its file (readPlayerData): false for a player without one, or with one that
    ///        doesn't read, so a game's onStartup knows when to set first-run values the members' defaults can't give
    template<typename T>
    [[nodiscard]] auto playerDataRead() const -> bool
    {
        return playerDataRead(std::type_index{ typeid(T) });
    }
    [[nodiscard]] auto playerDataRead(std::type_index type) const -> bool;

    /// @brief Fills 'object', a default-constructed instance of 'type', from the type's file
    /// @return False if there is no file or it doesn't read: 'object' is then thrown away
    using PlayerDataReader = std::function<bool(const reflect::TypeInfo& type, void* object)>;

    /// @brief Replaces every instance of player data with what 'read' makes of a new one, or with the defaults:
    ///        pointers from before are gone. Other game state stays as it is.
    void readPlayerData(const PlayerDataReader& read);

    /// @brief Replaces every instance with a new, default-constructed one, player data too: pointers from before are gone
    void reset();

    /// @brief Calls 'visit' with each type and its instance, in registration order
    void forEach(const std::function<void(const reflect::TypeInfo& type, void* object)>& visit);

private:
    struct Instance
    {
        const reflect::TypeInfo* type;
        std::shared_ptr<void> object;
        bool read{ false }; // Player data: from its file
    };

    [[nodiscard]] auto findInstance(std::type_index type) const -> const Instance*;

    std::vector<Instance> m_instances; // In registration order
};

/// @brief Registers T as game state named `name` (see reflect::TypeRegistry::gameState): the GameState store holds one
///        instance of it. Its fields are what save games and tools see: declared with AEGIS_FIELD
///        (aegis/reflect/field.h), or added to the builder it returns. A new run starts with the members' default values.
template<std::default_initializable T>
[[nodiscard]] auto registerGameState(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    return types.gameState<T>(name);
}

/// @brief Registers T as player data named `name`: game state (registerGameState) whose one instance is also kept in the
///        file `<name>.json` beside the save games, read when a run or a play starts and written when the game asks
///        (ScriptContext::savePlayerData). The file has only its fields: declared with AEGIS_FIELD
///        (aegis/reflect/field.h), or added to the builder it returns. The members' default values are what a player
///        without a file starts with. After a rename, keep the player's file with the builder's alias().
/// @return reflect::ErrorCode::InvalidName for a name that can't name the file (checkPlayerDataName)
template<std::default_initializable T>
[[nodiscard]] auto registerPlayerData(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    if (auto checked = checkPlayerDataName(name); !checked)
        return std::unexpected{ std::move(checked.error()) };
    auto builder = types.gameState<T>(name);
    if (builder)
        builder->attach(KeptInFile{});
    return builder;
}
}
