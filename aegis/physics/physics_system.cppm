export module aegis.physics:physics_system;

import std;
import aegis.math;
import aegis.world;
import :components;
import :forces;
import :layers;
import :queries;

namespace aegis::physics
{
// How the free functions (queries, forces and gravity) reach a PhysicsSystem's simulation
struct SystemAccess;
}

export namespace aegis::physics
{
/// @brief Simulates a world's rigid bodies and characters with Jolt Physics: one Jolt physics system per world, stepped
///        once per fixed step while the world plays (it doesn't run in UpdateMode::Edit, so editing leaves the bodies
///        alone).
///
/// - onBegin gives each entity with a Collider a body at its global pose (location and rotation; the global scale
///   scales the shape), and dynamic and kinematic ones a DynamicTag; each entity with a CharacterController becomes a
///   character at its global location, with a DynamicTag; it makes them in the order of their entities' StableIds. A
///   body or character with a saved motion (RigidBody::saved, CharacterController::saved: restored from a save game, see
///   onSnapshot) starts instead at its saved pose with its saved velocity, which uses the saved motion up. Another
///   dynamic body starts with its RigidBody's initialVelocity, or at rest when it replaces one. One with a
///   saved physics state (Collider::physicsState, CharacterController::physicsState) takes its saved Jolt body ID, made
///   before the others so none takes it, and gets Jolt's saved state back once all are made: its motion, its sleep and
///   the contacts the solver warm-starts from, so the restored world steps exactly as the saved one would have. A
///   Collider, RigidBody or CharacterController added or
///   removed later changes the bodies at the next fixed step, which first gives the new ones what scripts asked of them
///   since (setLinearVelocity, addImpulse, ...); a removed Collider, CharacterController or entity loses its body or
///   character at once. A save game keeps what was asked until then (RigidBody::askedMotion,
///   CharacterController::askedMotion), and the body or character made from it does it.
/// - Each fixed step first gives a dynamic body the friction, restitution, damping and gravity factor its RigidBody
///   holds, and a kinematic one the friction and restitution, where a script changed them since the last step.
/// - Each fixed step moves the kinematic bodies to their entity's pose and the characters by their desired velocity
///   (CharacterController), steps Jolt by the step and keeps each dynamic body's pose and each character's location
///   before and after it.
/// - After each step it emits the contact events (ContactBegin, ContactEnd) of the pairs that started or stopped
///   touching, in pair order; a body that goes away (or is replaced, when its Collider or RigidBody changes) ends its
///   contacts at once.
/// - Once per frame, after the fixed steps (Phase::FixedUpdate) and so before the TransformSystem, it writes each
///   dynamic body's pose and each character's location, blended by the world's alpha, into its entity's Transform: in
///   its parent's space when it has one, keeping the Transform's scale (and a character's rotation). The blend runs from the step before the last (alpha 0) to the last one, so
///   the Transform trails the simulation by one step. A pose a script writes there is overwritten: it moves such an
///   entity with physics::teleport.
/// - An entity's pose (at begin, for a kinematic body, and its parent's for the write) is composed from the Transforms
///   of it and its ancestors, as the TransformSystem computes its GlobalTransform: the GlobalTransforms themselves are
///   not computed yet at begin and lag a frame behind a script that moved them.
/// - A MeshShape or ConvexShape is built once per collision mesh (its asset's slot) while the world plays and serves
///   every entity and scale that names it; a mesh reloaded meanwhile changes the bodies at the next begin. A MeshShape
///   on a dynamic or kinematic body, or a mesh that isn't loaded or makes no shape, leaves its entity without a body
///   (with a warning). One whose mesh slot is still pending (a load that finishes later) waits instead: each step tries
///   again, and the body comes once the mesh is ready (or the warning, if it failed). What was asked of it before stays
///   kept until then.
/// - Bodies collide by their collision layers (Collider::layer, CharacterController::layer) and the CollisionLayers it
///   was made with: two bodies collide when at least one moves and their layers collide.
/// @note World::addSystem makes it the registry's context (world::Registry::setContext), where the free functions find it:
///       the ray casts, sweeps, overlaps, characterGround and characterContacts (queries), the velocity and force
///       functions, teleport, resizeCharacter, gravity and setGravity.
class PhysicsSystem : public world::System
{
public:
    /// @brief The engine's down axis times 9.81 m/s²
    static constexpr math::Float3 DEFAULT_GRAVITY{ math::worldUp * -9.81f };

    /// @param layers The collision layers that Collider::layer and CharacterController::layer name (the project's)
    explicit PhysicsSystem(CollisionLayers layers = {});
    PhysicsSystem(const PhysicsSystem&) = delete;
    PhysicsSystem(PhysicsSystem&&) = delete;
    ~PhysicsSystem() override;

    auto operator=(const PhysicsSystem&) -> PhysicsSystem& = delete;
    auto operator=(PhysicsSystem&&) -> PhysicsSystem& = delete;

    /// @brief Right after the fixed steps: the interpolated poses reach the Transforms before scripts and the
    ///        TransformSystem read them
    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::FixedUpdate; }

    void onAttach(world::Registry& registry) override;
    void onDetach(world::Registry& registry) override;
    void onBegin(world::Registry& registry) override;
    void onFixedUpdate(world::Registry& registry, float stepSeconds) override;
    void onUpdate(world::Registry& registry, float deltaSeconds) override;
    /// @brief Writes each dynamic body's velocities and pose at the last step into its RigidBody's saved motion, and
    ///        each character's velocity and feet into its CharacterController's; writes each
    ///        body's and character's physics state (its Jolt body ID and Jolt's state of it) into its Collider's or
    ///        CharacterController's physicsState. A dynamic body the next step makes in place of another is saved at rest at
    ///        its Transform, as that step makes it, with nothing of the old one, and a sleeping one whose gravity factor
    ///        changed since the last step awake, as that step wakes it. What scripts asked of a body or character that is
    ///        not made yet goes into its RigidBody's or CharacterController's askedMotion.
    /// @note The next fixed step clears the saved motions, physics states and asked motions again: this world's bodies keep
    ///       moving, so one made for them later starts from its Transform, and does what was asked once.
    void onSnapshot(world::Registry& registry) override;

    /// @brief The number of bodies in the simulation, static ones included
    [[nodiscard]] auto bodyCount() const -> std::size_t;
    /// @brief Whether the entity has a body (a character's inner body doesn't count)
    [[nodiscard]] auto hasBody(world::Entity entity) const -> bool;
    /// @brief Whether the entity is a character (CharacterController)
    [[nodiscard]] auto hasCharacter(world::Entity entity) const -> bool;
    /// @brief The collision layers it was made with
    [[nodiscard]] auto collisionLayers() const -> const CollisionLayers&;

private:
    friend struct SystemAccess;

    struct Impl;

    void onBodyChanged(entt::registry& registry, entt::entity entity);
    void onColliderDestroyed(entt::registry& registry, entt::entity entity);
    void onCharacterDestroyed(entt::registry& registry, entt::entity entity);

    std::unique_ptr<Impl> m_impl;
};

/// @brief The world's gravity in m/s², PhysicsSystem::DEFAULT_GRAVITY unless changed
/// @return None without a PhysicsSystem in the registry's context
[[nodiscard]] auto gravity(const world::Registry& registry) -> std::optional<math::Float3>;
/// @brief Sets the world's gravity in m/s²; it takes effect at the next fixed step
/// @return False after a warning, once per world, without a PhysicsSystem in the registry's context
auto setGravity(world::Registry& registry, const math::Float3& gravity) -> bool;
}
