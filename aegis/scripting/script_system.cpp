module aegis.scripting;

import std;
import aegis.core;
import aegis.platform;

namespace aegis::scripting
{
namespace
{
// What the messages a script of 'entity' logs are about: the entity, by its StableId, which a copy of the world keeps
auto subjectOf(const world::Registry& registry, world::Entity entity) -> log::Subject
{
    return registry.has<StableId>(entity) ? log::Subject::entity(registry.get<StableId>(entity).value) : log::Subject{};
}

// Makes 'input' the current one for its lifetime, then the one before again
class CurrentInputScope
{
public:
    CurrentInputScope(const platform::InputState*& current, const platform::InputState& input) :
        m_current{ current },
        m_before{ std::exchange(current, &input) }
    {
    }
    ~CurrentInputScope() { m_current = m_before; }
    CurrentInputScope(const CurrentInputScope&) = delete;
    auto operator=(const CurrentInputScope&) -> CurrentInputScope& = delete;

private:
    const platform::InputState*& m_current;
    const platform::InputState* m_before;
};
}

void ScriptSystem::onAttach(world::Registry& registry)
{
    registry.addDestroyListener(this, [this](world::Registry& owner, world::Entity entity) { destroyScripts(owner, entity); });
}

void ScriptSystem::onDetach(world::Registry& registry)
{
    destroyAll(registry);
    registry.removeDestroyListener(this);
}

void ScriptSystem::gatherInput(const world::Time& time)
{
    if (m_gatheredFrame == time.frame)
        return;
    m_gatheredFrame = time.frame;
    m_stepInput.accumulate(m_input);
    if (time.timeScale == 0.0f)
        m_stepInput.endStep(); // Paused: no step runs, and the next one must not see what happened meanwhile
}

void ScriptSystem::run(world::Registry& registry, float seconds, Hook hook)
{
    // Scripts spawn and destroy entities, which a view over Scripts must not see happen
    m_entities.clear();
    for (const auto entity : registry.view<Scripts>())
        m_entities.push_back(world::Entity{ entity });

    for (const auto entity : m_entities)
    {
        // Index-based: a hook can destroy the entity or attach scripts to it (they run in this loop),
        // which moves or removes the entries. Scripts attached to other entities start the
        // next time the scripts run (a fixed step or an update).
        for (std::size_t i = 0; registry.valid(entity) && registry.has<Scripts>(entity) && i < registry.get<Scripts>(entity).entries.size(); i++)
        {
            auto& entry = registry.get<Scripts>(entity).entries[i];
            if (entry.state == ScriptEntry::State::Destroyed)
                continue;

            const auto script = entry.script; // Alive for the call even if the hook destroys the entity
            ScriptContext context{ registry, entity, m_input, m_cursor };
            const log::SubjectScope subject{ subjectOf(registry, entity) };
            if (entry.state == ScriptEntry::State::Attached)
            {
                entry.state = ScriptEntry::State::Created;
                script->onCreate(context);
                if (!registry.valid(entity))
                    break;
            }
            if (hook == Hook::FixedUpdate)
            {
                ScriptContext stepContext{ registry, entity, m_stepInput, m_cursor, true };
                const CurrentInputScope current{ m_currentInput, m_stepInput };
                script->onFixedUpdate(stepContext, seconds);
            }
            else if (hook == Hook::Update)
            {
                script->onUpdate(context, seconds);
            }
        }
    }
}

void ScriptSystem::destroyScripts(world::Registry& registry, world::Entity entity)
{
    if (!registry.valid(entity) || !registry.has<Scripts>(entity))
        return;

    // An onDestroy can destroy the entity: outside Registry::destroy (destroyAll), with its parent for one
    for (std::size_t i = 0; registry.valid(entity) && i < registry.get<Scripts>(entity).entries.size(); i++)
    {
        auto& entry = registry.get<Scripts>(entity).entries[i];
        const bool running = entry.state == ScriptEntry::State::Created;
        entry.state = ScriptEntry::State::Destroyed;
        if (!running)
            continue;

        const auto script = entry.script;
        // Inside an onFixedUpdate it reads what that hook reads
        ScriptContext context{ registry, entity, *m_currentInput, m_cursor, m_currentInput == &m_stepInput };
        const log::SubjectScope subject{ subjectOf(registry, entity) };
        script->onDestroy(context);
    }
}

void ScriptSystem::destroyAll(world::Registry& registry)
{
    std::vector<world::Entity> entities;
    for (const auto entity : registry.view<Scripts>())
        entities.push_back(world::Entity{ entity });
    for (const auto entity : entities)
        destroyScripts(registry, entity);
}
}
