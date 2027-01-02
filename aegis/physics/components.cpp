module aegis.physics;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.world;

namespace aegis::physics
{
namespace
{
auto shapeType(const Collider& collider) -> ShapeType
{
    return static_cast<ShapeType>(collider.shape.index());
}

void setShapeType(Collider& collider, ShapeType type)
{
    if (shapeType(collider) == type)
        return;
    switch (type)
    {
    case ShapeType::Box: collider.shape = BoxShape{}; break;
    case ShapeType::Sphere: collider.shape = SphereShape{}; break;
    case ShapeType::Capsule: collider.shape = CapsuleShape{}; break;
    case ShapeType::Mesh: collider.shape = MeshShape{}; break;
    case ShapeType::Convex: collider.shape = ConvexShape{}; break;
    }
}

auto halfExtents(const Collider& collider) -> math::Float3
{
    const auto* box = std::get_if<BoxShape>(&collider.shape);
    return box ? box->halfExtents : BoxShape{}.halfExtents;
}

void setHalfExtents(Collider& collider, math::Float3 value)
{
    if (auto* box = std::get_if<BoxShape>(&collider.shape))
        box->halfExtents = value;
}

auto radius(const Collider& collider) -> float
{
    if (const auto* sphere = std::get_if<SphereShape>(&collider.shape))
        return sphere->radius;
    if (const auto* capsule = std::get_if<CapsuleShape>(&collider.shape))
        return capsule->radius;
    return SphereShape{}.radius;
}

void setRadius(Collider& collider, float value)
{
    if (auto* sphere = std::get_if<SphereShape>(&collider.shape))
        sphere->radius = value;
    else if (auto* capsule = std::get_if<CapsuleShape>(&collider.shape))
        capsule->radius = value;
}

auto halfHeight(const Collider& collider) -> float
{
    const auto* capsule = std::get_if<CapsuleShape>(&collider.shape);
    return capsule ? capsule->halfHeight : CapsuleShape{}.halfHeight;
}

void setHalfHeight(Collider& collider, float value)
{
    if (auto* capsule = std::get_if<CapsuleShape>(&collider.shape))
        capsule->halfHeight = value;
}

auto mesh(const Collider& collider) -> assets::AssetRef<assets::CollisionMesh>
{
    if (const auto* triangles = std::get_if<MeshShape>(&collider.shape))
        return triangles->mesh;
    if (const auto* hull = std::get_if<ConvexShape>(&collider.shape))
        return hull->mesh;
    return {};
}

void setMesh(Collider& collider, assets::AssetRef<assets::CollisionMesh> value)
{
    if (auto* triangles = std::get_if<MeshShape>(&collider.shape))
        triangles->mesh = std::move(value);
    else if (auto* hull = std::get_if<ConvexShape>(&collider.shape))
        hull->mesh = std::move(value);
}

static_assert(std::variant_size_v<ColliderShape> == 5, "name the new shape in ShapeType, setShapeType and the fields");

// Registers a member of the component's saved motion as a state field of the component itself, where save games have it.
template<class Component, class Motion, class Member>
void savedMotionField(reflect::TypeBuilder<Component>& type, std::string_view name, Member Motion::* member, reflect::FieldMeta meta = {})
{
    type.property(
            name,
            [member](const Component& component) { return component.saved.*member; },
            [member](Component& component, Member value) { component.saved.*member = value; },
            std::move(meta))
        .state();
}

// CharacterController's version 1 had maxSlope in degrees. An override of a prefab may hold it alone or not at all.
auto maxSlopeToRadians(reflect::Node& fields) -> std::expected<void, reflect::Error>
{
    auto* slope = fields.find("maxSlope");
    if (!slope)
        return {};
    const auto degrees = reflect::fromNode(reflect::FieldKind::Float, *slope);
    if (!degrees)
        return {}; // No number: reading the field reports it, with its name and line
    auto radians = reflect::toNode(reflect::FieldKind::Float, math::radians(std::get<float>(*degrees)));
    if (!radians)
        return std::unexpected{ radians.error() };
    slope->text = std::move(radians->text);
    return {};
}
}

auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    auto body = world::registerComponent<RigidBody>(types, "RigidBody");
    if (!body)
        return std::unexpected{ body.error() };
    body->displayName("Rigid Body")
        .category("Physics")
        .field("motionType", &RigidBody::motionType, { .tooltip = "Static never moves, Kinematic follows its Transform, Dynamic falls and collides" })
        .field("mass", &RigidBody::mass, { .min = 0.001, .step = 0.1, .unit = "kg", .tooltip = "Only a dynamic body uses it" })
        .field("friction", &RigidBody::friction, { .min = 0.0, .step = 0.05 })
        .field("restitution", &RigidBody::restitution, { .min = 0.0, .max = 1.0, .step = 0.05, .tooltip = "Bounciness: 1 keeps all the speed along the contact" })
        .field("linearDamping", &RigidBody::linearDamping, { .min = 0.0, .step = 0.01 })
        .field("angularDamping", &RigidBody::angularDamping, { .min = 0.0, .step = 0.01 })
        .field("gravityFactor", &RigidBody::gravityFactor, { .step = 0.05, .tooltip = "0 floats, 1 falls with the world's gravity" })
        .field("initialVelocity", &RigidBody::initialVelocity, { .step = 0.1, .unit = "m/s", .tooltip = "What it starts with, in world space. Only a dynamic body uses it" });
    savedMotionField(*body, "velocity", &SavedBodyMotion::velocity, { .unit = "m/s" });
    savedMotionField(*body, "angularSpeed", &SavedBodyMotion::angularVelocity, { .unit = "rad/s" });
    savedMotionField(*body, "stepLocation", &SavedBodyMotion::location, { .unit = "m" });
    savedMotionField(*body, "stepRotation", &SavedBodyMotion::rotation);
    savedMotionField(*body, "stepPoseSet", &SavedBodyMotion::set);
    body->field("askedMotion", &RigidBody::askedMotion, { .readOnly = true, .tooltip = "What scripts asked of the body before it was made", .advanced = true })
        .state();
    if (auto status = body->status(); !status)
        return status;

    auto collider = world::registerComponent<Collider>(types, "Collider");
    if (!collider)
        return std::unexpected{ collider.error() };
    // 'shape' first: the scene loader sets the fields in this order, and the others write the shape it picks. Each size
    // is active for the shapes that have it, so the inspector shows and a file holds only the shape's own.
    collider->category("Physics")
        .property("shape", shapeType, setShapeType)
        .property("halfExtents", halfExtents, setHalfExtents, { .min = 0.0, .step = 0.05, .unit = "m", .tooltip = "Half the size along each axis" })
        .activeWhen("shape", ShapeType::Box)
        .property("radius", radius, setRadius, { .min = 0.0, .step = 0.05, .unit = "m" })
        .activeWhen("shape", ShapeType::Sphere, ShapeType::Capsule)
        .property("halfHeight", halfHeight, setHalfHeight, { .min = 0.0, .step = 0.05, .unit = "m", .tooltip = "Half the length between its caps" })
        .activeWhen("shape", ShapeType::Capsule)
        .property("mesh", mesh, setMesh, { .tooltip = "The model's mesh part it collides as" })
        .activeWhen("shape", ShapeType::Mesh, ShapeType::Convex)
        .field("offset", &Collider::offset, { .step = 0.05, .unit = "m", .tooltip = "The shape's center in the entity's space" })
        .field("sensor", &Collider::sensor, { .tooltip = "A trigger volume: reports what enters and leaves it, but nothing collides with it" })
        .field("layer", &Collider::layer, { .tooltip = "The collision layer's name from the project file; empty is Default" })
        .field("physicsState", &Collider::physicsState, { .readOnly = true, .tooltip = "The body's saved physics state", .advanced = true })
        .state();
    if (auto status = collider->status(); !status)
        return status;

    // desiredVelocity and grounded are runtime state that nothing saves: a script and the PhysicsSystem write them while
    // the world plays (a script's next step sets desiredVelocity again; the first step finds the ground again).
    auto character = world::registerComponent<CharacterController>(types, "CharacterController");
    if (!character)
        return std::unexpected{ character.error() };
    character->displayName("Character Controller")
        .category("Physics")
        .version(2)
        .migration(1, maxSlopeToRadians)
        .field("radius", &CharacterController::radius, { .min = 0.01, .step = 0.05, .unit = "m" })
        .field("height", &CharacterController::height, { .min = 0.03, .step = 0.05, .unit = "m", .tooltip = "Feet to top: more than twice the radius" })
        .field("maxSlope", &CharacterController::maxSlope, { .widget = reflect::FieldWidget::Angle, .min = 0.0, .max = math::radians(90.0), .step = math::radians(1.0), .tooltip = "The steepest slope it walks up" })
        .field("stepHeight", &CharacterController::stepHeight, { .min = 0.0, .step = 0.05, .unit = "m", .tooltip = "The highest step it climbs" })
        .field("pushStrength", &CharacterController::pushStrength, { .min = 0.0, .step = 10.0, .unit = "N", .tooltip = "The most force it pushes a dynamic body with" })
        .field("gravityFactor", &CharacterController::gravityFactor, { .step = 0.05, .tooltip = "0 floats, 1 falls with the world's gravity" })
        .field("layer", &CharacterController::layer, { .tooltip = "The collision layer's name from the project file; empty is Default" });
    savedMotionField(*character, "velocity", &SavedCharacterMotion::velocity, { .unit = "m/s" });
    savedMotionField(*character, "stepLocation", &SavedCharacterMotion::location, { .unit = "m" });
    savedMotionField(*character, "stepPoseSet", &SavedCharacterMotion::set);
    character->field("physicsState", &CharacterController::physicsState, { .readOnly = true, .tooltip = "The character's saved physics state", .advanced = true })
        .state()
        .field("askedMotion", &CharacterController::askedMotion, { .readOnly = true, .tooltip = "What scripts asked of the character before it was made", .advanced = true })
        .state();
    return character->status();
}
}
