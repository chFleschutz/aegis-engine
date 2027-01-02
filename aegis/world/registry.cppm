module;

#include <cassert>

export module aegis.world:registry;

import std;
export import aegis.math;
import :entity;
import :components;
export import :events;
export import :time;

export namespace aegis::world
{
/// @brief Why a hierarchy change (Registry::addChild, insertChild, ...) was refused
enum class HierarchyError
{
    InvalidEntity, ///< An entity is null or destroyed
    NotChild,      ///< The entity is not a child of the given parent
    Cycle,         ///< The new parent is the entity itself or one of its descendants
};

[[nodiscard]] constexpr auto describe(HierarchyError error) -> std::string_view
{
    switch (error)
    {
    case HierarchyError::InvalidEntity: return "an entity is null or destroyed";
    case HierarchyError::NotChild: return "the entity is not a child of the parent";
    case HierarchyError::Cycle: return "the parent is the entity or one of its descendants";
    }
    return "unknown hierarchy error";
}

class Registry;

/// @brief Steps through an entity's children from first to last (Registry::children), yielding each by value
/// @note Its default value is the end.
class ChildIterator
{
public:
    // No C++17 iterator_category: operator* returns a value, not a reference
    using iterator_concept = std::forward_iterator_tag;
    using value_type = Entity;
    using difference_type = std::ptrdiff_t;

    ChildIterator() = default;
    ChildIterator(const Registry& registry, Entity child) :
        m_registry{ &registry },
        m_child{ child }
    {
    }

    [[nodiscard]] auto operator*() const -> Entity { return m_child; }

    /// @brief Steps to the next sibling
    auto operator++() -> ChildIterator&;

    auto operator++(int) -> ChildIterator
    {
        auto copy = *this;
        ++*this;
        return copy;
    }

    [[nodiscard]] auto operator==(const ChildIterator& other) const -> bool { return m_child == other.m_child; }

private:
    const Registry* m_registry{ nullptr };
    Entity m_child;
};

static_assert(std::forward_iterator<ChildIterator>);

/// @brief An entity's children from first to last (Registry::children): a lazy range over their links
class ChildRange : public std::ranges::view_interface<ChildRange>
{
public:
    ChildRange(const Registry& registry, Entity first) :
        m_begin{ registry, first }
    {
    }

    [[nodiscard]] auto begin() const -> ChildIterator { return m_begin; }
    [[nodiscard]] auto end() const -> ChildIterator { return ChildIterator{}; }

private:
    ChildIterator m_begin;
};

class Registry
{
public:
    Registry();
    Registry(const Registry&) = delete;
    Registry(Registry&&) = delete;

    auto operator=(const Registry&) -> Registry& = delete;
    auto operator=(Registry&&) -> Registry& = delete;

    /// @brief Number of live entities
    /// @note The entity storage keeps destroyed ids for reuse, its free list marks where the live ones end
    [[nodiscard]] auto entityCount() const -> std::size_t { return m_registry.storage<entt::entity>()->free_list(); }

    /// @brief Creates an entity with a StableId (random, unique in this registry), a Name and a Transform
    /// @note It is marked static-dirty (markStaticDirty): its global transform is the identity until the TransformSystem's
    ///       next begin or update.
    /// @note world::Entity can be passed by value
    auto create(const std::string& name = std::string{}, const math::Float3& location = math::Float3{ 0.0f },
        const math::Quat& rotation = math::Quat::identity(), const math::Float3& scale = math::Float3{ 1.0f }) -> Entity
    {
        return createWithId(unusedId(), name, location, rotation, scale);
    }

    /// @brief A random StableId value that no entity of the registry has: for an entity created with createWithId,
    ///        whose ID the caller picks (the holder of a scene instance)
    /// @note It is not reserved; random 64-bit IDs make a clash before its use unlikely, and createWithId refuses one.
    [[nodiscard]] auto unusedId() -> std::uint64_t;

    /// @brief Like create, with a given StableId (a loader restoring a saved entity)
    /// @return The new entity, or a null Entity (and nothing created) if the id is zero or already in use
    auto createWithId(std::uint64_t id, const std::string& name = std::string{}, const math::Float3& location = math::Float3{ 0.0f },
        const math::Quat& rotation = math::Quat::identity(), const math::Float3& scale = math::Float3{ 1.0f }) -> Entity;

    /// @brief Destroys the entity and its descendants, the deepest first (their StableIds are gone with them and are
    ///        not reused)
    /// @note It happens at once; Entity::destroy waits for the start of the next update.
    /// @note The listeners added with addDestroyListener run for each entity while it still has all its components.
    ///       What a listener destroys meanwhile is skipped, and what it puts below a dying entity stays alive as a root.
    ///       An entity whose listeners are running is going already: destroying it again does nothing, and destroying
    ///       one above it leaves it, with what is below it, to the first call.
    void destroy(Entity entity);

    /// @brief Destroys the entity alone, as destroy() does, and makes its children root entities
    void destroyKeepingChildren(Entity entity);

    /// @brief Destroys every entity, without calling the destroy listeners (end scripts and the like first)
    /// @note The StableIds are released; ids are random, so a new entity is unlikely to get a cleared one
    void clear();

    /// @brief Calls callback(*this, entity) once for each entity that destroy() or destroyKeepingChildren() destroys,
    ///        before the entity loses anything
    /// @param owner Identifies the listener for removeDestroyListener
    void addDestroyListener(const void* owner, std::function<void(Registry&, Entity)> callback);

    void removeDestroyListener(const void* owner);

    /// @brief The entity with this StableId, or a null Entity
    [[nodiscard]] auto find(StableId id) const -> Entity;

    /// @brief The entity 'ref' names, or a null Entity for none or for an ID no entity has
    [[nodiscard]] auto find(EntityRef ref) const -> Entity { return find(ref.id); }

    /// @brief The first entity that has all components of type T... (a null Entity if none does)
    /// @note This is how the scene's singletons are found: there is no side table that could dangle
    template<typename... T>
    [[nodiscard]] auto first() const -> Entity
    {
        const auto view = std::as_const(m_registry).template view<const T...>();
        const auto it = view.begin();
        return it == view.end() ? Entity{} : Entity{ *it };
    }

    /// @brief Checks that the entity is alive: not null, not destroyed (also when its id was recycled)
    [[nodiscard]] auto valid(Entity entity) const -> bool { return entity && m_registry.valid(entity.id()); }

    /// @brief Checks if the entity has all components of type T...
    template<typename... T>
    auto has(Entity entity) const -> bool
    {
        return m_registry.all_of<T...>(entity.id());
    }

    /// @brief Acces to the component of type T
    template<typename T>
    auto get(Entity entity) -> T&
    {
        assert(has<T>(entity) && "Cannot get Component: Entity does not have the component");
        return m_registry.get<T>(entity.id());
    }

    template<typename T>
    auto get(Entity entity) const -> const T&
    {
        assert(has<T>(entity) && "Cannot get Component: Entity does not have the component");
        return m_registry.get<T>(entity.id());
    }

    /// @brief Adds a component of type T to the entity
    /// @return A refrence to the new component
    template<typename T, typename... Args>
    auto add(Entity entity, Args&&... args) -> T&
    {
        assert(!has<T>(entity) && "Cannot add Component: Entity already has the component");
        return m_registry.emplace<T>(entity.id(), std::forward<Args>(args)...);
    }

    /// @brief Overload to add tag components (empty structs) to the entity
    template<TagComponent T>
    void add(Entity entity)
    {
        assert(!has<T>(entity) && "Cannot add Component: Entity already has the component");
        m_registry.emplace<T>(entity.id());
    }

    template<typename T>
    auto getOrAdd(Entity entity) -> T&
    {
        return m_registry.get_or_emplace<T>(entity.id());
    }

    /// @brief Removes a component of type T from the entity
    /// @note Entity MUST have the component, and it cannot be one of the entity's own (EntityComponent)
    template<typename T>
        requires(!EntityComponent<T>)
    void remove(Entity entity)
    {
        assert(has<T>(entity) && "Cannot remove Component: Entity does not have the component");
        m_registry.remove<T>(entity.id());
    }

    template<typename... Components, typename... Exclude>
    auto view(entt::exclude_t<Exclude...> exclusion = entt::exclude_t{})
    {
        return m_registry.view<Components...>(exclusion);
    }

    /// @brief The entities that have all of Components..., which it reads as const
    template<typename... Components>
    auto view() const
    {
        return std::as_const(m_registry).template view<const Components...>();
    }

    /// @brief Makes the entity the last child of parent, detaching it from its previous parent
    /// @return An error (and changes nothing) if either entity is null or destroyed, or parent is the entity
    ///         itself or one of its descendants
    auto setParent(Entity entity, Entity parent) -> std::expected<void, HierarchyError> { return addChild(parent, entity); }

    /// @brief Detaches the entity from its parent (nothing happens if it has none)
    auto removeParent(Entity entity) -> std::expected<void, HierarchyError>;

    /// @brief Checks if the entity is root or one of root's descendants
    [[nodiscard]] auto isInSubtree(Entity entity, Entity root) const -> bool;

    /// @brief The entity's parent, or a null Entity for a root
    /// @note The entity must be alive, as for get()
    [[nodiscard]] auto parent(Entity entity) const -> Entity;

    /// @brief The entity's children from first to last, read lazily through their links
    /// @note The entity must be alive. A loop that reparents or destroys the child it is on copies the range first
    ///       (std::ranges::to<std::vector>(registry.children(entity))).
    [[nodiscard]] auto children(Entity entity) const -> ChildRange;

    /// @brief 'root' and every entity below it, depth first: each parent before its children, siblings first to last
    /// @note 'root' must be alive. A walk that skips branches loops over children() instead.
    [[nodiscard]] auto subtree(Entity root) const -> std::vector<Entity>;

    /// @brief Makes child the last child of the entity, detaching it from its previous parent
    /// @note A child of the entity already keeps its place
    /// @return An error (and changes nothing) if either entity is null or destroyed, or the entity is child
    ///         itself or one of its descendants
    auto addChild(Entity entity, Entity child) -> std::expected<void, HierarchyError>;

    /// @brief Makes child the child of the entity at index, detaching it from its previous parent
    /// @param index The child's position among the entity's children afterwards; past the end it becomes the last
    /// @note A child of the entity is moved to the index (counted without it)
    /// @return An error (and changes nothing) if either entity is null or destroyed, or the entity is child
    ///         itself or one of its descendants
    auto insertChild(Entity entity, Entity child, std::size_t index) -> std::expected<void, HierarchyError>;

    /// @return An error (and changes nothing) if either entity is null or destroyed, or child is not a child of the entity
    auto removeChild(Entity entity, Entity child) -> std::expected<void, HierarchyError>;

    /// @brief Detaches every child of the entity
    auto removeChildren(Entity entity) -> std::expected<void, HierarchyError>;

    /// @brief Counts the changes to the static entities that consumers cannot follow entity by entity: it grows with
    ///        every invalidateStatic(). Consumers that cache the static set (the instance bridge) read all of it again
    ///        when the version differs from the one they read; single entities they follow through RenderDirtyTag, and a
    ///        written MeshRenderer by comparing it.
    [[nodiscard]] auto staticVersion() const noexcept -> std::uint64_t { return m_staticVersion; }

    /// @brief Everything static may have changed (the registry was cleared, the world began, a shared mesh or
    ///        material was reloaded): consumers read the whole static set again.
    auto invalidateStatic() noexcept -> void { ++m_staticVersion; }

    /// @brief Makes the TransformSystem's next update recompute the global transforms of the entity and its descendants
    ///        and tag the static ones with RenderDirtyTag, though no Transform changed (a new MeshRenderer)
    /// @note Writing a Transform needs no call, as the TransformSystem sees it, nor does changing the parent with the
    ///       methods above, which mark the entity.
    auto markStaticDirty(Entity entity) -> void;

    /// @brief Changes whenever what a hierarchy view shows may have changed: an entity created or destroyed, a parent
    ///        or the order of children changed (the hierarchy methods above), a Name, Parent, Siblings or Children
    ///        replaced or patched through entt, and invalidateHierarchy(). A Transform write leaves it. Consumers that
    ///        cache rows of the hierarchy (the editor's Scene panel) rebuild them when it differs from the one they built.
    /// @note Its values are unique across registries, so a cache of one registry also notices another in its place.
    [[nodiscard]] auto hierarchyVersion() const noexcept -> std::uint64_t { return m_hierarchyVersion; }

    /// @brief What a hierarchy view shows changed by a write entt doesn't see (a Name written through get<Name>()).
    auto invalidateHierarchy() noexcept -> void;

    /// @brief The time of the world that owns the registry (World::time): systems and scripts read it here
    /// @note A registry without a world keeps the default: no frame, no steps.
    [[nodiscard]] auto time() const noexcept -> const Time& { return m_time; }

    /// @brief The event queues of the world that owns the registry: emit an event during a frame, read it in the next
    ///        (a fixed step with Events::readStep)
    /// @note World::update swaps them and World::reset clears them; a registry without a world never swaps.
    [[nodiscard]] auto events() noexcept -> Events& { return m_events; }
    [[nodiscard]] auto events() const noexcept -> const Events& { return m_events; }

    /// @brief Makes 'value' reachable through context<T>() by whoever holds the registry: a world's services that
    ///        scripts and free functions find through the registry alone. World::addSystem calls it for every system,
    ///        so audio::playAt finds the world's AudioSystem. One per type; a second call replaces the first.
    /// @note The registry stores a pointer: 'value' must outlive it, or be removed with eraseContext<T>() first.
    ///       clear() keeps it.
    template<typename T>
    void setContext(T& value)
    {
        m_registry.ctx().insert_or_assign<T*>(&value);
    }

    /// @brief The value setContext<T> gave, or null
    template<typename T>
    [[nodiscard]] auto context() const -> T*
    {
        const auto* found = m_registry.ctx().find<T*>();
        return found ? *found : nullptr;
    }

    /// @brief Removes the value setContext<T> gave, if any
    template<typename T>
    void eraseContext()
    {
        m_registry.ctx().erase<T*>();
    }

    template<typename Component>
    auto onConstruct()
    {
        return m_registry.on_construct<Component>();
    }

    template<typename Component>
    auto onDestroy()
    {
        return m_registry.on_destroy<Component>();
    }

private:
    friend class World; // Writes the time, swaps and clears the events
    friend void warnOnce(Registry& registry, Entity entity, std::string_view message);

    /// @brief Checks if the entity's destroy listeners are running
    [[nodiscard]] auto isDying(Entity entity) const -> bool;

    /// @brief Unlinks the (valid) child from its parent's children, if it has a parent
    void detach(Entity child);

    struct DestroyListener
    {
        const void* owner;
        std::function<void(Registry&, Entity)> callback;
    };

    /// @brief The listener of the entt signals that change the hierarchy
    void onHierarchySignal(entt::registry& registry, entt::entity entity);

    static auto makeIdGenerator() -> std::mt19937_64;

    entt::registry m_registry;
    std::unordered_map<std::uint64_t, entt::entity> m_ids;
    std::mt19937_64 m_idGenerator{ makeIdGenerator() };
    std::vector<DestroyListener> m_destroyListeners;
    std::vector<Entity> m_dying; // Whose destroy listeners are running: several when a listener destroys another entity
    std::uint64_t m_staticVersion{ 0 };
    std::uint64_t m_hierarchyVersion{ 0 };
    Time m_time;
    Events m_events;
    std::map<entt::entity, std::set<std::string, std::less<>>> m_warnings; // What warnOnce logged, by the entity's ID
};

/// @brief Logs 'message' as a warning about 'entity', once per entity and message until the world is reset
///        (Registry::clear): for a call that scripts make every frame. "Cannot jump: it has no body" of a live entity
///        reads "Cannot jump: it has no body (entity 'Crate')", with the entity as the log subject; of a dead one it
///        ends in "(an entity that is gone)".
/// @param entity What the message is about; a null one means the world itself: once per world, naming no entity
/// @param message The same text each time: a value in it that changes from call to call logs a line per value
void warnOnce(Registry& registry, Entity entity, std::string_view message);
}