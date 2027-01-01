module;

#include <cassert>

module aegis.world;

import std;
import aegis.core;

namespace aegis::world
{
namespace
{
// The last hierarchy version handed out to any registry: each change takes the next, so no two registries share one
std::atomic<std::uint64_t> g_lastHierarchyVersion{ 0 };

// A Camera's entity carries its CameraMatrices for as long as it has the Camera
auto addCameraMatrices(entt::registry& registry, entt::entity entity) -> void
{
    std::ignore = registry.get_or_emplace<CameraMatrices>(entity);
}

auto removeCameraMatrices(entt::registry& registry, entt::entity entity) -> void
{
    registry.remove<CameraMatrices>(entity);
}
}

auto ChildIterator::operator++() -> ChildIterator&
{
    m_child = m_registry->get<Siblings>(m_child).next;
    return *this;
}

Registry::Registry()
{
    // Creating or destroying an entity adds or removes its StableId; its own components can't be removed (EntityComponent)
    m_registry.on_construct<StableId>().connect<&Registry::onHierarchySignal>(*this);
    m_registry.on_destroy<StableId>().connect<&Registry::onHierarchySignal>(*this);
    m_registry.on_update<Name>().connect<&Registry::onHierarchySignal>(*this);
    m_registry.on_update<Parent>().connect<&Registry::onHierarchySignal>(*this);
    m_registry.on_update<Siblings>().connect<&Registry::onHierarchySignal>(*this);
    m_registry.on_update<Children>().connect<&Registry::onHierarchySignal>(*this);
    m_registry.on_construct<Camera>().connect<&addCameraMatrices>();
    m_registry.on_destroy<Camera>().connect<&removeCameraMatrices>();
    invalidateHierarchy();
}

auto Registry::createWithId(std::uint64_t id, const std::string& name, const math::Float3& location, const math::Quat& rotation,
    const math::Float3& scale) -> Entity
{
    if (id == 0 || m_ids.contains(id))
        return Entity{};

    Entity entity{ m_registry.create() };
    m_ids.emplace(id, entity.id());
    add<StableId>(entity, id);
    add<Name>(entity, name.empty() ? "Entity" : name);
    add<Transform>(entity, location, rotation, scale);
    add<GlobalTransform>(entity);
    add<ComputedTransform>(entity);
    add<Parent>(entity);
    add<Siblings>(entity);
    add<Children>(entity);
    markStaticDirty(entity); // Its global transform is the identity until the TransformSystem computes it
    return entity;
}

void Registry::destroy(Entity entity)
{
    if (isDying(entity))
        return;

    // Collected first, so an entity that a listener adds below a dying one is not destroyed with it. An entity that is
    // already dying is left to the call that destroys it, with what is below it.
    std::vector<Entity> entities{ entity };
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        for (const auto child : children(entities[i]))
        {
            if (!isDying(child))
                entities.push_back(child);
        }
    }
    for (const auto next : entities | std::views::reverse)
    {
        if (valid(next)) // Else a listener destroyed it
            destroyKeepingChildren(next);
    }
}

void Registry::destroyKeepingChildren(Entity entity)
{
    if (isDying(entity))
        return;

    m_dying.push_back(entity);
    for (const auto& listener : m_destroyListeners)
        listener.callback(*this, entity);
    m_dying.pop_back();

    detach(entity);
    std::ignore = removeChildren(entity); // The entity is valid

    m_ids.erase(get<StableId>(entity).value);
    m_registry.destroy(entity.id());
}

void Registry::clear()
{
    m_registry.clear();
    m_ids.clear();
    m_warnings.clear();
    invalidateStatic();
    invalidateHierarchy();
}

void Registry::addDestroyListener(const void* owner, std::function<void(Registry&, Entity)> callback)
{
    m_destroyListeners.push_back({ owner, std::move(callback) });
}

void Registry::removeDestroyListener(const void* owner)
{
    std::erase_if(m_destroyListeners, [owner](const DestroyListener& listener) { return listener.owner == owner; });
}

auto Registry::find(StableId id) const -> Entity
{
    auto it = m_ids.find(id.value);
    return it == m_ids.end() ? Entity{} : Entity{ it->second };
}

auto Registry::removeParent(Entity entity) -> std::expected<void, HierarchyError>
{
    if (!valid(entity))
        return std::unexpected{ HierarchyError::InvalidEntity };

    detach(entity);
    return {};
}

auto Registry::isInSubtree(Entity entity, Entity root) const -> bool
{
    for (Entity current = entity; current; current = parent(current))
    {
        if (current == root)
            return true;
    }
    return false;
}

auto Registry::parent(Entity entity) const -> Entity
{
    assert(valid(entity) && "Cannot read the parent: the entity is null or destroyed");
    return get<Parent>(entity).entity;
}

auto Registry::children(Entity entity) const -> ChildRange
{
    assert(valid(entity) && "Cannot read the children: the entity is null or destroyed");
    return ChildRange{ *this, get<Children>(entity).first };
}

auto Registry::subtree(Entity root) const -> std::vector<Entity>
{
    assert(valid(root) && "Cannot read the subtree: the entity is null or destroyed");
    std::vector<Entity> entities;
    std::vector<Entity> stack{ root };
    while (!stack.empty())
    {
        const auto entity = stack.back();
        stack.pop_back();
        entities.push_back(entity);
        // Push the children last to first, so the first is visited next
        const auto pushed = stack.size();
        for (const auto child : children(entity))
            stack.push_back(child);
        std::ranges::reverse(stack.begin() + static_cast<std::ptrdiff_t>(pushed), stack.end());
    }
    return entities;
}

auto Registry::addChild(Entity entity, Entity child) -> std::expected<void, HierarchyError>
{
    if (valid(entity) && valid(child) && get<Parent>(child).entity == entity)
        return {};

    return insertChild(entity, child, std::numeric_limits<std::size_t>::max());
}

auto Registry::insertChild(Entity entity, Entity child, std::size_t index) -> std::expected<void, HierarchyError>
{
    if (!valid(entity) || !valid(child))
        return std::unexpected{ HierarchyError::InvalidEntity };

    if (isInSubtree(entity, child)) // Would create a cycle
        return std::unexpected{ HierarchyError::Cycle };

    detach(child);

    auto& children = get<Children>(entity);
    Entity next{}; // The child that ends up behind the new one
    if (index < children.count)
    {
        next = children.first;
        for (std::size_t i = 0; i < index; ++i)
            next = get<Siblings>(next).next;
    }
    const Entity prev = next ? get<Siblings>(next).prev : children.last;

    get<Parent>(child).entity = entity;
    get<Siblings>(child) = Siblings{ .next = next, .prev = prev };
    if (prev)
        get<Siblings>(prev).next = child;
    else
        children.first = child;
    if (next)
        get<Siblings>(next).prev = child;
    else
        children.last = child;
    children.count++;
    markStaticDirty(child);
    invalidateHierarchy(); // Written in place: entt sends no signal
    return {};
}

auto Registry::removeChild(Entity entity, Entity child) -> std::expected<void, HierarchyError>
{
    if (!valid(entity) || !valid(child))
        return std::unexpected{ HierarchyError::InvalidEntity };
    if (get<Parent>(child).entity != entity)
        return std::unexpected{ HierarchyError::NotChild };

    detach(child);
    return {};
}

auto Registry::removeChildren(Entity entity) -> std::expected<void, HierarchyError>
{
    if (!valid(entity))
        return std::unexpected{ HierarchyError::InvalidEntity };

    // This needs to be done in two steps to avoid invalidating the iterator
    auto& children = get<Children>(entity);
    std::vector<Entity> childrenToRemove;
    childrenToRemove.reserve(children.count);

    Entity current = children.first;
    while (current)
    {
        childrenToRemove.emplace_back(current);
        current = get<Siblings>(current).next;
    }

    children = Children{};
    for (auto& child : childrenToRemove)
    {
        get<Parent>(child) = Parent{};
        get<Siblings>(child) = Siblings{};
        markStaticDirty(child);
    }
    if (!childrenToRemove.empty())
        invalidateHierarchy();
    return {};
}

auto Registry::invalidateHierarchy() noexcept -> void
{
    m_hierarchyVersion = g_lastHierarchyVersion.fetch_add(1, std::memory_order_relaxed) + 1;
}

void Registry::onHierarchySignal(entt::registry&, entt::entity)
{
    invalidateHierarchy();
}

auto Registry::markStaticDirty(Entity entity) -> void
{
    if (!valid(entity))
        return;

    m_registry.get_or_emplace<StaticDirtyTag>(entity.id());
}

auto Registry::isDying(Entity entity) const -> bool
{
    return std::ranges::contains(m_dying, entity);
}

void Registry::detach(Entity child)
{
    const Entity parent = get<Parent>(child).entity;
    if (!parent)
        return;

    auto& children = get<Children>(parent);
    children.count--;

    auto& siblings = get<Siblings>(child);
    const Entity prevSibling = siblings.prev;
    const Entity nextSibling = siblings.next;

    // Update siblings and first/last child
    if (prevSibling)
        get<Siblings>(prevSibling).next = nextSibling;
    else // First Child
        children.first = nextSibling;

    if (nextSibling)
        get<Siblings>(nextSibling).prev = prevSibling;
    else // Last Child
        children.last = prevSibling;

    get<Parent>(child) = Parent{};
    get<Siblings>(child) = Siblings{};
    markStaticDirty(child);
    invalidateHierarchy();
}

auto Registry::makeIdGenerator() -> std::mt19937_64
{
    std::random_device device;
    std::seed_seq seed{ device(), device(), device(), device() };
    return std::mt19937_64{ seed };
}

auto Registry::unusedId() -> std::uint64_t
{
    std::uint64_t id = 0;
    while (id == 0 || m_ids.contains(id))
        id = m_idGenerator();
    return id;
}

void warnOnce(Registry& registry, Entity entity, std::string_view message)
{
    auto& logged = registry.m_warnings[entity.id()];
    if (logged.contains(message))
        return;
    logged.emplace(message);

    if (!entity)
    {
        log::warn("{}", message);
        return;
    }
    if (!registry.valid(entity))
    {
        log::warn("{} (an entity that is gone)", message);
        return;
    }
    const log::SubjectScope subject{ log::Subject::entity(registry.get<StableId>(entity).value) };
    log::warn("{} (entity '{}')", message, registry.get<Name>(entity).name);
}
}
