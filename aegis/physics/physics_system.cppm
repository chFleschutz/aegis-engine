export module aegis.physics:physics_system;

import std;
import aegis.math;
import aegis.world;
import :components;
import :forces;
import :layers;
import :queries;

export namespace aegis::physics
{
/// @brief Simulates a world's rigid bodies and characters with Jolt Physics: one Jolt physics system per world, stepped
///        once per fixed step while the world plays (it doesn't run in UpdateMode::Edit, so editing leaves the bodies
///        alone).
///
/// - onBegin gives each entity with a Collider a body at its global pose (location and rotation; the global scale
///   scales the shape), and dynamic and kinematic ones a DynamicTag; each entity with a CharacterController becomes a
///   character at its global location, with a DynamicTag; it makes them in the order of their entities' StableIds. A
///   body or character whose stepPoseSet is set (restored from a save game, see onSnapshot) starts instead at its saved
///   pose with its saved velocity, and the flag is cleared. One with a saved physics state (Collider::physicsState,
///   CharacterController::physicsState) takes its saved Jolt body ID, made before the others so none takes it, and gets
///   Jolt's saved state back once all are made: its motion, its sleep and the contacts the solver warm-starts from, so the
///   restored world steps exactly as the saved one would have. A Collider, RigidBody or CharacterController added or
///   removed later changes the bodies at the next fixed step; a removed Collider, CharacterController or entity loses
///   its body or character at once.
/// - Each fixed step moves the kinematic bodies to their entity's pose and the characters by their desired velocity
///   (CharacterController), steps Jolt by the step and keeps each dynamic body's pose and each character's location
///   before and after it.
/// - After each step it emits the contact events (ContactBegin, ContactEnd) of the pairs that started or stopped
///   touching, in pair order; a body that goes away (or is replaced, when its Collider or RigidBody changes) ends its
///   contacts at once.
/// - Once per frame, after the fixed steps (Phase::FixedUpdate) and so before the TransformSystem, it writes each
///   dynamic body's pose and each character's location, blended by the world's alpha, into its entity's Transform: in
///   its parent's space when it has one, keeping the Transform's scale (and a character's rotation). The blend runs from the step before the last (alpha 0) to the last one, so
///   the Transform trails the simulation by one step.
/// - An entity's pose (at begin, for a kinematic body, and its parent's for the write) is composed from the Transforms
///   of it and its ancestors, as the TransformSystem computes its GlobalTransform: the GlobalTransforms themselves are
///   not computed yet at begin and lag a frame behind a script that moved them.
/// - A MeshShape or ConvexShape is built once per collision mesh (its asset's slot) while the world plays and serves
///   every entity and scale that names it; a mesh reloaded meanwhile changes the bodies at the next begin. A MeshShape
///   on a dynamic or kinematic body, or a mesh that isn't loaded or makes no shape, leaves its entity without a body
///   (with a warning). One whose mesh slot is still pending (a load that finishes later) waits instead: each step tries
///   again, and the body comes once the mesh is ready (or the warning, if it failed).
/// - Bodies collide by their collision layers (Collider::layer, CharacterController::layer) and the CollisionLayers it
///   was made with: two bodies collide when at least one moves and their layers collide.
/// @note It makes itself the registry's context (world::Registry::setContext), where the engine's other code finds it.
class PhysicsSystem : public world::System
{
public:
    /// @brief The engine's down axis times 9.81 m/s²
    static constexpr math::Float3 DEFAULT_GRAVITY{ math::world::up<float> * -9.81f };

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
    void onReset(world::Registry& registry) override;
    /// @brief Writes each dynamic body's velocities and pose at the last step into its RigidBody's state fields, and
    ///        each character's velocity and feet into its CharacterController's, and sets their stepPoseSet; writes each
    ///        body's and character's physics state (its Jolt body ID and Jolt's state of it) into its Collider's or
    ///        CharacterController's physicsState
    /// @note The next fixed step clears the flags and physics states again: this world's bodies keep moving, so one
    ///       made for them later starts from its Transform.
    void onSnapshot(world::Registry& registry) override;

    [[nodiscard]] auto gravity() const -> math::Float3;
    /// @brief The world's gravity in m/s², DEFAULT_GRAVITY unless changed; takes effect at the next step
    void setGravity(const math::Float3& gravity);

    /// @brief The number of bodies in the simulation, static ones included
    [[nodiscard]] auto bodyCount() const -> std::size_t;
    /// @brief Whether the entity has a body (a character's inner body doesn't count)
    [[nodiscard]] auto hasBody(world::Entity entity) const -> bool;
    /// @brief Whether the entity is a character (CharacterController)
    [[nodiscard]] auto hasCharacter(world::Entity entity) const -> bool;
    /// @brief The collision layers it was made with
    [[nodiscard]] auto collisionLayers() const -> const CollisionLayers&;

    /// @brief physics::raycast on this world's bodies
    [[nodiscard]] auto raycast(const math::Float3& origin, const math::Float3& direction, float maxDistance, world::Entity ignore, LayerMask layers = LayerMask::all()) const
        -> std::optional<RayHit>;
    /// @brief physics::overlapSphere on this world's bodies
    [[nodiscard]] auto overlapSphere(const math::Float3& center, float radius, world::Entity ignore, LayerMask layers = LayerMask::all()) const -> std::vector<world::Entity>;
    /// @brief physics::overlapBox on this world's bodies
    [[nodiscard]] auto overlapBox(const math::Float3& center, const math::Float3& halfExtents, const math::Quat& rotation, world::Entity ignore,
        LayerMask layers = LayerMask::all()) const -> std::vector<world::Entity>;

    /// @brief physics::linearVelocity of this world's dynamic body
    [[nodiscard]] auto linearVelocity(world::Entity entity) const -> std::optional<math::Float3>;
    /// @brief physics::angularVelocity of this world's dynamic body
    [[nodiscard]] auto angularVelocity(world::Entity entity) const -> std::optional<math::Float3>;
    /// @brief physics::setLinearVelocity on this world's dynamic body
    auto setLinearVelocity(world::Entity entity, const math::Float3& velocity) -> bool;
    /// @brief physics::setAngularVelocity on this world's dynamic body
    auto setAngularVelocity(world::Entity entity, const math::Float3& velocity) -> bool;
    /// @brief physics::addForce on this world's dynamic body
    auto addForce(world::Entity entity, const math::Float3& force) -> bool;
    /// @brief physics::addTorque on this world's dynamic body
    auto addTorque(world::Entity entity, const math::Float3& torque) -> bool;
    /// @brief physics::addImpulse on this world's dynamic body
    auto addImpulse(world::Entity entity, const math::Float3& impulse) -> bool;
    /// @brief physics::addImpulseAt on this world's dynamic body
    auto addImpulseAt(world::Entity entity, const math::Float3& impulse, const math::Float3& point) -> bool;

private:
    struct Impl;

    void onBodyChanged(entt::registry& registry, entt::entity entity);
    void onColliderDestroyed(entt::registry& registry, entt::entity entity);
    void onCharacterDestroyed(entt::registry& registry, entt::entity entity);

    std::unique_ptr<Impl> m_impl;
};
}
