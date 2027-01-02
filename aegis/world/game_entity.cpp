module;

#include <cassert>

module aegis.world;

import std;
import aegis.core;

namespace aegis
{
auto Entity::name() const -> const std::string&
{
    static const std::string none;
    return *this ? m_registry->get<Name>(m_id).name : none;
}

auto Entity::worldLocation() const -> math::Float3
{
    if (!*this)
    {
        warnOnce("Cannot tell a world location: the entity is null or gone");
        return math::Float3{ 0.0f };
    }
    return world::globalFromTransforms(*m_registry, m_id).location();
}

auto Entity::parent() const -> Entity
{
    return of(*this ? m_registry->parent(m_id) : world::Entity{});
}

auto Entity::children() const -> std::vector<Entity>
{
    std::vector<Entity> entities;
    if (*this)
    {
        for (const auto child : m_registry->children(m_id))
            entities.push_back(of(child));
    }
    return entities;
}

auto Entity::subtree() const -> std::vector<Entity>
{
    std::vector<Entity> entities;
    if (*this)
    {
        for (const auto entity : m_registry->subtree(m_id))
            entities.push_back(of(entity));
    }
    return entities;
}

auto Entity::setParent(Entity parent) const -> bool
{
    if (!*this)
    {
        warnOnce("Cannot set the parent: the entity is null or gone");
        return false;
    }
    assert((!parent.m_id || parent.m_registry == m_registry) && "Cannot set the parent: it is an entity of another world");

    const auto changed = parent.m_id ? m_registry->setParent(m_id, parent.m_id) : m_registry->removeParent(m_id);
    if (!changed)
        warnOnce(std::format("Cannot set the parent: {}", world::describe(changed.error())));
    return changed.has_value();
}

void Entity::setHidden(bool hidden) const
{
    if (!*this)
    {
        warnOnce("Cannot hide or show: the entity is null or gone");
        return;
    }
    if (hidden == this->hidden())
        return;
    if (hidden)
        add<Hidden>();
    else
        remove<Hidden>();
}

auto Entity::hidden() const -> bool
{
    return has<Hidden>();
}

void Entity::destroy() const
{
    if (!m_registry)
        return;
    auto* owner = m_registry->context<world::World>();
    if (!owner)
    {
        log::warn("Cannot destroy an entity: the registry belongs to no world");
        return;
    }
    owner->defer([id = m_id](world::Registry& registry) {
        if (registry.valid(id))
            registry.destroy(id);
    });
}

void Entity::warnOnce(std::string_view message) const
{
    if (m_registry)
    {
        world::warnOnce(*m_registry, m_id, message);
        return;
    }
    static std::set<std::string, std::less<>> logged; // Of the main thread, as the worlds are
    if (logged.contains(message))
        return;
    logged.emplace(message);
    log::warn("{}", message);
}
}
