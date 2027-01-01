// aegis.game:game_types: how a game registers its types (GameModule::registerTypes).
export module aegis.game:game_types;

import std;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

export namespace aegis
{
/// @brief What a game's registerTypes lists its types in, one call each: `types.script<Door>("Door");`. The name is what
///        scene files and save games store. A type declares its fields with AEGIS_FIELD (aegis/reflect/field.h), and a
///        static `describe(auto& type)` in it says what the macro can't (the components a script needs).
///
///        Nothing returns an error: the first one is kept (status) and the calls after it still register, and the
///        engine, which calls registerTypes, ends the start with it (registerGameTypes).
class GameTypes
{
public:
    /// @param registry Where the types go; must outlive this
    explicit GameTypes(reflect::TypeRegistry& registry) :
        m_registry{ registry }
    {
    }
    GameTypes(const GameTypes&) = delete;
    GameTypes(GameTypes&&) = delete;
    ~GameTypes() = default;

    auto operator=(const GameTypes&) -> GameTypes& = delete;
    auto operator=(GameTypes&&) -> GameTypes& = delete;

    /// @brief Registers the script T (scripting::registerScript)
    template<std::derived_from<scripting::Script> T>
    void script(std::string_view name)
    {
        keep(name, scripting::registerScript<T>(m_registry, name));
    }

    /// @brief Registers the component T (world::registerComponent)
    template<class T>
    void component(std::string_view name)
    {
        keep(name, world::registerComponent<T>(m_registry, name));
    }

    /// @brief Registers the component T, which a world holds one of at most (world::registerSingleton)
    template<class T>
    void singleton(std::string_view name)
    {
        keep(name, world::registerSingleton<T>(m_registry, name));
    }

    /// @brief Registers T as game state (scripting::registerGameState)
    template<std::default_initializable T>
    void gameState(std::string_view name)
    {
        keep(name, scripting::registerGameState<T>(m_registry, name));
    }

    /// @brief Registers T as player data (scripting::registerPlayerData), which also names its file
    template<std::default_initializable T>
    void playerData(std::string_view name)
    {
        keep(name, scripting::registerPlayerData<T>(m_registry, name));
    }

    /// @brief The registry itself, for what the calls above don't cover. Hand check() what its calls return.
    [[nodiscard]] auto registry() -> reflect::TypeRegistry& { return m_registry; }

    /// @brief Keeps the error of 'result', if it is the first one
    void check(std::expected<void, reflect::Error> result);

    /// @brief The first error of the calls so far, naming the type it is about
    [[nodiscard]] auto status() const -> const std::expected<void, reflect::Error>& { return m_status; }

private:
    // Keeps the error of the registration of 'name' or of the builder it gave
    template<class T>
    void keep(std::string_view name, const std::expected<reflect::TypeBuilder<T>, reflect::Error>& builder)
    {
        if (!builder)
            keepError(name, builder.error());
        else if (!builder->status())
            keepError(name, builder->status().error());
    }

    void keepError(std::string_view name, const reflect::Error& error);

    reflect::TypeRegistry& m_registry;
    std::expected<void, reflect::Error> m_status;
};
}
