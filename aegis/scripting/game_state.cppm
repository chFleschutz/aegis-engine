export module aegis.scripting:game_state;

import std;
import aegis.reflect;

export namespace aegis::scripting
{
/// @brief What a game knows across its scenes: one instance of every type registered with registerGameState (the level a
///        menu picked, the time of the last run). The engine owns the one store and makes it each world's registry
///        context (world::Registry::setContext<GameState>), so a scene change leaves it alone and every world sees the
///        same. Scripts reach it through ScriptContext::gameState, a game's other code through GameContext::gameState.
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

    /// @brief Replaces every instance with a new, default-constructed one: pointers from before are gone
    void reset();

    /// @brief Calls 'visit' with each type and its instance, in registration order
    void forEach(const std::function<void(const reflect::TypeInfo& type, void* object)>& visit);

private:
    struct Instance
    {
        const reflect::TypeInfo* type;
        std::shared_ptr<void> object;
    };

    std::vector<Instance> m_instances; // In registration order
};

/// @brief Registers T as game state named `name` (see reflect::TypeRegistry::gameState): the GameState store holds one
///        instance of it. Add the fields that save games and tools see to the builder it returns; a new run starts with
///        the members' default values.
template<std::default_initializable T>
[[nodiscard]] auto registerGameState(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    return types.gameState<T>(name);
}
}
