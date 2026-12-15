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
/// fixed step of the world (in Phase::FixedUpdate, before Update) and onUpdate every frame. onDestroy runs when the entity is destroyed and when the scene is reset, while the entity
/// still has all its components. A script that was never created gets no onDestroy.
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
    void onDetach(world::Registry& registry) override
    {
        destroyAll(registry);
        registry.removeDestroyListener(this);
    }

    /// @brief Creates the scripts that exist when the scene begins
    void onBegin(world::Registry& registry) override { run(registry, 0.0f, Hook::None); }

    void onFixedUpdate(world::Registry& registry, float stepSeconds) override { run(registry, stepSeconds, Hook::FixedUpdate); }

    void onUpdate(world::Registry& registry, float deltaSeconds) override { run(registry, deltaSeconds, Hook::Update); }

private:
    /// @brief What run calls on every script after creating the ones that need it
    enum class Hook
    {
        None,
        FixedUpdate,
        Update,
    };

    /// @brief Creates the scripts that need it and calls 'hook' on them all
    void run(world::Registry& registry, float seconds, Hook hook);

    /// @brief Calls onDestroy on the entity's running scripts
    void destroyScripts(world::Registry& registry, world::Entity entity);

    void destroyAll(world::Registry& registry);

    const platform::InputState& m_input;
    platform::Input* m_cursor;
    platform::InputState m_noInput;        // What the constructor without input points at
    std::vector<world::Entity> m_entities; // Scratch for run()
};
}
