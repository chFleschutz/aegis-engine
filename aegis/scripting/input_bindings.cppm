export module aegis.scripting:input_bindings;

import std;
import aegis.platform;

export namespace aegis::scripting
{
/// @brief The name, without ".json", of the file beside the save games that keeps the inputs the player changed. No player
///        data can have it (checkPlayerDataName).
inline constexpr std::string_view inputBindingsFileName{ "input" };

/// @brief What ScriptContext::setActionBindings, setAxisBindings and resetInputBindings go through: keeps what scripts
///        asked for. The engine makes it each world's registry context
///        (world::Registry::setContext<InputBindingRequests>) and changes the input map at the frame's safe point, so
///        aegis.scripting needs no engine.
class InputBindingRequests
{
public:
    /// @brief The action 'name' reads 'sources' from now on, and nothing else
    struct SetAction
    {
        std::string name;
        std::vector<platform::InputSource> sources;
    };

    /// @brief The axis 'name' reads 'bindings' from now on, and nothing else
    struct SetAxis
    {
        std::string name;
        std::vector<platform::AxisBinding> bindings;
    };

    /// @brief Every action and axis is the project's again
    struct Reset
    {
    };

    using Request = std::variant<SetAction, SetAxis, Reset>;

    InputBindingRequests() = default;
    InputBindingRequests(const InputBindingRequests&) = delete;
    InputBindingRequests(InputBindingRequests&&) = delete;
    ~InputBindingRequests() = default;

    auto operator=(const InputBindingRequests&) -> InputBindingRequests& = delete;
    auto operator=(InputBindingRequests&&) -> InputBindingRequests& = delete;

    /// @brief Asks for a change of the input map at the frame's next safe point, after those asked for before it
    void request(Request request) { m_requests.push_back(std::move(request)); }
    /// @brief What scripts asked for since the last call, in that order
    [[nodiscard]] auto take() -> std::vector<Request> { return std::exchange(m_requests, {}); }

private:
    std::vector<Request> m_requests;
};
}
