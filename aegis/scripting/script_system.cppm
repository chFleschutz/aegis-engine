export module aegis.scripting:script_system;

import std;
import aegis.platform;
import aegis.world;
import :script;

export namespace aegis::scripting
{
/// @brief Runs the scripts of every entity that has a Scripts component
///
/// Per entity, in attach order: onCreate once (before the script's first other hook), then onFixedUpdate once per
/// fixed step of the world (in Phase::FixedUpdate, before Update) and onUpdate every frame. onDestroy runs when the
/// entity is destroyed and when the scene is reset, while the entity still has all its components. A script that was
/// never created gets no onDestroy.
///
/// A script whose entity lacks a component the script needs (reflect::TypeBuilder::needs) doesn't run: no hook is called,
/// and a warning names the entity, the script and the component, once per component in the script's life. Once the
/// component is there the script starts, with onCreate first. If it goes while the script runs, the hooks stop, onDestroy
/// included, until it is back; onCreate isn't called again.
///
/// It says which input is current (currentInput), for the running hook and every script's method called from it: the step
/// input while it calls an onFixedUpdate, else the frame's. So an onDestroy that an onFixedUpdate causes
/// (Registry::destroy) reads the step's too. The step input gathers the frames since the last fixed step, so a press
/// reaches exactly one step whatever the frame rate. A frame with a time scale of 0 leaves nothing for the next step:
/// what was pressed while the game is paused doesn't happen when it resumes. Events reach one step each too
/// (world::Events::readStep), but those emitted before a pause wait for the first step after it.
///
/// What a hook logs is about its entity: each call runs in a log::SubjectScope of the entity's StableId.
/// Add it before the systems that read what scripts write (the TransformSystem), so a script's change
/// shows up in the same frame.
class ScriptSystem : public world::System
{
public:
    /// @param input What scripts see as input; it is read every frame, so whoever owns it updates it in place
    /// @param cursor Lets scripts change the cursor mode, or null in a world without a window
    explicit ScriptSystem(const platform::InputState& input, platform::Input* cursor = nullptr) :
        m_input(input),
        m_cursor(cursor)
    {
    }
    /// @brief For a world without a window: scripts see no input
    ScriptSystem() :
        ScriptSystem(m_noInput)
    {
    }
    ScriptSystem(const ScriptSystem&) = delete;
    ScriptSystem& operator=(const ScriptSystem&) = delete;

    /// @brief Starts listening for destroyed entities, to end their scripts
    void onAttach(world::Registry& registry) override;
    /// @brief Ends the running scripts (onDestroy) and stops listening
    void onDetach(world::Registry& registry) override;

    /// @brief Creates the scripts that exist when the scene begins
    void onBegin(world::Registry& registry) override { run(registry, 0.0f, Hook::None); }

    void onFixedUpdate(world::Registry& registry, float stepSeconds) override
    {
        gatherInput(registry.time());
        run(registry, stepSeconds, Hook::FixedUpdate);
        m_stepInput.endStep();
    }

    void onUpdate(world::Registry& registry, float deltaSeconds) override
    {
        gatherInput(registry.time());
        run(registry, deltaSeconds, Hook::Update);
    }

    /// @brief The input that what is running reads (Script::input): the step input while an onFixedUpdate runs, else the
    ///        frame's
    [[nodiscard]] auto currentInput() const -> const platform::InputState& { return *m_currentInput; }
    /// @brief What changes the cursor mode, or null in a world without a window
    [[nodiscard]] auto cursor() const -> platform::Input* { return m_cursor; }

private:
    /// @brief What run calls on every script after creating the ones that need it
    enum class Hook
    {
        None,
        FixedUpdate,
        Update,
    };

    /// @brief Adds the frame's input to the step input, in the first call of a frame
    void gatherInput(const world::Time& time);

    /// @brief Creates the scripts that need it and calls 'hook' on them all
    void run(world::Registry& registry, float seconds, Hook hook);

    /// @brief Calls onDestroy on the entity's running scripts
    void destroyScripts(world::Registry& registry, world::Entity entity);

    void destroyAll(world::Registry& registry);

    const platform::InputState& m_input;
    platform::Input* m_cursor;
    platform::InputState m_noInput; // What the constructor without input points at
    platform::InputState m_stepInput;
    const platform::InputState* m_currentInput{ &m_input }; // m_stepInput while an onFixedUpdate runs
    std::optional<std::uint64_t> m_gatheredFrame;           // The last frame m_stepInput gathered, as Time::frame counts them
    std::vector<world::Entity> m_entities;                  // Scratch for run()
};
}
