export module aegis.physics:components;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;

export namespace aegis::physics
{
/// @brief How a body moves
enum class MotionType : std::uint8_t
{
    Static,    ///< Never moves; others collide with it
    Kinematic, ///< Follows its entity's Transform (a script moves it) and pushes dynamic bodies, unaffected by them
    Dynamic    ///< Moved by gravity and collisions; the PhysicsSystem writes its pose into the entity's Transform
};

/// @brief An entity's body in a playing world's physics. It needs a Collider for its shape; without one the entity has
///        no body (the PhysicsSystem warns at begin).
struct RigidBody
{
    MotionType motionType{ MotionType::Dynamic };
    /// @brief In kilograms; only a dynamic body uses it
    float mass{ 1.0f };
    float friction{ 0.5f };
    /// @brief Bounciness: 0 keeps nothing of the speed along the contact, 1 keeps all of it
    float restitution{ 0.0f };
    float linearDamping{ 0.05f };
    float angularDamping{ 0.05f };
    /// @brief 0 floats, 1 falls with the world's gravity
    float gravityFactor{ 1.0f };

    // State fields (saved in save games, not scene files) of a dynamic body: the PhysicsSystem writes them when a save
    // game captures the world (PhysicsSystem::onSnapshot), and a body made while stepPoseSet is set starts from them.
    /// @brief Its linear velocity in m/s at the last fixed step (physics::linearVelocity reads the live one)
    math::Float3 velocity{ 0.0f };
    /// @brief Its angular velocity in rad/s at the last fixed step (physics::angularVelocity reads the live one)
    math::Float3 angularSpeed{ 0.0f };
    /// @brief Its world-space location at the last fixed step (the Transform holds a blended one)
    math::Float3 stepLocation{ 0.0f };
    /// @brief Its world-space rotation at the last fixed step
    math::Quat stepRotation{ math::Quat::identity() };
    /// @brief Whether the fields above hold a saved motion: the body made next starts from them, and clears it
    bool stepPoseSet{ false };
};

/// @brief A box, by half its size along each axis
struct BoxShape
{
    math::Float3 halfExtents{ 0.5f };
};

struct SphereShape
{
    float radius{ 0.5f };
};

/// @brief A cylinder with half-sphere caps, standing along the entity's up axis (math::world::up)
struct CapsuleShape
{
    float radius{ 0.5f };
    /// @brief Half the length of the cylinder between the caps; the whole capsule is 2 * (halfHeight + radius) tall
    float halfHeight{ 0.5f };
};

/// @brief A static triangle mesh: the triangles of a model's mesh part, as they are. Only a static body may use it (Jolt
///        can't simulate a moving one); the PhysicsSystem gives a dynamic or kinematic one no body.
struct MeshShape
{
    assets::AssetRef<assets::CollisionMesh> mesh;
};

/// @brief The convex hull of a model's mesh part: the smallest convex shape around its positions. Any body may use it.
struct ConvexShape
{
    assets::AssetRef<assets::CollisionMesh> mesh;
};

/// @brief The shapes a Collider can have; a new shape is one more alternative (and its case in the PhysicsSystem)
using ColliderShape = std::variant<BoxShape, SphereShape, CapsuleShape, MeshShape, ConvexShape>;

/// @brief Names the alternatives of ColliderShape for the editor and the scene file (Collider's 'shape' field)
enum class ShapeType : std::uint8_t
{
    Box,
    Sphere,
    Capsule,
    Mesh,
    Convex
};

/// @brief The shape an entity collides with, at an offset from its location. The entity's global scale scales it.
///        An entity with a Collider and no RigidBody is a static body: moving the entity moves what is drawn, but the
///        body stays where it was made. What a script moves takes a kinematic RigidBody.
struct Collider
{
    ColliderShape shape; // A BoxShape, the first alternative
    /// @brief The shape's center in the entity's space (scaled with it)
    math::Float3 offset{ 0.0f };
    /// @brief A trigger volume: the body sends ContactBegin and ContactEnd for the moving bodies and characters that
    ///        enter and leave its shape, but nothing collides with it. Make it static (no RigidBody) or kinematic to
    ///        move it with its entity; a dynamic sensor falls through everything.
    bool sensor{ false };
    /// @brief The name of the body's collision layer (CollisionLayers, from the project file); empty is Default. An
    ///        unknown name warns at begin and puts the body on Default.
    std::string layer;

    // A state field (saved in save games, not scene files): the PhysicsSystem writes it when a save game captures the
    // world (PhysicsSystem::onSnapshot), and the body made next restores it and clears it.
    /// @brief The body's state in the physics world at the last fixed step, as Jolt keeps it (encoded): its body ID, its
    ///        motion and sleep, and the contacts the solver carries into the next step. A body made from it takes the
    ///        same ID and state, so a restored world steps as the saved one did. Empty for none.
    std::string physicsState;
};

/// @brief Walks its entity through a playing world as a character: an upright capsule that slides along walls, climbs
///        steps and slopes, sticks to the floor and pushes the dynamic bodies it walks into (Jolt's CharacterVirtual).
///        Each fixed step the PhysicsSystem moves it by desiredVelocity and gravity and writes its location, blended by
///        alpha, into the entity's Transform; it leaves the Transform's rotation and scale alone. A location a script
///        writes there is overwritten: it puts the character elsewhere with physics::teleport.
/// @note The entity's location is the capsule's bottom, the character's feet. The capsule stands along the up axis
///       (math::world::up) whatever the entity's rotation and scale, which don't change it. A Collider or RigidBody on
///       the same entity does nothing (the PhysicsSystem warns). Bodies, ray casts and overlaps meet the character
///       through an inner body of its shape, which carries its entity.
struct CharacterController
{
    /// @brief The capsule's radius in meters
    /// @note Read when the character is made, as height is: a playing character changes both with
    ///       physics::resizeCharacter, which writes them here
    float radius{ 0.3f };
    /// @brief The capsule's whole height in meters, feet to top: more than twice the radius. A playing character changes
    ///        it with physics::resizeCharacter.
    float height{ 1.8f };
    /// @brief The steepest slope it walks up, in degrees from level; steeper ground counts as a wall
    float maxSlope{ 50.0f };
    /// @brief The highest step it climbs, and how far down it follows the floor, in meters
    float stepHeight{ 0.3f };
    /// @brief The most force it pushes a dynamic body with, in newtons
    float pushStrength{ 100.0f };
    /// @brief How much of the world's gravity acts on it, read each fixed step: 0 floats (and presses down on nothing it
    ///        stands on), 1 falls, a negative one rises
    float gravityFactor{ 1.0f };
    /// @brief The name of the character's collision layer (CollisionLayers, from the project file), which its inner
    ///        body is on and its movement collides by; empty is Default. An unknown name warns at begin and uses Default.
    std::string layer;

    /// @brief The velocity a script asks for in m/s, read each fixed step (not saved). The part across the up axis
    ///        walks. The part along it is a jump: the take-off speed while grounded, ignored in the air, where the
    ///        character keeps its vertical speed and falls with the world's gravity times gravityFactor (a jump in the
    ///        air sets that speed with setLinearVelocity). Set it every step; it stays until changed, so a jump that
    ///        should happen once is cleared after the step.
    math::Float3 desiredVelocity{ 0.0f };
    /// @brief Whether it stands on ground no steeper than maxSlope after the last fixed step, or after a teleport or
    ///        resize since (the PhysicsSystem fills it; not saved)
    bool grounded{ false };

    // State fields (saved in save games, not scene files): the PhysicsSystem writes them when a save game captures the
    // world (PhysicsSystem::onSnapshot), and a character made while stepPoseSet is set starts from them.
    /// @brief Its velocity in m/s at the last fixed step, its fall speed included
    math::Float3 velocity{ 0.0f };
    /// @brief Its feet's world-space location at the last fixed step (the Transform holds a blended one)
    math::Float3 stepLocation{ 0.0f };
    /// @brief Whether the fields above hold a saved motion: the character made next starts from them, and clears it
    bool stepPoseSet{ false };
    /// @brief The character's and its inner body's state in the physics world at the last fixed step, as Jolt keeps
    ///        it (encoded), as Collider::physicsState is a body's; empty for none
    std::string physicsState;
};

/// @brief Registers RigidBody, Collider and CharacterController (see world::registerComponent), so a scene file saves
///        them and the editor shows them; CharacterController's desiredVelocity and grounded are not saved. Their
///        motion fields (velocity, stepLocation, ...) are state fields (reflect::TypeBuilder::state): save games keep
///        them, scene files don't.
/// @note Collider's shape is saved as the fields 'shape' (its ShapeType), 'halfExtents', 'radius', 'halfHeight' and
///       'mesh'. Each reads and writes the active shape; one the shape lacks reads as that shape's default and ignores
///       writes. Each size is active only for the shapes that have it (reflect::FieldInfo::activeWhen), so a file holds
///       only the shape's own. 'mesh' is an asset reference the asset library resolves (reflect::FieldInfo::assetSlot).
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;
}

export template<>
struct aegis::reflect::EnumNames<aegis::physics::MotionType>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::physics::MotionType>>({
        { "Static", aegis::physics::MotionType::Static },
        { "Kinematic", aegis::physics::MotionType::Kinematic },
        { "Dynamic", aegis::physics::MotionType::Dynamic },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::physics::ShapeType>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::physics::ShapeType>>({
        { "Box", aegis::physics::ShapeType::Box },
        { "Sphere", aegis::physics::ShapeType::Sphere },
        { "Capsule", aegis::physics::ShapeType::Capsule },
        { "Mesh", aegis::physics::ShapeType::Mesh },
        { "Convex", aegis::physics::ShapeType::Convex },
    });
};
