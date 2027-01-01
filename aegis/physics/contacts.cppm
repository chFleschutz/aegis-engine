export module aegis.physics:contacts;

import std;
import aegis.math;
import aegis.world;

export namespace aegis::physics
{
/// @brief The bodies of two entities started touching in a fixed step (a character's, too): an event (world::Events)
///        that the PhysicsSystem emits after the step, so scripts and systems read it in the next update. For those
///        that look at every pair: one entity's contacts are contactsBegan's.
/// @note 'a' is the entity with the lower ID, so a pair always reads the same. A pair that stays in contact sends one
///       begin, also while its bodies sleep, until a ContactEnd.
struct ContactBegin
{
    world::Entity a;
    world::Entity b;
    /// @brief Where they touch, in world space
    math::Float3 point;
    /// @brief Unit length, pointing from a toward b
    math::Float3 normal;
};

/// @brief The bodies of two entities that sent a ContactBegin stopped touching in a fixed step, or one of them lost its
///        body (its entity was destroyed, or its Collider changed or was removed): read it in the next update. One
///        entity's are contactsEnded's.
/// @note An entity may be gone by then: check world::Registry::valid before using it.
struct ContactEnd
{
    world::Entity a;
    world::Entity b;
};

/// @brief A contact as one of its two entities sees it
struct Contact
{
    /// @brief The entity it touches; false as an Entity is when it is gone by the time the contact is read
    Entity other;
    /// @brief Where they touch, in world space
    math::Float3 point;
    /// @brief Unit length, pointing from 'other' toward the entity
    math::Float3 normal;
};

/// @brief The contacts of the entity's body (a character's, too) that began, each given once: in onUpdate those since the
///        last update, in onFixedUpdate those since the last fixed step (Events::readCurrent of ContactBegin)
/// @return In the order of the events; empty for an entity that is null or gone
[[nodiscard]] auto contactsBegan(Entity entity) -> std::vector<Contact>;

/// @brief The entities the entity's body stopped touching, read as contactsBegan reads the contacts that began
///        (ContactEnd); one may be gone
/// @return In the order of the events; empty for an entity that is null or gone
[[nodiscard]] auto contactsEnded(Entity entity) -> std::vector<Entity>;
}
