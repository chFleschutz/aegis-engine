export module aegis.physics:forces;

import std;
import aegis.math;
import aegis.world;

// Scripts move dynamic bodies through these: velocities and impulses change the body at once, forces and torques
// accumulate and act in the next fixed step. Each takes the entity of a dynamic body in a playing world with a
// PhysicsSystem. A change wakes a sleeping body. All vectors are in world space.
//
// The setters report their own failures (docs/adr/0026-calls-for-scripts-report-their-own-failures.md): one that can't do
// what it is asked does nothing, logs a warning that names the entity and the reason (world::warnOnce: once per entity
// and reason) and returns false. That is so for an entity that is null or gone, one without a dynamic body (none, or a
// static or kinematic one), before the world begins (in the onCreate of a scene's start the physics hasn't begun yet) and
// without a PhysicsSystem, which is warned of once per world. The getters return none there, without a warning.
//
// An entity whose Collider or RigidBody comes while the world plays gets its body at the next fixed step, as its
// components and Transform are by then. The setters take it at once: when that step is to make a dynamic body, they
// return true, and what they ask is kept and done in call order once the body is made, before it moves. So a script can
// spawn a ball and throw it in the same update. A save game made in between keeps what was asked, so the ball flies in the
// loaded world too. What was asked goes with the entity or its Collider, and when the step makes no dynamic body after all
// (it warns when it makes none). While the Collider's collision mesh is still loading they fail, but what was asked before
// stays kept. The getters return none until the body is made.
//
// Of these, a character (CharacterController) has only its linear velocity: linearVelocity and setLinearVelocity take
// its entity too, setLinearVelocity also one whose character the next fixed step makes. For the others it is an entity
// without a dynamic body.
//
// teleport puts an entity somewhere else, where writing its Transform doesn't: it takes characters and kinematic bodies
// too. resizeCharacter takes only characters.
export namespace aegis::physics
{
/// @brief The body's or character's velocity in m/s
/// @note A character's is the one the last fixed step left it with after sliding along what it hit, the velocity of the
///       ground it stands on (CharacterGround::velocity) included: about zero for one that walks into a wall. A slope
///       or step it can walk up takes none of the walk's speed across the up axis; the slope adds the climb. Before its
///       first step it is zero, or the saved one after a save game.
[[nodiscard]] auto linearVelocity(Entity entity) -> std::optional<math::Float3>;
/// @brief The body's spin: its axis times its rate in radians per second
[[nodiscard]] auto angularVelocity(Entity entity) -> std::optional<math::Float3>;

/// @brief Sets the body's or character's velocity in m/s, replacing the one it had
/// @note The next fixed step moves a character as every step does, so only the part along the up axis lasts: in the air
///       always (a second jump), on the ground when it leaves the ground by 0.1 m/s or more (a jump pad). The part
///       across it gives way to the walk of CharacterController::desiredVelocity.
auto setLinearVelocity(Entity entity, const math::Float3& velocity) -> bool;
/// @brief Sets the body's spin (its axis times its rate in radians per second), replacing the one it had
auto setAngularVelocity(Entity entity, const math::Float3& velocity) -> bool;

/// @brief Adds a force in newtons at the body's center of mass. Forces added before a fixed step add up and act for
///        that step only: a thruster adds its force every step.
auto addForce(Entity entity, const math::Float3& force) -> bool;
/// @brief Adds a torque in newton meters (its axis times its strength), which adds up with others and acts for the next
///        fixed step only, like addForce
auto addTorque(Entity entity, const math::Float3& torque) -> bool;

/// @brief Adds an impulse in newton seconds at the body's center of mass: its velocity changes at once by impulse / mass
auto addImpulse(Entity entity, const math::Float3& impulse) -> bool;
/// @brief Adds an impulse in newton seconds at a point in world space: off the center of mass it spins the body too
/// @note For a body the next fixed step makes, the point counts from where that step makes it
auto addImpulseAt(Entity entity, const math::Float3& impulse, const math::Float3& point) -> bool;

/// @brief Puts the entity's dynamic or kinematic body, or its character, at a world-space location at once, meeting
///        nothing on the way and with no blended frame, and writes its Transform
/// @param location Where its origin goes, a character's feet. It should be free: what overlaps there is pushed apart.
/// @param rotation Kept when none is given. A character's turns only its Transform: its capsule stays upright.
/// @return False after a warning, changing nothing, where the setters above fail, but a kinematic body it moves
/// @note For an entity whose body or character the next fixed step makes, it only writes the Transform: that step makes
///       it there.
/// @note It keeps its velocity (a character's without the climb of a slope it walked up): a respawn that should stand
///       still sets it to zero (setLinearVelocity). A character's ground is the one at its new place at once
///       (characterGround), and its contacts are empty until its next step. It wakes a sleeping body, and those resting
///       on it. It works while the world's time scale is 0.
auto teleport(Entity entity, const math::Float3& location, std::optional<math::Quat> rotation = {}) -> bool;

/// @brief Gives the entity's character a capsule of another size at once (a crouch, a slide, standing up again), its feet
///        staying where they are, and writes the size into its CharacterController
/// @param radius In meters, above zero
/// @param height Its whole height in meters, feet to top: more than twice the radius
/// @return False, changing nothing, when the capsule doesn't fit among the bodies the character collides with (a low
///         ceiling, a box on its head, the slope a wider one stands on; like every character it keeps a gap of about 2 cm
///         to them, and needs a ceiling about 4 cm above its height): an answer, so without a warning. False after a
///         warning for sizes that make no capsule, for an entity without a character (one whose CharacterController came
///         since the last fixed step is made at its fields' size in the next: write those), for one that is null or gone,
///         before the world begins and without a PhysicsSystem.
/// @note A script whose capsule doesn't fit tries again in a later step. Ray casts and overlaps meet the new size at once,
///       characterGround is the ground under it, and characterContacts stay the last step's. It wakes the bodies resting
///       on the character. The size it has already always fits and wakes nothing, so a script can ask for its stance's
///       every step.
auto resizeCharacter(Entity entity, float radius, float height) -> bool;
}
