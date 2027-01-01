export module aegis.physics:queries;

import std;
import aegis.math;
import aegis.world;
import :layers;

export namespace aegis::physics
{
/// @brief The furthest a sweep moves, in meters: one asked to go further stops there. A ray's default distance too.
constexpr float MAX_SWEEP_DISTANCE{ 10'000.0f };

/// @brief What a ray cast or sweep meets, and how far it goes: `{ .maxDistance = 20.0f, .ignore = self }`
struct CastOptions
{
    /// @brief In meters, from the origin
    float maxDistance{ MAX_SWEEP_DISTANCE };
    /// @brief An entity whose body it passes through (the caller's own); null ignores none
    world::Entity ignore;
    /// @brief The collision layers whose bodies it can hit, by name or as a mask; it passes through the others
    LayerFilter layers;
};

/// @brief Which bodies an overlap test counts: `{ .ignore = self, .layers = { "Enemy" } }`
struct OverlapOptions
{
    /// @brief An entity left out of the result (the caller's own); null leaves out none
    world::Entity ignore;
    /// @brief The collision layers whose bodies count, by name or as a mask; the others are left out
    LayerFilter layers;
};

/// @brief An upright capsule, standing along the up axis (math::world::up), sized as a CharacterController is
struct Capsule
{
    float radius{ 0.3f };
    /// @brief The whole height in meters, feet to top: more than twice the radius, or a query with it finds nothing
    float height{ 1.8f };
};

/// @brief Where a ray cast hit a body
struct RayHit
{
    /// @brief The body's entity (a character's for its inner body)
    Entity entity;
    /// @brief Where the ray hit, in world space
    math::Float3 point;
    /// @brief The surface's normal at the point, unit length and pointing out of the body
    math::Float3 normal;
    /// @brief From the origin to the point, in meters
    float distance;
};

/// @brief The first body the ray from 'origin' along 'direction' hits
/// @param registry A playing world's registry: its context holds the PhysicsSystem
/// @param direction Need not be unit length; a zero direction hits nothing
/// @return None without a hit, before the world begins, or without a PhysicsSystem in the registry's context
/// @note A ray that starts inside a body hits it at distance 0.
[[nodiscard]] auto raycast(world::Registry& registry, const math::Float3& origin, const math::Float3& direction, const CastOptions& options = {})
    -> std::optional<RayHit>;

/// @brief Every body the ray from 'origin' along 'direction' passes through, nearest first, each once at its nearest hit
/// @param direction Need not be unit length; a zero direction hits nothing
/// @return Empty without a hit, before the world begins, or without a PhysicsSystem in the registry's context
/// @note Bodies at the same distance, like several the ray starts inside (at distance 0), are ordered by entity.
[[nodiscard]] auto raycastAll(world::Registry& registry, const math::Float3& origin, const math::Float3& direction, const CastOptions& options = {})
    -> std::vector<RayHit>;

/// @brief Where a sweep, a shape moved along a direction, first touched a body
struct SweepHit
{
    /// @brief The body's entity (a character's for its inner body)
    Entity entity;
    /// @brief Where the shape touched the body, on the body, in world space
    math::Float3 point;
    /// @brief The contact's normal, unit length and pointing from the body toward the shape
    math::Float3 normal;
    /// @brief How far the shape's center moved before it touched, in meters
    float distance;
};

/// @brief The first body a sphere meets when moved from 'origin' along 'direction', by MAX_SWEEP_DISTANCE at most
/// @param origin The sphere's center at the start
/// @param direction Need not be unit length; a zero direction hits nothing
/// @return None without a hit, before the world begins, or without a PhysicsSystem in the registry's context
/// @note It meets what a ray meets, sensors and characters included. One that starts inside a body hits it at distance 0
///       whichever way it moves; a mesh (MeshShape) has no inside, only its triangles. One that starts just touching a
///       body, like the floor it stands on, may hit it too: start clear of it.
[[nodiscard]] auto sweepSphere(world::Registry& registry, const math::Float3& origin, float radius, const math::Float3& direction, const CastOptions& options = {})
    -> std::optional<SweepHit>;

/// @brief The first body an upright capsule meets when moved from 'center' along 'direction', by MAX_SWEEP_DISTANCE at
///        most
/// @param center The capsule's center at the start; a character's is half its height above its feet
/// @param direction Need not be unit length; a zero direction hits nothing
/// @return None without a hit, before the world begins, or without a PhysicsSystem in the registry's context
/// @note It meets what sweepSphere meets, and starts inside or touching a body the same way.
[[nodiscard]] auto sweepCapsule(world::Registry& registry, const math::Float3& center, const Capsule& capsule, const math::Float3& direction,
    const CastOptions& options = {}) -> std::optional<SweepHit>;

/// @brief The entities whose bodies overlap the sphere, ordered by entity, each once
/// @return None before the world begins, or without a PhysicsSystem in the registry's context
[[nodiscard]] auto overlapSphere(world::Registry& registry, const math::Float3& center, float radius, const OverlapOptions& options = {}) -> std::vector<Entity>;

/// @brief The entities whose bodies overlap the box (half its size along each axis, turned by 'rotation'), ordered by
///        entity, each once
/// @return None before the world begins, or without a PhysicsSystem in the registry's context
[[nodiscard]] auto overlapBox(world::Registry& registry, const math::Float3& center, const math::Float3& halfExtents, const math::Quat& rotation,
    const OverlapOptions& options = {}) -> std::vector<Entity>;

/// @brief The entities whose bodies overlap the upright capsule, ordered by entity, each once
/// @param center The capsule's center; a character's is half its height above its feet
/// @return None before the world begins, or without a PhysicsSystem in the registry's context
[[nodiscard]] auto overlapCapsule(world::Registry& registry, const math::Float3& center, const Capsule& capsule, const OverlapOptions& options = {})
    -> std::vector<Entity>;

// The positional forms, until their callers give the options: each forwards to the one above.
[[nodiscard]] auto raycast(world::Registry& registry, const math::Float3& origin, const math::Float3& direction, float maxDistance, world::Entity ignore = {},
    LayerMask layers = LayerMask::all()) -> std::optional<RayHit>;
[[nodiscard]] auto raycastAll(world::Registry& registry, const math::Float3& origin, const math::Float3& direction, float maxDistance, world::Entity ignore = {},
    LayerMask layers = LayerMask::all()) -> std::vector<RayHit>;
[[nodiscard]] auto sweepSphere(world::Registry& registry, const math::Float3& origin, float radius, const math::Float3& direction, float maxDistance,
    world::Entity ignore = {}, LayerMask layers = LayerMask::all()) -> std::optional<SweepHit>;
[[nodiscard]] auto sweepCapsule(world::Registry& registry, const math::Float3& center, float radius, float halfHeight, const math::Float3& direction,
    float maxDistance, world::Entity ignore = {}, LayerMask layers = LayerMask::all()) -> std::optional<SweepHit>;
[[nodiscard]] auto overlapSphere(world::Registry& registry, const math::Float3& center, float radius, world::Entity ignore, LayerMask layers = LayerMask::all())
    -> std::vector<Entity>;
[[nodiscard]] auto overlapBox(world::Registry& registry, const math::Float3& center, const math::Float3& halfExtents, const math::Quat& rotation,
    world::Entity ignore, LayerMask layers = LayerMask::all()) -> std::vector<Entity>;
[[nodiscard]] auto overlapCapsule(world::Registry& registry, const math::Float3& center, float radius, float halfHeight, world::Entity ignore = {},
    LayerMask layers = LayerMask::all()) -> std::vector<Entity>;

/// @brief How the ground holds a character
enum class GroundState
{
    /// @brief It touches nothing
    InAir,
    /// @brief It stands on ground no steeper than CharacterController::maxSlope, or between steeper slopes that hold it
    OnGround,
    /// @brief What is under it is steeper than that: it slides down
    OnSteepGround,
    /// @brief It touches something that doesn't hold it, like a ledge's edge or a wall beside it in the air
    Unsupported,
};

/// @brief What a character stands on
struct CharacterGround
{
    GroundState state{ GroundState::InAir };
    /// @brief The surface's normal, unit length and pointing away from the ground; zero in the air
    /// @note The average where it stands on more than one surface. On the edge of a step it climbs, the edge's, which can
    ///       be steeper than maxSlope while the state is OnGround.
    math::Float3 normal{ 0.0f };
    /// @brief The ground's velocity under the character in m/s, like that of a kinematic platform; zero in the air
    /// @note On the ground, physics::linearVelocity includes it and CharacterController::desiredVelocity comes on top of
    ///       it: a script that walks on by its last velocity subtracts it first, or a platform speeds it up every step.
    math::Float3 velocity{ 0.0f };
    /// @brief The entity of the body (or other character) it stands on, or touches while Unsupported; null in the air
    Entity entity;
};

/// @brief What the character stands on, as of the last fixed step
/// @return None without a character of that entity, before the world begins, or without a PhysicsSystem in the
///         registry's context
/// @note CharacterController::grounded is whether its state is OnGround. One made since the last step is in the air until
///       its first, unless a save game restored it: its ground is known at once, as it is after a teleport or a
///       resize (resizeCharacter).
[[nodiscard]] auto characterGround(Entity entity) -> std::optional<CharacterGround>;

/// @brief Where a character touched a body
struct CharacterContact
{
    /// @brief The body's entity
    Entity entity;
    /// @brief Where they touched, in world space
    math::Float3 point;
    /// @brief The contact's normal, unit length and pointing from the body toward the character
    math::Float3 normal;
};

/// @brief The solid bodies the character touched in the last fixed step, its ground included, in Jolt's order
/// @return Valid until the world's next fixed step, or until the character is teleported or goes; empty without a
///         character of that entity
/// @note One body can give several contacts, with different normals. Sensors and other characters are left out. Empty
///       until its first step, after a restored save game or a teleport too.
[[nodiscard]] auto characterContacts(Entity entity) -> std::span<const CharacterContact>;
}
