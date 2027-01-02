module;

#include <cassert>

export module aegis.world:game_entity;

import std;
import :components;
import :entity;
import :registry;

export namespace aegis
{
/// @brief An entity as a game uses it: a world::Entity (its bare ID) that knows the registry of its world, so what it is,
///        has and does is asked of it alone. Passed by value.
///
/// It reads as true while the entity is alive. One that is gone, or a null one (of no entity; Registry::find gives the
/// ID of one), has nothing and does nothing: only get, add and getOrAdd, which return a reference, assert on it. Its
/// calls are const, as a pointer's are: a const Entity still changes the entity.
/// @note It is no component field and isn't saved: a field that names an entity is an EntityRef. Nor does one outlive its
///       World, or a reset of it, any better than a world::Entity does.
class Entity
{
public:
    /// @brief A null entity of no world
    Entity() = default;
    /// @param entity May be null or dead: the result still knows its world
    explicit Entity(world::Registry& registry, world::Entity entity) :
        m_registry{ &registry },
        m_id{ entity }
    {
    }

    /// @brief Whether it names an entity that is alive
    [[nodiscard]] explicit operator bool() const { return m_registry && m_registry->valid(m_id); }

    /// @brief Whether both name the same entity of the same world; every null one equals every other
    [[nodiscard]] auto operator==(const Entity& other) const -> bool { return m_id == other.m_id && (!m_id || m_registry == other.m_registry); }
    /// @brief Whether it has the ID 'other', which says nothing of a world
    [[nodiscard]] auto operator==(world::Entity other) const -> bool { return m_id == other; }

    /// @brief The registry of its world, for engine code and the calls that take one
    /// @note A null Entity may have none, which asserts; every live one has it.
    [[nodiscard]] auto registry() const -> world::Registry&
    {
        assert(m_registry && "Cannot get the registry: a null Entity of no world");
        return *m_registry;
    }
    /// @brief Its bare ID, which it also converts to by itself
    [[nodiscard]] auto id() const -> world::Entity { return m_id; }
    [[nodiscard]] operator world::Entity() const { return m_id; }

    /// @brief Whether it is alive and has all components of type T...
    template<typename... T>
    [[nodiscard]] auto has() const -> bool
    {
        return *this && m_registry->template has<T...>(m_id);
    }

    /// @brief Its component of type T, which it must have
    template<typename T>
        requires(!TagComponent<T>)
    [[nodiscard]] auto get() const -> T&
    {
        assert(has<T>() && "Cannot get Component: Entity is gone or does not have the component");
        return m_registry->template get<T>(m_id);
    }

    /// @brief Its component of type T, or null without one
    /// @note For the running hook, not for a member: the entity may be gone in the next update.
    template<typename T>
        requires(!TagComponent<T>)
    [[nodiscard]] auto tryGet() const -> T*
    {
        return has<T>() ? &m_registry->template get<T>(m_id) : nullptr;
    }

    /// @brief Adds a component of type T, which it must not have yet, made from 'args'
    template<typename T, typename... Args>
        requires(!TagComponent<T>)
    auto add(Args&&... args) const -> T&
    {
        assert(*this && "Cannot add Component: Entity is null or gone");
        return m_registry->template add<T>(m_id, std::forward<Args>(args)...);
    }

    /// @brief Adds the tag T (a component without data), which it must not have yet
    template<TagComponent T>
    void add() const
    {
        assert(*this && "Cannot add Component: Entity is null or gone");
        m_registry->template add<T>(m_id);
    }

    /// @brief Its component of type T, added with its defaults if it has none
    template<typename T>
        requires(!TagComponent<T>)
    auto getOrAdd() const -> T&
    {
        assert(*this && "Cannot add Component: Entity is null or gone");
        return m_registry->template getOrAdd<T>(m_id);
    }

    /// @brief Removes its component or tag of type T, if it has one; not one of the entity's own (EntityComponent)
    template<typename T>
        requires(!EntityComponent<T>)
    void remove() const
    {
        if (has<T>())
            m_registry->template remove<T>(m_id);
    }

    /// @brief The first script attached to it that is a T or derives from it, or null; its onCreate may still be to come
    /// @note For the running hook, not for a member: the entity may be gone in the next update.
    template<typename T>
    [[nodiscard]] auto script() const -> T*
    {
        // scripting::findScript: this module doesn't know aegis.scripting, argument-dependent lookup finds it through T's
        // base Script
        return findScript(*this, std::type_identity<T>{});
    }

    /// @brief Attaches a new script of type T, the one registered for it, after those it has, and gives it for its fields to
    ///        be set: `if (auto* mover = entity().addScript<Oscillator>()) mover->period = 2.0f;`. Its onCreate comes when
    ///        the scripts run next, which is later in the same round of hooks for the entity whose script is running and at
    ///        the latest in the next one (the next fixed step or onUpdate) for another. What is set before the hook returns
    ///        is there by then.
    /// @return The script, or null after a warning (warnOnce), with nothing changed: T is not registered, or needs a
    ///         component that isn't, the world has no reflect::TypeRegistry in its registry's context (the engine's worlds
    ///         have it), or the entity is null, gone or being destroyed (its onDestroy is running)
    /// @note It adds a second T beside one the entity has: ask script<T>() first where one is wanted, as in an onCreate,
    ///       which runs again after a save game, with the script it added, is loaded. A component that T needs and the
    ///       entity lacks is not added: the script waits for it.
    /// @note As with script(), the pointer is for the running hook, not for a member.
    template<typename T>
    auto addScript() const -> T*
    {
        return attachScriptOf(*this, std::type_identity<T>{}); // scripting::attachScriptOf, found as findScript is
    }

    /// @brief Its name; empty for one that is null or gone
    /// @note The reference lasts until the entity is renamed or gone.
    [[nodiscard]] auto name() const -> const std::string&;

    /// @brief Where it is in the world, composed from its Transform and its ancestors', so it is right in the frame
    ///        something moved or was spawned (its GlobalTransform follows at the frame's end)
    /// @return The origin after a warning (warnOnce) for one that is null or gone
    [[nodiscard]] auto worldLocation() const -> math::Float3;

    /// @brief Its parent; a null Entity for a root, and for one that is null or gone
    [[nodiscard]] auto parent() const -> Entity;

    /// @brief Its children from first to last, as they are now: a loop over them may destroy or move them
    [[nodiscard]] auto children() const -> std::vector<Entity>;

    /// @brief Itself and every entity below it, depth first, each parent before its children, as they are now: a loop over
    ///        them may destroy or move them. Empty for one that is null or gone.
    [[nodiscard]] auto subtree() const -> std::vector<Entity>;

    /// @brief Itself or the first entity below it, depth first, that has a T; else a null Entity
    template<typename T>
    [[nodiscard]] auto firstWith() const -> Entity
    {
        for (const auto entity : subtree())
        {
            if (entity.has<T>())
                return entity;
        }
        return of({});
    }

    /// @brief Makes it the last child of 'parent', an entity of the same world, or a root for a null one. Its Transform
    ///        stays, and is relative to the new parent from then on.
    /// @return Whether it is now; false after a warning (warnOnce), with nothing changed, if either is gone, this one is
    ///         null, or 'parent' is this entity or below it
    auto setParent(Entity parent) const -> bool;

    /// @brief Hides it and everything below it from the next frame on, or shows it again (Hidden, which says what goes on
    ///        meanwhile). Does nothing if it is so already, and warns (warnOnce) for one that is null or gone.
    /// @note What is below another hidden entity stays hidden with that one.
    void setHidden(bool hidden) const;

    /// @brief Whether it is hidden itself (setHidden): false for one that only is below a hidden entity, which isn't drawn
    ///        either, and for one that is null or gone
    [[nodiscard]] auto hidden() const -> bool;

    /// @brief Destroys it and what is below it at the start of the next update (their scripts get onDestroy then); one that
    ///        is null, or gone by then, is skipped. Registry::destroy does it at once.
    /// @note Does nothing, with a warning, in a registry without a World.
    void destroy() const;

    /// @brief Logs 'message' as a warning that names the entity, once per entity and message until the world is reset
    ///        (world::warnOnce)
    /// @note A null Entity stands for its world; one of no world has none to remember the message in, so it is logged once
    ///       per run.
    void warnOnce(std::string_view message) const;

private:
    /// @brief The entity 'id' of the same world
    [[nodiscard]] auto of(world::Entity id) const -> Entity
    {
        auto entity = *this;
        entity.m_id = id;
        return entity;
    }

    world::Registry* m_registry{ nullptr }; // Null only with a null m_id
    world::Entity m_id;
};
}

export template<>
struct std::hash<aegis::Entity>
{
    // The ID alone: equal entities have equal ones, and those of two worlds in one container are rare
    [[nodiscard]] auto operator()(const aegis::Entity& entity) const noexcept -> std::size_t
    {
        return std::hash<std::uint32_t>{}(static_cast<std::uint32_t>(entity.id().id()));
    }
};
