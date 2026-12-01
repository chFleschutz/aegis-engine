export module aegis.physics:forces;

import std;
import aegis.math;
import aegis.world;

// Scripts move dynamic bodies through these: velocities and impulses change the body at once, forces and torques
// accumulate and act in the next fixed step. Each takes a playing world's registry, whose context holds the
// PhysicsSystem, and the entity of a dynamic body. Before the world begins, without a PhysicsSystem, or for an entity
// without a dynamic body (none, or a static or kinematic one, or one whose Collider came this frame and gets its body at
// the next fixed step) the setters do nothing and return false, and the getters return none. A change wakes a sleeping
// body. All vectors are in world space.
export namespace aegis::physics
{
/// @brief The body's velocity in m/s
[[nodiscard]] auto linearVelocity(const world::Registry& registry, world::Entity entity) -> std::optional<math::Float3>;
/// @brief The body's spin: its axis times its rate in radians per second
[[nodiscard]] auto angularVelocity(const world::Registry& registry, world::Entity entity) -> std::optional<math::Float3>;

/// @brief Sets the body's velocity in m/s, replacing the one it had
auto setLinearVelocity(world::Registry& registry, world::Entity entity, const math::Float3& velocity) -> bool;
/// @brief Sets the body's spin (its axis times its rate in radians per second), replacing the one it had
auto setAngularVelocity(world::Registry& registry, world::Entity entity, const math::Float3& velocity) -> bool;

/// @brief Adds a force in newtons at the body's center of mass. Forces added before a fixed step add up and act for
///        that step only: a thruster adds its force every step.
auto addForce(world::Registry& registry, world::Entity entity, const math::Float3& force) -> bool;
/// @brief Adds a torque in newton meters (its axis times its strength), which adds up with others and acts for the next
///        fixed step only, like addForce
auto addTorque(world::Registry& registry, world::Entity entity, const math::Float3& torque) -> bool;

/// @brief Adds an impulse in newton seconds at the body's center of mass: its velocity changes at once by impulse / mass
auto addImpulse(world::Registry& registry, world::Entity entity, const math::Float3& impulse) -> bool;
/// @brief Adds an impulse in newton seconds at a point in world space: off the center of mass it spins the body too
auto addImpulseAt(world::Registry& registry, world::Entity entity, const math::Float3& impulse, const math::Float3& point) -> bool;
}
